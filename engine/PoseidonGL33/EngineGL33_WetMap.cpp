#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>

#include <glad/gl.h>

#include <Poseidon/Foundation/Framework/Log.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

// How wet the ground has got so far: a map round the camera, laid on the
// world (x, z), 512 texels of 25 cm, kept from frame to frame (two textures in
// turn, one read while the other is written). Where the rain reaches now the
// ground wets over about a minute; where it can't, it dries over twenty while
// it rains (when it has stopped, the world's own drying takes over and the map
// holds still). So when the wind turns, the old dry patch in a house's lee
// fills in slowly instead of the dry shape swinging round with the rain, and
// the new lee stays wet. Only what stands still keeps the rain off here (the
// cover map before the moving things are drawn into it): a soldier or a
// vehicle doesn't dry the ground he stands on. Laid out round the world
// (texel = world texel mod 512), so as the camera moves only the strip coming
// into reach is new; that starts as wet as the rain there now.
// The lit shaders read it on unit 7 (skyRain2.w = 1 when it is there).
// GHOSTPOINT_NO_WET_MAP turns it off.

namespace Poseidon
{
GLuint GpTerrainHeights(const float*& params); // (EngineGL33_Shaders.cpp: unit 9's map, skyTerr)
void GpSetWetMapOn(bool on);                   // (EngineGL33_Shaders.cpp)
} // namespace Poseidon

namespace
{
constexpr int kWetRes = 512;
constexpr float kWetTexel = 0.25f; // (m: 128 m across, as the cover map)

const char* kWetVS = R"(#version 330 core
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char* kWetPS = R"(#version 330 core
uniform sampler2D prevWet;          // the map as it was
uniform sampler2D terrHeight;       // the island's heights (unit 9)
uniform sampler2DShadow rainCoverCmp; // what stands still, seen down the rain (unit 15)
uniform mat4 uCoverVP;  // camera-relative world to the cover map
uniform vec4 uCam;      // camera x, y, z (m), the cover's depth bias
uniform vec4 uOrg;      // the map's corner now (x, z, in texels), the last frame's
uniform vec4 uStep;     // wetting this frame, drying this frame, 1 = start afresh, texel (m)
uniform vec4 uTerr;     // skyTerr: 1/terrain grid (m), terrain size (vertices)
out vec4 fragColor;
void main() {
    const float N = 512.0;
    vec2 i = floor(gl_FragCoord.xy);
    vec2 kNew = uOrg.xy + mod(i - uOrg.xy, N);
    vec2 kOld = uOrg.zw + mod(i - uOrg.zw, N);
    vec2 w = (kNew + 0.5) * uStep.w;
    float h = uTerr.y > 0.5 ? textureLod(terrHeight, (w * uTerr.x + 0.5) / uTerr.y, 0.0).r : uCam.y - 1.7;
    vec3 rel = vec3(w.x, h + 0.3, w.y) - uCam.xyz;
    vec4 c = uCoverVP * vec4(rel, 1.0);
    vec2 uv = c.xy * 0.5 + 0.5;
    float e = 1.0;
    vec2 edge = min(uv, 1.0 - uv);
    if (min(edge.x, edge.y) > 0.0) {
        // (soft: a few filtered taps over about a metre)
        float ref = c.z - uCam.w;
        float rad = 3.0 / 1024.0;
        e = texture(rainCoverCmp, vec3(uv, ref));
        e += texture(rainCoverCmp, vec3(uv + vec2(0.81, 0.31) * rad, ref));
        e += texture(rainCoverCmp, vec3(uv + vec2(-0.31, 0.81) * rad, ref));
        e += texture(rainCoverCmp, vec3(uv + vec2(-0.81, -0.31) * rad, ref));
        e += texture(rainCoverCmp, vec3(uv + vec2(0.31, -0.81) * rad, ref));
        e = mix(1.0, e * 0.2, clamp(min(edge.x, edge.y) * 25.0, 0.0, 1.0));
    }
    float prev = texelFetch(prevWet, ivec2(i), 0).r;
    bool fresh = uStep.z > 0.5 || any(notEqual(kNew, kOld));
    float v = fresh ? e : (e > prev ? min(e, prev + uStep.x) : max(e, prev - uStep.y));
    fragColor = vec4(v, 0.0, 0.0, 1.0);
}
)";

struct WetMapGL
{
    void* context = nullptr;
    GLuint prog = 0, vao = 0;
    GLuint tex[2] = {0, 0}, fbo[2] = {0, 0};
    int cur = 0; // (the one holding the latest)
    bool have = false, failed = false;
    float orgX = 0, orgZ = 0; // (texels)
    float lastTime = -1;
    GLint locPrev = -1, locCoverVP = -1, locCam = -1, locOrg = -1, locStep = -1, locTerr = -1;
} s_wet;

GLuint CompileWet(GLenum type, const char* src, const char* name)
{
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[1024];
        glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        LOG_ERROR(Graphics, "GL33: {} compile error: {}", name, log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

bool EnsureWetMap(void* context)
{
    WetMapGL& s = s_wet;
    if (s.context != context)
    {
        s = WetMapGL{};
        s.context = context;
    }
    if (s.failed)
        return false;
    if (s.prog)
        return true;
    GLuint vs = CompileWet(GL_VERTEX_SHADER, kWetVS, "wetMapVS");
    GLuint fs = CompileWet(GL_FRAGMENT_SHADER, kWetPS, "wetMapPS");
    GLuint p = 0;
    if (vs && fs)
    {
        p = glCreateProgram();
        glAttachShader(p, vs);
        glAttachShader(p, fs);
        glLinkProgram(p);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            LOG_ERROR(Graphics, "GL33: wet map program link failed");
            glDeleteProgram(p);
            p = 0;
        }
    }
    if (vs)
        glDeleteShader(vs);
    if (fs)
        glDeleteShader(fs);
    if (!p)
    {
        s.failed = true;
        return false;
    }
    s.prog = p;
    glUseProgram(p);
    glUniform1i(glGetUniformLocation(p, "prevWet"), 7);
    glUniform1i(glGetUniformLocation(p, "terrHeight"), 9);
    glUniform1i(glGetUniformLocation(p, "rainCoverCmp"), 15);
    s.locCoverVP = glGetUniformLocation(p, "uCoverVP");
    s.locCam = glGetUniformLocation(p, "uCam");
    s.locOrg = glGetUniformLocation(p, "uOrg");
    s.locStep = glGetUniformLocation(p, "uStep");
    s.locTerr = glGetUniformLocation(p, "uTerr");
    glGenVertexArrays(1, &s.vao);
    glGenTextures(2, s.tex);
    glGenFramebuffers(2, s.fbo);
    bool ok = true;
    for (int k = 0; k < 2; k++)
    {
        glActiveTexture(GL_TEXTURE7);
        glBindTexture(GL_TEXTURE_2D, s.tex[k]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, kWetRes, kWetRes, 0, GL_RED, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT); // (laid round the world)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glBindFramebuffer(GL_FRAMEBUFFER, s.fbo[k]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.tex[k], 0);
        ok = ok && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    glActiveTexture(GL_TEXTURE0);
    GL33Bind::Invalidate();
    if (!ok)
    {
        LOG_ERROR(Graphics, "GL33: wet map targets incomplete; the dry patches follow the rain");
        s.failed = true;
        return false;
    }
    return true;
}
} // namespace

namespace Poseidon
{
// After the cover map has what stands still in it (EngineGL33::RenderRainCover):
// bring the map up to this frame. False = there is none (the lit shaders then
// go by the cover map alone).
bool GpUpdateWetMap(void* context, GLuint coverTex, GLuint coverCmpSampler, const float* coverVP, float bias,
                    const float* cam3, float rainNow, float gameTime)
{
    static const bool off = std::getenv("GHOSTPOINT_NO_WET_MAP") != nullptr;
    if (off || !context || !coverTex || !EnsureWetMap(context))
    {
        GpSetWetMapOn(false);
        return false;
    }
    WetMapGL& s = s_wet;
    float dt = s.lastTime < 0 ? -1.0f : gameTime - s.lastTime;
    // (a new map, or time skipped: as the rain falls there now)
    const bool fresh = !s.have || dt < 0 || dt > 600;
    // (every third frame is plenty: it changes over a minute)
    static uint32_t frame = 0;
    if (!fresh && (++frame % 3) != 0)
    {
        GpSetWetMapOn(true);
        return true;
    }
    s.lastTime = gameTime;
    if (dt < 0)
        dt = 0;
    const float orgX = std::floor(cam3[0] / kWetTexel) - kWetRes / 2;
    const float orgZ = std::floor(cam3[2] / kWetTexel) - kWetRes / 2;
    // (while it rains: a minute or so to wet through, twenty to dry under cover;
    // once it stops the map holds still)
    const bool raining = rainNow > 0.05f;
    const float wetStep = raining ? dt * (0.3f + rainNow) / 60.0f : 0.0f;
    const float dryStep = raining ? dt / 1200.0f : 0.0f;
    if (!fresh && wetStep <= 0 && dryStep <= 0 && orgX == s.orgX && orgZ == s.orgZ)
    {
        GpSetWetMapOn(true);
        return true; // (nothing to change)
    }

    GLint prevFBO = 0, prevProg = 0, prevVAO = 0;
    GLint prevVP[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
    glGetIntegerv(GL_VIEWPORT, prevVP);
    const GLboolean depthOn = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean blendOn = glIsEnabled(GL_BLEND);
    const GLboolean stencilOn = glIsEnabled(GL_STENCIL_TEST);
    const GLboolean scissorOn = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean cullOn = glIsEnabled(GL_CULL_FACE);
    GLboolean colorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    GLboolean depthMask = GL_TRUE;
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);

    const int src = s.cur, dst = 1 - s.cur;
    glBindFramebuffer(GL_FRAMEBUFFER, s.fbo[dst]);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, kWetRes, kWetRes);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glUseProgram(s.prog);
    glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, s.tex[src]);
    glActiveTexture(GL_TEXTURE15);
    glBindTexture(GL_TEXTURE_2D, coverTex);
    glBindSampler(15, coverCmpSampler);
    const float* terr = nullptr;
    const GLuint terrTex = GpTerrainHeights(terr);
    glActiveTexture(GL_TEXTURE9);
    glBindTexture(GL_TEXTURE_2D, terrTex);
    glActiveTexture(GL_TEXTURE0);
    glUniformMatrix4fv(s.locCoverVP, 1, GL_FALSE, coverVP);
    glUniform4f(s.locCam, cam3[0], cam3[1], cam3[2], bias);
    glUniform4f(s.locOrg, orgX, orgZ, fresh ? orgX : s.orgX, fresh ? orgZ : s.orgZ);
    glUniform4f(s.locStep, wetStep, dryStep, fresh ? 1.0f : 0.0f, kWetTexel);
    glUniform4f(s.locTerr, terr && terrTex ? terr[0] : 0.0f, terr && terrTex ? terr[1] : 0.0f, 0, 0);
    glBindVertexArray(s.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    s.cur = dst;
    s.have = true;
    s.orgX = orgX;
    s.orgZ = orgZ;

    // (handed to the lit shaders on unit 7)
    glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, s.tex[s.cur]);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFBO));
    glViewport(prevVP[0], prevVP[1], prevVP[2], prevVP[3]);
    glUseProgram(static_cast<GLuint>(prevProg));
    glBindVertexArray(static_cast<GLuint>(prevVAO));
    if (depthOn)
        glEnable(GL_DEPTH_TEST);
    if (blendOn)
        glEnable(GL_BLEND);
    if (stencilOn)
        glEnable(GL_STENCIL_TEST);
    if (scissorOn)
        glEnable(GL_SCISSOR_TEST);
    if (cullOn)
        glEnable(GL_CULL_FACE);
    glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
    glDepthMask(depthMask);
    GL33Bind::Invalidate();
    GpSetWetMapOn(true);
    return true;
}
} // namespace Poseidon
