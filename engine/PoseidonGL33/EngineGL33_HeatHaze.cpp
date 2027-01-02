#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>

#include <glad/gl.h>

#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Graphics/Core/GLCullState.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>

#include <algorithm>
#include <cmath>

// Heat haze (the owner 12-18): over each hot place (a fire, a blast, a hot barrel:
// HeatHaze.hpp) a soft sheet facing the camera, standing up from it as the hot
// air rises, through which the world drawn so far (copied first) is seen bent
// by rising, rippling noise. Depth-tested against the world, so what stands in
// front of the heat is not bent; drawn before the cockpit pass, so the player's
// own gun and the cab are not either (the air over his hot barrel bends what
// lies behind it). A big blast's shockwave (the owner 12-19): a disc at its sphere's
// front, a faint whitish halo on the front, the view bent a little there and
// softened inside. None in a thermal sight. GHOSTPOINT_NO_HEAT_HAZE turns it off.

namespace
{
const char* kHazeVS = R"(#version 330 core
uniform mat4 uProj;
uniform mat4 uView;   // rotation only: positions are camera-relative
uniform vec4 uSpot;   // camera-relative centre, radius (m)
uniform vec4 uShape;  // strength, rise (radii above), seed, time
uniform vec2 uTarget; // the target's size (pixels)
uniform float uShock; // a blast's shockwave: how far through its run 0..1; -1 hot air
out vec2 vLocal;      // across -1..1, up -1..rise (a shockwave: -1.25..1.25, its sphere's edge at 1)
flat out float vAmp;  // how far it bends, in screen heights
flat out float vFreq; // ripples across its radius
void main() {
    vec3 c = uSpot.xyz;
    float r = uSpot.w;
    float dist = length(c);
    vec3 e = c / max(dist, 1e-3);
    vec4 cc = uProj * (uView * vec4(c, 1.0));
    // the radius as the screen sees it (screen heights)
    float rScreen = r * abs(uProj[1][1]) / max(cc.w, 0.05) * 0.5;
    if (uShock >= 0.0) {
        // a sphere seen from outside: a disc facing the eye, brought to the
        // sphere's front (so what is inside it is softened), as big as the
        // sphere looks; none once the eye is inside it
        vec2 corner = vec2(float(gl_VertexID & 1) * 2.0 - 1.0, (gl_VertexID & 2) != 0 ? 1.0 : -1.0) * 1.25;
        vLocal = corner;
        vFreq = 1.0;
        vAmp = uShape.x * clamp(rScreen * 0.02, 0.0, 0.005);
        if (dist < r * 1.05 + 0.3) {
            // the eye inside it: the front just gone past, the whole view
            // softened a moment, fading as the front runs on
            float passing = 1.0 - smoothstep(0.0, 8.0, r - dist);
            if (passing < 0.01) {
                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
                return;
            }
            vLocal = vec2(0.0);
            vFreq = passing;
            gl_Position = vec4(float(gl_VertexID & 1) * 2.0 - 1.0, (gl_VertexID & 2) != 0 ? 1.0 : -1.0, 0.0, 1.0); // (the near plane: clip control is 0..1)
            return;
        }
        vec3 side = cross(vec3(0.0, 1.0, 0.0), e);
        float sl = length(side);
        side = sl > 0.05 ? side / sl : vec3(1.0, 0.0, 0.0);
        vec3 up = cross(e, side);
        float pull = min(r, dist - 0.3);
        float rw = (dist - pull) * r / sqrt(max(dist * dist - r * r, 1e-4));
        vec3 p = c - e * pull + side * (rw * corner.x) + up * (rw * corner.y);
        gl_Position = uProj * (uView * vec4(p, 1.0));
        return;
    }
    vec2 corner = vec2(float(gl_VertexID & 1) * 2.0 - 1.0, (gl_VertexID & 2) != 0 ? uShape.y : -1.0);
    // standing up as the hot air rises, turned to face the camera
    vec3 up = vec3(0.0, 1.0, 0.0) - e * e.y;
    float ul = length(up);
    up = ul > 0.05 ? up / ul : normalize(cross(e, vec3(1.0, 0.0, 0.0)));
    vec3 side = normalize(cross(up, e));
    // (pulled toward the eye a little, so the ground the fire stands on and the
    // barrel itself don't cut it off; never through the near plane)
    vec3 at = c - e * min(r * 0.6, max(dist - 0.12, 0.0));
    vec3 p = at + side * (r * corner.x) + up * (r * corner.y);
    vLocal = corner;
    // (the owner 12-19: the ripples fine and many, about one every 20-40 cm over a
    // fire, three across a barrel's; never finer than a few pixels; the bend
    // kept small)
    float px = rScreen * uTarget.y;
    vFreq = clamp(min(max(r * 2.5, 3.0), 12.0), 1.3, max(px / 6.0, 1.3));
    vAmp = uShape.x * clamp(rScreen * 0.035, 0.0003, 0.003);
    gl_Position = uProj * (uView * vec4(p, 1.0));
}
)";

const char* kHazePS = R"(#version 330 core
in vec2 vLocal;
flat in float vAmp;
flat in float vFreq;
uniform sampler2D scene;
uniform vec4 uShape;  // strength, rise, seed, time
uniform vec2 uTarget; // the target's size (pixels)
uniform float uBlur;  // the view through it softened too 0..1 (a rocket's exhaust)
uniform float uShock; // a blast's shockwave: how far through its run 0..1; -1 hot air
out vec4 fragColor;
float h(vec2 p) {
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 19.19);
    return fract(p.x * p.y);
}
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(h(i), h(i + vec2(1.0, 0.0)), f.x), mix(h(i + vec2(0.0, 1.0)), h(i + vec2(1.0, 1.0)), f.x), f.y);
}
vec3 soft(vec2 uv, float px) {
    vec2 s = vec2(px) / uTarget;
    return (texture(scene, uv).rgb * 2.0 + texture(scene, uv + vec2(s.x, 0.0)).rgb + texture(scene, uv - vec2(s.x, 0.0)).rgb +
            texture(scene, uv + vec2(0.0, s.y)).rgb + texture(scene, uv - vec2(0.0, s.y)).rgb) / 6.0;
}
// (a rocket's exhaust, the owner 12-19: wider, smoother; two rings of taps, `px`
// at 1080 lines, scaled to the picture's height)
vec3 softWide(vec2 uv, float px) {
    vec2 s = vec2(px * uTarget.y / 1080.0) / uTarget;
    vec3 c = texture(scene, uv).rgb * 2.0;
    for (int i = 0; i < 8; i++) {
        float a = float(i) * 0.785398 + 0.39;
        vec2 o = vec2(cos(a), sin(a)) * s;
        c += texture(scene, uv + o).rgb + texture(scene, uv + o * 0.45).rgb;
    }
    return c / 18.0;
}
void main() {
    vec2 uv = gl_FragCoord.xy / uTarget;
    if (uShock >= 0.0) {
        // the shockwave (the owner 12-19): a thin front bending the view a little
        // outward, a faint whitish halo on it, the view softened inside it;
        // all fading as it spreads
        float age = uShock;
        float d = length(vLocal);
        float fade = pow(1.0 - age, 1.3) * vFreq; // (vFreq: the eye inside it, the front just past)
        float w = 0.05 + 0.1 * age;
        float ring = exp(-((d - 1.0) * (d - 1.0)) / (w * w));
        float inside = 1.0 - smoothstep(0.7, 1.0, d);
        float mask = max(ring, inside * 0.7) * fade;
        if (mask < 0.004) discard;
        vec2 radial = vLocal / max(d, 1e-3);
        float n = noise(vLocal * 7.0 + uShape.z * 11.0) - 0.5;
        vec2 bend = radial * ring * (1.0 + 0.8 * n) * vAmp * fade;
        bend.x *= uTarget.y / uTarget.x;
        float b = inside * fade;
        vec3 c = b > 0.02 ? soft(uv - bend, 1.0 + 2.5 * b) : texture(scene, uv - bend).rgb;
        // (the owner 12-19: soft and whitish, seen well at first, fading as it spreads)
        // (barely there at first, as seen now by half its way out, the owner 12-20)
        float travelled = 1.0 - pow(1.0 - age, 2.2);
        float grow = mix(0.08, 1.0, smoothstep(0.0, 0.5, travelled));
        float halo = (ring * 0.22 + inside * 0.025) * fade * grow * uShape.x;
        c = mix(c, vec3(0.93, 0.95, 0.98), halo);
        fragColor = vec4(c, clamp(mask * 1.6, 0.0, 1.0));
        return;
    }
    float rise = max(uShape.y, 0.1);
    // strongest just over the heat, thinning out sideways and as it rises
    float across = 1.0 - vLocal.x * vLocal.x;
    float mask = across * sqrt(max(across, 0.0)) * smoothstep(-1.0, -0.2, vLocal.y) *
                 (1.0 - smoothstep(rise * 0.35, rise, vLocal.y));
    if (mask < 0.01) discard;
    // rising ripples, two sizes, each wavering
    float t = uShape.w;
    vec2 q = vLocal * vec2(1.0, 0.75) * vFreq + uShape.z * 17.0;
    q.y -= t * 4.5;
    q.x += 0.35 * sin(t * 2.1 + q.y * 0.7);
    vec2 n1 = vec2(noise(q), noise(q + 31.7)) - 0.5;
    vec2 q2 = vLocal * vec2(2.2, 1.6) * vFreq + uShape.z * 5.0;
    q2.y -= t * 7.0;
    vec2 n2 = vec2(noise(q2 + 7.3), noise(q2 + 59.1)) - 0.5;
    vec2 bend = (n1 * 1.3 + n2 * 0.9) * vAmp * mask;
    bend.x *= uTarget.y / uTarget.x; // (screen heights to the picture's own)
    // (blended in by the same mask: sheets that overlap keep each other's bend)
    // (a fire's: softest at its foot, the owner 12-20; flames rise 2, a rocket's
    // exhaust 1.2 keeps its blur throughout)
    float foot = uShape.y > 1.6 ? 1.0 - 0.65 * smoothstep(-0.3, rise * 0.6, vLocal.y) : 1.0;
    vec3 c = uBlur > 0.0 ? softWide(uv + bend, 1.0 + 8.0 * uBlur * mask * foot) : texture(scene, uv + bend).rgb;
    fragColor = vec4(c, smoothstep(0.0, 0.35, mask));
}
)";

struct HeatHazeGL
{
    void* context = nullptr;
    GLuint prog = 0, vao = 0;
    GLuint fbo = 0, tex = 0;
    int w = 0, h = 0;
    bool failed = false;
    GLint locProj = -1, locView = -1, locSpot = -1, locShape = -1, locTarget = -1, locBlur = -1, locShock = -1;
} s_haze;

GLuint CompileHaze(GLenum type, const char* src, const char* name)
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

bool EnsureHaze(void* context, int w, int h)
{
    HeatHazeGL& s = s_haze;
    if (s.context != context)
    {
        s = HeatHazeGL{};
        s.context = context;
    }
    if (s.failed)
        return false;
    if (!s.prog)
    {
        GLuint vs = CompileHaze(GL_VERTEX_SHADER, kHazeVS, "heatHazeVS");
        GLuint fs = CompileHaze(GL_FRAGMENT_SHADER, kHazePS, "heatHazePS");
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
                char log[1024];
                glGetProgramInfoLog(p, sizeof(log), nullptr, log);
                LOG_ERROR(Graphics, "GL33: heat haze link error: {}", log);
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
        glUniform1i(glGetUniformLocation(p, "scene"), 0);
        s.locProj = glGetUniformLocation(p, "uProj");
        s.locView = glGetUniformLocation(p, "uView");
        s.locSpot = glGetUniformLocation(p, "uSpot");
        s.locShape = glGetUniformLocation(p, "uShape");
        s.locTarget = glGetUniformLocation(p, "uTarget");
        s.locBlur = glGetUniformLocation(p, "uBlur");
        s.locShock = glGetUniformLocation(p, "uShock");
        glGenVertexArrays(1, &s.vao);
        LOG_INFO(Graphics, "GL33: heat haze ready");
    }
    if (!s.fbo || s.w != w || s.h != h)
    {
        if (s.tex)
            glDeleteTextures(1, &s.tex);
        if (s.fbo)
            glDeleteFramebuffers(1, &s.fbo);
        glGenTextures(1, &s.tex);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &s.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, s.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s.tex, 0);
        const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        GL33Bind::Invalidate();
        if (!ok)
        {
            LOG_ERROR(Graphics, "GL33: heat haze copy target incomplete");
            s.failed = true;
            return false;
        }
        s.w = w;
        s.h = h;
    }
    return true;
}
} // namespace

void EngineGL33::DrawHeatHaze(const HeatHazeSpot* spots, int n, float time)
{
    if (!_glContext || n <= 0 || !spots || GetThermal() != 0)
        return;
    int w = 0, h = 0;
    RenderTargetSize(w, h);
    if (w < 16 || h < 16)
        return;
    GLint targetFbo = 0, prevProg = 0, prevVAO = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &targetFbo);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
    GLint viewport[4] = {0, 0, w, h};
    glGetIntegerv(GL_VIEWPORT, viewport);
    if (!EnsureHaze(_glContext, w, h))
    {
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
        return;
    }
    HeatHazeGL& s = s_haze;
    // the world so far, to look through the hot air at
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.fbo);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);

    // over the world, tested against its depth, not written; both faces
    const GLboolean a2c = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    render::depthstencil::ReadOnly(_hasStencilBuffer);
    render::cull::None();
    glUseProgram(s.prog);
    glUniformMatrix4fv(s.locProj, 1, GL_FALSE, reinterpret_cast<const float*>(&_frameState.projection));
    glUniformMatrix4fv(s.locView, 1, GL_FALSE, reinterpret_cast<const float*>(&_frameState.view));
    glUniform2f(s.locTarget, static_cast<float>(w), static_cast<float>(h));
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    glBindTexture(GL_TEXTURE_2D, s.tex);
    GL33Bind::Vao(s.vao);
    const float t = std::fmod(time, 600.0f);
    for (int i = 0; i < n; i++)
    {
        const HeatHazeSpot& sp = spots[i];
        const float c[3] = {sp.pos[0] - _frameState.cameraPos[0], sp.pos[1] - _frameState.cameraPos[1],
                            sp.pos[2] - _frameState.cameraPos[2]};
        glUniform4f(s.locSpot, c[0], c[1], c[2], sp.radius);
        glUniform4f(s.locShape, std::clamp(sp.strength, 0.0f, 1.0f), std::max(sp.rise, 0.2f), sp.seed, t);
        glUniform1f(s.locBlur, std::clamp(sp.blur, 0.0f, 1.0f));
        glUniform1f(s.locShock, sp.shock >= 0.0f ? std::min(sp.shock, 1.0f) : -1.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    // back as it was
    glDisable(GL_BLEND);
    if (a2c)
        glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glUseProgram(static_cast<GLuint>(prevProg));
    GL33Bind::Vao(static_cast<GLuint>(prevVAO));
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}
