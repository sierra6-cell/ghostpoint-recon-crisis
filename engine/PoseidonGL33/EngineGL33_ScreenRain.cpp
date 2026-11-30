#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>

#include <glad/gl.h>

#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

// Rain on the glass and in the eye: drops drawn over the finished 3D picture,
// each bending the view behind it (the picture copied first), some sliding
// down with a trail of beads, the way the glass moves (up and sideways at
// speed). In a vehicle only over its cockpit glass (the stencil's 0x40, set as
// the cockpit pass draws its glass), so open vehicles and the panels stay dry;
// on foot a few big, soft drops towards the edges of the view, more looking
// up into the rain (World: how many). New drops only where the rain reaches
// (the cover map, unit 14). GHOSTPOINT_NO_SCREEN_RAIN turns it off.

namespace Poseidon
{
void GpBindRainCover(bool drops);
}

namespace Poseidon
{
const float* GpRainCover(float& bias); // (EngineGL33_Shaders.cpp)
}

namespace
{
const char* kScreenRainVS = R"(#version 330 core
out vec2 vUV;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char* kScreenRainPS = R"(#version 330 core
in vec2 vUV;
uniform sampler2D scene;
uniform sampler2D rainCover;
uniform mat4 uCoverVP;
uniform vec4 uCover;  // 1 = on, depth bias, height above the camera to test (m)
uniform vec4 uRain;   // amount 0..1, time (s), aspect, mode (0 the eye, 1 glass)
uniform vec4 uFlow;   // the way the drops run (screen heights a second), streak 0..1
uniform vec2 uTexel;
uniform mat3 uCamToVeh; // the camera's aside, up, forward in the vehicle's frame
uniform vec4 uView;     // the view's half-width and half-height (tangents), 0, 1 = drops sit on the vehicle
uniform vec4 uTravel;   // how far the runs have gone: on the windscreen, on the other windows
out vec4 fragColor;

float h1(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
// beads sitting on the glass: xy how they bend the view, z how much they cover
vec3 Beads(vec2 q, float t, float amount, float scale, float rMin, float rMax) {
    // (the cells' grid turned and warped, and each bead anywhere in its cell,
    // so they never line up in rows)
    vec2 g = q * scale;
    g = vec2(g.x * 0.86 - g.y * 0.51, g.x * 0.51 + g.y * 0.86);
    g += 0.45 * vec2(sin(g.y * 0.37 + 1.3), sin(g.x * 0.41 + 4.1));
    vec2 id = floor(g);
    vec2 f = fract(g) - 0.5;
    float h = h1(id);
    if (h > amount) return vec3(0.0);
    float r = mix(rMin, rMax, h1(id + 11.3));
    vec2 c = (vec2(h1(id + 3.1), h1(id + 7.7)) - 0.5) * max(1.0 - 2.0 * r, 0.0);
    // (each one dries away in time, and another forms)
    float life = fract(t * 0.035 + h * 13.0);
    r *= smoothstep(0.0, 0.06, life) * (1.0 - smoothstep(0.88, 1.0, life));
    vec2 d = f - c;
    float l = length(d);
    float m = smoothstep(r, r * 0.6, l);
    return vec3(d / max(r, 1e-3) * m, m);
}
// drops running down (or back at speed): an oval head and a thin wet trail of
// small beads behind it
vec3 Runs(vec2 q, float travel, float amount, vec2 flow) {
    float speed = max(length(flow), 0.02);
    vec2 dy = flow / speed;
    vec2 dx = vec2(-dy.y, dy.x);
    vec2 p = vec2(dot(q, dx), dot(q, dy));
    float stretch = 1.0 + clamp(speed - 0.3, 0.0, 2.0);
    vec2 g = p * vec2(9.0, 1.4 / stretch);
    float col = floor(g.x);
    float hc = h1(vec2(col, 5.0));
    if (hc > amount * 0.75) return vec3(0.0);
    float yy = g.y - travel * (0.5 + hc) * 1.4 / stretch;
    float cid = floor(yy);
    float hr = h1(vec2(col, cid));
    if (hr > 0.55) return vec3(0.0);
    float fy = fract(yy) - 0.5;
    float wob = 0.12 * sin(yy * 9.0 + hc * 6.0);
    float fx = fract(g.x) - 0.5 - (hr - 0.5) * 0.5 - wob;
    // in screen heights
    vec2 hd = vec2(fx / 9.0, (fy - 0.32) * stretch / 1.4);
    float r = mix(0.006, 0.011, h1(vec2(col, cid + 0.5)));
    vec2 he = hd * vec2(1.0, 0.75);
    float head = smoothstep(r, r * 0.6, length(he));
    // the trail behind it
    float behind = smoothstep(0.32, -0.45, fy) * step(fy, 0.32);
    float trail = smoothstep(0.0035, 0.0, abs(hd.x)) * behind * 0.6;
    float tb = fract(fy * 12.0) - 0.5;
    float bead = smoothstep(0.22, 0.12, length(vec2(hd.x * 9.0 * 3.0, tb))) * behind * step(0.5, h1(vec2(col, floor(fy * 12.0) + cid * 17.0)));
    float m = max(head, max(trail * 0.5, bead * 0.8));
    vec2 n = (head > trail ? he / r : vec2(hd.x / 0.0035, 0.0)) * m;
    return vec3(dx * n.x + dy * n.y, m);
}
// drops on the eye or goggles: uneven beads that sit a moment and then run down,
// faster as they go, getting smaller as they leave water behind, wandering
// from side to side, with a thin wet trail along the path they took
float EyeWander(float s, float h) {
    return 0.16 * sin(s * 7.0 + h * 20.0) + 0.07 * sin(s * 17.0 + h * 7.0);
}
vec3 EyeDrops(vec2 q, float t, float amount, vec2 flow) {
    float speed = max(length(flow), 0.02);
    vec2 dy = flow / speed;
    vec2 dx = vec2(-dy.y, dy.x);
    vec2 p = vec2(dot(q, dx), dot(q, dy));
    const vec2 CELL = vec2(10.0, 3.2);
    vec2 g = p * CELL;
    vec2 id = floor(g);
    float h = h1(id);
    if (h > amount) return vec3(0.0);
    float period = 1.6 + 2.4 * h1(id + 1.7);
    float life = fract(t / period + h * 7.0);
    float tl = life * period;
    float hold = 0.15 + 0.4 * h1(id + 2.9);
    float run = max(tl - hold, 0.0);
    float travel = (0.7 + 0.7 * h1(id + 5.3)) * run * run + 0.15 * run;
    float x0 = (h1(id + 3.1) - 0.5) * 0.2;
    vec2 c = vec2(x0 + EyeWander(travel, h) - EyeWander(0.0, h), -0.4 + travel);
    vec2 f = fract(g) - 0.5;
    // (in screen heights)
    vec2 dd = (f - c) / CELL;
    float r0 = mix(0.007, 0.014, h1(id + 11.3));
    // (smaller the further it has run)
    float r = r0 * mix(1.0, 0.5, smoothstep(0.0, 0.6, travel));
    float stretch = 1.0 + min(run * 2.0, 0.9);
    vec2 de = vec2(dd.x, (dd.y < 0.0 ? dd.y / stretch : dd.y * 1.15));
    float ang = atan(de.y, de.x);
    float l = length(de) * (1.0 + 0.2 * sin(ang * 3.0 + h * 20.0) + 0.1 * sin(ang * 5.0 + h * 37.0));
    float fade = smoothstep(0.0, 0.04, life) * (1.0 - smoothstep(0.3, 0.46, c.y));
    float head = smoothstep(r, r * 0.5, l) * fade;
    // the trail: along the path it wandered, thin
    float sAt = f.y + 0.4;
    float tx = x0 + EyeWander(sAt, h) - EyeWander(0.0, h);
    float onTrail = step(0.0, sAt) * step(f.y, c.y - r * CELL.y * 0.5) * step(0.001, run);
    float tw = r0 * 0.22;
    float trail = smoothstep(tw, 0.0, abs((f.x - tx) / CELL.x)) * onTrail * fade * 0.4;
    float m = max(head, trail);
    vec2 n = head >= trail ? de / max(r, 1e-4) * head : vec2((f.x - tx) / CELL.x / max(tw, 1e-4), 0.0) * trail;
    return vec3(dx * n.x + dy * n.y, m);
}
void main() {
    float t = uRain.y;
    float aspect = uRain.z;
    bool glass = uRain.w > 0.5;
    vec2 q = (vUV - 0.5) * vec2(aspect, 1.0);
    // (new drops only where the rain reaches)
    float expo = 1.0;
    if (uCover.x > 0.5) {
        vec4 c = uCoverVP * vec4(0.0, uCover.z, 0.0, 1.0);
        vec2 cuv = c.xy * 0.5 + 0.5;
        if (all(greaterThan(cuv, vec2(0.0))) && all(lessThan(cuv, vec2(1.0))))
            expo = c.z - uCover.y > texture(rainCover, cuv).r ? 0.0 : 1.0;
    }
    float a = uRain.x * mix(0.4, 1.0, expo);
    vec3 b, rn = vec3(0.0);
    float bend;
    if (glass) {
        // (on the vehicle's glass: laid out by where the view looks in the
        // vehicle's frame, its heading and pitch, so they stay put on the glass
        // as the head turns; the windscreen's run up at speed, the side and back
        // windows' only down)
        vec2 qg = q;
        float front = 1.0;
        vec2 trv = vec2(t * max(length(uFlow.xy), 0.02), t * 0.22);
        if (uView.w > 0.5) {
            vec2 ndc = vUV * 2.0 - 1.0;
            vec3 rv = normalize(uCamToVeh * vec3(ndc.x * uView.x, ndc.y * uView.y, 1.0));
            float yaw = atan(rv.x, rv.z);
            qg = vec2(yaw, asin(clamp(rv.y, -1.0, 1.0)));
            front = 1.0 - smoothstep(0.7, 1.0, abs(yaw));
            trv = uTravel.xy;
        }
        b = Beads(qg, t, a, 26.0, 0.08, 0.26) +
            Beads(vec2(qg.x * 0.6 + qg.y * 0.8, qg.y * 0.6 - qg.x * 0.8) * 1.9 + 3.3, t + 5.0, a * 0.9, 26.0, 0.1, 0.3) * 0.8;
        vec3 rf = front > 0.0 ? Runs(qg, trv.x, a, uFlow.xy) : vec3(0.0);
        vec3 rs = front < 1.0 ? Runs(qg + vec2(7.3, 0.0), trv.y, a, vec2(0.0, -0.22)) : vec3(0.0);
        rn = rf * front + rs * (1.0 - front);
        bend = 0.010;
    } else {
        // the eye: small uneven drops that soon run down, out of focus, towards the edges
        float edge = smoothstep(0.15, 0.55, length(q));
        if (edge * a < 0.02) discard; // (the middle of the view stays clear: no work there)
        b = EyeDrops(q, t, a * edge, uFlow.xy);
        if (b.z < 0.01) b = EyeDrops(q * 1.37 + 2.1, t + 3.0, a * edge * 0.8, uFlow.xy) * 0.9;
        bend = 0.02;
    }
    vec2 off = (b.xy + rn.xy) * bend;
    float m = clamp(b.z + rn.z, 0.0, 1.0);
    if (m < 0.01) discard;
    vec3 base = texture(scene, vUV).rgb;
    // (the view through a drop: bent, a little lighter; through an out-of-focus one, soft)
    vec3 refr;
    if (glass) {
        refr = texture(scene, vUV - off).rgb;
    } else {
        vec2 s = uTexel * 6.0;
        refr = (texture(scene, vUV - off + vec2(s.x, 0.0)).rgb + texture(scene, vUV - off - vec2(s.x, 0.0)).rgb +
                texture(scene, vUV - off + vec2(0.0, s.y)).rgb + texture(scene, vUV - off - vec2(0.0, s.y)).rgb) * 0.25;
    }
    float rim = smoothstep(0.45, 1.0, length(b.xy + rn.xy));
    vec3 drop = refr * (1.06 - (glass ? 0.3 : 0.5) * rim) + vec3(0.015) * (1.0 - rim);
    // (on the eye: a small bright glint high in each bead, so they show against a grey sky)
    if (!glass) {
        vec2 nb = b.xy + rn.xy;
        float gl = smoothstep(0.55, 0.85, dot(nb, normalize(vec2(-0.45, 0.9)))) * m;
        drop += vec3(0.25) * gl;
    }
    fragColor = vec4(mix(base, drop, m * (glass ? 1.0 : 0.85)), 1.0);
}
)";

struct ScreenRainGL
{
    void* context = nullptr;
    GLuint prog = 0, vao = 0;
    GLuint fbo = 0, tex = 0;
    int w = 0, h = 0;
    bool failed = false;
    GLint locCoverVP = -1, locCover = -1, locRain = -1, locFlow = -1, locTexel = -1, locCamToVeh = -1, locView = -1,
          locTravel = -1;
} s_screenRain;

GLuint CompileScreenRain(GLenum type, const char* src, const char* name)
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

bool EnsureScreenRain(void* context, int w, int h)
{
    ScreenRainGL& s = s_screenRain;
    if (s.context != context)
    {
        s = ScreenRainGL{};
        s.context = context;
    }
    if (s.failed)
        return false;
    if (!s.prog)
    {
        GLuint vs = CompileScreenRain(GL_VERTEX_SHADER, kScreenRainVS, "screenRainVS");
        GLuint fs = CompileScreenRain(GL_FRAGMENT_SHADER, kScreenRainPS, "screenRainPS");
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
                LOG_ERROR(Graphics, "GL33: screen rain program link failed");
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
        glUniform1i(glGetUniformLocation(p, "rainCover"), 14);
        s.locCoverVP = glGetUniformLocation(p, "uCoverVP");
        s.locCover = glGetUniformLocation(p, "uCover");
        s.locRain = glGetUniformLocation(p, "uRain");
        s.locFlow = glGetUniformLocation(p, "uFlow");
        s.locTexel = glGetUniformLocation(p, "uTexel");
        s.locCamToVeh = glGetUniformLocation(p, "uCamToVeh");
        s.locView = glGetUniformLocation(p, "uView");
        s.locTravel = glGetUniformLocation(p, "uTravel");
        glGenVertexArrays(1, &s.vao);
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
            LOG_ERROR(Graphics, "GL33: screen rain copy target incomplete");
            s.failed = true;
            return false;
        }
        s.w = w;
        s.h = h;
    }
    return true;
}
} // namespace

void EngineGL33::ApplyScreenRain(const ScreenRainFrame& frame)
{
    static const bool off = std::getenv("GHOSTPOINT_NO_SCREEN_RAIN") != nullptr;
    const bool glass = frame.glass > 0.01f;
    const float amount = glass ? frame.glass : frame.eye;
    if (off || !_glContext || amount <= 0.01f || GetThermal() != 0)
        return;
    if (glass && !_hasStencilBuffer)
        return;
    int w = 0, h = 0;
    RenderTargetSize(w, h);
    if (w < 16 || h < 16)
        return;
    GLint targetFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &targetFbo);
    if (!EnsureScreenRain(_glContext, w, h))
    {
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
        return;
    }
    ScreenRainGL& s = s_screenRain;

    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    // the finished picture, to look through the drops at
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.fbo);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
    glViewport(0, 0, w, h);
    if (glass)
    {
        // only over the cockpit's glass
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_EQUAL, 0x40, 0x40);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    }
    else
    {
        glDisable(GL_STENCIL_TEST);
    }
    Poseidon::GpBindRainCover(true); // (the men and vehicles in it: nothing falls in a cab)
    glUseProgram(s.prog);
    float bias = 0;
    const float* cover = Poseidon::GpRainCover(bias);
    if (cover)
        glUniformMatrix4fv(s.locCoverVP, 1, GL_FALSE, cover);
    glUniform4f(s.locCover, cover ? 1.0f : 0.0f, bias, frame.coverHeight, 0);
    glUniform4f(s.locRain, std::clamp(amount, 0.0f, 1.0f), std::fmod(frame.time, 3600.0f),
                static_cast<float>(w) / static_cast<float>(h), glass ? 1.0f : 0.0f);
    glUniform4f(s.locFlow, frame.flow[0], frame.flow[1], std::clamp(frame.speed / 30.0f, 0.0f, 1.0f), 0);
    glUniform2f(s.locTexel, 1.0f / w, 1.0f / h);
    const float camToVeh[9] = {frame.camAside[0], frame.camAside[1], frame.camAside[2], frame.camUp[0], frame.camUp[1],
                               frame.camUp[2],    frame.camFwd[0],   frame.camFwd[1],   frame.camFwd[2]};
    glUniformMatrix3fv(s.locCamToVeh, 1, GL_FALSE, camToVeh);
    glUniform4f(s.locView, frame.tanX, frame.tanY, 0, glass && frame.vehicleFrame ? 1.0f : 0.0f);
    glUniform4f(s.locTravel, frame.travelFront, frame.travelSide, 0, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    glBindTexture(GL_TEXTURE_2D, s.tex);
    glBindVertexArray(s.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    // (the stencil and the rest handed back to ApplyPipeline)
    if (_hasStencilBuffer)
    {
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    }
    Poseidon::GpBindRainCover(false);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}
