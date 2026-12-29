#include <Poseidon/Graphics/Textures/TextureBump.hpp>
#include <Poseidon/World/Season.hpp>
#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>

#include <glad/gl.h>

#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Graphics/Core/GLClear.hpp>
#include <Poseidon/Graphics/Core/GLCullState.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>
#include <Poseidon/Graphics/Shared/PNGWriter.hpp>
#include <PoseidonGL33/TextureGL33.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

// Self-contained offscreen depth render used to validate the GL shadow-depth
// path against the CPU oracle. Renders
// triangle geometry from the light into a depth FBO and reads the depth back.
// Off the live render path entirely — only invoked by the triShadowDepthProbe
// test verb, so it cannot affect normal rendering.

namespace
{
GLuint s_prog = 0;
GLint s_locVP = -1;
GLuint s_fbo = 0;
GLuint s_tex = 0;
int s_res = 0;
GLuint s_vao = 0;
GLuint s_vbo = 0;

// Cascade depth-map array (the live lit path; the single-layer s_fbo/s_tex above
// stays for the ShadowDepthProbe CPU-oracle cross-check test).
GLuint s_arrFbo = 0;
GLuint s_arrTex = 0;
int s_arrRes = 0;
int s_arrLayers = 0;

// Alpha-tested caster pass: a second depth program + mesh that samples the
// caster texture alpha and discards, so cutout foliage casts a leaf silhouette.
GLuint s_alphaProg = 0;
GLint s_alphaLocVP = -1;
GLint s_alphaLocTex = -1;
GLuint s_alphaVao = 0;
GLuint s_alphaVbo = 0;

struct ResolvedAlphaBatch
{
    GLuint handle;
    int firstVertex;
    int vertexCount;
    float leafLoss = 0; // (the season: a broadleaf's fallen leaves cast no shadow)
};
GLint s_alphaLocLeaf = -1;

// how many of a cut-out texture's leaves have fallen (0: not a broadleaf's, or summer)
float LeafLossFor(const TextureGL33* t33)
{
    const Poseidon::SeasonState& season = Poseidon::Season();
    if (!t33 || !season.on || season.leafLoss <= 0.0f || t33->ThermalClass() != Poseidon::TextureBump::kThermalFoliage)
        return 0.0f;
    return std::clamp(season.leafLoss * 1.2f - 0.1f, 0.0f, 1.0f);
}

const char* kVS = R"(#version 330 core
layout(location = 0) in vec3 pos;
uniform mat4 uLightVP;
void main() { gl_Position = uLightVP * vec4(pos, 1.0); }
)";

const char* kFS = R"(#version 330 core
void main() {}
)";

GLuint CompileOne(GLenum type, const char* src)
{
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[512];
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        LOG_ERROR(Graphics, "GL33 shadow-depth shader compile: {}", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

bool EnsureProgram()
{
    if (s_prog)
        return true;
    GLuint vs = CompileOne(GL_VERTEX_SHADER, kVS);
    GLuint fs = CompileOne(GL_FRAGMENT_SHADER, kFS);
    if (!vs || !fs)
        return false;
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        glDeleteProgram(prog);
        return false;
    }
    s_prog = prog;
    s_locVP = glGetUniformLocation(prog, "uLightVP");
    return true;
}

bool EnsureTarget(int res)
{
    if (s_fbo && s_res == res)
        return true;
    if (s_tex)
    {
        GL33Bind::OnTexDeleted(s_tex);
        glDeleteTextures(1, &s_tex);
        s_tex = 0;
    }
    if (s_fbo)
    {
        glDeleteFramebuffers(1, &s_fbo);
        s_fbo = 0;
    }

    glGenTextures(1, &s_tex);
    glBindTexture(GL_TEXTURE_2D, s_tex);
    GL33Bind::Invalidate(); // raw init-path bind on an unknown unit
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, res, res, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &s_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, s_tex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        LOG_ERROR(Graphics, "GL33 shadow-depth FBO incomplete: {}", static_cast<unsigned>(status));
        return false;
    }
    s_res = res;
    return true;
}

bool EnsureArrayTarget(int res, int layers)
{
    if (s_arrFbo && s_arrRes == res && s_arrLayers == layers)
        return true;
    if (s_arrTex)
    {
        glDeleteTextures(1, &s_arrTex);
        s_arrTex = 0;
    }
    if (s_arrFbo)
    {
        glDeleteFramebuffers(1, &s_arrFbo);
        s_arrFbo = 0;
    }

    glGenTextures(1, &s_arrTex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, s_arrTex);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, res, res, layers, 0, GL_DEPTH_COMPONENT, GL_FLOAT,
                 nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &s_arrFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_arrFbo);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_arrTex, 0, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        LOG_ERROR(Graphics, "GL33 cascade FBO incomplete: {}", static_cast<unsigned>(status));
        return false;
    }
    s_arrRes = res;
    s_arrLayers = layers;
    return true;
}

bool EnsureMesh()
{
    if (s_vao)
        return true;
    glGenVertexArrays(1, &s_vao);
    glGenBuffers(1, &s_vbo);
    GL33Bind::Vao(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    GL33Bind::Vao(0);
    return true;
}

const char* kAlphaVS = R"(#version 330 core
layout(location = 0) in vec3 pos;
layout(location = 1) in vec2 uv;
uniform mat4 uLightVP;
out vec2 vUV;
void main() { vUV = uv; gl_Position = uLightVP * vec4(pos, 1.0); }
)";

const char* kAlphaFS = R"(#version 330 core
in vec2 vUV;
uniform sampler2D uTex;
uniform float uLeaf; // the season: share of a broadleaf's leaves fallen (as GpSeasonFoliage)
float gpHash(vec2 p) { // (as the lit shaders' gpHash: the same leaves fall)
    uvec2 u = floatBitsToUint(p);
    uint h = u.x * 0x9e3779b9u ^ (u.y + 0x7f4a7c15u) * 0x85ebca6bu;
    h ^= h >> 16; h *= 0x7feb352du;
    h ^= h >> 15; h *= 0x846ca68bu;
    h ^= h >> 16;
    return float(h >> 8) * (1.0 / 16777216.0);
}
void main() {
    vec4 t = texture(uTex, vUV);
    if (t.a < 0.5) discard;
    if (uLeaf > 0.0) {
        float leafy = smoothstep(0.012, 0.07, t.g - 0.5 * (t.r + t.b));
        if (leafy > 0.35 && gpHash(floor(vUV * 48.0) + 0.37) < uLeaf * 1.02) discard;
    }
}
)";

bool EnsureAlphaProgram()
{
    if (s_alphaProg)
        return true;
    GLuint vs = CompileOne(GL_VERTEX_SHADER, kAlphaVS);
    GLuint fs = CompileOne(GL_FRAGMENT_SHADER, kAlphaFS);
    if (!vs || !fs)
        return false;
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        glDeleteProgram(prog);
        return false;
    }
    s_alphaProg = prog;
    s_alphaLocVP = glGetUniformLocation(prog, "uLightVP");
    s_alphaLocTex = glGetUniformLocation(prog, "uTex");
    s_alphaLocLeaf = glGetUniformLocation(prog, "uLeaf");
    return true;
}

bool EnsureAlphaMesh()
{
    if (s_alphaVao)
        return true;
    glGenVertexArrays(1, &s_alphaVao);
    glGenBuffers(1, &s_alphaVbo);
    GL33Bind::Vao(s_alphaVao);
    glBindBuffer(GL_ARRAY_BUFFER, s_alphaVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    GL33Bind::Vao(0);
    return true;
}
} // namespace

namespace
{
// Render `vertCount` world-space triangle vertices from the light into the depth
// FBO; optionally read the depth back. Depth state goes through the Core bundles
// so the GL-state audits stay green; ApplyPipeline re-owns depth/cull on the next
// draw, so only bindings (FBO / program / VAO / buffer / viewport) are restored.
bool RenderDepthFBO(void* glContext, const float* lightVP16, const float* triXYZ, int vertCount, int res,
                    float* outDepthOrNull)
{
    if (!glContext || !lightVP16 || !triXYZ || vertCount < 3 || res <= 0)
        return false;
    if (!EnsureProgram() || !EnsureTarget(res) || !EnsureMesh())
        return false;

    GLint prevFBO = 0, prevProg = 0, prevVAO = 0, prevArrayBuf = 0;
    GLint prevVP[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);
    glGetIntegerv(GL_VIEWPORT, prevVP);
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glViewport(0, 0, res, res);
    Poseidon::render::depthstencil::Normal(/*hasStencil*/ false); // test on, LEQUAL, write on
    Poseidon::render::cull::None();                               // single-map probe: capture both faces
    glClearDepth(1.0);
    Poseidon::render::clear::WithMask(GL_DEPTH_BUFFER_BIT);

    glUseProgram(s_prog);
    glUniformMatrix4fv(s_locVP, 1, GL_FALSE, lightVP16);

    GL33Bind::Vao(s_vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertCount) * 3 * sizeof(float), triXYZ, GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, vertCount);

    // GL_DEPTH_COMPONENT float == window-space depth in [0,1]; with ZERO_TO_ONE
    // clip control window z == NDC z, matching the CPU oracle. Origin bottom-left.
    if (outDepthOrNull)
        glReadPixels(0, 0, res, res, GL_DEPTH_COMPONENT, GL_FLOAT, outDepthOrNull);

    glDisable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(0.0f, 0.0f);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFBO));
    glViewport(prevVP[0], prevVP[1], prevVP[2], prevVP[3]);
    glUseProgram(static_cast<GLuint>(prevProg));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevArrayBuf));
    GL33Bind::Vao(static_cast<GLuint>(prevVAO));
    return true;
}

using CasterRange = Poseidon::Engine::ShadowCasterRange;

// Draw the part of [first, first + count) that reaches the cascade: neighbouring
// runs joined, all in one call. `next` walks the ranges along with the batches,
// which are in the same order. No ranges: the whole run.
void DrawCascadeCasters(const CasterRange* ranges, int rangeCount, int& next, int first, int count, int cascade)
{
    if (!ranges)
    {
        glDrawArrays(GL_TRIANGLES, first, count);
        return;
    }
    static std::vector<GLint> firsts;
    static std::vector<GLsizei> counts;
    firsts.clear();
    counts.clear();
    for (; next < rangeCount && ranges[next].firstVertex < first + count; next++)
    {
        const CasterRange& r = ranges[next];
        if (((r.cascades >> cascade) & 1u) == 0 || r.vertexCount < 3)
            continue;
        if (!firsts.empty() && firsts.back() + counts.back() == r.firstVertex)
        {
            counts.back() += r.vertexCount;
            continue;
        }
        firsts.push_back(r.firstVertex);
        counts.push_back(r.vertexCount);
    }
    if (!firsts.empty())
        glMultiDrawArrays(GL_TRIANGLES, firsts.data(), counts.data(), static_cast<GLsizei>(firsts.size()));
}

// Render the casters into each cascade layer of the depth array, once per cascade
// with that cascade's light-VP: solid triangles with the depth-only program, then
// the alpha-cutout batches with the texture-alpha-discard program (one bind per
// caster texture). Depth/clear go through the Core bundles so the GL-state audits
// stay green; ApplyPipeline re-owns depth/cull/texture on the next draw.
bool RenderCascadeArray(void* glContext, const float* lightVPs, int numCascades, int res, const float* solidXYZ,
                        int solidVertCount, const float* alphaXYZUV, int alphaVertCount,
                        const ResolvedAlphaBatch* batches, int batchCount, const CasterRange* solidRanges,
                        int solidRangeCount, const CasterRange* alphaRanges, int alphaRangeCount)
{
    const bool haveSolid = solidXYZ && solidVertCount >= 3;
    const bool haveAlpha = alphaXYZUV && alphaVertCount >= 3 && batches && batchCount > 0;
    if (!glContext || !lightVPs || res <= 0 || numCascades < 1 || (!haveSolid && !haveAlpha))
        return false;
    if (!EnsureProgram() || !EnsureArrayTarget(res, numCascades) || !EnsureMesh())
        return false;
    if (haveAlpha && (!EnsureAlphaProgram() || !EnsureAlphaMesh()))
        return false;

    GLint prevFBO = 0, prevProg = 0, prevVAO = 0, prevArrayBuf = 0;
    GLint prevVP[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);
    glGetIntegerv(GL_VIEWPORT, prevVP);

    glBindFramebuffer(GL_FRAMEBUFFER, s_arrFbo);
    glViewport(0, 0, res, res);
    Poseidon::render::depthstencil::Normal(/*hasStencil*/ false);
    Poseidon::render::cull::None();

    // Upload the (cascade-invariant) geometry once; only the light-VP changes per layer.
    if (haveSolid)
    {
        GL33Bind::Vao(s_vao);
        glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(solidVertCount) * 3 * sizeof(float), solidXYZ,
                     GL_DYNAMIC_DRAW);
    }
    if (haveAlpha)
    {
        GL33Bind::Vao(s_alphaVao);
        glBindBuffer(GL_ARRAY_BUFFER, s_alphaVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(alphaVertCount) * 5 * sizeof(float), alphaXYZUV,
                     GL_DYNAMIC_DRAW);
    }

    glClearDepth(1.0);
    // slope-scaled depth offset: surfaces at a grazing angle to the sun (and
    // ones facing away, whose own back faces are stored) no longer shadow
    // themselves in stripes (acne)
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);
    for (int i = 0; i < numCascades; i++)
    {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, s_arrTex, 0, i);
        Poseidon::render::clear::WithMask(GL_DEPTH_BUFFER_BIT);

        if (haveSolid)
        {
            // Store the BACK faces (cull front): a lit front-facing surface is then
            // strictly nearer the light than the stored depth, so it cannot
            // self-shadow — kills the soldier's self-shadow acne/animation flicker
            // and lets the bias stay tiny (no peter-panning / shadows vanishing up
            // close). ApplyPipeline re-owns cull on the next draw.
            Poseidon::render::cull::Front();
            glUseProgram(s_prog);
            glUniformMatrix4fv(s_locVP, 1, GL_FALSE, lightVPs + i * 16);
            GL33Bind::Vao(s_vao);
            int next = 0;
            DrawCascadeCasters(solidRanges, solidRangeCount, next, 0, solidVertCount, i);
        }
        if (haveAlpha)
        {
            Poseidon::render::cull::None(); // cutout foliage is two-sided
            glUseProgram(s_alphaProg);
            glUniformMatrix4fv(s_alphaLocVP, 1, GL_FALSE, lightVPs + i * 16);
            glUniform1i(s_alphaLocTex, 0);
            GL33Bind::ActiveUnit(0);
            GL33Bind::Vao(s_alphaVao);
            int next = 0;
            for (int b = 0; b < batchCount; b++)
            {
                if (batches[b].vertexCount < 3)
                    continue;
                GL33Bind::Tex2D(0, batches[b].handle);
                glUniform1f(s_alphaLocLeaf, batches[b].leafLoss);
                DrawCascadeCasters(alphaRanges, alphaRangeCount, next, batches[b].firstVertex, batches[b].vertexCount,
                                   i);
            }
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFBO));
    glViewport(prevVP[0], prevVP[1], prevVP[2], prevVP[3]);
    glUseProgram(static_cast<GLuint>(prevProg));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevArrayBuf));
    GL33Bind::Vao(static_cast<GLuint>(prevVAO));
    return true;
}
} // namespace

bool EngineGL33::ShadowDepthProbe(const float* lightVP16, const float* triXYZ, int vertCount, int res, float* outDepth)
{
    if (!outDepth)
        return false;
    const bool ok = RenderDepthFBO(_glContext, lightVP16, triXYZ, vertCount, res, outDepth);
    // RenderDepthFBO writes cull/depth directly and restores only bindings; drop
    // the pass-dedup cache so a later lit draw re-applies its raster state.
    InvalidatePipelineCache();
    return ok;
}

void EngineGL33::RenderShadowDepthScene(const float* lightVPs, const float* splitViewDist, const float* camFwd3,
                                        int numCascades, int omniCount, int res, const ShadowCasterSet& casters)
{
    if (numCascades > kShadowCascades)
        numCascades = kShadowCascades;

    // Resolve each alpha batch's caster texture to a GL handle (loading its base
    // mip if the depth pass beat the lit draw to it), like SetTexture does.
    std::vector<ResolvedAlphaBatch> resolved;
    resolved.reserve(static_cast<size_t>(casters.alphaBatchCount));
    for (int b = 0; b < casters.alphaBatchCount; b++)
    {
        const ShadowCasterBatch& src = casters.alphaBatches[b];
        TextureGL33* t33 = static_cast<TextureGL33*>(src.texture);
        if (_textBank && t33)
            _textBank->UseMipmap(t33, 0, 0);
        GLuint handle = t33 ? t33->GetHandle() : _fallbackWhiteTex;
        if (handle == 0)
            handle = _fallbackWhiteTex;
        resolved.push_back({handle, src.firstVertex, src.vertexCount, LeafLossFor(t33)});
    }

    const bool rendered = numCascades >= 1 &&
                          RenderCascadeArray(_glContext, lightVPs, numCascades, res, casters.solidXYZ,
                                             casters.solidVertexCount, casters.alphaXYZUV, casters.alphaVertexCount,
                                             resolved.data(), static_cast<int>(resolved.size()),
                                             casters.solidRanges, casters.solidRangeCount, casters.alphaRanges,
                                             casters.alphaRangeCount);
    if (numCascades >= 1)
    {
        // The cascade loop writes cull::Front/None directly and RenderCascadeArray
        // restores only bindings, not raster state. Drop the effort-06 pass-dedup
        // cache so the next lit draw re-applies its own cull via ApplyPipeline
        // instead of inheriting the depth pass's front-face cull (which would
        // front-face-cull the geometry away). Mirrors the FlushQueue invalidation.
        InvalidatePipelineCache();
    }
    if (!rendered)
    {
        _shadowMapActive = false;
        return;
    }
    _shadowMapTex = s_arrTex;
    _shadowMapRes = res;
    _shadowCascades = numCascades;
    _shadowOmniCount = (omniCount < 0) ? 0 : (omniCount > numCascades ? numCascades : omniCount);
    for (int i = 0; i < numCascades * 16; i++)
    {
        _shadowMapVP[i] = lightVPs[i];
    }
    for (int i = 0; i < numCascades; i++)
    {
        _shadowSplits[i] = splitViewDist[i];
    }
    _shadowCamPos[0] = _frameState.cameraPos[0];
    _shadowCamPos[1] = _frameState.cameraPos[1];
    _shadowCamPos[2] = _frameState.cameraPos[2];
    _shadowCamFwd[0] = camFwd3[0];
    _shadowCamFwd[1] = camFwd3[1];
    _shadowCamFwd[2] = camFwd3[2];
    _shadowMapActive = true;
}

bool EngineGL33::DumpShadowMap(const char* path)
{
    if (!_glContext || !path || !_shadowMapActive || !s_arrTex || _shadowMapRes <= 0 || _shadowCascades < 1)
        return false;
    const int res = _shadowMapRes;
    // Read the whole array and dump cascade 0 (the tightest, near cascade).
    std::vector<float> all(static_cast<size_t>(res) * res * _shadowCascades, 1.0f);
    GLint prevTex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &prevTex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, s_arrTex);
    glGetTexImage(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT, GL_FLOAT, all.data());
    glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(prevTex));
    const float* depth = all.data(); // layer 0

    std::vector<uint8_t> gray(static_cast<size_t>(res) * res);
    for (int y = 0; y < res; y++)
    {
        const float* srcRow = depth + static_cast<size_t>(res - 1 - y) * res; // bottom-origin -> top-down
        uint8_t* dstRow = gray.data() + static_cast<size_t>(y) * res;
        for (int x = 0; x < res; x++)
        {
            float d = srcRow[x];
            dstRow[x] =
                (d >= 0.999f) ? static_cast<uint8_t>(35) : static_cast<uint8_t>((0.15f + (1.0f - d) * 0.85f) * 255.0f);
        }
    }
    return ::PNGWriter::WritePNG(path, res, res, 1, gray.data());
}

bool EngineGL33::ShadowMapCacheSelfTest()
{
    if (!_glContext)
        return true; // no GL context — not applicable, don't fail the suite

    const bool savedActive = _shadowMapActive;

    // Prime the pass-dedup cache as if a lit draw had just set it, then run a
    // one-cascade depth pass on a tiny caster. The depth pass leaves cull::Front
    // behind; the next identical-descriptor lit draw would short-circuit
    // ApplyPipeline and inherit it, front-face-culling the geometry away — unless
    // the depth pass invalidated the cache. Assert it did.
    _lastApplied.valid = true;

    const float lightVP[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float tri[9] = {-1.0f, 0.0f, -1.0f, 1.0f, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f};
    const float splits[1] = {10.0f};
    const float fwd[3] = {0.0f, 0.0f, 1.0f};
    ShadowCasterSet cs;
    cs.solidXYZ = tri;
    cs.solidVertexCount = 3;

    RenderShadowDepthScene(lightVP, splits, fwd, /*numCascades*/ 1, /*omniCount*/ 0, /*res*/ 256, cs);

    const bool invalidated = !_lastApplied.valid;
    _shadowMapActive = savedActive;
    return invalidated;
}

// ---------------------------------------------------------------------------
// Rain cover: the shadow casters seen from the sky along the rain's fall, a
// depth map round the camera (unit 14). The lit shaders keep what lies under
// something dry; the rain's own drops are hidden under it (no rain indoors).
// ---------------------------------------------------------------------------
namespace Poseidon
{
// (EngineGL33_Shaders.cpp: the world's wetness, and the sky block's rain part)
bool GpRainWanted();
void GpRainFallDirection(float out3[3]);
bool SnowCoverFixed();
bool SnowLies();
void GpBindRainCover(bool drops);
void GpSetRainCover(const float* vp16, float bias, bool on);
bool GpUpdateWetMap(void* context, GLuint coverTex, GLuint coverCmpSampler, const float* coverVP, float bias,
                    const float* cam3, float rainNow, float gameTime);
float GpRainNow();
} // namespace Poseidon

namespace
{
GLuint s_rainFbo = 0;
GLuint s_rainTex = 0;
// (what stands still, drawn now and then and kept: the map each frame starts
// as a copy of it, the moving things drawn over)
GLuint s_rainStaticFbo = 0;
GLuint s_rainStaticTex = 0;
bool s_rainStaticHave = false;
float s_rainStaticCam[3] = {0, 0, 0};
float s_rainStaticFall[3] = {0, 0, 0};
float s_rainStaticVP[16] = {};
float s_rainStaticTime = -1;
GLuint s_rainCmpSampler = 0;
int s_rainRes = 0;
void* s_rainContext = nullptr;

bool EnsureRainTarget(void* context, int res)
{
    if (s_rainContext != context)
    {
        // (a new GL context: the old names went with the old one)
        s_rainFbo = s_rainTex = 0;
        s_rainStaticFbo = s_rainStaticTex = 0;
        s_rainStaticHave = false;
        s_rainCmpSampler = 0;
        s_rainRes = 0;
        s_rainContext = context;
    }
    if (s_rainFbo && s_rainRes == res)
        return true;
    if (s_rainTex)
        glDeleteTextures(1, &s_rainTex);
    if (s_rainFbo)
        glDeleteFramebuffers(1, &s_rainFbo);
    if (s_rainStaticTex)
        glDeleteTextures(1, &s_rainStaticTex);
    if (s_rainStaticFbo)
        glDeleteFramebuffers(1, &s_rainStaticFbo);
    s_rainStaticHave = false;
    glGenTextures(1, &s_rainStaticTex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_rainStaticTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, res, res, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &s_rainStaticFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_rainStaticFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, s_rainStaticTex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const bool staticOk = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!staticOk)
    {
        LOG_ERROR(Graphics, "GL33 rain cover static FBO incomplete");
        glDeleteFramebuffers(1, &s_rainStaticFbo);
        s_rainStaticFbo = 0;
        return false;
    }
    glGenTextures(1, &s_rainTex);
    glActiveTexture(GL_TEXTURE14);
    glBindTexture(GL_TEXTURE_2D, s_rainTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, res, res, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    glActiveTexture(GL_TEXTURE0);
    GL33Bind::Invalidate();
    // (the lit shaders read it filtered and compared too, on unit 15: smooth
    // edges to the rain's shadow for one fetch)
    if (!s_rainCmpSampler)
    {
        glGenSamplers(1, &s_rainCmpSampler);
        glSamplerParameteri(s_rainCmpSampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glSamplerParameteri(s_rainCmpSampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glSamplerParameteri(s_rainCmpSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glSamplerParameteri(s_rainCmpSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glSamplerParameteri(s_rainCmpSampler, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glSamplerParameteri(s_rainCmpSampler, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    }
    glGenFramebuffers(1, &s_rainFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_rainFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, s_rainTex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        LOG_ERROR(Graphics, "GL33 rain cover FBO incomplete: {}", static_cast<unsigned>(status));
        glDeleteFramebuffers(1, &s_rainFbo);
        s_rainFbo = 0;
        return false;
    }
    s_rainRes = res;
    return true;
}
} // namespace

namespace Poseidon
{
// The cover map on units 14 and 15: for the drops and flakes, with the men and
// vehicles in it (none falls inside a cab); for the lit shaders while snow lies,
// what stands still only, so the snow's shelter doesn't go about under them
// (the owner 11-30). The rain and screen rain bind it for the drops, then back.
void GpBindRainCover(bool drops)
{
    if (!s_rainTex)
        return;
    const GLuint tex = !drops && s_rainStaticTex && SnowCoverFixed() ? s_rainStaticTex : s_rainTex;
    glActiveTexture(GL_TEXTURE14);
    glBindTexture(GL_TEXTURE_2D, tex);
    glActiveTexture(GL_TEXTURE15);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindSampler(15, s_rainCmpSampler);
    glActiveTexture(GL_TEXTURE0);
    GL33Bind::Invalidate();
}
} // namespace Poseidon

bool EngineGL33::WantRainCover() const
{
    static const bool off = std::getenv("GHOSTPOINT_NO_RAIN_COVER") != nullptr;
    return !off && _glContext && Poseidon::GpRainWanted();
}

// What stands still is drawn into the cover only now and then: when there is
// none yet, the camera has gone 4 m from where it was drawn, the rain's fall
// has turned, or every 3 s (a house blown down). The Scene then collects it.
bool EngineGL33::WantRainCoverStatic() const
{
    if (!s_rainStaticHave)
        return true;
    // GPDBG_RAINCOVER_HOLD: never draw what stands still again after the first time (a test)
    static const bool hold = std::getenv("GPDBG_RAINCOVER_HOLD") != nullptr;
    if (hold)
        return false;
    const float* cam = _frameState.cameraPos;
    const float dx = cam[0] - s_rainStaticCam[0], dz = cam[2] - s_rainStaticCam[2], dy = cam[1] - s_rainStaticCam[1];
    if (dx * dx + dz * dz > 16.0f || std::fabs(dy) > 20.0f)
        return true;
    float f[3];
    Poseidon::GpRainFallDirection(f);
    if (f[0] * s_rainStaticFall[0] + f[1] * s_rainStaticFall[1] + f[2] * s_rainStaticFall[2] < 0.9995f)
        return true;
    const float now = Glob.time.toFloat();
    return now < s_rainStaticTime || now - s_rainStaticTime > 3.0f;
}

void EngineGL33::RenderRainCover(const ShadowCasterSet& casters, const ShadowCasterSet& moving)
{
    // 128 m square round the camera, 1024 texels (12.5 cm), 200 m above and below
    constexpr int kRes = 1024;
    constexpr float kHalf = 64.0f;
    constexpr float kDepth = 400.0f;
    const bool haveSolid = casters.solidXYZ && casters.solidVertexCount >= 3;
    const bool haveAlpha = casters.alphaXYZUV && casters.alphaVertexCount >= 3 && casters.alphaBatches &&
                           casters.alphaBatchCount > 0;
    if (!WantRainCover() || !EnsureProgram() || !EnsureMesh() ||
        (haveAlpha && (!EnsureAlphaProgram() || !EnsureAlphaMesh())) || !EnsureRainTarget(_glContext, kRes))
    {
        Poseidon::GpSetRainCover(nullptr, 0, false);
        return;
    }
    // (new static casters this frame: draw them; none: the kept ones)
    const bool redraw = haveSolid || haveAlpha;
    if (!redraw && !s_rainStaticHave)
    {
        Poseidon::GpSetRainCover(nullptr, 0, false);
        return;
    }

    // the view down the rain's fall (f), across it (r, u); a world-anchored
    // grid (the centre snapped to whole texels) so the edges don't crawl
    float f[3];
    Poseidon::GpRainFallDirection(f);
    float up[3] = {0, 0, 1};
    if (std::fabs(f[2]) > 0.9f)
        up[0] = 1, up[2] = 0;
    float r[3] = {up[1] * f[2] - up[2] * f[1], up[2] * f[0] - up[0] * f[2], up[0] * f[1] - up[1] * f[0]};
    float rl = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    for (float& v : r)
        v /= rl;
    float u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    const float* cam = _frameState.cameraPos;
    const float texel = 2 * kHalf / kRes;
    const float cr = cam[0] * r[0] + cam[1] * r[1] + cam[2] * r[2];
    const float cu = cam[0] * u[0] + cam[1] * u[1] + cam[2] * u[2];
    const float offR = cr - std::floor(cr / texel) * texel;
    const float offU = cu - std::floor(cu / texel) * texel;
    // column-major: x = (p.r + offR) / half, y = (p.u + offU) / half, z = (p.f + depth/2) / depth
    const float vpFresh[16] = {r[0] / kHalf, u[0] / kHalf, f[0] / kDepth, 0,
                               r[1] / kHalf, u[1] / kHalf, f[1] / kDepth, 0,
                               r[2] / kHalf, u[2] / kHalf, f[2] / kDepth, 0,
                               offR / kHalf, offU / kHalf, 0.5f,          1};
    if (redraw)
    {
        std::memcpy(s_rainStaticVP, vpFresh, sizeof(vpFresh));
        for (int i = 0; i < 3; i++)
        {
            s_rainStaticCam[i] = cam[i];
            s_rainStaticFall[i] = f[i];
        }
        s_rainStaticTime = Glob.time.toFloat();
    }
    // the kept map, for the camera now (its casters are camera-relative to
    // where it was then): moved by how far the camera has gone since
    float vp[16];
    std::memcpy(vp, s_rainStaticVP, sizeof(vp));
    {
        const float d[3] = {cam[0] - s_rainStaticCam[0], cam[1] - s_rainStaticCam[1], cam[2] - s_rainStaticCam[2]};
        for (int row = 0; row < 3; row++)
            vp[12 + row] += vp[row] * d[0] + vp[4 + row] * d[1] + vp[8 + row] * d[2];
    }

    GLint prevFBO = 0, prevProg = 0, prevVAO = 0, prevArrayBuf = 0;
    GLint prevVP[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);
    glGetIntegerv(GL_VIEWPORT, prevVP);

    glBindFramebuffer(GL_FRAMEBUFFER, s_rainStaticFbo);
    glViewport(0, 0, kRes, kRes);
    Poseidon::render::depthstencil::Normal(/*hasStencil*/ false);
    Poseidon::render::cull::None(); // (a roof keeps the rain off from either side)
    glDisable(GL_POLYGON_OFFSET_FILL);
    // GPDBG_RAINCOVER_REDRAWS: log each frame what stands still is drawn again
    static const bool logRedraws = std::getenv("GPDBG_RAINCOVER_REDRAWS") != nullptr;
    if (redraw && logRedraws)
        LOG_INFO(Graphics, "GPDBG raincover redraw: frame {} time {:.2f} solid {} alpha {} verts", GetFrameCounter(),
                 Glob.time.toFloat(), haveSolid ? casters.solidVertexCount : 0, haveAlpha ? casters.alphaVertexCount : 0);
    if (redraw)
    {
        glClearDepth(1.0);
        Poseidon::render::clear::WithMask(GL_DEPTH_BUFFER_BIT);
        s_rainStaticHave = true;
    }
    if (haveSolid)
    {
        glUseProgram(s_prog);
        glUniformMatrix4fv(s_locVP, 1, GL_FALSE, vpFresh);
        GL33Bind::Vao(s_vao);
        glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(casters.solidVertexCount) * 3 * sizeof(float),
                     casters.solidXYZ, GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, casters.solidVertexCount);
    }
    // GPDBG_RAINCOVER_NOALPHA: no cut-out casters (leaves, fences) in it (a test)
    static const bool noAlpha = std::getenv("GPDBG_RAINCOVER_NOALPHA") != nullptr;
    // (while snow lies and none falls as rain: the trees' and fences' cut-outs
    // left out, their lacy shelter in the snow looked wrong (snow falls from
    // every side) and cost the most; only what is solid overhead keeps it
    // off, softly; the owner 12-02)
    // (and in the rain on lying snow too: the cut-outs had sheltered it in
    // stepped square blocks under a forest's canopy cards. GPDBG_WETCUT 2048
    // in the shader still leaves the cover out of the snow, a test)
    const bool snowCover = Poseidon::SnowLies() && !std::getenv("GHOSTPOINT_SNOW_LEAF_COVER");
    if (haveAlpha && !noAlpha && !snowCover)
    {
        glUseProgram(s_alphaProg);
        glUniformMatrix4fv(s_alphaLocVP, 1, GL_FALSE, vpFresh);
        glUniform1i(s_alphaLocTex, 0);
        GL33Bind::Vao(s_alphaVao);
        glBindBuffer(GL_ARRAY_BUFFER, s_alphaVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(casters.alphaVertexCount) * 5 * sizeof(float),
                     casters.alphaXYZUV, GL_DYNAMIC_DRAW);
        GL33Bind::ActiveUnit(0);
        for (int b = 0; b < casters.alphaBatchCount; b++)
        {
            const ShadowCasterBatch& src = casters.alphaBatches[b];
            if (src.vertexCount < 3)
                continue;
            TextureGL33* t33 = static_cast<TextureGL33*>(src.texture);
            if (_textBank && t33)
                _textBank->UseMipmap(t33, 0, 0);
            // (a texture still streaming in has only its small, blurred copy or
            // nothing: its leaves cut out as big solid squares, dry patches on
            // the road below that came and went as the camera turned; until its
            // detail is in it keeps no rain off)
            if (t33 && (!t33->GetBigHandle() || t33->_levelLoaded > 3))
                continue;
            GLuint handle = t33 ? t33->GetHandle() : _fallbackWhiteTex;
            GL33Bind::Tex2D(0, handle ? handle : _fallbackWhiteTex);
            glUniform1f(s_alphaLocLeaf, LeafLossFor(t33));
            glDrawArrays(GL_TRIANGLES, src.firstVertex, src.vertexCount);
        }
    }
    // what stands still is in: the wet map from it (how wet the ground has got),
    // then soldiers and vehicles over it, for the drops alone
    const float bias = 0.25f / kDepth;
    Poseidon::GpUpdateWetMap(_glContext, s_rainStaticTex, s_rainCmpSampler, vp, bias, _frameState.cameraPos,
                             Poseidon::GpRainNow(), Glob.time.toFloat());
    // this frame's map: the kept one, then the moving things over it
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s_rainStaticFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_rainFbo);
    glBlitFramebuffer(0, 0, kRes, kRes, 0, 0, kRes, kRes, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, s_rainFbo);
    if (moving.solidXYZ && moving.solidVertexCount >= 3)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, s_rainFbo);
        glViewport(0, 0, kRes, kRes);
        Poseidon::render::depthstencil::Normal(/*hasStencil*/ false);
        Poseidon::render::cull::None();
        glUseProgram(s_prog);
        glUniformMatrix4fv(s_locVP, 1, GL_FALSE, vp);
        GL33Bind::Vao(s_vao);
        glBindBuffer(GL_ARRAY_BUFFER, s_vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(moving.solidVertexCount) * 3 * sizeof(float),
                     moving.solidXYZ, GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, moving.solidVertexCount);
    }
    // GPDBG_RAINCOVER: once every 2 s or so, what lies above the camera in the map
    // (depth 0..1, the camera itself at 0.5; under 0.5 - bias = under cover)
    static const bool dbgCover = std::getenv("GPDBG_RAINCOVER") != nullptr;
    static int dbgFrame = 0;
    if (dbgCover && (dbgFrame++ % 120) == 0)
    {
        const int cx = static_cast<int>((vp[12] * 0.5f + 0.5f) * kRes);
        const int cy = static_cast<int>((vp[13] * 0.5f + 0.5f) * kRes);
        float d[25] = {};
        glReadPixels(std::clamp(cx - 2, 0, kRes - 5), std::clamp(cy - 2, 0, kRes - 5), 5, 5, GL_DEPTH_COMPONENT, GL_FLOAT, d);
        int covered = 0;
        float lo = 1.0f;
        for (float v : d)
        {
            covered += v < 0.5f - 0.25f / kDepth ? 1 : 0;
            lo = std::min(lo, v);
        }
        // GPDBG_RAINCOVER_PNG=path: the whole map as a picture (mid grey = the
        // camera's height along the fall, darker = above it, 4 steps a metre,
        // white = nothing; the camera's texel black)
        if (const char* png = std::getenv("GPDBG_RAINCOVER_PNG"))
        {
            std::vector<float> all(static_cast<size_t>(kRes) * kRes);
            glReadPixels(0, 0, kRes, kRes, GL_DEPTH_COMPONENT, GL_FLOAT, all.data());
            std::vector<uint8_t> gray(all.size());
            for (size_t i = 0; i < all.size(); i++)
            {
                const float v = all[i];
                gray[i] = v >= 0.9999f ? 255 : static_cast<uint8_t>(std::clamp(128.0f + (v - 0.5f) * kDepth * 4.0f, 0.0f, 254.0f));
            }
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++)
                {
                    const int x = std::clamp(cx + dx, 0, kRes - 1), y = std::clamp(cy + dy, 0, kRes - 1);
                    gray[static_cast<size_t>(y) * kRes + x] = 0;
                }
            ::PNGWriter::WritePNG(png, kRes, kRes, 1, gray.data());
        }
        LOG_INFO(Graphics, "GPDBG raincover: solid {} verts (+{} moving), alpha {} verts in {} batches; above camera {:.4f} (min {:.4f}, {:.1f} m up), {}/25 texels covered; fall {:.2f} {:.2f} {:.2f}",
                 haveSolid ? casters.solidVertexCount : 0, moving.solidXYZ ? moving.solidVertexCount : 0,
                 haveAlpha ? casters.alphaVertexCount : 0,
                 haveAlpha ? casters.alphaBatchCount : 0, d[12], lo, (0.5f - lo) * kDepth, covered, f[0], f[1], f[2]);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFBO));
    glViewport(prevVP[0], prevVP[1], prevVP[2], prevVP[3]);
    glUseProgram(static_cast<GLuint>(prevProg));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevArrayBuf));
    GL33Bind::Vao(static_cast<GLuint>(prevVAO));
    // (kept on unit 14 for the lit shaders and the rain)
    Poseidon::GpBindRainCover(false);
    InvalidatePipelineCache();
    // (a surface counts as under cover 25 cm below what is above it)
    Poseidon::GpSetRainCover(vp, bias, true);
}
