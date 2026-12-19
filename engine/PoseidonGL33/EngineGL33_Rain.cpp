#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>

#include <glad/gl.h>

#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Graphics/Core/GLCullState.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace Poseidon
{
void GpBindRainCover(bool drops);
}

namespace Poseidon
{
const float* GpRainCover(float& bias); // (EngineGL33_Shaders.cpp)
}

// Rain: falling drops round the camera instead of a picture scrolled over the
// screen.
//
// Each drop is a thin streak (as the eye sees a falling drop) drawn instanced
// from a hash of its number: a box of drops anchored in the world, wrapped
// round the camera, falling with the wind, so the rain stays put as the camera
// moves through it and streaks the right way when it drives or flies. Three
// boxes, near to far, of fewer and fainter drops. Drops are lit as they are
// in life: faintly by the sky, more when looking towards the sun, and the
// lamps, headlights, flashes and fires near the camera light them up, most
// where the light is beyond them (a drop throws light forwards): the rain
// glitters in a headlight beam and round a street lamp or a burning wreck.

namespace
{

const char* kRainVS = R"(#version 330 core
layout(location = 0) in vec2 aCorner; // x: -1 / +1 across the streak, y: 0 head .. 1 tail
uniform mat4 uProj;
uniform mat4 uView;     // rotation only: positions are camera-relative
uniform vec4 uCam;      // camera (world xyz), time (s)
uniform vec4 uBox;      // box side (m), box height (m), inner radius (m: the nearer box's), share of drops drawn
uniform vec4 uCentre;   // where the box is (camera-relative): round a lamp, or (0) round the camera
uniform vec4 uLayer;    // seed, alpha, metres a pixel at 1 m, streak exposure (s)
uniform vec4 uFall;     // the drops' velocity (m/s, world)
uniform mat4 uCoverVP;  // the rain's cover map seen from the sky (unit 14)
uniform vec4 uCover;    // 1 = on, depth bias, sea level (m), 1 = the sea is there
uniform sampler2D rainCover;
uniform vec4 uCamVel;   // the camera's (m/s)
uniform vec4 uSunDir;   // the sun's light direction (towards the ground), w: sun on
uniform vec4 uSunDif;
uniform vec4 uAmb;
uniform vec4 uFog;      // start, 1/range, enabled
uniform vec4 uLocal;    // x: local lights' scale
uniform vec4 uSnow;     // x: 1 = snow (flakes drifting, not drops), y: their flutter (m)
layout(std140) uniform LocalLights {
    vec4 _llPad[33];
    vec4 lightCount;
    vec4 lightPos[8];       // xyz camera-relative, w = startAtten
    vec4 lightDiffuse[8];
    vec4 lightAmbient[8];
    vec4 localLightDir[8];  // xyz beam dir, w: 1 spot, 2 street lamp
} ll;
out vec2 vUV;
out vec3 vCol;
out float vA;

uint hash2(uint x, uint y) {
    uint h = x * 0x8da6b343u ^ y * 0xd8163841u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15;
    return h;
}
float u16(uint h) { return float(h & 0xffffu) / 65536.0; }
float u16hi(uint h) { return float(h >> 16u) / 65536.0; }

void hide() {
    vUV = vec2(0.0); vCol = vec3(0.0); vA = 0.0;
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
}

// what the lamps near the camera throw on a drop at p, seen along e
vec3 Lamps(vec3 p, vec3 e) {
    const float MIN_INSIDE2 = 0.95677279; // (cos 12deg)^2
    const float MAX_INSIDE2 = 0.98063081; // (cos 8deg)^2
    vec3 sum = vec3(0.0);
    int n = int(ll.lightCount.x);
    for (int i = 0; i < 8; i++) {
        if (i >= n) break;
        vec3 toLight = ll.lightPos[i].xyz - p;
        float size2 = dot(toLight, toLight);
        float w = ll.localLightDir[i].w;
        // lamps and fires light the rain only close round them (a street lamp
        // lights the drops under it, not a whole yard 30 m off); a headlight's
        // beam reaches on
        float start = ll.lightPos[i].w;
        if (!(w > 0.5 && w < 1.5)) start = min(start, w > 1.5 ? 6.0 : 3.0); // (fires and flashes: closer still)
        float start2 = start * start;
        float reach2 = start2 * ((w > 0.5 && w < 1.5) ? 25.0 : 9.0);
        if (size2 >= reach2) continue;
        float cone = 1.0;
        if (w > 0.5 && w < 1.5) {
            float inside = -dot(toLight, ll.localLightDir[i].xyz);
            if (inside <= 0.0) continue;
            float cos2 = inside * inside / size2;
            if (cos2 < MIN_INSIDE2) continue;
            cone = clamp((cos2 - MIN_INSIDE2) / (MAX_INSIDE2 - MIN_INSIDE2), 0.0, 1.0);
            cone = cone * cone * (3.0 - 2.0 * cone);
        }
        if (w > 1.5) {
            float down = dot(-toLight, ll.localLightDir[i].xyz) * inversesqrt(max(size2, 1e-6));
            float c = clamp((down - 0.035) / (0.5 - 0.035), 0.0, 1.0);
            cone = 0.15 + 0.85 * c * c * (3.0 - 2.0 * c);
        }
        float atten = size2 >= start2 ? start2 / size2 : 1.0;
        atten *= clamp(1.0 - size2 / reach2, 0.0, 1.0);
        // a drop throws most of the light on forwards: brightest with the
        // light beyond it, a glint still from the side
        float fwd = max(dot(e, toLight * inversesqrt(max(size2, 1e-6))), 0.0);
        float scatter = 0.6 + 4.0 * pow(fwd, 4.0);
        sum += (ll.lightDiffuse[i].rgb + ll.lightAmbient[i].rgb * 0.5) * (atten * cone * scatter);
    }
    return sum;
}

void main() {
    uint id = uint(gl_InstanceID);
    uint seed = uint(uLayer.x);
    uint h1 = hash2(id, seed * 0x9e3779b9u + 0x68e31da4u);
    uint h2 = hash2(h1, 0x1b873593u);
    uint h3 = hash2(h2, 0xcc9e2d51u);
    if (u16(h3) >= uBox.w) { hide(); return; }

    vec3 box = vec3(uBox.x, uBox.y, uBox.x);
    vec3 vel = uFall.xyz * (0.85 + 0.3 * u16hi(h2));
    // where it is: anchored in the world, falling, wrapped round the camera
    vec3 w = vec3(u16(h1), u16hi(h1), u16(h2)) * box + vel * uCam.w;
    // (a snowflake flutters: round and round as it drifts down)
    if (uSnow.x > 0.5) {
        float ph = 6.2832 * u16(h3 >> 3u), f = 0.6 + 0.9 * u16hi(h3);
        vec3 fl = vec3(sin(uCam.w * f + ph), 0.3 * sin(uCam.w * f * 1.7 + ph), cos(uCam.w * f * 0.8 + ph)) * uSnow.y;
        w += fl;
        vel += vec3(cos(uCam.w * f + ph), 0.0, -sin(uCam.w * f * 0.8 + ph)) * uSnow.y * f;
    }
    vec3 inBox = mod(w - uCam.xyz - uCentre.xyz + box * 0.5, box) - box * 0.5;
    vec3 rel = inBox + uCentre.xyz;
    float dist = length(rel);
    float horiz = length(inBox.xz);
    // (round, not a box; the nearer box's drops are its own)
    float fade = (1.0 - smoothstep(uBox.x * 0.36, uBox.x * 0.5, horiz)) *
                 (1.0 - smoothstep(uBox.y * 0.38, uBox.y * 0.5, abs(inBox.y)));
    fade *= uBox.z > 0.0 ? smoothstep(uBox.z * 0.8, uBox.z, dist) : smoothstep(0.35, 1.4, dist);
    // a lamp's or fire's box: its lit rain is a soft round cloud, thinning from
    // the middle out, so no box edges or flat top show
    if (uCentre.w > 0.5) {
        float q = length(inBox / (box * 0.5));
        float r = 1.0 - smoothstep(0.2, 0.92, q);
        fade *= r * r;
    }
    if (fade <= 0.001) { hide(); return; }
    // (none under the sea)
    if (uCover.w > 0.5 && rel.y + uCam.y < uCover.z) { hide(); return; }
    // (no rain under a roof: the drop is below something the sky's view saw)
    if (uCover.x > 0.5) {
        vec4 cc = uCoverVP * vec4(rel, 1.0);
        vec2 cuv = cc.xy * 0.5 + 0.5;
        if (all(greaterThan(cuv, vec2(0.0))) && all(lessThan(cuv, vec2(1.0))) &&
            cc.z - uCover.y > textureLod(rainCover, cuv, 0.0).r) { hide(); return; }
    }

    // a streak along its motion as the eye sees it (against the camera's)
    vec3 v = vel - uCamVel.xyz;
    float sp = length(v);
    vec3 axis = sp > 0.01 ? v / sp : vec3(0.0, -1.0, 0.0);
    float len = uSnow.x > 0.5 ? clamp(sp * uLayer.w, 0.012, 0.6) : clamp(sp * uLayer.w, 0.1, 1.6);
    vec3 e = rel / max(dist, 1e-3);
    vec3 side = cross(axis, e);
    float sl = length(side);
    side = sl > 1e-3 ? side / sl : normalize(cross(vec3(0.0, 0.0, 1.0), e) + vec3(1e-4, 0.0, 0.0));
    // a millimetre or two wide, or a pixel, when it is fainter for it
    float width = max(uSnow.x > 0.5 ? 0.008 + 0.006 * u16(h2 >> 5u) : 0.0012, uLayer.z * dist * 1.1);
    float cover = clamp((uSnow.x > 0.5 ? 0.012 : 0.0032) / width, 0.22, 1.0);
    vec3 p = rel - axis * (len * aCorner.y) + side * (width * 0.5 * aCorner.x);

    // the sky's light, the sun's (bright looking into it), the lamps'
    vec3 toSun = -uSunDir.xyz;
    float intoSun = pow(max(dot(e, toSun), 0.0), 6.0);
    // (a lamp's own box: only its light, the sky's rain is the camera's boxes')
    vec3 col = uCentre.w > 0.5 ? vec3(0.0) : uAmb.rgb * 0.75 + uSunDif.rgb * uSunDir.w * (0.12 + 1.4 * intoSun);
    // (snow: white, lit all round by the sky and the sun, no lens glints)
    if (uSnow.x > 0.5 && uCentre.w < 0.5) col = uAmb.rgb * 1.15 + uSunDif.rgb * uSunDir.w * 0.75;
    // (a lamp-lit drop still glints when it is under a pixel wide: a bright
    // point, not dimmed away like the unlit ones)
    // (dimmer close to the eye: a lit drop a few metres off is a big bright
    // streak already, it was a shower of sparks round a fire)
    float nearDim = mix(0.2, 1.0, smoothstep(1.5, 10.0, dist));
    // (a drop is a tumbling lens: it flashes now and then as it catches a
    // light just so, it doesn't glow evenly)
    float tw = 0.5 + 0.5 * sin(uCam.w * (8.0 + 7.0 * u16(h1)) + 6.2832 * u16hi(h3));
    float sparkle = uSnow.x > 0.5 ? 1.0 : 0.55 + 2.2 * pow(tw, 10.0);
    col += Lamps(rel, e) * (uLocal.x * nearDim * sparkle / max(cover, 0.3));
    // (and a wet bead near the eye shows the sky's light bent through it)
    if (uSnow.x < 0.5) col += uAmb.rgb * (0.3 * (1.0 - smoothstep(1.5, 7.0, dist)));
    vCol = min(col, vec3(dist < 10.0 ? 1.5 : 5.0));
    if (uLocal.y > 0.5 && uCentre.w > 0.5) vCol = vec3(1.0, 0.0, 1.0) / max(cover, 0.3); // (GPDBG_RAIN: a lamp's box, magenta)
    float fog = clamp(1.0 - (dist - uFog.x) * uFog.y, 0.0, 1.0);
    vA = uLayer.y * fade * cover * (uFog.z > 0.5 ? fog : 1.0) * (uSnow.x > 0.5 ? 1.8 : 1.0);
    vUV = vec2(aCorner.x, uSnow.x > 0.5 ? aCorner.y + 2.0 : aCorner.y); // (y past 1: a flake, round)
    gl_Position = uProj * (uView * vec4(p, 1.0));
}
)";

const char* kRainPS = R"(#version 330 core
in vec2 vUV;
in vec3 vCol;
in float vA;
out vec4 fragColor;
void main() {
    if (vUV.y > 1.5) {
        // a snowflake: a soft white dot (or a short smear, driven by the wind),
        // hiding what is behind it
        float y = (vUV.y - 2.0) * 2.0 - 1.0;
        float a = vA * max(1.0 - (vUV.x * vUV.x + y * y * 0.6), 0.0);
        if (a < 0.002) discard;
        a = min(a, 1.0);
        fragColor = vec4(vCol * a, a * 0.85);
        return;
    }
    float across = 1.0 - vUV.x * vUV.x;
    float along = smoothstep(0.0, 0.18, vUV.y) * (1.0 - smoothstep(0.5, 1.0, vUV.y));
    float a = vA * across * along;
    if (a < 0.002) discard;
    // light it adds, a little of what is behind it hidden
    fragColor = vec4(vCol * a, a * 0.3);
}
)";

struct RainGL
{
    void* context = nullptr;
    GLuint prog = 0, vao = 0, vbo = 0;
    bool failed = false;
    GLint locProj = -1, locView = -1, locCam = -1, locBox = -1, locCentre = -1, locLayer = -1, locFall = -1, locCamVel = -1,
          locSunDir = -1, locSunDif = -1, locAmb = -1, locFog = -1, locLocal = -1, locCoverVP = -1, locCover = -1,
          locSnow = -1;
};
RainGL s_rain;

GLuint CompileRain(GLenum type, const char* src, const char* name)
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

// the boxes, near to far: side, height (m), drops at full rain, alpha
struct RainLayer
{
    float side, height;
    int drops;
    float alpha;
};
// (heavier rain: more drops further out, fainter each; the near box carries the streaks)
constexpr int kLayerCount = 4;
constexpr RainLayer kLayers[kLayerCount] = {{9.0f, 9.0f, 5000, 0.5f},
                                            {24.0f, 16.0f, 11000, 0.38f},
                                            {56.0f, 28.0f, 20000, 0.26f},
                                            {110.0f, 40.0f, 26000, 0.17f}};

} // namespace

bool EngineGL33::DrawRain(const RainFrame& frame)
{
    // (not IsIn3DPass(): a 2D draw earlier in the frame, such as a blast's
    // flash, leaves the pass marked as screen space, and the rain round a
    // burning wreck then fell back to the old overlay. The camera and
    // projection are the frame's own, whatever the pass.)
    if (ThermalScene())
    {
        return true; // (a FLIR barely sees rain)
    }
    if (s_rain.context != _glContext)
    {
        s_rain = RainGL{};
        s_rain.context = _glContext;
    }
    if (s_rain.failed)
    {
        return false;
    }

    GLint prevProg = 0, prevVAO = 0, prevArrayBuf = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);

    if (!s_rain.prog)
    {
        GLuint vs = CompileRain(GL_VERTEX_SHADER, kRainVS, "vsRain");
        GLuint fs = CompileRain(GL_FRAGMENT_SHADER, kRainPS, "psRain");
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
                LOG_ERROR(Graphics, "GL33: rain link error: {}", log);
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
            LOG_ERROR(Graphics, "GL33: rain shader failed; the old rain overlay instead");
            s_rain.failed = true;
            return false;
        }
        s_rain.prog = p;
        const GLuint ll = glGetUniformBlockIndex(p, "LocalLights");
        if (ll != GL_INVALID_INDEX)
            glUniformBlockBinding(p, ll, 0);
        s_rain.locProj = glGetUniformLocation(p, "uProj");
        s_rain.locView = glGetUniformLocation(p, "uView");
        s_rain.locCam = glGetUniformLocation(p, "uCam");
        s_rain.locBox = glGetUniformLocation(p, "uBox");
        s_rain.locCentre = glGetUniformLocation(p, "uCentre");
        s_rain.locLayer = glGetUniformLocation(p, "uLayer");
        s_rain.locFall = glGetUniformLocation(p, "uFall");
        s_rain.locCoverVP = glGetUniformLocation(p, "uCoverVP");
        s_rain.locCover = glGetUniformLocation(p, "uCover");
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p, "rainCover"), 14);
        s_rain.locCamVel = glGetUniformLocation(p, "uCamVel");
        s_rain.locSunDir = glGetUniformLocation(p, "uSunDir");
        s_rain.locSunDif = glGetUniformLocation(p, "uSunDif");
        s_rain.locAmb = glGetUniformLocation(p, "uAmb");
        s_rain.locFog = glGetUniformLocation(p, "uFog");
        s_rain.locLocal = glGetUniformLocation(p, "uLocal");
        s_rain.locSnow = glGetUniformLocation(p, "uSnow");

        const float corners[8] = {-1, 0, 1, 0, -1, 1, 1, 1};
        glGenVertexArrays(1, &s_rain.vao);
        GL33Bind::Vao(s_rain.vao);
        glGenBuffers(1, &s_rain.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, s_rain.vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(corners), corners, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
        LOG_INFO(Graphics, "GL33: rain ready");
    }

    // the lamps near the camera, at their full strength (the drops' own scale below)
    if (frame.lights && GScene && GScene->MainLight())
    {
        TLMaterial white{};
        white.emmisive = HBlack;
        white.diffuse = HWhite;
        white.ambient = HWhite;
        UploadVSLights(*frame.lights, white, GScene->MainLight()->NightEffect());
        // (that overwrote the lights SetMaterial believes are up: without this
        // the next object with the same material and lights as the one drawn
        // before skipped its upload and was lit by these instead, so a lamp's
        // sheen on a wet road could vanish for a frame as the draw order changed)
        InvalidateMaterialCache();
    }

    // GHOSTPOINT_RAIN="drops,brightness,lamps" scales them (1 = as tuned)
    static float tune[3] = {1, 1, 1};
    static const bool tuneRead = [] {
        if (const char* e = std::getenv("GHOSTPOINT_RAIN"))
            std::sscanf(e, "%f,%f,%f", &tune[0], &tune[1], &tune[2]);
        LOG_INFO(Graphics, "GL33: rain drops x{:.2f}, brightness x{:.2f}, lamps x{:.2f}", tune[0], tune[1], tune[2]);
        return true;
    }();
    (void)tuneRead;

    Poseidon::GpBindRainCover(true); // (the men and vehicles in it: nothing falls in a cab)
    glUseProgram(s_rain.prog);
    glUniformMatrix4fv(s_rain.locProj, 1, GL_FALSE, reinterpret_cast<const float*>(&_frameState.projection));
    glUniformMatrix4fv(s_rain.locView, 1, GL_FALSE, reinterpret_cast<const float*>(&_frameState.view));
    // (time wrapped so the drops' positions keep their precision)
    glUniform4f(s_rain.locCam, _frameState.cameraPos[0], _frameState.cameraPos[1], _frameState.cameraPos[2],
                std::fmod(frame.time, 900.0f));
    // drops fall at ~8 m/s and drift with most of the wind; snowflakes at about
    // 1.2 m/s, going where the wind takes them (a snowstorm drives them along)
    if (frame.snow)
        glUniform4f(s_rain.locFall, frame.wind[0], -1.2f + frame.wind[1] * 0.5f, frame.wind[2], 0);
    else
        glUniform4f(s_rain.locFall, frame.wind[0] * 0.85f, -8.0f + frame.wind[1] * 0.5f, frame.wind[2] * 0.85f, 0);
    glUniform4f(s_rain.locSnow, frame.snow ? 1.0f : 0.0f, 0.25f, 0, 0);
    {
        float bias = 0;
        const float* cover = Poseidon::GpRainCover(bias);
        if (cover)
            glUniformMatrix4fv(s_rain.locCoverVP, 1, GL_FALSE, cover);
        glUniform4f(s_rain.locCover, cover ? 1.0f : 0.0f, bias, GLandscape ? GLandscape->GetSeaLevel() : 0.0f,
                    GLandscape ? 1.0f : 0.0f);
    }
    glUniform4f(s_rain.locCamVel, frame.cameraVelocity[0], frame.cameraVelocity[1], frame.cameraVelocity[2], 0);
    glUniform4f(s_rain.locSunDir, _frameState.sunDir[0], _frameState.sunDir[1], _frameState.sunDir[2],
                _frameState.sunEnabled ? 1.0f : 0.0f);
    glUniform4f(s_rain.locSunDif, frame.sunDiffuse[0], frame.sunDiffuse[1], frame.sunDiffuse[2], 0);
    glUniform4f(s_rain.locAmb, frame.ambient[0], frame.ambient[1], frame.ambient[2], 0);
    glUniform4fv(s_rain.locFog, 1, _frameState.fogParams);
    static const bool dbgBoxes = std::getenv("GPDBG_RAIN") != nullptr;
    glUniform4f(s_rain.locLocal, 18.0f * tune[2], dbgBoxes ? 1.0f : 0.0f, 0, 0);
    // metres a pixel covers 1 m away (vertical field of view over the viewport's height)
    const float* proj = reinterpret_cast<const float*>(&_frameState.projection);
    const float vpH = _frameState.viewport[3] > 1 ? _frameState.viewport[3] : static_cast<float>(Height());
    const float mPerPx = 2.0f / (std::max(std::fabs(proj[5]), 1e-3f) * std::max(vpH, 1.0f));

    // blended over the scene, depth-tested, not written; both faces
    const GLboolean a2c = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    render::depthstencil::ReadOnly(_hasStencilBuffer);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    render::cull::None();
    GL33Bind::Vao(s_rain.vao);

    const float share = std::clamp(frame.density * tune[0], 0.0f, 1.0f);
    const float extra = std::max(frame.density * tune[0], 1.0f); // past full: brighter, not more
    for (int i = 0; i < kLayerCount; i++)
    {
        const RainLayer& L = kLayers[i];
        const float inner = i > 0 ? kLayers[i - 1].side * 0.36f : 0.0f;
        glUniform4f(s_rain.locCentre, 0, 0, 0, 0);
        glUniform4f(s_rain.locBox, L.side, L.height, inner, share);
        glUniform4f(s_rain.locLayer, static_cast<float>(17 + i * 31), L.alpha * tune[1] * std::min(extra, 2.0f),
                    mPerPx, frame.snow ? 0.02f : 0.055f);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, L.drops);
    }
    // the rain round each lamp, headlight and fire further off: a box of
    // drops round it (round the camera's boxes, there are none out there),
    // seen as a lit haze of streaks or glints at any distance
    if (frame.lights && GScene && GScene->MainLight())
    {
        const float night = GScene->MainLight()->NightEffect();
        int done = 0;
        static float dbgNext = 0;
        const bool logBoxes = dbgBoxes && frame.time >= dbgNext;
        if (logBoxes)
        {
            dbgNext = frame.time + 2.0f;
            LOG_INFO(Graphics, "GPDBG rain: {} lights, night {:.2f}", frame.lights->Size(), night);
        }
        for (int i = 0; i < frame.lights->Size() && done < 8; i++)
        {
            Light* light = (*frame.lights)[i];
            if (!light || std::max(night, light->DayStrength()) <= 0.0f)
                continue;
            LightDescription desc;
            light->GetDescription(desc);
            const bool spot = desc.type == LTSpotLight;
            if (desc.type != LTPoint && !spot)
                continue;
            done++;
            float c[3] = {desc.pos.X() - _frameState.cameraPos[0], desc.pos.Y() - _frameState.cameraPos[1],
                          desc.pos.Z() - _frameState.cameraPos[2]};
            float side = 22.0f, height = 16.0f;
            int drops = 3000;
            if (spot)
            {
                // down the beam
                Vector3 beam = desc.dir;
                beam.Normalize();
                c[0] += beam.X() * 12.0f, c[1] += beam.Y() * 12.0f, c[2] += beam.Z() * 12.0f;
                side = 26.0f, height = 10.0f;
            }
            else if (light->Downward())
            {
                c[1] -= 3.0f; // (the street under it)
            }
            else
            {
                side = 13.0f, height = 10.0f, drops = 700; // a fire, a flash: lights the rain close round it
                c[1] += 2.0f;
            }
            const float d = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
            if (d > 220.0f)
                continue; // (too far to show)
            if (logBoxes)
            {
                LOG_INFO(Graphics, "GPDBG rain box {}: centre {:.1f} {:.1f} {:.1f} (camera-relative), {:.0f} m, side {:.0f}, share {:.2f}, prog {}",
                         i, c[0], c[1], c[2], d, side, share, s_rain.prog);
            }
            glUniform4f(s_rain.locCentre, c[0], c[1], c[2], 1);
            glUniform4f(s_rain.locBox, side, height, 0.0f, share);
            glUniform4f(s_rain.locLayer, static_cast<float>(101 + i * 13), 0.35f * tune[1] * std::min(extra, 2.0f),
                        mPerPx, frame.snow ? 0.02f : 0.055f);
            glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, drops);
        }
        glUniform4f(s_rain.locCentre, 0, 0, 0, 0);
    }

    // back as it was
    if (a2c)
        glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    Poseidon::GpBindRainCover(false);
    glUseProgram(static_cast<GLuint>(prevProg));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevArrayBuf));
    GL33Bind::Vao(static_cast<GLuint>(prevVAO));
    InvalidatePipelineCache();
    return true;
}
