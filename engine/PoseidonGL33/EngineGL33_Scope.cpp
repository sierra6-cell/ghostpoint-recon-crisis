// Scope picture-in-picture: the world around a scope, wide, low-detail and
// blurred, composited around the zoomed scope view (see Engine.hpp).
//
// The frame is rendered twice when aiming through a scope: first the wide
// view (shorter draw distance), which CaptureScopeBackground shrinks into a
// small texture, blurs (the nearer the more, by the frame's depth) and clears
// away; then the zoomed view as usual. The
// scope overlay is drawn round, and DrawScopeBackground paints the blurred
// wide view over everything outside the scope's circle.

#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>
#include <PoseidonGL33/TextureGL33.hpp>
#include <glad/gl.h>
#include <cstdio>
#include <cstdlib>
#include <Poseidon/Graphics/Core/GLClear.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>

#include <algorithm>
#include <cstring>

namespace
{
// The wide view is kept at this fraction of the frame's size per axis.
constexpr int ScopeDownscale = 4;
// Blur passes (horizontal + vertical each) over the small copy.
constexpr int ScopeBlurPasses = 2;
// The depth-aware blur's step over that copy, and the near things' over half of it,
// in texels of a 1080 line frame's copies: about 14 and 34 pixels of it (the
// Gaussian's sigma) far off and near; the weapon's round the scope, about 9.
constexpr float FarBlurStep = 1.45f, NearBlurStep = 1.6f, RifleBlurStep = 1.3f;
// Blurred the most up to this near (m), then less as the distance grows.
constexpr float NearDistance = 4.0f;

const char* s_vsScopeGLSL = R"(#version 330 core
out vec2 vUV;
void main()
{
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Separable 9-tap Gaussian.
const char* s_psScopeBlurGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D image;
uniform vec2 step;
// the naked eye's night from the goggles' frame (w > 0.5, first pass only):
// x the light's scale (1 / tube gain), y how far the colour goes (night sight
// sees little colour), z what is left of a light the tube showed at full
uniform vec4 tone;
out vec4 fragColor;
vec4 Tap(vec2 uv)
{
    vec4 t = texture(image, uv);
    vec3 c = t.rgb;
    if (tone.w > 0.5)
    {
        float l = dot(c, vec3(0.30, 0.59, 0.11));
        // (a lamp or fire the tube clipped at full stays a bright patch)
        // (and a lamp-lit wall the tube shows bright stays visible, its light
        // lost to the tube's clipping put back in part)
        float hot = smoothstep(0.45, 1.0, l);
        hot = hot * hot * tone.z;
        c = c * tone.x;
        float lc = dot(c, vec3(0.30, 0.59, 0.11));
        c = mix(c, vec3(lc) * vec3(0.85, 0.95, 1.15), tone.y) + vec3(hot) * vec3(1.0, 0.85, 0.6);
    }
    return vec4(c, t.a);
}
void main()
{
    const float w[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec4 c = Tap(vUV) * w[0];
    for (int i = 1; i < 5; i++)
    {
        c += Tap(vUV + step * float(i)) * w[i];
        c += Tap(vUV - step * float(i)) * w[i];
    }
    fragColor = c;
}
)";

// How near what a small copy's pixel shows is (1: near, blurred the most), into its
// alpha: from the frame's depth, `near` its near plane (the far one so far off that
// it makes no odds).
const char* s_psScopeNearGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D image;
uniform vec2 texel;   // of the depth
uniform float near;
uniform float within; // metres
out vec4 fragColor;
float Near(vec2 at)
{
    float distance = near / max(1.0 - texture(image, at).r, 1e-6);
    return min(within / distance, 1.0);
}
void main()
{
    float n = Near(vUV + texel * vec2(-1.0, -1.0)) + Near(vUV + texel * vec2(1.0, -1.0)) +
              Near(vUV + texel * vec2(-1.0, 1.0)) + Near(vUV + texel * vec2(1.0, 1.0));
    fragColor = vec4(0.0, 0.0, 0.0, 0.25 * n);
}
)";

// All outside a circle, as a ring of triangles: whole ones, nothing thrown away
// pixel by pixel, so that the card's coarse depth knows of it too.
const char* s_vsScopeMaskGLSL = R"(#version 330 core
uniform vec4 ring; // the centre, the inner radius (-1..1 up the screen), its width / height
void main()
{
    const int Sides = 64;
    float turn = 6.2831853 / float(Sides);
    float a = turn * float((gl_VertexID / 2) % Sides);
    // (the flat sides' middles on the circle; the outer ones past any corner)
    float r = (gl_VertexID & 1) == 0 ? ring.z / cos(0.5 * turn) : 8.0;
    vec2 p = vec2(cos(a), sin(a)) * r;
    gl_Position = vec4(ring.x + p.x / ring.w, ring.y + p.y, 0.0, 1.0);
}
)";
const char* s_psScopeMaskGLSL = R"(#version 330 core
void main() {}
)";

// The scope's shadow in binoculars: dark where neither eye's disc is.
const char* s_psEyeShadowGLSL = R"(#version 330 core
uniform vec2 centre;  // pixels
uniform float apart;  // pixels, either way
uniform vec2 radii;   // pixels, across and up
uniform vec2 dark;    // of the radii: from, by
out vec4 fragColor;
void main()
{
    vec2 d = gl_FragCoord.xy - centre;
    float t = min(length((d - vec2(apart, 0.0)) / radii), length((d + vec2(apart, 0.0)) / radii));
    fragColor = vec4(0.0, 0.0, 0.0, smoothstep(dark.x, dark.y, t));
}
)";

// The blurred wide view outside the scope's circle, darker towards the scope
// (the eye's own view past the scope tube).
const char* s_psScopeCompositeGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D image;
uniform sampler2D nearImage; // the same, blurred more
uniform float byDepth;       // 1: that one where the image's alpha says near
uniform vec2 centre;     // pixels
uniform vec2 radii;      // inner, outer, pixels
out vec4 fragColor;
void main()
{
    float d = distance(gl_FragCoord.xy, centre);
    float a = smoothstep(radii.x, radii.y, d);
    float shade = mix(0.35, 1.0, smoothstep(radii.y, radii.y * 1.6, d));
    vec4 c = texture(image, vUV);
    c.rgb = mix(c.rgb, texture(nearImage, vUV).rgb, byDepth * c.a);
    fragColor = vec4(c.rgb * shade, a);
}
)";

// Night vision halos, step one: the frame's bright points at a quarter size,
// each texel the brightest of its 4 x 4 (a star a pixel wide is kept).
const char* s_psHaloGLSL = R"(#version 330 core
uniform sampler2D image;
uniform vec2 size; // the frame's, pixels
out vec4 fragColor;
void main()
{
    ivec2 base = ivec2(gl_FragCoord.xy) * 4;
    ivec2 hi = ivec2(size) - 1;
    float m = 0.0;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
        {
            vec3 c = texelFetch(image, min(base + ivec2(x, y), hi), 0).rgb;
            m = max(m, dot(c, vec3(0.30, 0.59, 0.11)));
        }
    // (the frame is drawn at NightVisionHeadroom: past ~0.38 the tube is near full)
    float b = smoothstep(0.36, 0.95, m);
    fragColor = vec4(b, b, b, 1.0);
}
)";

// The weapon round the scope's eyepiece, a thin dark edge round the glass, and in the
// glass the scope's shadow.
const char* s_psScopeEyepieceGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D image;
uniform vec2 centre; // pixels
uniform vec2 radii;  // the glass, the dark edge's outer one, pixels
uniform vec4 lit;    // the disc the eye sees: its centre, dark from and by, pixels
uniform vec4 field;  // the scope's field, its edge the same way
uniform float apart; // two glasses, either side of the centre by this (pixels; binoculars')
out vec4 fragColor;
void main()
{
    float d = min(distance(gl_FragCoord.xy, centre + vec2(apart, 0.0)),
                  distance(gl_FragCoord.xy, centre - vec2(apart, 0.0)));
    float a = smoothstep(radii.x - 1.5, radii.x + 1.5, d);
    float rim = 1.0 - smoothstep(radii.x, radii.y, d);
    vec3 c = mix(texture(image, vUV).rgb, vec3(0.015), rim);
    float shadow = max(smoothstep(lit.z, lit.w, distance(gl_FragCoord.xy, lit.xy)),
                       smoothstep(field.z, field.w, distance(gl_FragCoord.xy, field.xy))) * (1.0 - a);
    float whole = a + shadow;
    fragColor = vec4(c * a / max(whole, 1e-4), whole);
}
)";

// Looking through a lens: towards the rim the image bends (barrel distortion,
// the edge shows a little more than it should) and the colours part slightly.
// Redraws the circle from a copy of the frame; outside it is left alone.
const char* s_psScopeWarpGLSL = R"(#version 330 core
uniform sampler2D image;
uniform vec2 centre; // pixels
uniform float radius; // pixels
uniform vec2 size;    // pixels
uniform float warp;   // how much further out the rim samples (fraction of the radius)
uniform float noise;  // night vision tube grain (< 0: a scope, no tube)
uniform float seed;   // changes every frame
uniform vec3 phosphor; // night vision: drawn monochrome in this colour (zero: not)
uniform float tubeGain; // night vision: the tube's gain on the picture (NightVisionHeadroom)
uniform float blur;     // softness, pixels at the rim (a few percent of it at the centre)
uniform vec2 shift;     // where the circle's middle is off the view's, pixels
uniform float relief;   // the eye relief: how dark towards the rim
uniform float mono;     // a TV's black and white (1), or colour (0)
uniform sampler2D halo; // night vision: the bright points (unit 1), quarter size
uniform vec4 haloK;      // on, size (pixels at the smallest ring), strength, auto gain
out vec4 fragColor;
float Hash(vec2 p)
{
    return fract(sin(dot(p, vec2(12.9898, 78.233)) + seed) * 43758.5453);
}
void main()
{
    vec2 d = gl_FragCoord.xy - centre;
    vec2 from = centre - shift;
    float t = length(d) / radius;
    if (t > 1.0)
        discard;
    float k = warp * t * t * t * t;
    float ca = 0.004 * t * t;
    float r = texture(image, (from + d * (1.0 + k * 1.4 + ca)) / size).r;
    float g = texture(image, (from + d * (1.0 + k)) / size).g;
    float b = texture(image, (from + d * (1.0 + k * 0.6 - ca)) / size).b;
    vec3 c = vec3(r, g, b);
    if (blur > 0.0)
    {
        // eight taps round the point, wider towards the rim
        float reach = blur * (0.15 + 0.85 * t * t);
        vec3 sum = c * 2.0;
        for (int i = 0; i < 8; i++)
        {
            float a = float(i) * 0.7853982;
            sum += texture(image, (from + d * (1.0 + k) + reach * vec2(cos(a), sin(a))) / size).rgb;
        }
        c = sum / 10.0;
    }
    if (phosphor != vec3(0.0))
    {
        // an image intensifier: brightness only, on the phosphor's green
        // (the tube more sensitive to red than the eye: red lights, the red dots, bright)
        float l = dot(c, vec3(0.42, 0.48, 0.10)) * tubeGain;
        if (haloK.x > 0.5)
        {
            // the tube's halo round anything bright: a soft round glow, wider
            // for brighter (its bright area is bigger), a faint cross of flare
            vec2 p = centre + d * (1.0 + k);
            float h = 0.0;
            const float radii[4] = float[](1.0, 2.6, 5.5, 10.0);
            const float weights[4] = float[](0.55, 0.32, 0.17, 0.08);
            for (int ring = 0; ring < 4; ring++)
            {
                float rr = haloK.y * radii[ring];
                float s = 0.0;
                for (int i = 0; i < 8; i++)
                {
                    float a = (float(i) + 0.5 * float(ring)) * 0.7853982;
                    s += texture(halo, (p + rr * vec2(cos(a), sin(a))) / size).r;
                }
                h += weights[ring] * s / 8.0;
            }
            float flare = 0.0;
            for (int i = 1; i <= 4; i++)
            {
                float rr = haloK.y * 3.0 * float(i);
                flare += (texture(halo, (p + vec2(rr, 0.0)) / size).r + texture(halo, (p - vec2(rr, 0.0)) / size).r +
                          texture(halo, (p + vec2(0.0, rr)) / size).r + texture(halo, (p - vec2(0.0, rr)) / size).r) /
                         float(i);
            }
            h += flare * 0.03;
            // the tube's auto gain: a bright light in view dims the rest
            float mean = textureLod(halo, vec2(0.5), 20.0).r;
            l = l / (1.0 + mean * haloK.w) + h * haloK.z;
        }
        c = phosphor * min(l, 1.0);
    }
    c = mix(c, vec3(dot(c, vec3(0.30, 0.59, 0.11))), mono);
    if (noise >= 0.0)
    {
        // the tube: grain over the image (brighter where it is lit), and dimmer
        // towards the edge of the round screen, black past it
        float grain = Hash(floor(gl_FragCoord.xy / 1.5)) - 0.5;
        c += noise * grain * (0.08 + c);
        c *= 1.0 - smoothstep(0.75, 0.93, t) * 0.6;
        c *= 1.0 - smoothstep(0.9, 0.97, t);
    }
    else if (phosphor != vec3(0.0))
    {
        // a night sight (the AN/PVS-4): its tube's grain, a little; the
        // scope's own rim
        float grain = Hash(floor(gl_FragCoord.xy / 1.5)) - 0.5;
        c += 0.24 * grain * (0.08 + c);
    }
    // (the rim not a hard edge: the picture fading out over its last 7 percent)
    c *= 1.0 - smoothstep(0.93, 1.0, t);
    c *= 1.0 - relief * smoothstep(0.78, 1.0, t);
    fragColor = vec4(c, 1.0);
}
)";

// Lens warp at the rim (fraction of the radius the edge samples further out).
constexpr float LensWarp = 0.08f;
// (the sights' own warps a little stronger too)
constexpr float LensWarpGain = 1.35f;

GLuint Compile(GLenum type, const char* source, const char* name)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[1024];
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        LOG_ERROR(Graphics, "GL33: scope shader {} failed: {}", name, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint Build(const char* fsSource, const char* name, const char* vsSource = s_vsScopeGLSL)
{
    GLuint vs = Compile(GL_VERTEX_SHADER, vsSource, name);
    GLuint fs = Compile(GL_FRAGMENT_SHADER, fsSource, name);
    GLuint program = 0;
    if (vs && fs)
    {
        program = glCreateProgram();
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glLinkProgram(program);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            LOG_ERROR(Graphics, "GL33: scope program {} failed to link", name);
            glDeleteProgram(program);
            program = 0;
        }
    }
    if (vs)
        glDeleteShader(vs);
    if (fs)
        glDeleteShader(fs);
    if (program)
    {
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program, "image"), 0);
    }
    return program;
}

// A colour target of this size (made, or made anew when the size changes).
bool MakeTarget(GLuint& tex, GLuint& fbo, int w, int h)
{
    if (!tex)
    {
        glGenTextures(1, &tex);
        glGenFramebuffers(1, &fbo);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
        return true;
    LOG_ERROR(Graphics, "GL33: scope target {}x{} incomplete", w, h);
    return false;
}
} // namespace

bool EngineGL33::PrepareScopeTargets(int w, int h)
{
    if (_scopeUnavailable)
        return false;
    if (!_scopeBlurProgram)
    {
        _scopeBlurProgram = Build(s_psScopeBlurGLSL, "scopeBlur");
        _scopeCompositeProgram = Build(s_psScopeCompositeGLSL, "scopeComposite");
        _scopeWarpProgram = Build(s_psScopeWarpGLSL, "scopeWarp"); // optional
        _haloProgram = Build(s_psHaloGLSL, "nvHalo"); // optional
        _scopeEyepieceProgram = Build(s_psScopeEyepieceGLSL, "scopeEyepiece"); // optional
        _scopeNearProgram = Build(s_psScopeNearGLSL, "scopeNear");             // optional
        _scopeMaskProgram = Build(s_psScopeMaskGLSL, "scopeMask", s_vsScopeMaskGLSL); // optional
        _eyeShadowProgram = Build(s_psEyeShadowGLSL, "eyeShadow");             // optional
        if (!_scopeBlurProgram || !_scopeCompositeProgram)
        {
            _scopeUnavailable = true;
            return false;
        }
        glUseProgram(_scopeCompositeProgram);
        glUniform1i(glGetUniformLocation(_scopeCompositeProgram, "nearImage"), 1);
        glGenVertexArrays(1, &_scopeVao);
        glGenTextures(2, _scopeTex);
        glGenFramebuffers(2, _scopeFbo);
    }
    if (w == _scopeW && h == _scopeH)
        return true;
    for (int i = 0; i < 2; i++)
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _scopeTex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, _scopeFbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _scopeTex[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            LOG_ERROR(Graphics, "GL33: scope target {}x{} incomplete; scope surroundings disabled", w, h);
            _scopeUnavailable = true;
            BindFrameRenderTarget();
            return false;
        }
    }
    _scopeW = w;
    _scopeH = h;
    return true;
}

// The frame so far (resolved, if it is multisampled) made small into `target`: by
// halves, so that nothing thin flickers in it.
void EngineGL33::ShrinkFrame(int w, int h, unsigned int target, int sw, int sh)
{
    GLuint source = SSAAActive() ? _ssaaFbo : 0;
    if (SSAAActive() && _msaaSamples > 1)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, _ssaaFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _ssaaResolveFbo);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        source = _ssaaResolveFbo;
    }
    const int hw = std::max(1, w / 2), hh = std::max(1, h / 2);
    const bool byHalves = hw > sw || hh > sh; // (else half of it is what is asked for)
    if (byHalves && (hw != _halfW || hh != _halfH))
    {
        const bool ready = MakeTarget(_halfTex, _halfFbo, hw, hh);
        _halfW = ready ? hw : 0;
        _halfH = ready ? hh : 0;
    }
    if (byHalves && _halfW)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _halfFbo);
        glBlitFramebuffer(0, 0, w, h, 0, 0, hw, hh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        source = _halfFbo;
        w = hw, h = hh;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target);
    glBlitFramebuffer(0, 0, w, h, 0, 0, sw, sh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
}

// The picture in the first of two like targets blurred, across into the other and
// down back into it, the samples `step` texels apart.
void EngineGL33::BlurScope(const unsigned int tex[2], const unsigned int fbo[2], int w, int h, float step,
                           float nightScale)
{
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, w, h);
    glUseProgram(_scopeBlurProgram);
    const GLint stepLoc = glGetUniformLocation(_scopeBlurProgram, "step");
    const GLint toneLoc = glGetUniformLocation(_scopeBlurProgram, "tone");
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    glBindVertexArray(_scopeVao);
    for (int i = 0; i < 2; i++)
    {
        // (nightScale > 0: the across pass turns the goggles' frame into the naked eye's night)
        if (nightScale > 0 && i == 0)
            glUniform4f(toneLoc, nightScale, 0.75f, 0.45f, 1.0f);
        else
            glUniform4f(toneLoc, 1.0f, 0.0f, 0.0f, 0.0f);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[1 - i]);
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glUniform2f(stepLoc, i ? 0.0f : step / w, i ? step / h : 0.0f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
}

// The frame's depth so far as a texture (false: it has none to be had, the frame
// drawn straight to the window).
bool EngineGL33::CopyScopeDepth(int w, int h)
{
    if (!SSAAActive() || !_scopeNearProgram)
        return false;
    if (w != _scopeDepthW || h != _scopeDepthH)
    {
        if (!_scopeDepthTex)
        {
            glGenTextures(1, &_scopeDepthTex);
            glGenFramebuffers(1, &_scopeDepthFbo);
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _scopeDepthTex);
        // (the frame's own format: a multisampled one is only resolved into the same)
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, w, h, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        glBindFramebuffer(GL_FRAMEBUFFER, _scopeDepthFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, _scopeDepthTex, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        _scopeDepthW = w;
        _scopeDepthH = h;
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            LOG_ERROR(Graphics, "GL33: scope depth target {}x{} incomplete; the same blur near and far", w, h);
            glDeleteProgram(_scopeNearProgram);
            _scopeNearProgram = 0;
            return false;
        }
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, _ssaaFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _scopeDepthFbo);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    return true;
}

// The blurred wide view ready to be drawn outside a circle (pixels).
void EngineGL33::UseScopeComposite(float centreX, float centreY, float inner, float outer)
{
    glUseProgram(_scopeCompositeProgram);
    glUniform2f(glGetUniformLocation(_scopeCompositeProgram, "centre"), centreX, centreY);
    glUniform2f(glGetUniformLocation(_scopeCompositeProgram, "radii"), inner, outer);
    glUniform1f(glGetUniformLocation(_scopeCompositeProgram, "byDepth"), _nearTaken ? 1.0f : 0.0f);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, _nearTaken ? _nearTex[0] : _scopeTex[0]);
    glBindSampler(1, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _scopeTex[0]);
    glBindSampler(0, 0);
    glBindVertexArray(_scopeVao);
}

namespace Poseidon
{
void GpSetPlainView(bool on); // (EngineGL33_Shaders.cpp)
}

void EngineGL33::CaptureScopeBackground(float depthNear)
{
    CaptureScopeCopy(true, 0, depthNear);
}

void EngineGL33::CaptureNightBackgroundFromFrame(float scale)
{
    CaptureScopeCopy(false, scale);
}

void EngineGL33::CaptureScopeCopy(bool clearAfter, float scale, float depthNear)
{
    if (!_glContext)
        return;
    BeginScreenPass(); // flush the wide pass's queues
    _rifleTaken = false;
    _nearTaken = false;
    int w, h;
    RenderTargetSize(w, h); // (what was drawn: half the frame each way in a small view)
    if (_smallView)
        Poseidon::GpSetPlainView(false);
    _smallView = false;
    int fullW, fullH;
    RenderTargetSize(fullW, fullH);
    const int sw = std::max(1, fullW / ScopeDownscale), sh = std::max(1, fullH / ScopeDownscale);
    if (PrepareScopeTargets(sw, sh))
    {
        if (depthNear <= 0)
        {
            // (the goggles': the same at any distance)
            // (the goggles' own frame: on the first pass the naked eye's night made of it)
            ShrinkFrame(w, h, _scopeFbo[0], sw, sh);
            for (int pass = 0; pass < ScopeBlurPasses; pass++)
                BlurScope(_scopeTex, _scopeFbo, sw, sh, 1, scale > 0 && pass == 0 ? scale : 0);
        }
        else
        {
            const float scale = sh / 270.0f; // (as large on any screen)
            const bool depth = CopyScopeDepth(w, h);
            ShrinkFrame(w, h, _scopeFbo[0], sw, sh);
            if (depth)
            {
                // how near into its alpha, blurred along with it: soft edges
                Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
                glDisable(GL_BLEND);
                glDisable(GL_CULL_FACE);
                glDisable(GL_SCISSOR_TEST);
                glBindFramebuffer(GL_FRAMEBUFFER, _scopeFbo[0]);
                glViewport(0, 0, sw, sh);
                glUseProgram(_scopeNearProgram);
                glUniform2f(glGetUniformLocation(_scopeNearProgram, "texel"), 1.0f / w, 1.0f / h);
                glUniform1f(glGetUniformLocation(_scopeNearProgram, "near"), depthNear);
                glUniform1f(glGetUniformLocation(_scopeNearProgram, "within"), NearDistance);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, _scopeDepthTex);
                glBindSampler(0, 0);
                glBindVertexArray(_scopeVao);
                glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            }
            BlurScope(_scopeTex, _scopeFbo, sw, sh, 0.8f * FarBlurStep * scale);
            BlurScope(_scopeTex, _scopeFbo, sw, sh, 1.2f * FarBlurStep * scale);
            const int nw = std::max(1, sw / 2), nh = std::max(1, sh / 2);
            if (depth && (nw != _nearW || nh != _nearH))
            {
                const bool ready = MakeTarget(_nearTex[0], _nearFbo[0], nw, nh) && MakeTarget(_nearTex[1], _nearFbo[1], nw, nh);
                _nearW = ready ? nw : 0;
                _nearH = ready ? nh : 0;
            }
            if (depth && _nearW)
            {
                glBindFramebuffer(GL_READ_FRAMEBUFFER, _scopeFbo[0]);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _nearFbo[0]);
                glBlitFramebuffer(0, 0, sw, sh, 0, 0, nw, nh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
                BlurScope(_nearTex, _nearFbo, nw, nh, 0.8f * NearBlurStep * scale);
                BlurScope(_nearTex, _nearFbo, nw, nh, 1.2f * NearBlurStep * scale);
                _nearTaken = true;
            }
        }
    }

    // back to the frame, cleared for the zoomed pass (same clear colour as the
    // frame); the goggles' own frame is kept
    BindFrameRenderTarget();
    glViewport(0, 0, fullW, fullH);
    if (clearAfter)
        Poseidon::render::clear::WithMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

bool EngineGL33::PaintScopeBackground()
{
    if (!_glContext || _scopeUnavailable || !_scopeW || !_scopeEyepieceProgram || !_scopeWarpProgram)
        return false;
    BeginScreenPass();
    int w, h;
    RenderTargetSize(w, h);
    BindFrameRenderTarget();
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glViewport(0, 0, w, h);
    // (the composite's far outside: the picture alone)
    UseScopeComposite(-100.0f, -100.0f, 1.0f, 2.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
    return true;
}

void EngineGL33::CaptureScopeRifle()
{
    if (!_glContext)
        return;
    BeginScreenPass();
    int w, h;
    RenderTargetSize(w, h);
    const int rw = std::max(1, w / ScopeDownscale), rh = std::max(1, h / ScopeDownscale);
    bool ready = true;
    if (rw != _rifleW || rh != _rifleH)
    {
        ready = MakeTarget(_rifleTex[0], _rifleFbo[0], rw, rh) && MakeTarget(_rifleTex[1], _rifleFbo[1], rw, rh);
        _rifleW = ready ? rw : 0;
        _rifleH = ready ? rh : 0;
    }
    if (ready)
    {
        // out of focus, so near the eye
        ShrinkFrame(w, h, _rifleFbo[0], rw, rh);
        BlurScope(_rifleTex, _rifleFbo, rw, rh, RifleBlurStep * rh / 270.0f);
        _rifleTaken = true;
    }
    BindFrameRenderTarget();
    Poseidon::render::clear::WithMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

// The scope's circle is a third of the frame or so; the rest of the zoomed view was
// drawn, ground, forest and all, only for the blurred view and the rifle to go over
// it. The nearest depth there first: the card leaves it out before shading it.
// GPDBG_NO_LENS_MASK=1: as before.
void EngineGL33::MaskOutsideScope(float centreX, float centreY, float radius)
{
    static const bool off = std::getenv("GPDBG_NO_LENS_MASK") != nullptr;
    if (off || !_glContext || _scopeUnavailable || !_scopeMaskProgram || GetThermal() != 0)
        return; // (a thermal sight stretches its picture by the whole frame's)
    BeginScreenPass();
    int w, h;
    RenderTargetSize(w, h);
    BindFrameRenderTarget();
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glViewport(0, 0, w, h);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthRange(0.0, 0.0);
    glUseProgram(_scopeMaskProgram);
    glUniform4f(glGetUniformLocation(_scopeMaskProgram, "ring"), 2.0f * centreX * h / w - 1.0f, 1.0f - 2.0f * centreY,
                2.0f * radius, static_cast<float>(w) / h);
    glBindVertexArray(_scopeVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 130);
    glDepthRange(0.0, 1.0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

bool EngineGL33::BeginScopeEyepiece(float centreX, float centreY, float glass, float lensWarp, float edgeBlur)
{
    if (!_glContext || !_rifleTaken)
        return false;
    BeginScreenPass();
    FlushQueues();
    int w, h;
    RenderTargetSize(w, h);
    const GLuint frame = SSAAActive() ? _ssaaFbo : 0;
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);

    _warpRelief = 0.6f;
    // (a little past the glass: the weapon's edge over it is soft)
    WarpFrame(centreX, centreY, glass * 1.012f, -1, lensWarp, edgeBlur, w, h, frame);
    _warpRelief = 0;

    glBindFramebuffer(GL_FRAMEBUFFER, frame);
    glViewport(0, 0, w, h);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
    return true;
}

void EngineGL33::DrawEyeShadow(float centreX, float centreY, float apart, float radiusX, float radiusY, float from,
                               float to)
{
    if (!_glContext || !_eyeShadowProgram)
        return;
    BeginScreenPass();
    FlushQueues();
    int w, h;
    RenderTargetSize(w, h);
    BindFrameRenderTarget();
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, w, h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(_eyeShadowProgram);
    glUniform2f(glGetUniformLocation(_eyeShadowProgram, "centre"), centreX * h, (1.0f - centreY) * h);
    glUniform1f(glGetUniformLocation(_eyeShadowProgram, "apart"), apart * h);
    glUniform2f(glGetUniformLocation(_eyeShadowProgram, "radii"), radiusX * h, radiusY * h);
    glUniform2f(glGetUniformLocation(_eyeShadowProgram, "dark"), from, to);
    glBindVertexArray(_scopeVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

void EngineGL33::DrawScopeEyepiece(float centreX, float centreY, float glass, float rim,
                                   const float lit[4], const float field[4], float apart)
{
    if (!_glContext || !_rifleTaken)
        return;
    _rifleTaken = false;
    BeginScreenPass();
    // (the reticle's picture still waiting to be drawn: else it came over the
    // weapon, with its own painted ring and all, and stayed as the scope moved)
    FlushQueues();
    int w, h;
    RenderTargetSize(w, h);
    const GLuint frame = SSAAActive() ? _ssaaFbo : 0;
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, frame);
    glViewport(0, 0, w, h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(_scopeEyepieceProgram);
    glUniform2f(glGetUniformLocation(_scopeEyepieceProgram, "centre"), centreX * h, (1.0f - centreY) * h);
    glUniform2f(glGetUniformLocation(_scopeEyepieceProgram, "radii"), glass * h, rim * h);
    glUniform1f(glGetUniformLocation(_scopeEyepieceProgram, "apart"), apart * h);
    glUniform4f(glGetUniformLocation(_scopeEyepieceProgram, "lit"), lit[0] * h, (1.0f - lit[1]) * h, lit[2] * h,
                lit[3] * h);
    glUniform4f(glGetUniformLocation(_scopeEyepieceProgram, "field"), field[0] * h, (1.0f - field[1]) * h,
                field[2] * h, field[3] * h);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _rifleTex[0]);
    glBindSampler(0, 0);
    glBindVertexArray(_scopeVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

// The lens over the frame drawn so far (DrawScopeBackground's, and a vehicle's
// night sight's: ApplySightLens): the view inside the circle bent at its rim,
// softened, and as an image intensifier shows it when night vision is on.
void EngineGL33::WarpFrame(float centreX, float centreY, float outerRadius, float tubeNoise, float lensWarp,
                           float edgeBlur, int w, int h, unsigned int frame)
{
    // the lens: the view inside the circle bent at its rim
    if (_scopeWarpProgram)
    {
        if (!_scopeFrameTex)
        {
            glGenTextures(1, &_scopeFrameTex);
            glGenFramebuffers(1, &_scopeFrameFbo);
        }
        if (_scopeFrameW != w || _scopeFrameH != h)
        {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, _scopeFrameTex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindFramebuffer(GL_FRAMEBUFFER, _scopeFrameFbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _scopeFrameTex, 0);
            _scopeFrameW = w;
            _scopeFrameH = h;
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            {
                LOG_ERROR(Graphics, "GL33: lens warp target {}x{} incomplete; no warp", w, h);
                glDeleteProgram(_scopeWarpProgram);
                _scopeWarpProgram = 0;
            }
        }
        if (_scopeWarpProgram)
        {
            GLuint source = frame;
            if (SSAAActive() && _msaaSamples > 1)
            {
                glBindFramebuffer(GL_READ_FRAMEBUFFER, _ssaaFbo);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _ssaaResolveFbo);
                glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                source = _ssaaResolveFbo;
            }
            glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _scopeFrameFbo);
            glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

            // night vision: the bright points for the halos
            static const bool noHalo = std::getenv("GHOSTPOINT_NO_NV_HALO") != nullptr;
            const bool halos = GetNightVision() && _haloProgram && !noHalo;
            if (halos)
            {
                const int hw = std::max(1, (w + 3) / 4), hh = std::max(1, (h + 3) / 4);
                if (!_haloTex)
                {
                    glGenTextures(1, &_haloTex);
                    glGenFramebuffers(1, &_haloFbo);
                }
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, _haloTex);
                if (_haloW != hw || _haloH != hh)
                {
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, hw, hh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                    glGenerateMipmap(GL_TEXTURE_2D);
                    glBindFramebuffer(GL_FRAMEBUFFER, _haloFbo);
                    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _haloTex, 0);
                    _haloW = hw, _haloH = hh;
                }
                glBindTexture(GL_TEXTURE_2D, 0);
                glBindFramebuffer(GL_FRAMEBUFFER, _haloFbo);
                glViewport(0, 0, hw, hh);
                glDisable(GL_BLEND);
                glUseProgram(_haloProgram);
                glUniform2f(glGetUniformLocation(_haloProgram, "size"), static_cast<float>(w), static_cast<float>(h));
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, _scopeFrameTex);
                glBindSampler(0, 0);
                glBindVertexArray(_scopeVao);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, _haloTex);
                glBindSampler(1, 0);
                glGenerateMipmap(GL_TEXTURE_2D);
                glActiveTexture(GL_TEXTURE0);
            }

            glBindFramebuffer(GL_FRAMEBUFFER, frame);
            glViewport(0, 0, w, h);
            glDisable(GL_BLEND);
            glUseProgram(_scopeWarpProgram);
            {
                // halos a little bigger and softer in the older (second
                // generation) tubes: their grain is heavier
                static float haloTune[2] = {1, 1};
                static const bool haloRead = [] {
                    if (const char* e = std::getenv("GHOSTPOINT_NV_HALO"))
                        std::sscanf(e, "%f,%f", &haloTune[0], &haloTune[1]);
                    return true;
                }();
                (void)haloRead;
                const float older = std::clamp((tubeNoise - 0.12f) / 0.33f, 0.0f, 1.0f);
                glUniform1i(glGetUniformLocation(_scopeWarpProgram, "halo"), 1);
                glUniform4f(glGetUniformLocation(_scopeWarpProgram, "haloK"), halos ? 1.0f : 0.0f,
                            h * 0.0045f * (1.0f + 0.45f * older) * haloTune[0], 0.9f * haloTune[1], 2.5f);
            }
            glUniform2f(glGetUniformLocation(_scopeWarpProgram, "centre"), centreX * h, (1.0f - centreY) * h);
            glUniform1f(glGetUniformLocation(_scopeWarpProgram, "radius"), outerRadius * h);
            glUniform2f(glGetUniformLocation(_scopeWarpProgram, "size"), static_cast<float>(w), static_cast<float>(h));
            glUniform1f(glGetUniformLocation(_scopeWarpProgram, "warp"), lensWarp >= 0 ? lensWarp * LensWarpGain : LensWarp);
            glUniform1f(glGetUniformLocation(_scopeWarpProgram, "blur"), edgeBlur * h);
            glUniform1f(glGetUniformLocation(_scopeWarpProgram, "mono"), _warpMono);
            glUniform2f(glGetUniformLocation(_scopeWarpProgram, "shift"), _warpShift[0], _warpShift[1]);
            glUniform1f(glGetUniformLocation(_scopeWarpProgram, "relief"), _warpRelief);
            {
                // a moonlit night gives the tube more light: less grain (down to half)
                float grain = tubeNoise;
                if (grain > 0 && GetNightVision() && GScene && GScene->MainLight())
                {
                    grain *= 1.0f - 0.5f * std::clamp(GScene->MainLight()->MoonLevel(), 0.0f, 1.0f);
                }
                glUniform1f(glGetUniformLocation(_scopeWarpProgram, "noise"), grain);
            }
            const Color screen = GetNightVision() ? GetNightVisionScreen() : Color(0, 0, 0);
            glUniform3f(glGetUniformLocation(_scopeWarpProgram, "phosphor"), screen.R(), screen.G(), screen.B());
            glUniform1f(glGetUniformLocation(_scopeWarpProgram, "tubeGain"), 1.0f / NightVisionHeadroom);
            glUniform1f(glGetUniformLocation(_scopeWarpProgram, "seed"),
                        static_cast<float>(GetFrameCounter() % 1000) * 0.618f);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, _scopeFrameTex);
            glBindSampler(0, 0);
            glBindVertexArray(_scopeVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
    }
}

void EngineGL33::ApplySightLens(float centreX, float centreY, float radius, float lensWarp, float edgeBlur,
                                float tubeNoise, float mono, bool shifted)
{
    if (!_glContext || _scopeUnavailable)
        return;
    BeginScreenPass();
    int w, h;
    RenderTargetSize(w, h);
    if (!PrepareScopeTargets(w, h))
        return;
    const GLuint frame = SSAAActive() ? _ssaaFbo : 0;
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    _warpMono = mono;
    if (shifted)
    {
        _warpShift[0] = centreX * h - 0.5f * w;
        _warpShift[1] = (0.5f - centreY) * h;
    }
    WarpFrame(centreX, centreY, radius, tubeNoise, lensWarp, edgeBlur, w, h, frame);
    _warpShift[0] = _warpShift[1] = 0;
    _warpMono = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, frame);
    glViewport(0, 0, w, h);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

void EngineGL33::DrawScopeBackground(float centreX, float centreY, float innerRadius, float outerRadius,
                                     float tubeNoise, float lensWarp, float edgeBlur)
{
    if (!_glContext || _scopeUnavailable || !_scopeW)
        return;
    BeginScreenPass();
    int w, h;
    RenderTargetSize(w, h);
    const GLuint frame = SSAAActive() ? _ssaaFbo : 0;
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);

    WarpFrame(centreX, centreY, outerRadius, tubeNoise, lensWarp, edgeBlur, w, h, frame);

    glBindFramebuffer(GL_FRAMEBUFFER, frame);
    glViewport(0, 0, w, h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // fractions of the screen height -> target pixels (GL's origin is bottom left)
    UseScopeComposite(centreX * h, (1.0f - centreY) * h, innerRadius * h, outerRadius * h);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

// FLIR: the frame as a thermal sight shows it. Grey (the 3D shaders have
// drawn it as brightness, warm things glowing), stretched, white or black
// hot, on the sight's screen colour, with a little grain.
namespace
{
const char* s_psThermalGLSL = R"(#version 330 core
uniform sampler2D image;
uniform vec2 size;      // pixels
uniform float blackHot; // > 0.5: black hot
uniform vec3 screen;    // the display's colour (white, or a red or green screen)
uniform float seed;     // changes every frame
out vec4 fragColor;
float Hash(vec2 p)
{
    return fract(sin(dot(p, vec2(12.9898, 78.233)) + seed) * 43758.5453);
}
void main()
{
    vec3 c = texture(image, gl_FragCoord.xy / size).rgb;
    float v = clamp(dot(c, vec3(0.30, 0.59, 0.11)) * 1.35, 0.0, 1.0); // (the shaders' overlay inversion: the same 1.35)
    if (blackHot > 0.5)
        v = 1.0 - v;
    v = clamp(v + (Hash(floor(gl_FragCoord.xy / 1.5)) - 0.5) * 0.06, 0.0, 1.0);
    fragColor = vec4(screen * v, 1.0);
}
)";
} // namespace

void EngineGL33::ThermalNotWarm()
{
    if (!ThermalScene())
        return;
    FlushAndFreeAllQueues(_queueNo, true); // (what is queued keeps its own)
    // (black hot: drawn inverted, as ApplyThermal's inversion leaves it as it is)
    const float notWarm[4] = {0, 1, _thermal == 2 ? 1.0f : 0.0f, 0};
    memcpy(_psConstants.thermal, notWarm, sizeof(notWarm));
    UploadPSConstant(PSConstants::SlotThermal, _psConstants.thermal);
}

bool EngineGL33::MakeThermalProgram()
{
    if (_thermalProgram || _thermalUnavailable)
        return !_thermalUnavailable;
    _thermalProgram = Build(s_psThermalGLSL, "thermal");
    if (!_thermalProgram)
    {
        _thermalUnavailable = true;
        return false;
    }
    glGenVertexArrays(1, &_thermalVao);
    glGenTextures(1, &_thermalTex);
    glGenFramebuffers(1, &_thermalFbo);
    return true;
}

void EngineGL33::ApplyThermal()
{
    if (!_glContext || _thermalUnavailable || !_thermal)
        return;
    BeginScreenPass();
    int w, h;
    RenderTargetSize(w, h);
    if (!MakeThermalProgram())
        return;
    if (_thermalW != w || _thermalH != h)
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _thermalTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, _thermalFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _thermalTex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            LOG_ERROR(Graphics, "GL33: thermal target {}x{} incomplete; no FLIR picture", w, h);
            _thermalUnavailable = true;
            BindFrameRenderTarget();
            return;
        }
        _thermalW = w;
        _thermalH = h;
    }
    // the frame (resolved if multisampled) copied, then drawn back through the shader
    const GLuint frame = SSAAActive() ? _ssaaFbo : 0;
    GLuint source = frame;
    if (SSAAActive() && _msaaSamples > 1)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, _ssaaFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _ssaaResolveFbo);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        source = _ssaaResolveFbo;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _thermalFbo);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glBindFramebuffer(GL_FRAMEBUFFER, frame);
    glViewport(0, 0, w, h);
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(_thermalProgram);
    glUniform2f(glGetUniformLocation(_thermalProgram, "size"), static_cast<float>(w), static_cast<float>(h));
    glUniform1f(glGetUniformLocation(_thermalProgram, "blackHot"), _thermal == 2 ? 1.0f : 0.0f);
    const Color screen = GetThermalScreen();
    glUniform3f(glGetUniformLocation(_thermalProgram, "screen"), screen.R(), screen.G(), screen.B());
    glUniform1f(glGetUniformLocation(_thermalProgram, "seed"), static_cast<float>(GetFrameCounter() % 1000) * 0.618f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _thermalTex);
    glBindSampler(0, 0);
    glBindVertexArray(_thermalVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // what is drawn after it (the sight's overlay, the HUD) is not warm, nor
    // brightened by its gain
    SetThermalApplied(true);
    UpdateEyeAccommodation();
    const float off[4] = {0, 0, 0, 0};
    memcpy(_psConstants.thermal, off, sizeof(off));
    UploadPSConstant(PSConstants::SlotThermal, _psConstants.thermal);

    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

namespace
{
// A period cockpit TV: the picture turned over (the screen texture's rows run
// top down), a little soft across, its lines darker between, a little noise.
const char* s_psPipTvGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D image;
uniform vec2 texel;
uniform float lines;
uniform float depth;
uniform float seed;
uniform float mono;
uniform vec3 tint;
out vec4 fragColor;
float Hash(vec2 p)
{
    return fract(sin(dot(p, vec2(12.9898, 78.233)) + seed) * 43758.5453);
}
void main()
{
    vec2 uv = vec2(vUV.x, 1.0 - vUV.y);
    // (no lines at all: pages drawn for the screen, not a TV's picture)
    if (lines < 0.5)
    {
        fragColor = vec4(texture(image, uv).rgb, 1.0);
        return;
    }
    vec3 c = texture(image, uv).rgb * 0.5 + (texture(image, uv + vec2(texel.x, 0.0)).rgb +
             texture(image, uv - vec2(texel.x, 0.0)).rgb) * 0.25;
    // (the scanlines: dark between them, soft-edged, `lines` down the picture)
    float scan = 1.0 - depth * pow(abs(cos(uv.y * lines * 3.1415927)), 2.0);
    c = c * scan + (Hash(floor(gl_FragCoord.xy)) - 0.5) * 0.05;
    vec2 d = uv - 0.5;
    c *= 1.0 - dot(d, d) * 0.6;
    // (a black-and-white set: pipMono, the V-80's Shkval; a green one, the
    // AH-64A's: its tint)
    c = mix(c, vec3(dot(c, vec3(0.30, 0.59, 0.11))), mono);
    c *= tint;
    fragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
)";
// The screen's own texture as it is, round where its picture goes (a panel
// with its screen in it: the M1A2 commander's)
const char* s_psPipBackGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D image;
uniform vec2 size;
uniform float keepAlpha;
out vec4 fragColor;
void main()
{
    fragColor = textureLod(image, gl_FragCoord.xy / size, 0.0);
    fragColor.a = keepAlpha > 0.5 ? fragColor.a : 1.0;
}
)";
} // namespace

namespace
{
// A cockpit's map box: its face's own texture, and in its part `rect` the map
// under the glass, the moving map's two strips (clear tape, a hairline along
// its middle) crossing where the aircraft is.
const char* s_psMapScreenGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D image;
uniform sampler2D map;
uniform vec4 rect;
uniform vec2 pos;
uniform vec2 size;
uniform vec2 strip;
uniform float heading;   // radians from north
uniform float headingUp; // > 0.5: the moving map turned to the heading, the aircraft fixed low on it
uniform float blank;     // > 0.5: the screen off, dark
uniform vec4 marks[32];  // the blue force tracker's: map u, v, kind (0 inf 1 armour 2 air 3 arty), side (0 ours 1 enemy)
uniform int markCount;
out vec4 fragColor;
// a NATO symbol at the screen's point `q` from its middle (units of its half
// height): ours a light blue rectangle, the enemy a red diamond, black framed,
// its icon in black (infantry a cross, armour an oval, aircraft a bow tie,
// artillery a dot); vec4(colour, coverage)
vec4 natoSymbol(vec2 q, float px, float kind, float side)
{
    // (the target locked, the Longbow's Hellfire's: a yellow box round it, a cross in it;
    // side 2, the owner 11-22)
    if (side > 1.5)
    {
        float box = max(abs(q.x), abs(q.y)) / 1.8;
        if (box > 1.0 + px)
            return vec4(0.0);
        if (box > 0.86 || (min(abs(q.x), abs(q.y)) < 0.1 + px && max(abs(q.x), abs(q.y)) < 0.6))
            return vec4(1.0, 0.85, 0.1, 1.0);
        return vec4(0.0);
    }
    bool enemy = side > 0.5;
    float inside = enemy ? (abs(q.x) / 1.4 + abs(q.y) / 1.4) : max(abs(q.x) / 1.5, abs(q.y));
    float edge = enemy ? 0.14 : 0.12;
    if (inside > 1.0 + px)
        return vec4(0.0);
    vec3 fill = enemy ? vec3(1.0, 0.5, 0.5) : vec3(0.5, 0.78, 1.0);
    if (inside > 1.0 - edge)
        return vec4(vec3(0.0), 1.0);
    float w = 0.09 + px;
    bool icon = false;
    vec2 a = enemy ? q * 1.25 : q;
    if (kind < 0.5)
        icon = abs(abs(a.x) / 1.5 - abs(a.y)) < w && abs(a.y) < 0.88;
    else if (kind < 1.5)
        icon = abs(length(a / vec2(0.9, 0.45)) - 1.0) < w * 1.6;
    else if (kind < 2.5)
        icon = (abs(a.y) < 0.45 && abs(abs(a.y) - abs(a.x) * 0.55) < w && abs(a.x) < 0.85) || (abs(a.x) > 0.75 && abs(a.x) < 0.85 + w && abs(a.y) < 0.47);
    else
        icon = length(a) < 0.28;
    return vec4(icon ? vec3(0.0) : fill, 1.0);
}
vec3 withMarks(vec3 col, vec2 l, bool headingUp)
{
    for (int i = 0; i < markCount; i++)
    {
        vec2 at;
        if (headingUp)
        {
            vec2 d = marks[i].xy - pos;
            vec2 en = vec2(d.x, -d.y) / 0.32;
            float s = sin(heading), k = cos(heading);
            float right = en.x * k - en.y * s, ahead = en.x * s + en.y * k;
            at = vec2(right, -ahead) + vec2(0.5, 0.75);
        }
        else
            at = marks[i].xy;
        vec2 h = vec2(0.022, 0.022 * (rect.z - rect.x) / max(rect.w - rect.y, 1e-3));
        vec2 q = (l - at) / h;
        if (abs(q.x) > 2.0 || abs(q.y) > 2.0)
            continue;
        vec4 s = natoSymbol(q, 1.0 / (h.x * size.x * (rect.z - rect.x)), marks[i].z, marks[i].w);
        col = mix(col, s.rgb, s.a);
    }
    return col;
}
void main()
{
    vec2 uv = gl_FragCoord.xy / size;
    vec4 c = textureLod(image, uv, 0.0);
    vec2 l = (uv - rect.xy) / (rect.zw - rect.xy);
    if (blank > 0.5 && l.x >= 0.0 && l.y >= 0.0 && l.x <= 1.0 && l.y <= 1.0)
    {
        fragColor = vec4(0.015, 0.018, 0.018, c.a);
        return;
    }
    if (headingUp > 0.5 && l.x >= 0.0 && l.y >= 0.0 && l.x <= 1.0 && l.y <= 1.0)
    {
        // the screen's point from the aircraft (fixed a quarter up from the
        // bottom), turned to the ground: its right the heading's right, up ahead
        vec2 o = l - vec2(0.5, 0.75);
        float s = sin(heading), k = cos(heading);
        float ahead = -o.y, right = o.x;
        vec2 en = 0.32 * vec2(right * k + ahead * s, -right * s + ahead * k); // (east, north) in sheets
        vec2 m = pos + vec2(en.x, -en.y);
        vec3 col = (m.x < 0.0 || m.y < 0.0 || m.x > 1.0 || m.y > 1.0) ? vec3(0.05) : texture(map, m).rgb;
        col = withMarks(col, l, true);
        // the aircraft: a helicopter's mark, its fuselage and rotor bar
        vec2 px = 1.0 / ((rect.zw - rect.xy) * size);
        vec2 d = abs(o);
        // (thick enough to last on the small screen: the target is mipmapped)
        bool body = d.x < 6.0 * px.x && o.y > -0.05 && o.y < 0.035;
        bool rotor = d.y < 6.0 * px.y && d.x < 0.045;
        bool tail = abs(o.y - 0.035) < 6.0 * px.y && d.x < 0.016;
        if (body || rotor || tail)
            col = vec3(0.95, 0.95, 0.95);
        fragColor = vec4(col, c.a);
        return;
    }
    if (l.x >= 0.0 && l.y >= 0.0 && l.x <= 1.0 && l.y <= 1.0)
    {
        vec3 m = texture(map, l).rgb;
        vec2 d = abs(l - pos);
        vec2 px = 1.0 / ((rect.zw - rect.xy) * size);
        // (the tapes: a little grey, darker at their edges, a hairline along them)
        if (d.x < strip.x)
            m = mix(m, vec3(0.55, 0.6, 0.6), d.x > strip.x - 1.5 * px.x ? 0.55 : 0.22);
        if (d.y < strip.y)
            m = mix(m, vec3(0.55, 0.6, 0.6), d.y > strip.y - 1.5 * px.y ? 0.55 : 0.22);
        if (d.x < 0.8 * px.x || d.y < 0.8 * px.y)
            m *= 0.25;
        m = withMarks(m, l, false);
        c = vec4(m, c.a);
    }
    fragColor = c;
}
)";
constexpr int MapScreenSize = 1024;
} // namespace

void EngineGL33::SetMapScreenImage(int w, int h, const unsigned char* rgba)
{
    if (!_glContext || w <= 0 || h <= 0 || !rgba)
        return;
    if (!_mapImageTex)
        glGenTextures(1, &_mapImageTex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _mapImageTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenerateMipmap(GL_TEXTURE_2D);
    GL33Bind::Invalidate();
}

void EngineGL33::ComposeMapScreen(const Texture* screen, const float rect[4], float u, float v, float heading,
                                  bool headingUp, bool blank)
{
    _mapScreen = nullptr;
    if (rect)
    {
        for (int i = 0; i < 4; i++)
        {
            _mapRect[i] = rect[i];
        }
    }
    if (!screen || !_glContext || _mapUnavailable || !_mapImageTex)
        return;
    // (the same texture as the gunner's sight's picture, the OH-58's two screens
    // on one: the map drawn over that picture, not the bare texture)
    const unsigned int own = _pipScreen == screen && _pipTex ? _pipTex
                                                              : static_cast<const TextureGL33*>(screen)->GetHandle();
    if (!own)
        return;
    if (!_mapProgram)
    {
        _mapProgram = Build(s_psMapScreenGLSL, "mapScreen");
        if (!_mapProgram)
        {
            _mapUnavailable = true;
            return;
        }
        glUniform1i(glGetUniformLocation(_mapProgram, "map"), 1);
        if (!_pipVao)
            glGenVertexArrays(1, &_pipVao);
    }
    if (!_mapOutTex)
    {
        glGenTextures(1, &_mapOutTex);
        glGenFramebuffers(1, &_mapOutFbo);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _mapOutTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, MapScreenSize, MapScreenSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glBindFramebuffer(GL_FRAMEBUFFER, _mapOutFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _mapOutTex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            LOG_ERROR(Graphics, "GL33: map box target incomplete; no map");
            _mapUnavailable = true;
            BindFrameRenderTarget();
            return;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, _mapOutFbo);
    glViewport(0, 0, MapScreenSize, MapScreenSize);
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(_mapProgram);
    glUniform4f(glGetUniformLocation(_mapProgram, "rect"), rect[0], rect[1], rect[2], rect[3]);
    glUniform2f(glGetUniformLocation(_mapProgram, "pos"), u, v);
    glUniform2f(glGetUniformLocation(_mapProgram, "size"), static_cast<float>(MapScreenSize),
                static_cast<float>(MapScreenSize));
    // (the tapes about 4 mm wide on the 16 cm box)
    glUniform2f(glGetUniformLocation(_mapProgram, "strip"), 0.014f, 0.017f);
    glUniform1f(glGetUniformLocation(_mapProgram, "heading"), heading);
    glUniform1f(glGetUniformLocation(_mapProgram, "headingUp"), headingUp ? 1.0f : 0.0f);
    glUniform1f(glGetUniformLocation(_mapProgram, "blank"), blank ? 1.0f : 0.0f);
    {
        const int n = std::min(static_cast<int>(_mapMarks.size() / 4), 32);
        glUniform1i(glGetUniformLocation(_mapProgram, "markCount"), n);
        if (n > 0)
        {
            glUniform4fv(glGetUniformLocation(_mapProgram, "marks"), n, _mapMarks.data());
        }
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, _mapImageTex);
    glBindSampler(1, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, own);
    glBindSampler(0, 0);
    glBindVertexArray(_pipVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindTexture(GL_TEXTURE_2D, _mapOutTex);
    glGenerateMipmap(GL_TEXTURE_2D);
    _mapScreen = screen;

    BindFrameRenderTarget();
    int w, h;
    RenderTargetSize(w, h);
    glViewport(0, 0, w, h);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

// A cockpit screen's picture: the frame drawn so far (the gunner's sight,
// World::DrawPipScreen) shrunk into a texture the screen's faces are drawn
// with (SetTexture), then the frame cleared for the cockpit's view.
// The screen's picture dark (its power off): the texture the screen is drawn
// with cleared (made the first time by a capture)
void EngineGL33::KeepPip()
{
    if (!_glContext || _pipUnavailable || !_pipTex || !_pipFbo)
        return;
    if (_pipKeptTex && (_pipKeptW != _pipW || _pipKeptH != _pipH))
    {
        glDeleteTextures(1, &_pipKeptTex);
        glDeleteFramebuffers(1, &_pipKeptFbo);
        _pipKeptTex = _pipKeptFbo = 0;
    }
    if (!_pipKeptTex)
    {
        glGenTextures(1, &_pipKeptTex);
        glGenFramebuffers(1, &_pipKeptFbo);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _pipKeptTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, _pipW, _pipH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, _pipKeptFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _pipKeptTex, 0);
        _pipKeptW = _pipW;
        _pipKeptH = _pipH;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, _pipFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _pipKeptFbo);
    glBlitFramebuffer(0, 0, _pipW, _pipH, 0, 0, _pipW, _pipH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _pipKeptTex);
    glGenerateMipmap(GL_TEXTURE_2D);
    BindFrameRenderTarget();
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

void EngineGL33::BlankPip()
{
    if (!_glContext || _pipUnavailable)
        return;
    if (!_pipTex)
    {
        CapturePip();
        if (!_pipTex)
            return;
    }
    int w, h;
    RenderTargetSize(w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, _pipFbo);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.015f, 0.018f, 0.018f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    // (the screen's panel as it is, only the screen's own part dark: not the
    // whole object it is painted on, the M1A2's commander's station)
    DrawPipBack();
    glBindFramebuffer(GL_FRAMEBUFFER, _pipFbo);
    {
        const int dx0 = static_cast<int>(_pipRect[0] * _pipW), dx1 = static_cast<int>(_pipRect[2] * _pipW);
        const int dyTop = static_cast<int>(_pipRect[1] * _pipH), dyBottom = static_cast<int>(_pipRect[3] * _pipH);
        glEnable(GL_SCISSOR_TEST);
        glScissor(dx0, dyTop, std::max(dx1 - dx0, 1), std::max(dyBottom - dyTop, 1));
        glClearColor(0.015f, 0.018f, 0.018f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _pipTex);
    glGenerateMipmap(GL_TEXTURE_2D);
    BindFrameRenderTarget();
    glViewport(0, 0, w, h);
    GL33Bind::Invalidate();
}

void EngineGL33::PrepareScreenPrograms()
{
    if (!_glContext)
        return;
    int w, h;
    RenderTargetSize(w, h);
    if (w > 0 && h > 0)
        PrepareScopeTargets(w, h);
    MakeThermalProgram();
    if (!_pipUnavailable)
    {
        if (!_pipVao)
            glGenVertexArrays(1, &_pipVao);
        if (!_pipBackProgram)
            _pipBackProgram = Build(s_psPipBackGLSL, "pipBack");
        if (!_pipTvProgram)
            _pipTvProgram = Build(s_psPipTvGLSL, "pipTv");
    }
    BindFrameRenderTarget();
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

void EngineGL33::DrawPipBack()
{
    // (the screen's texture itself round it, its panel)
    if (const unsigned int own = _pipScreen ? static_cast<const TextureGL33*>(_pipScreen)->GetHandle() : 0)
    {
        if (!_pipBackProgram)
        {
            _pipBackProgram = Build(s_psPipBackGLSL, "pipBack");
            if (!_pipVao)
                glGenVertexArrays(1, &_pipVao);
        }
        if (_pipBackProgram)
        {
            glViewport(0, 0, _pipW, _pipH);
            Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
            glDisable(GL_BLEND);
            glDisable(GL_CULL_FACE);
            glUseProgram(_pipBackProgram);
            glUniform2f(glGetUniformLocation(_pipBackProgram, "size"), static_cast<float>(_pipW),
                        static_cast<float>(_pipH));
            glUniform1f(glGetUniformLocation(_pipBackProgram, "keepAlpha"), _pipKeepAlpha ? 1.0f : 0.0f);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, own);
            glBindSampler(0, 0);
            glBindVertexArray(_pipVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
    }
}

void EngineGL33::CapturePip()
{
    if (!_glContext || _pipUnavailable)
        return;
    BeginScreenPass();
    int w, h;
    RenderTargetSize(w, h);
    // (the texture as large as puts the asked pixels on the screen's part of it)
    const float ru = std::max(_pipRect[2] - _pipRect[0], 0.05f), rv = std::max(_pipRect[3] - _pipRect[1], 0.05f);
    const int pw = std::clamp(static_cast<int>(std::lround(_pipRes[0] / ru)), 64, 4096);
    const int ph = std::clamp(static_cast<int>(std::lround(_pipRes[1] / rv)), 64, 4096);
    if (_pipTex && (pw != _pipW || ph != _pipH))
    {
        glDeleteTextures(1, &_pipTex);
        glDeleteFramebuffers(1, &_pipFbo);
        _pipTex = _pipFbo = 0;
    }
    if (!_pipTex)
    {
        glGenTextures(1, &_pipTex);
        glGenFramebuffers(1, &_pipFbo);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _pipTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pw, ph, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, _pipFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _pipTex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            LOG_ERROR(Graphics, "GL33: cockpit screen target incomplete; no screen picture");
            _pipUnavailable = true;
            glDeleteTextures(1, &_pipTex);
            _pipTex = 0;
            BindFrameRenderTarget();
            return;
        }
        _pipW = pw;
        _pipH = ph;
    }
    GLuint source = SSAAActive() ? _ssaaFbo : 0;
    if (SSAAActive() && _msaaSamples > 1)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, _ssaaFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _ssaaResolveFbo);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        source = _ssaaResolveFbo;
    }
    // (the middle of the frame at the screen's 4:3; the texture's rows run top
    // down as a picture file's do: the blit turns it over)
    const int cw = std::min(w, h * 4 / 3), x0 = (w - cw) / 2;
    // (into its place on the screen's texture, the rest of it dark)
    glBindFramebuffer(GL_FRAMEBUFFER, _pipFbo);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.02f, 0.03f, 0.03f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    DrawPipBack();
    const int dx0 = static_cast<int>(_pipRect[0] * _pipW), dx1 = static_cast<int>(_pipRect[2] * _pipW);
    const int dyTop = static_cast<int>(_pipRect[1] * _pipH), dyBottom = static_cast<int>(_pipRect[3] * _pipH);
    // the picture shrunk to the screen's pixels, then drawn into its place as a
    // TV shows it (PipTv: its lines, a little softness and noise)
    const int rw = std::max(dx1 - dx0, 1), rh = std::max(dyBottom - dyTop, 1);
    if (!_pipTvProgram)
    {
        _pipTvProgram = Build(s_psPipTvGLSL, "pipTv");
        if (!_pipVao)
            glGenVertexArrays(1, &_pipVao);
    }
    if (!_pipRawTex || _pipRawW != rw || _pipRawH != rh)
    {
        if (_pipRawTex)
        {
            glDeleteTextures(1, &_pipRawTex);
            glDeleteFramebuffers(1, &_pipRawFbo);
        }
        glGenTextures(1, &_pipRawTex);
        glGenFramebuffers(1, &_pipRawFbo);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _pipRawTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, rw, rh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, _pipRawFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _pipRawTex, 0);
        _pipRawW = rw;
        _pipRawH = rh;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _pipRawFbo);
    // (pipMirror: left for right, as a stock model's screen face shows it)
    glBlitFramebuffer(x0, 0, x0 + cw, h, _pipMirror ? rw : 0, 0, _pipMirror ? 0 : rw, rh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    if (_pipTvProgram)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, _pipFbo);
        glViewport(dx0, dyTop, rw, rh);
        Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glUseProgram(_pipTvProgram);
        glUniform2f(glGetUniformLocation(_pipTvProgram, "texel"), 1.0f / rw, 1.0f / rh);
        glUniform1f(glGetUniformLocation(_pipTvProgram, "lines"), _pipScan[0]);
        glUniform1f(glGetUniformLocation(_pipTvProgram, "depth"), _pipScan[1]);
        glUniform1f(glGetUniformLocation(_pipTvProgram, "mono"), _pipMono ? 1.0f : 0.0f);
        glUniform3f(glGetUniformLocation(_pipTvProgram, "tint"), _pipTint[0], _pipTint[1], _pipTint[2]);
        glUniform1f(glGetUniformLocation(_pipTvProgram, "seed"), static_cast<float>(GetFrameCounter() % 1000) * 0.618f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _pipRawTex);
        glBindSampler(0, 0);
        glBindVertexArray(_pipVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    else
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, _pipRawFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _pipFbo);
        glBlitFramebuffer(0, 0, rw, rh, dx0, dyBottom, dx1, dyTop, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
    // (the picture opaque: the frame's alpha is not, and the screen's face is
    // alpha-tested; round it the texture's own, its holes kept)
    glBindFramebuffer(GL_FRAMEBUFFER, _pipFbo);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glEnable(GL_SCISSOR_TEST);
    glScissor(dx0, dyTop, std::max(dx1 - dx0, 1), std::max(dyBottom - dyTop, 1));
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // (models are drawn with mipmapped sampling: the picture's levels made)
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _pipTex);
    glGenerateMipmap(GL_TEXTURE_2D);

    BindFrameRenderTarget();
    glViewport(0, 0, w, h);
    Poseidon::render::clear::WithMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}
