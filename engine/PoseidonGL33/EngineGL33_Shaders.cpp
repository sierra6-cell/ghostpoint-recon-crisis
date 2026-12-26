#include <Poseidon/Core/Application.hpp>
#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/Graphics/Core/MatrixConversion.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>
#include <Poseidon/Foundation/Common/GamePaths.hpp>

#include <SDL3/SDL.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <vector>

// Screen-space vertex shader (pre-transformed TLVertex).
// Attribute layout matches VAO: pos(vec3)@0, rhw(float)@1, color@2, specular@3, uv0@4, uv1@5
static const char s_vsScreenGLSL[] = R"(#version 330 core
// Shared VS UBO; vsScreen reads vpScale at slot 21 (offset 336 bytes).
// The 21-slot prefix is laid out so the byte offsets match what
// vsTransform reads; vsScreen ignores those fields, but std140
// requires the layout to match the shared binding's contents.
layout(std140) uniform VSConstants {
    mat4 _pad_proj;     // slots 0..3 — VSTransform's projection
    mat4 _pad_view;     // slots 4..7
    mat4 _pad_world;    // slots 8..11
    vec4 _pad_sunDir;   // slot 12
    vec4 _pad_ambient;  // 13
    vec4 _pad_diffuse;  // 14
    vec4 _pad_emissive; // 15
    vec4 _pad_fog;      // 16
    vec4 _pad_camPos;   // 17
    vec4 _pad_spec;     // 18
    vec4 _pad_specEn;   // 19
    vec4 _pad_sunEn;    // 20
    vec4 vpScale;       // 21 — {2/width, 2/height, 0, 0}
};

layout(location = 0) in vec3 aPos;
layout(location = 1) in float aRhw;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec4 aSpecular;
layout(location = 4) in vec2 aUV0;
layout(location = 5) in vec2 aUV1;

out vec4 vColor;
out vec4 vSpecColor;
out vec2 vUV0;
out vec2 vUV1;
out float vFogTC;
out vec3 vWorldRel;
out vec3 vNormalW;  // (the snow: none on screen draws)
out vec3 vWorldAbs;
out vec4 vSnowRest;
out vec4 vSnowBody;
out float vNextFrame; // (a flipbook's puff: how far its frame is into the next, at vUV1: EngineGL33::DrawSprite)

void main() {
    float w = 1.0 / aRhw;
    gl_Position.x = (aPos.x * vpScale.x - 1.0) * w;
    gl_Position.y = (1.0 - aPos.y * vpScale.y) * w;
    gl_Position.z = aPos.z * w;
    gl_Position.w = w;
    vColor = aColor;
    bool frames = abs(aSpecular.r * 255.0 - 1.0) < 0.5 && abs(aSpecular.g * 255.0 - 254.0) < 0.5;
    vNextFrame = frames ? aSpecular.b : 0.0;
    vSpecColor = vec4(frames ? vec3(0.0) : aSpecular.rgb, 0.0); // (its alpha the fog's, vFogTC: never FLIR heat, which turned black overlays white)
    vUV0 = aUV0;
    vUV1 = aUV1;
    vFogTC = aSpecular.a;
    vWorldRel = vec3(0.0); // screen draws are never shadow-mapped
    vNormalW = vec3(0.0);
    vWorldAbs = vec3(0.0);
    vSnowRest = vec4(0.0);
    vSnowBody = vec4(0.0);
}
)";

// 3D mesh vertex shader with lighting, fog, and texture generation.
// Separate Proj/View/World transform.
static const char s_vsTransformGLSL[] = R"(#version 330 core
layout(std140) uniform VSConstants {
    mat4 proj;          // c0-c3
    mat4 view;          // c4-c7
    mat4 world;         // c8-c11
    vec4 sunDir;        // c12
    vec4 ambient;       // c13
    vec4 diffuse;       // c14
    vec4 emissive;      // c15
    vec4 fogParam;      // c16: {start, invRange, enabled, 0}
    vec4 camPos;        // c17
    vec4 specular;      // c18: rgb + power(w)
    vec4 specEn;        // c19: {enabled, 0, 0, 0}
    vec4 sunEn;         // c20: {enabled, 0, 0, 0}
    vec4 vpScale;       // c21: {2/width, 2/height, 0, 0} — VSScreen only, declared here for layout parity
    vec4 sway;          // c22: vegetation: {model foot y, 1/height, top's sway (m, 0: none), Hz}
    vec4 cloth;         // c23: tents, nets, covers: {how hard the air works it, how quick, time, phase}
    mat4 texMat0;       // c24-c27
    mat4 texMat1;       // c28-c31
    vec4 texCtrl;       // c32: {genTex0, genTex1, 0, 0}
    vec4 lightCount;        // c33: x = active local light count
    vec4 lightPos[8];       // c34-c41: xyz world pos, w = startAtten
    vec4 lightDiffuse[8];   // c42-c49: diffuse * nightEffect
    vec4 lightAmbient[8];   // c50-c57: ambient * nightEffect
    vec4 localLightDir[8];  // c58-c65: xyz beam dir (world), w = isSpot
    mat4 lightVP;           // c66-c69: shadow-map light view-projection (sampled per fragment)
    vec4 swayScene;         // c70: {wind x, wind z (m/s), time (s), 0}
    vec4 swayCamera;        // c71: the camera (world), the draws' positions being relative to it
    vec4 blastPos[4];       // c72-c75: the last blasts, camera-relative xyz, w = reach (m)
    vec4 blastThrow;        // c76: how far each throws a top just now (m; its spring-back signed)
    vec4 hotA[3];           // c77-c79: hot spots (FLIR): a (camera-relative), radius
    vec4 hotB[3];           // c80-c82: b (camera-relative), warmth (0: none)
};

// Per-instance world matrices (perf effort 08). Plain glDrawElements has
// gl_InstanceID == 0, so slot 0 carries the classic single world matrix
// and non-instanced draws are unchanged.
layout(std140) uniform WorldInstances {
    mat4 worldArr[256];
};

layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
// (men and vehicles: the snow's data from the model as made, ShapeLOD
// ComputeSnowRest and SnowBody.cpp; unbound: (0, 0, 0, 1))
layout(location = 3) in vec4 aSnowRest;
layout(location = 4) in vec4 aSnowBody;
// (cloth: the way each point may go and how far, metres; unbound: 0: ClothMesh)
layout(location = 5) in vec4 aCloth;

out vec4 vColor;
out vec4 vSpecColor;
out vec2 vUV0;
out vec2 vUV1;
out float vFogTC;
out vec3 vWorldRel;
out vec3 vNormalW;  // the snow (Season.hpp): which way it faces, where it is in the world
out vec3 vWorldAbs;
out vec4 vSnowRest;
out vec4 vSnowBody;
out float vNextFrame; // (screen draws only)

void main() {
    vec3 madePos = pos, madeNormal = normal;
    float mayGo = cloth.x > 0.0 ? length(aCloth.xyz) : 0.0;
    if (mayGo > 0.0) {
        // ripples running aft over it, broad and slow in a breeze, short and
        // quick in a gale or a rotor's wash; mostly blown out, now and then in
        const vec3 k1 = vec3(2.1, 0.5, 4.2), k2 = vec3(-3.4, 0.7, 5.6), k3 = vec3(3.0, 0.8, 6.0), k4 = vec3(-5.2, 1.0, 4.0);
        // (a gun's cover: short ripples, and only off it, never into it)
        bool cover = aCloth.w > 0.5;
        float fine = cover ? 6.0 : 1.0;
        vec3 at = pos * fine;
        float t = 6.2831853 * cloth.z;
        float a1 = dot(at, k1) + cloth.w + t * 1.1, a2 = dot(at, k2) + cloth.w * 1.7 + t * 1.7;
        float a3 = dot(at, k3) + cloth.w + t * 4.3, a4 = dot(at, k4) + cloth.w * 1.7 + t * 6.1;
        float wave = mix(0.6 * sin(a1) + 0.4 * sin(a2), 0.6 * sin(a3) + 0.4 * sin(a4), cloth.y);
        vec3 slope = mix(0.6 * cos(a1) * k1 + 0.4 * cos(a2) * k2, 0.6 * cos(a3) * k3 + 0.4 * cos(a4) * k4, cloth.y);
        madePos += aCloth.xyz * cloth.x * (cover ? 0.5 + 0.5 * wave : 0.35 + 0.65 * wave);
        // (the light on it, on either of its sides)
        slope *= 0.65 * fine * cloth.x * mayGo * (dot(normal, aCloth.xyz) < 0.0 ? -1.0 : 1.0);
        slope -= normal * dot(slope, normal);
        madeNormal = normalize(normal - slope);
    }
    vec4 worldPos    = worldArr[gl_InstanceID] * vec4(madePos, 1.0);
    vec3 worldNormal = normalize(mat3(worldArr[gl_InstanceID]) * madeNormal);
    // vegetation: bent over with the wind and back, its top the most (the
    // bend the square of the height up it), each tree out of step with the
    // next (its place), a flutter across; thrown back by the last blasts
    if (sway.z > 0.0) {
        float up = clamp((pos.y - sway.x) * sway.y, 0.0, 1.0);
        float bend = up * up;
        vec2 at = worldPos.xz + swayCamera.xz;
        float phase = dot(at, vec2(0.13, 0.09));
        float windSpeed = length(swayScene.xy);
        vec2 dir = windSpeed > 0.05 ? swayScene.xy / windSpeed : vec2(0.8, 0.6);
        float t = swayScene.z;
        float w = 6.2831853 * sway.w;
        float gust = 0.65 + 0.35 * sin(t * 0.31 + phase * 0.4);
        float lean = 0.5 + 0.5 * (0.7 * sin(t * w + phase) + 0.3 * sin(t * w * 2.3 + phase * 1.7));
        vec2 offset = dir * (sway.z * bend * lean * gust) +
                      vec2(-dir.y, dir.x) * (0.25 * sway.z * bend * sin(t * w * 1.7 + phase * 2.1));
        float height = 1.0 / max(sway.y, 0.05);
        for (int i = 0; i < 4; i++) {
            if (blastThrow[i] == 0.0) continue;
            vec2 away = worldPos.xz - blastPos[i].xz;
            float d = length(away);
            float reach = blastPos[i].w;
            float near = 1.0 / (1.0 + (d * d) / (reach * reach));
            offset += (away / max(d, 0.5)) * (blastThrow[i] * near * bend * min(height, 8.0) / 8.0);
        }
        worldPos.xz += offset;
    }
    vec4 viewPos     = view * worldPos;
    gl_Position      = proj * viewPos;
    vWorldRel        = worldPos.xyz; // camera-relative world pos for cascade shadow lookup
    vNormalW         = worldNormal;
    vWorldAbs        = worldPos.xyz + swayCamera.xyz;
    vSnowRest        = aSnowRest;
    vSnowBody        = aSnowBody;

    float NdotL = max(0.0, dot(worldNormal, -sunDir.xyz));
    vec4 litColor;
    litColor.rgb = emissive.rgb + ambient.rgb * sunEn.x + diffuse.rgb * NdotL * sunEn.x;
    litColor.a   = emissive.a   + ambient.a   * sunEn.x + diffuse.a   * NdotL * sunEn.x;

    // Local lights (street lamps, vehicle headlights) — per-vertex contribution
    // mirroring the legacy LightPoint::Apply / LightReflector::Apply.  toLight =
    // lightPos - vertex (world space); diffuse uses the outward-normal convention
    // of the sun term above.  Quadratic falloff past startAtten, cut off at 100x.
    // Spotlights (localLightDir.w > 0.5) additionally gate by a cone factor: full
    // inside cos 8deg, zero outside cos 12deg, linear in cos^2 between.
    const float MIN_INSIDE2 = 0.95677279; // (cos 12deg)^2
    const float MAX_INSIDE2 = 0.98063081; // (cos 8deg)^2
    int nLights = int(lightCount.x);
    for (int i = 0; i < nLights; i++)
    {
        vec3 toLight = lightPos[i].xyz - worldPos.xyz;
        float size2 = dot(toLight, toLight);
        float startAtten2 = lightPos[i].w * lightPos[i].w;
        float endAtten2 = startAtten2 * 100.0;
        if (size2 >= endAtten2)
            continue;

        float cone = 1.0;
        bool ownCone = localLightDir[i].w > 0.5 && localLightDir[i].w < 1.5;
        if (localLightDir[i].w > 0.5)
        {
            // inside = (vertex - light) . beamDir; cos^2(angleFromAxis) = inside^2/size2
            float inside = -dot(toLight, localLightDir[i].xyz);
            if (inside <= 0.0)
                continue;
            float cos2 = (inside * inside) / size2;
            // (a light's own cone: w its outer cos^2 (over 1: none, the stock
            // one), the diffuse's w its inner, fading softly between; the owner 12-09)
            bool own = localLightDir[i].w < 1.5;
            float outer2 = own ? localLightDir[i].w : MIN_INSIDE2;
            float inner2 = own ? lightDiffuse[i].w : MAX_INSIDE2;
            if (cos2 < outer2)
                continue;
            cone = clamp((cos2 - outer2) / (inner2 - outer2), 0.0, 1.0);
            if (own)
                cone = cone * cone * (3.0 - 2.0 * cone);
        }

        float atten = (size2 >= startAtten2) ? (startAtten2 / size2) : 1.0;
        // (a light of its own cone a short one: gone by 2.5 times its
        // full-strength distance, fading from 1.5 times it; the goggles'
        // illuminator, the owner 12-09)
        if (ownCone)
            atten *= 1.0 - smoothstep(2.25 * startAtten2, 6.25 * startAtten2, size2);
        float cosFi = dot(toLight, worldNormal);
        vec3 contrib;
        if (cosFi > 0.0)
        {
            cosFi *= inversesqrt(size2);
            contrib = (lightDiffuse[i].rgb * cosFi + lightAmbient[i].rgb) * (atten * cone);
        }
        else
        {
            contrib = lightAmbient[i].rgb * atten;
        }
        litColor.rgb += contrib;
    }

    vColor = clamp(litColor, 0.0, 1.0);

    vec3 spec = vec3(0.0);
    if (specEn.x > 0.5 && sunEn.x > 0.0) {
        vec3 viewDir = normalize(camPos.xyz - worldPos.xyz);
        vec3 halfVec = normalize(-sunDir.xyz + viewDir);
        float NdotH = max(0.0, dot(worldNormal, halfVec));
        float specPow = max(1.0, specular.w);
        spec = specular.rgb * pow(NdotH, specPow) * sunEn.x;
    }
    // (its alpha: how much warmer the hot spots near it make it, FLIR)
    float hotter = 0.0;
    for (int i = 0; i < 3; i++) {
        if (hotB[i].w == 0.0) continue;
        vec3 a = hotA[i].xyz, ab = hotB[i].xyz - a;
        float along = clamp(dot(worldPos.xyz - a, ab) / max(dot(ab, ab), 1e-4), 0.0, 1.0);
        float d = length(worldPos.xyz - (a + ab * along));
        hotter += hotB[i].w * (1.0 - smoothstep(hotA[i].w * 0.35, hotA[i].w, d));
    }
    vSpecColor = vec4(clamp(spec, 0.0, 1.0), hotter);

    float dist = length(worldPos.xyz - camPos.xyz);
    float fogFactor = clamp(1.0 - (dist - fogParam.x) * fogParam.y, 0.0, 1.0);
    vFogTC = (fogParam.z > 0.5) ? fogFactor : 1.0;
    vNextFrame = 0.0;

    vUV0 = (texCtrl.x > 0.5) ? (texMat0 * vec4(uv, 0, 1)).xy : uv;
    vUV1 = (texCtrl.y > 0.5) ? (texMat1 * vec4(uv, 0, 1)).xy : uv;
}
)";

// PSNormal — diffuse * texture + specular + fog + night vision
static const char s_psNormalGLSL[] = R"(#version 330 core
layout(std140) uniform PSConstants {
    vec4 fogColor;    // c0
    vec4 alphaRef;    // c1: {ref, enabled, alphaToCoverage, flatDebug}
    vec4 shadowCtl;   // c2: {enable, bias, darkness, texelSize}
    vec4 constColor; // c3: per-object IsColored tint (white = no-op)
    vec4 _pad4;
    vec4 _pad5;
    vec4 _pad6;
    vec4 rgbEyeCoef;  // c7
    mat4 cascadeVP[4]; // c8-c23: per-cascade light view-projection
    vec4 cascadeSplits;// c24: per-tier select distance (omni: radius; frustum: far eye-depth)
    vec4 cascadeCtl;   // c25: {count, fadeRange, biasBase, omniCount}
    vec4 camFwd;       // c26: camera forward (eye-depth = dot(vWorldRel, camFwd))
    vec4 thermal;      // c27: FLIR {heat, on, 0, 0}
    vec4 screenRectA;  // c28: a cockpit screen's part of the texture bound (u0 v0 u1 v1)
    vec4 screenRectB;  // c29: its second screen's
    vec4 screenLit;    // c30: {on, brightness}: those parts lit from within, as by day
    vec4 seasonScene;  // c31: the seasons: {leaves turned, leaves gone, spring green, grass browned}
    vec4 seasonObj;    // c32: what is drawn: {kind of tree, its own number, how its green browns, needles}
    vec4 seasonSnow;   // c33: the snow: {lying 0..1, melting now, the spring thaw, on}
    vec4 snowObj;      // c34: what is drawn: {takes snow, its bottom (world y), its top, 0 ground 1 plant 2 object, 3 man, 4 vehicle}
    vec4 snowDirt;     // c35: a man's {snow lying, kneeling, mud lying, kneeling}; a vehicle's {mud, 0, 0, 0}
    vec4 seasonSnow2;  // c36: men and vehicles late in the winter: {tops' snow gone, slush, mud, a snowstorm at the start}
    vec4 snowMove;     // c37: a man's or vehicle's snow: {at the mission's start, settled since}
    vec4 objFade;      // c38: objects near as far as they are drawn: {gone from here, to here (0: none)}
};

uniform sampler2D tex0;

in vec4 vColor;
in vec4 vSpecColor;
in vec2 vUV0;
in vec2 vUV1;
in float vFogTC;

uniform sampler2DArray shadowMap; // unit 2 — cascade depth-map array (unused unless shadowCtl.x>0.5)
in vec3 vWorldRel;
in vec3 vNormalW;
in vec3 vWorldAbs;
in vec4 vSnowRest; // (men and vehicles: the model's own snow data, attribute 3)
in vec4 vSnowBody; // (attribute 4)
in float vNextFrame; // (a flipbook puff: how far into the frame at vUV1)

out vec4 fragColor;

// Seasons' colours (Season.hpp): the date's (seasonScene) and what is drawn
// (seasonObj). A colour of the same brightness as c, of the hue of t
vec3 GpRetint(vec3 c, vec3 t) {
    const vec3 W = vec3(0.30, 0.59, 0.11);
    return t * (dot(c, W) / max(dot(t, W), 0.02));
}
float GpSeasonHash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
// how green a texel is (leaves and grass against twigs, bark and soil)
float GpGreenness(vec3 c) { return smoothstep(0.012, 0.07, c.g - 0.5 * (c.r + c.b)); }
// Leaves through the year: fresh in spring, turning in the fall by the kind of
// tree (each tree at its own pace, each leaf in turn), then brown and dead as
// they would fall (not a conifer's needles)
// (set when this texel's leaf has fallen: the caller discards it; bare
// trees and bushes in winter, as in the graphics build; the owner 12-09)
bool gpLeafGone = false;
vec3 GpSeasonFoliage(vec3 c, vec2 uv) {
    int kind = int(floor(seasonObj.x + 0.01));
    if (thermal.y > 0.5 || kind <= 1 || seasonObj.w > 0.5) return c;
    float own = seasonObj.y;
    // (the flowering cherry (7): its picture pink all over; its leaves green
    // but in its blossom (seasonObj.x's fraction), mid April to early May)
    if (kind == 7) {
        float blossom = clamp((seasonObj.x - 7.0) / 0.45, 0.0, 1.0);
        float pink = smoothstep(0.015, 0.08, 0.5 * (c.r + c.b) - c.g);
        if (pink > 0.0) c = mix(c, GpRetint(c, vec3(0.30, 0.56, 0.17)), pink * (1.0 - blossom));
    }
    float leafy = GpGreenness(c);
    if (leafy <= 0.0) return c;
    vec2 cell = floor(uv * 48.0); // (each leaf a cell of the texture, its own number)
    float w = GpSeasonHash(cell + 5.1);
    vec3 brown = vec3(0.45, 0.30, 0.14);
    float a = clamp(seasonScene.x * 1.35 - own * 0.35, 0.0, 1.0);
    if (a > 0.0) {
        vec3 yellow = vec3(0.80, 0.66, 0.16), golden = vec3(0.86, 0.55, 0.12), orange = vec3(0.84, 0.38, 0.08);
        vec3 red = vec3(0.64, 0.15, 0.07), russet = vec3(0.56, 0.33, 0.12);
        vec3 t;
        if (kind == 2 || kind == 8) t = mix(yellow, golden, w);
        else if (kind == 3) t = mix(brown, russet, w);
        else if (kind == 4) t = mix(orange, red, w * 0.7);
        else if (kind == 6) t = mix(red, brown, w);
        else t = own < 0.4 ? mix(yellow, golden, w) : own < 0.75 ? mix(orange, brown, w) : mix(red, orange, w);
        // (some leaves turn before the rest; the last ones on the tree are brown)
        float aLeaf = clamp(a * 1.4 - (1.0 - w) * 0.4, 0.0, 1.0);
        t = mix(t, brown, seasonScene.y * 0.6);
        c = mix(c, GpRetint(c, t) * 1.08, aLeaf * leafy);
    }
    // the leaves falling, the trees bare at their own pace, leaf by leaf (twigs
    // and branches stay); the last ones dead and a dull brown
    float dead = clamp(seasonScene.y * 1.2 - 0.1 + (own - 0.5) * 0.3, 0.0, 1.0);
    float v = GpSeasonHash(cell + 0.37);
    if (kind == 8) {
        // (a tall, narrow crown (poplars, firs the names miss): it keeps its
        // crown, a dark dull green-brown; with snow lying the whole crown alike
        // snow-dusted, its lighter texels (the clumps' tops) the most, by the
        // texture itself, not by leaf cells or cards (those came out patchy,
        // card by card; the owner 12-10). Without snow up to a third of its fine
        // texels thin out.)
        float snowy = seasonSnow.w > 0.5 ? smoothstep(0.03, 0.35, seasonSnow.x) * (1.0 - 0.7 * seasonSnow.y) : 0.0;
        float lumC = dot(c, vec3(0.30, 0.59, 0.11));
        float fineV = GpSeasonHash(floor(uv * 256.0) + 0.37);
        if (snowy < 0.05 && leafy > 0.35 && fineV < dead * 0.33) gpLeafGone = true;
        float dull = clamp(dead * 1.5, 0.0, 1.0);
        if (dull > 0.0) c = mix(c, GpRetint(c, vec3(0.24, 0.25, 0.16)) * 0.85, dull);
        if (snowy > 0.0) {
            vec3 sn = vec3(0.88, 0.90, 0.95) * (0.86 + 0.14 * fineV);
            float s = snowy * (0.42 + 0.4 * smoothstep(0.12, 0.5, lumC));
            c = mix(c, sn, clamp(s, 0.0, 0.85));
        }
    } else {
        if (leafy > 0.35 && v < dead * 1.02) gpLeafGone = true;
        if (dead > 0.0) c = mix(c, GpRetint(c, brown) * 0.85, leafy * clamp((dead * 1.02 - v) * 4.0 + dead * 0.5, 0.0, 1.0));
    }
    // spring: fresh, light green
    if (seasonScene.z > 0.0)
        c = mix(c, GpRetint(c, vec3(0.42, 0.78, 0.22)) * 1.1, seasonScene.z * leafy * 0.6);
    return c;
}
// grass and green ground through the year: browning in the fall, fresh in spring
vec3 GpSeasonGrass(vec3 c) {
    float k = seasonObj.z;
    if (thermal.y > 0.5 || k <= 0.0) return c;
    float g = GpGreenness(c);
    if (g <= 0.0) return c;
    c = mix(c, GpRetint(c, vec3(0.64, 0.56, 0.32)), seasonScene.w * k * g);
    if (seasonScene.z > 0.0) c = mix(c, GpRetint(c, vec3(0.42, 0.74, 0.24)), seasonScene.z * 0.78 * k * g);
    return c;
}
vec3 GpSeason(vec3 c, vec2 uv) { return seasonObj.x > 0.5 ? GpSeasonFoliage(c, uv) : GpSeasonGrass(c); }

// Snow lying (Season.hpp), ported from the graphics build on the campaign's
// renderer (the owner 12-08): on what faces up, the deeper the snow the steeper the
// slope it holds on (thin only on the flat, deep to about 60 degrees); patchy
// while thin, the texture's dark hollows first; clumps on a tree's and bush's
// tops; a building's roof, not its floors inside (no cover map here: on a
// tall object only its upper part); melting greyer and broken, the spring
// thaw taking the thin snow first, the drifts last. Not on men, vehicles,
// glass, the screen or through the FLIR.
float GpSnowNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = GpSeasonHash(i), b = GpSeasonHash(i + vec2(1.0, 0.0));
    float c = GpSeasonHash(i + vec2(0.0, 1.0)), d = GpSeasonHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
// Snow on men and vehicles (seasons port step 3, from the graphics build, the owner
// 12-09): by the model's own data (vSnowRest: 1 + his back or 5 his head,
// how much it faces up on the model as made, height above its bottom (10+
// what a man holds), inside; vSnowBody: his knees, elbows, hips, 4 + arm, or
// a wheel's offset from its middle with w 5), so it stays on the same parts
// however he is posed or the vehicle tilts. The snow it had at the mission's
// start (snowMove.x), more on its top while it stood still in falling snow
// (snowMove.y); its lowest part caked (boots, wheels, tracks), going to slush
// and mud late in the winter (seasonSnow2); his face and what he holds clean
// unless the mission began in a snowstorm.
float gpSnowLow = 0.0;
float GpSnowMoving(vec2 uv, float lum, vec3 n) {
    bool man = snowObj.w < 3.5;
    float S = snowMove.x;
    float accum = snowMove.y;
    float Slow = max(S, 0.45 * seasonSnow2.z);
    float snowK = man ? mix(0.45, 1.0, clamp(S + accum, 0.0, 1.0)) : 1.0;
    if (max(S, Slow) + accum <= 0.002) return 0.0;
    bool rest = vSnowRest.x > 0.5;
    float inside = rest ? clamp(vSnowRest.w, 0.0, 1.0) : 0.0;
    if (inside > 0.99) return 0.0;
    vec2 q = uv * 9.0;
    float nz = GpSnowNoise(q * 0.35) * 0.6 + GpSnowNoise(q * 2.7 + 3.0) * 0.4;
    float up = n.y;
    float restUp = vSnowRest.y;
    float Sup = min(1.0, S + accum);
    float thr = mix(0.80, 0.42, Sup);
    float slope = smoothstep(thr - 0.05, thr + 0.07, up + (nz - 0.5) * 0.14);
    if (rest) {
        float St = S * (1.0 - seasonSnow2.x);
        float thrS = man ? mix(0.62, 0.22, St) : mix(0.80, 0.42, St);
        float soft = man ? 0.22 : 0.06;
        float upR = restUp;
        float armR = 0.0;
        if (man) {
            float flag = vSnowRest.x;
            bool held = vSnowRest.z > 9.5;
            float headK = smoothstep(2.1, 4.9, flag);
            if (held) headK = 1.0;
            if (headK > 0.0) {
                snowK *= 1.0 - headK * (seasonSnow2.w < 0.5 ? 1.0 : 0.7);
                if (snowK <= 0.0) return 0.0;
            }
            upR = max(upR, clamp(min(flag, 2.0) - 1.0, 0.0, 1.0) * 0.6 * (1.0 - headK));
            armR = vSnowBody.w > 3.5 ? clamp(vSnowBody.w - 4.0, 0.0, 1.0) : 0.0;
        }
        slope = St > 0.002 ? smoothstep(thrS - soft, thrS + soft, upR + (nz - 0.5) * (man ? 0.3 : 0.14)) : 0.0;
        if (man) {
            slope *= mix(0.45, 1.0, smoothstep(0.35, 0.9, upR)) * mix(0.7, 1.0, nz);
            slope = mix(slope, smoothstep(thrS, thrS + 0.3, up + (nz - 0.5) * 0.3) * 0.35, armR);
        }
        if (accum > 0.0) {
            float SA = min(1.0, St + accum * 1.5);
            float thrA = man ? mix(0.62, 0.22, SA) : mix(0.80, 0.42, SA);
            slope = max(slope, smoothstep(thrA - soft, thrA + soft, mix(upR, up * 0.35, armR) + (nz - 0.5) * 0.14) * smoothstep(0.0, 0.15, accum));
        }
    }
    // its lowest part caked whichever way it faces (boots; wheels, tracks, skirts)
    {
        float rubber = 1.0 - smoothstep(0.12, 0.35, lum);
        float wheelR = rest && !man && vSnowBody.w > 4.5 ? min(length(vSnowBody.xy), 1.0) : -1.0;
        if (wheelR >= 0.0) rubber = smoothstep(0.62, 0.92, wheelR + (nz - 0.5) * 0.14);
        float top = man ? 0.06 + 0.12 * min(1.0, Slow + accum) : mix(0.28, 1.15, rubber);
        float above = rest ? vSnowRest.z : vWorldAbs.y - snowObj.y;
        float low = wheelR >= 0.0 ? mix(0.45, 1.0, rubber) : 1.0 - smoothstep(top, top + (man ? 0.15 : 0.35), above);
        float fine = GpSnowNoise(uv * 41.0 + 5.0);
        float caked = man ? low * smoothstep(0.3, 0.65, nz * 0.6 + fine * 0.4 + Slow * 0.25) * mix(0.75, 1.0, Slow) / max(snowK, 0.45)
                          : low * smoothstep(0.5, 0.8, nz * 0.6 + fine * 0.4 + Slow * 0.15 + rubber * 0.3) * mix(wheelR >= 0.0 ? 0.35 : 0.2, 0.8, rubber);
        gpSnowLow = caked * low / max(caked * low + slope * (1.0 - low), 1e-4);
        slope = mix(slope, caked, low);
    }
    float depth = smoothstep(0.0, 0.3, max(Sup, Slow) * 1.25 + (nz - 0.5) * 0.5 - (lum - 0.4) * 0.25);
    return clamp(slope * depth * snowK * (1.0 - inside), 0.0, 1.0);
}
// mud: dark wet earth, the texture's grain a little through it
vec3 GpMudColour(vec3 tex, vec2 uv) {
    float g = GpSnowNoise(uv * 31.0 + 7.0);
    return vec3(0.25, 0.20, 0.14) * (0.75 + 0.35 * g) * (0.9 + 0.2 * dot(tex, vec3(0.30, 0.59, 0.11)));
}
// a man's dirt from lying and kneeling, a military vehicle's mud low down
// (snowDirt): {snow, mud, wet} 0..1
vec3 GpBodyDirt(vec2 uv, float lum) {
    if (seasonSnow.w < 0.5 || thermal.y > 0.5 || snowObj.x < 0.5 || snowObj.w < 2.5 || vSnowRest.x < 0.5) return vec3(0.0);
    if (dot(vWorldRel, vWorldRel) <= 0.0) return vec3(0.0);
    if (vSnowRest.w > 0.99) return vec3(0.0); // (a vehicle's insides)
    float nz = GpSnowNoise(uv * 3.2) * 0.6 + GpSnowNoise(uv * 23.0 + 3.0) * 0.4;
    if (snowObj.w < 3.5) {
        if (vSnowBody.w < 1.5) return vec3(0.0);
        float hip = vSnowBody.w < 3.5 ? clamp(vSnowBody.w - 2.0, 0.0, 1.0) : 0.0;
        float lyingR = max(max(vSnowBody.x, vSnowBody.y), max(vSnowBody.z * 0.9, hip * 0.5));
        float kneelR = max(vSnowBody.y, vSnowBody.x * 0.2);
        float r = max(lyingR, kneelR);
        if (r < 0.02) return vec3(0.0);
        float v = r * 0.65 + nz * 0.45;
        vec2 amt = vec2(max(snowDirt.x * lyingR, snowDirt.y * kneelR) / max(r, 0.02),
                        max(snowDirt.z * lyingR, snowDirt.w * kneelR) / max(r, 0.02));
        vec2 cov = vec2(smoothstep(1.05 - amt.x * 0.6, 1.3 - amt.x * 0.6, v) * step(0.01, amt.x),
                        smoothstep(1.05 - amt.y * 0.6, 1.3 - amt.y * 0.6, v) * step(0.01, amt.y));
        cov.x *= 1.0 - 0.5 * max(seasonSnow2.y, seasonSnow2.z);
        return vec3(cov * smoothstep(0.08, 0.4, r) * 0.6, 0.0);
    }
    float wheelR = vSnowBody.w > 4.5 ? min(length(vSnowBody.xy), 1.0) : -1.0;
    float ring = wheelR >= 0.0 ? smoothstep(0.5, 0.62, wheelR) * (1.0 - smoothstep(0.74, 0.86, wheelR)) : 0.0;
    float thawWet = max(seasonSnow2.y, seasonSnow2.z);
    if (snowDirt.x <= 0.0) return vec3(0.0, 0.0, ring * thawWet * 0.8);
    float rubber = wheelR >= 0.0 ? smoothstep(0.62, 0.92, wheelR + (nz - 0.5) * 0.14) : 1.0 - smoothstep(0.12, 0.35, lum);
    float top = mix(0.28, 1.2, rubber);
    float low = wheelR >= 0.0 ? mix(0.45, 1.0, rubber) : 1.0 - smoothstep(top, top + 0.4, vSnowRest.z);
    float fine = GpSnowNoise(uv * 41.0 + 9.0);
    float m = low * smoothstep(0.45, 0.75, nz * 0.6 + fine * 0.4 + snowDirt.x * 0.25 + rubber * 0.2) * mix(wheelR >= 0.0 ? 0.35 : 0.2, 0.9, rubber);
    if (wheelR < 0.0) m *= 1.0 - smoothstep(0.55, 0.85, vSnowRest.y) * smoothstep(0.5, 0.9, vSnowRest.z);
    m = clamp(m * min(1.0, snowDirt.x * 1.4), 0.0, 1.0);
    float wet = wheelR >= 0.0 ? max(ring * min(1.0, snowDirt.x * 1.4), ring * thawWet) * 0.8
                              : (1.0 - smoothstep(top + 0.05, top + 0.55, vSnowRest.z)) * (1.0 - m) * min(1.0, snowDirt.x * 1.4) * 0.6;
    return vec3(0.0, m, wet);
}
float GpSnowCover(vec2 uv, float lum) {
    float S = seasonSnow.x;
    if (snowObj.w > 2.5) {
        if (seasonSnow.w < 0.5 || snowObj.x < 0.5 || thermal.y > 0.5) return 0.0;
        if (dot(vNormalW, vNormalW) < 0.25 || dot(vWorldRel, vWorldRel) <= 0.0) return 0.0;
        return GpSnowMoving(uv, lum, normalize(vNormalW));
    }
    if (seasonSnow.w < 0.5 || snowObj.x < 0.5 || S <= 0.002 || thermal.y > 0.5) return 0.0;
    if (dot(vNormalW, vNormalW) < 0.25 || dot(vWorldRel, vWorldRel) <= 0.0) return 0.0;
    vec3 n = normalize(vNormalW);
    vec3 wp = vWorldAbs;
    int kind = int(snowObj.w + 0.5);
    if (kind == 2) {
        // (a building: its roof; its floors inside are below its upper part)
        float H = snowObj.z - snowObj.y;
        if (H > 3.0 && wp.y - snowObj.y < max(2.2, 0.55 * H)) return 0.0;
    }
    bool plant = kind == 1;
    if (plant && int(floor(seasonObj.x + 0.01)) == 8) return 0.0; // (a tall narrow crown: its snow its own, GpSeasonFoliage)
    vec2 q = plant ? uv * 9.0 + seasonObj.y * 37.0 : wp.xz;
    float nz = GpSnowNoise(q * 0.35) * 0.6 + GpSnowNoise(q * 2.7 + 3.0) * 0.4;
    float cov;
    if (plant) {
        float clump = smoothstep(0.35, 0.75, GpSnowNoise(q * 0.7)) * smoothstep(0.2, 0.6, GpSnowNoise(q * 2.3 + 1.7)) * 0.8;
        cov = smoothstep(0.1, 0.6, n.y) * clump * smoothstep(0.05, 0.5, S) * 0.85;
    } else {
        float thr = mix(0.80, 0.42, S);
        float slope = smoothstep(thr - 0.05, thr + 0.07, n.y + (nz - 0.5) * 0.14);
        float depth = smoothstep(0.0, 0.3, S * 1.25 + (nz - 0.5) * 0.5 - (lum - 0.4) * 0.25);
        cov = slope * depth;
    }
    if (cov <= 0.0) return 0.0;
    if (seasonSnow.y > 0.0) cov *= 1.0 - seasonSnow.y * smoothstep(0.55, 0.85, nz + 0.3 * (1.0 - S));
    float thaw = seasonSnow.z;
    if (thaw > 0.0 && !plant) {
        float cn = GpSnowNoise(wp.xz * 0.11 + 11.0) * 0.6 + GpSnowNoise(wp.xz * 0.55 + 5.0) * 0.3 + nz * 0.1;
        float t = 0.05 + 0.75 * pow(thaw, 0.8);
        cov *= smoothstep(t, t + 0.08, cn);
    }
    return clamp(cov, 0.0, 1.0);
}
// none where there is next to nothing for it to lie on: a net's holes and thin
// half-clear threads, a leaf's edge, a fence's wire (it made a white film of them)
float GpSnowHolds(float alpha) {
    // (the ground's own, and a road's or a track's edge fading into it: all of it)
    bool flatOnGround = snowObj.w < 0.5 || (snowObj.w > 1.5 && snowObj.w < 2.5 && snowObj.z - snowObj.y < 0.5);
    return flatOnGround ? 1.0 : smoothstep(0.25, 0.85, alpha);
}
// the snow's own colour: a cold white, greyer as it melts, the texture's grain
// faintly through it
vec3 GpSnowColour(vec3 tex) {
    vec3 sn = vec3(0.90, 0.92, 0.96) * (0.93 + 0.14 * dot(tex, vec3(0.30, 0.59, 0.11)));
    if (snowObj.w > 2.5) {
        // (men and vehicles late in the winter: on top wet snow, low down slush then mud)
        float slushK = clamp(seasonSnow2.y * 1.6, 0.0, 1.0);
        vec3 top = mix(sn, sn * vec3(0.80, 0.81, 0.82), slushK);
        if (seasonSnow2.y + seasonSnow2.z > 0.0 && gpSnowLow > 0.0) {
            float g = dot(tex, vec3(0.30, 0.59, 0.11));
            vec3 c = mix(sn, vec3(0.50, 0.47, 0.42) * (0.9 + 0.2 * g), slushK);
            return mix(top, mix(c, vec3(0.25, 0.20, 0.14) * (0.8 + 0.3 * g), smoothstep(0.0, 0.3, seasonSnow2.z)), gpSnowLow);
        }
        return top;
    }
    return mix(sn, sn * vec3(0.78, 0.79, 0.80), seasonSnow.y * 0.6);
}
void main() {
    // No gl_FragDepth — opaque draws use DepthMode::Normal (stencil
    // ALWAYS+REPLACE 0).  Even if early-Z fires the stencil write
    // before discard, REPLACE 0 to a stencil already 0 (cleared at
    // frame start, never written non-zero outside the shadow
    // accumulator pass) is idempotent.  Removing the late-test forcing
    // lets early-Z and hierarchical-Z work — meaningful perf win on
    // opaque-heavy scenes.
    if (objFade.y > 0.0) {
        // (dissolved pixel by pixel towards the end of their range, not gone at once)
        float gone = clamp((length(vWorldRel) - objFade.x) / (objFade.y - objFade.x), 0.0, 1.0);
        float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
        if (grain < gone) discard;
    }
    vec4 t0s = texture(tex0, vUV0);
    if (vNextFrame > 0.0) {
        // (each frame's colour by how much of it there is)
        vec4 t1s = texture(tex0, vUV1);
        float a = mix(t0s.a, t1s.a, vNextFrame);
        t0s = vec4(mix(t0s.rgb * t0s.a, t1s.rgb * t1s.a, vNextFrame) / max(a, 0.0001), a);
    }
    t0s.rgb = GpSeason(t0s.rgb, vUV0); // (the season's colours)
    if (gpLeafGone) discard;
    vec4 r0 = vColor * t0s;
    r0 *= constColor; // per-object IsColored tint (opacity + fade); white = no-op
    {
        float lum = dot(t0s.rgb, vec3(0.30, 0.59, 0.11));
        float sc = GpSnowCover(vUV0, lum); // (the snow lying)
        vec3 dirt = GpBodyDirt(vUV0, lum); // (a man's knees and elbows, a vehicle's mud)
        if (dirt.z > 0.0) r0.rgb *= 1.0 - 0.3 * dirt.z; // (wet: darker)
        if (dirt.y > 0.0) r0.rgb = mix(r0.rgb, vColor.rgb * constColor.rgb * GpMudColour(t0s.rgb, vUV0), dirt.y);
        sc = max(sc, dirt.x) * GpSnowHolds(t0s.a);
        if (sc > 0.0) r0.rgb = mix(r0.rgb, vColor.rgb * constColor.rgb * GpSnowColour(t0s.rgb), sc);
    }
    r0.rgb += vSpecColor.rgb;

    if (shadowCtl.x > 0.5) {
        // Tiered shadow maps: the first omniCount tiers are camera-centred spheres
        // (selected by 3D distance, so a caster in ANY direction around the player —
        // including behind the camera — casts into view); the rest are frustum
        // slices reaching the far view distance (selected by eye-depth). Pick the
        // tightest matching tier, then advance to the first tier whose projection is
        // in bounds (coverage fallthrough, so a too-tight near tier never drops the
        // shadow). 3x3-PCF the layer, cross-fade to the next tier over a band, fade
        // at the far edge, and dim by the fog factor so distant shadows aren't harsh.
        // cascadeCtl = {count, fadeRange, biasBase, omniCount}; cascadeSplits =
        // per-tier select distance (omni: sphere radius; frustum: far eye-depth).
        int nC = int(cascadeCtl.x);
        int omniN = int(cascadeCtl.w);
        float eyeDepth = dot(vWorldRel, camFwd.xyz);
        float dist3D = length(vWorldRel);
        int ci = nC;
        for (int i = 0; i < 4; ++i) {
            if (i >= nC) break;
            float metric = (i < omniN) ? dist3D : eyeDepth;
            if (metric <= cascadeSplits[i]) { ci = i; break; }
        }
        if (ci < nC) {
            float ts = shadowCtl.w;
            float prevEdge = (ci > 0) ? cascadeSplits[ci - 1] : 0.0;
            float ciMetric = (ci < omniN) ? dist3D : eyeDepth;
            float band = (cascadeSplits[ci] - prevEdge) * 0.15;
            float bw = (ci + 1 < nC) ? clamp((ciMetric - (cascadeSplits[ci] - band)) / max(band, 0.001), 0.0, 1.0) : 0.0;
            float litSum = 0.0;
            float wSum = 0.0;
            for (int p = 0; p < 4; ++p) {
                int c = ci + p;
                if (c >= nC) break;
                // p0 = primary, p1 = blend partner; while nothing has covered yet a
                // later p force-samples the next looser tier (coverage fallthrough).
                float w = (p == 0) ? (1.0 - bw) : ((wSum <= 0.0) ? 1.0 : ((p == 1) ? bw : 0.0));
                if (w <= 0.0) continue;
                vec4 cp = cascadeVP[c] * vec4(vWorldRel, 1.0);
                vec3 sc = cp.xyz / cp.w;
                vec2 suv = sc.xy * 0.5 + 0.5;
                if (suv.x > 0.0 && suv.x < 1.0 && suv.y > 0.0 && suv.y < 1.0 && sc.z > 0.0 && sc.z < 1.0) {
                    float bias = cascadeCtl.z * float(c + 1) * float(c + 1);
                    float lit = 0.0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            lit += (sc.z - bias > texture(shadowMap, vec3(suv + vec2(float(dx), float(dy)) * ts, float(c))).r) ? 0.0 : 1.0;
                    litSum += w * (lit / 9.0);
                    wSum += w;
                }
            }
            if (wSum > 0.0) {
                float lit = litSum / wSum;
                float lastSplit = cascadeSplits[nC - 1];
                float fade = clamp((lastSplit - eyeDepth) / max(cascadeCtl.y, 0.001), 0.0, 1.0);
                float strength = (1.0 - lit) * fade * clamp(vFogTC, 0.0, 1.0); // dimmer in fog / far
                r0.rgb *= mix(1.0, shadowCtl.z, strength);
            }
        }
    }

    if (alphaRef.z > 0.5) {
        // Alpha-to-coverage: sharpen alpha around the cutout threshold so the
        // MSAA resolve grades sub-pixel cutout features (fence wire, foliage)
        // instead of the hard test keeping or killing the whole pixel.
        float cov = clamp((r0.a - alphaRef.x) / max(fwidth(r0.a), 1e-4) + 0.5, 0.0, 1.0);
        if (cov <= 0.0) discard;
        r0.a = cov;
    } else if (r0.a - alphaRef.x * alphaRef.y < 0.0) discard;

    // (a cockpit screen's picture: lit from within, as bright as by day, not
    // by the cockpit's light; the owner 11-22)
    bool screenPx = false;
    if (screenLit.x > 0.5) {
        vec4 ra = screenRectA, rb = screenRectB;
        screenPx = (vUV0.x >= ra.x && vUV0.x <= ra.z && vUV0.y >= ra.y && vUV0.y <= ra.w) ||
                   (vUV0.x >= rb.x && vUV0.x <= rb.z && vUV0.y >= rb.y && vUV0.y <= rb.w);
        if (screenPx) r0.rgb = texture(tex0, vUV0).rgb * screenLit.y;
    }
    if (thermal.y > 0.5) {
        // FLIR: brightness only; something warm glows whatever lights it, its
        // texture showing through a little
        float l = dot(r0.rgb, vec3(0.30, 0.59, 0.11));
        if (thermal.x > 0.0 || vSpecColor.a > 0.0) {
            // (warmer where the sun falls on it; a section's own warmth, a
            // track's cooler; its hot spots warmer still)
            float t = dot(texture(tex0, vUV0).rgb, vec3(0.30, 0.59, 0.11));
            float sun = dot(vColor.rgb, vec3(0.30, 0.59, 0.11));
            float heat = thermal.x * (thermal.w > 0.0 ? thermal.w : 1.0) * (0.82 + 0.3 * sun) + vSpecColor.a;
            heat = min(heat, 1.25);
            l = mix(l, heat * (0.95 + 0.3 * t), clamp(heat * 1.5, 0.0, 1.0));
        }
        if (thermal.z > 0.5) {
            l = (1.0 - l) / 1.35; // a sight's overlay under black hot: ApplyThermal turns it back
        }
        r0.rgb = vec3(l);
    }
    float luminance= clamp(dot(r0.rgb, rgbEyeCoef.rgb), 0.0, 1.0);
    float nightBlend = screenPx ? 1.0 : clamp(luminance + rgbEyeCoef.a, 0.0, 1.0);
    r0.rgb = mix(vec3(luminance), r0.rgb, nightBlend);

    r0.rgb = mix(fogColor.rgb, r0.rgb, vFogTC);
    fragColor = alphaRef.w > 0.5 ? vec4(1.0, 0.0, 0.0, 1.0) : r0;
}
)";

// PSDetail — detail texturing (two texture samples, detail blend)
static const char s_psDetailGLSL[] = R"(#version 330 core
layout(std140) uniform PSConstants {
    vec4 fogColor;
    vec4 alphaRef;
    vec4 shadowCtl;   // c2: {enable, bias, darkness, texelSize}
    vec4 constColor; // c3: per-object IsColored tint (white = no-op)
    vec4 _pad4;
    vec4 _pad5;
    vec4 _pad6;
    vec4 rgbEyeCoef;
    mat4 cascadeVP[4]; // c8-c23: per-cascade light view-projection
    vec4 cascadeSplits;// c24: per-tier select distance (omni: radius; frustum: far eye-depth)
    vec4 cascadeCtl;   // c25: {count, fadeRange, biasBase, omniCount}
    vec4 camFwd;       // c26: camera forward (eye-depth = dot(vWorldRel, camFwd))
    vec4 thermal;      // c27: FLIR {heat, on, 0, 0}
    vec4 screenRectA;  // c28: a cockpit screen's part of the texture bound (u0 v0 u1 v1)
    vec4 screenRectB;  // c29: its second screen's
    vec4 screenLit;    // c30: {on, brightness}: those parts lit from within, as by day
    vec4 seasonScene;  // c31: the seasons: {leaves turned, leaves gone, spring green, grass browned}
    vec4 seasonObj;    // c32: what is drawn: {kind of tree, its own number, how its green browns, needles}
    vec4 seasonSnow;   // c33: the snow: {lying 0..1, melting now, the spring thaw, on}
    vec4 snowObj;      // c34: what is drawn: {takes snow, its bottom (world y), its top, 0 ground 1 plant 2 object, 3 man, 4 vehicle}
    vec4 snowDirt;     // c35: a man's {snow lying, kneeling, mud lying, kneeling}; a vehicle's {mud, 0, 0, 0}
    vec4 seasonSnow2;  // c36: men and vehicles late in the winter: {tops' snow gone, slush, mud, a snowstorm at the start}
    vec4 snowMove;     // c37: a man's or vehicle's snow: {at the mission's start, settled since}
    vec4 objFade;      // c38: objects near as far as they are drawn: {gone from here, to here (0: none)}
};

uniform sampler2D tex0;
uniform sampler2D tex1;

in vec4 vColor;
in vec4 vSpecColor;
in vec2 vUV0;
in vec2 vUV1;
in float vFogTC;

uniform sampler2DArray shadowMap; // unit 2 — cascade depth-map array (unused unless shadowCtl.x>0.5)
in vec3 vWorldRel;
in vec3 vNormalW;
in vec3 vWorldAbs;
in vec4 vSnowRest; // (men and vehicles: the model's own snow data, attribute 3)
in vec4 vSnowBody; // (attribute 4)

out vec4 fragColor;

// Seasons' colours (Season.hpp): the date's (seasonScene) and what is drawn
// (seasonObj). A colour of the same brightness as c, of the hue of t
vec3 GpRetint(vec3 c, vec3 t) {
    const vec3 W = vec3(0.30, 0.59, 0.11);
    return t * (dot(c, W) / max(dot(t, W), 0.02));
}
float GpSeasonHash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
// how green a texel is (leaves and grass against twigs, bark and soil)
float GpGreenness(vec3 c) { return smoothstep(0.012, 0.07, c.g - 0.5 * (c.r + c.b)); }
// Leaves through the year: fresh in spring, turning in the fall by the kind of
// tree (each tree at its own pace, each leaf in turn), then brown and dead as
// they would fall (not a conifer's needles)
// (set when this texel's leaf has fallen: the caller discards it; bare
// trees and bushes in winter, as in the graphics build; the owner 12-09)
bool gpLeafGone = false;
vec3 GpSeasonFoliage(vec3 c, vec2 uv) {
    int kind = int(floor(seasonObj.x + 0.01));
    if (thermal.y > 0.5 || kind <= 1 || seasonObj.w > 0.5) return c;
    float own = seasonObj.y;
    // (the flowering cherry (7): its picture pink all over; its leaves green
    // but in its blossom (seasonObj.x's fraction), mid April to early May)
    if (kind == 7) {
        float blossom = clamp((seasonObj.x - 7.0) / 0.45, 0.0, 1.0);
        float pink = smoothstep(0.015, 0.08, 0.5 * (c.r + c.b) - c.g);
        if (pink > 0.0) c = mix(c, GpRetint(c, vec3(0.30, 0.56, 0.17)), pink * (1.0 - blossom));
    }
    float leafy = GpGreenness(c);
    if (leafy <= 0.0) return c;
    vec2 cell = floor(uv * 48.0); // (each leaf a cell of the texture, its own number)
    float w = GpSeasonHash(cell + 5.1);
    vec3 brown = vec3(0.45, 0.30, 0.14);
    float a = clamp(seasonScene.x * 1.35 - own * 0.35, 0.0, 1.0);
    if (a > 0.0) {
        vec3 yellow = vec3(0.80, 0.66, 0.16), golden = vec3(0.86, 0.55, 0.12), orange = vec3(0.84, 0.38, 0.08);
        vec3 red = vec3(0.64, 0.15, 0.07), russet = vec3(0.56, 0.33, 0.12);
        vec3 t;
        if (kind == 2 || kind == 8) t = mix(yellow, golden, w);
        else if (kind == 3) t = mix(brown, russet, w);
        else if (kind == 4) t = mix(orange, red, w * 0.7);
        else if (kind == 6) t = mix(red, brown, w);
        else t = own < 0.4 ? mix(yellow, golden, w) : own < 0.75 ? mix(orange, brown, w) : mix(red, orange, w);
        // (some leaves turn before the rest; the last ones on the tree are brown)
        float aLeaf = clamp(a * 1.4 - (1.0 - w) * 0.4, 0.0, 1.0);
        t = mix(t, brown, seasonScene.y * 0.6);
        c = mix(c, GpRetint(c, t) * 1.08, aLeaf * leafy);
    }
    // the leaves falling, the trees bare at their own pace, leaf by leaf (twigs
    // and branches stay); the last ones dead and a dull brown
    float dead = clamp(seasonScene.y * 1.2 - 0.1 + (own - 0.5) * 0.3, 0.0, 1.0);
    float v = GpSeasonHash(cell + 0.37);
    if (kind == 8) {
        // (a tall, narrow crown (poplars, firs the names miss): it keeps its
        // crown, a dark dull green-brown; with snow lying the whole crown alike
        // snow-dusted, its lighter texels (the clumps' tops) the most, by the
        // texture itself, not by leaf cells or cards (those came out patchy,
        // card by card; the owner 12-10). Without snow up to a third of its fine
        // texels thin out.)
        float snowy = seasonSnow.w > 0.5 ? smoothstep(0.03, 0.35, seasonSnow.x) * (1.0 - 0.7 * seasonSnow.y) : 0.0;
        float lumC = dot(c, vec3(0.30, 0.59, 0.11));
        float fineV = GpSeasonHash(floor(uv * 256.0) + 0.37);
        if (snowy < 0.05 && leafy > 0.35 && fineV < dead * 0.33) gpLeafGone = true;
        float dull = clamp(dead * 1.5, 0.0, 1.0);
        if (dull > 0.0) c = mix(c, GpRetint(c, vec3(0.24, 0.25, 0.16)) * 0.85, dull);
        if (snowy > 0.0) {
            vec3 sn = vec3(0.88, 0.90, 0.95) * (0.86 + 0.14 * fineV);
            float s = snowy * (0.42 + 0.4 * smoothstep(0.12, 0.5, lumC));
            c = mix(c, sn, clamp(s, 0.0, 0.85));
        }
    } else {
        if (leafy > 0.35 && v < dead * 1.02) gpLeafGone = true;
        if (dead > 0.0) c = mix(c, GpRetint(c, brown) * 0.85, leafy * clamp((dead * 1.02 - v) * 4.0 + dead * 0.5, 0.0, 1.0));
    }
    // spring: fresh, light green
    if (seasonScene.z > 0.0)
        c = mix(c, GpRetint(c, vec3(0.42, 0.78, 0.22)) * 1.1, seasonScene.z * leafy * 0.6);
    return c;
}
// grass and green ground through the year: browning in the fall, fresh in spring
vec3 GpSeasonGrass(vec3 c) {
    float k = seasonObj.z;
    if (thermal.y > 0.5 || k <= 0.0) return c;
    float g = GpGreenness(c);
    if (g <= 0.0) return c;
    c = mix(c, GpRetint(c, vec3(0.64, 0.56, 0.32)), seasonScene.w * k * g);
    if (seasonScene.z > 0.0) c = mix(c, GpRetint(c, vec3(0.42, 0.74, 0.24)), seasonScene.z * 0.78 * k * g);
    return c;
}
vec3 GpSeason(vec3 c, vec2 uv) { return seasonObj.x > 0.5 ? GpSeasonFoliage(c, uv) : GpSeasonGrass(c); }

// Snow lying (Season.hpp), ported from the graphics build on the campaign's
// renderer (the owner 12-08): on what faces up, the deeper the snow the steeper the
// slope it holds on (thin only on the flat, deep to about 60 degrees); patchy
// while thin, the texture's dark hollows first; clumps on a tree's and bush's
// tops; a building's roof, not its floors inside (no cover map here: on a
// tall object only its upper part); melting greyer and broken, the spring
// thaw taking the thin snow first, the drifts last. Not on men, vehicles,
// glass, the screen or through the FLIR.
float GpSnowNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = GpSeasonHash(i), b = GpSeasonHash(i + vec2(1.0, 0.0));
    float c = GpSeasonHash(i + vec2(0.0, 1.0)), d = GpSeasonHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
// Snow on men and vehicles (seasons port step 3, from the graphics build, the owner
// 12-09): by the model's own data (vSnowRest: 1 + his back or 5 his head,
// how much it faces up on the model as made, height above its bottom (10+
// what a man holds), inside; vSnowBody: his knees, elbows, hips, 4 + arm, or
// a wheel's offset from its middle with w 5), so it stays on the same parts
// however he is posed or the vehicle tilts. The snow it had at the mission's
// start (snowMove.x), more on its top while it stood still in falling snow
// (snowMove.y); its lowest part caked (boots, wheels, tracks), going to slush
// and mud late in the winter (seasonSnow2); his face and what he holds clean
// unless the mission began in a snowstorm.
float gpSnowLow = 0.0;
float GpSnowMoving(vec2 uv, float lum, vec3 n) {
    bool man = snowObj.w < 3.5;
    float S = snowMove.x;
    float accum = snowMove.y;
    float Slow = max(S, 0.45 * seasonSnow2.z);
    float snowK = man ? mix(0.45, 1.0, clamp(S + accum, 0.0, 1.0)) : 1.0;
    if (max(S, Slow) + accum <= 0.002) return 0.0;
    bool rest = vSnowRest.x > 0.5;
    float inside = rest ? clamp(vSnowRest.w, 0.0, 1.0) : 0.0;
    if (inside > 0.99) return 0.0;
    vec2 q = uv * 9.0;
    float nz = GpSnowNoise(q * 0.35) * 0.6 + GpSnowNoise(q * 2.7 + 3.0) * 0.4;
    float up = n.y;
    float restUp = vSnowRest.y;
    float Sup = min(1.0, S + accum);
    float thr = mix(0.80, 0.42, Sup);
    float slope = smoothstep(thr - 0.05, thr + 0.07, up + (nz - 0.5) * 0.14);
    if (rest) {
        float St = S * (1.0 - seasonSnow2.x);
        float thrS = man ? mix(0.62, 0.22, St) : mix(0.80, 0.42, St);
        float soft = man ? 0.22 : 0.06;
        float upR = restUp;
        float armR = 0.0;
        if (man) {
            float flag = vSnowRest.x;
            bool held = vSnowRest.z > 9.5;
            float headK = smoothstep(2.1, 4.9, flag);
            if (held) headK = 1.0;
            if (headK > 0.0) {
                snowK *= 1.0 - headK * (seasonSnow2.w < 0.5 ? 1.0 : 0.7);
                if (snowK <= 0.0) return 0.0;
            }
            upR = max(upR, clamp(min(flag, 2.0) - 1.0, 0.0, 1.0) * 0.6 * (1.0 - headK));
            armR = vSnowBody.w > 3.5 ? clamp(vSnowBody.w - 4.0, 0.0, 1.0) : 0.0;
        }
        slope = St > 0.002 ? smoothstep(thrS - soft, thrS + soft, upR + (nz - 0.5) * (man ? 0.3 : 0.14)) : 0.0;
        if (man) {
            slope *= mix(0.45, 1.0, smoothstep(0.35, 0.9, upR)) * mix(0.7, 1.0, nz);
            slope = mix(slope, smoothstep(thrS, thrS + 0.3, up + (nz - 0.5) * 0.3) * 0.35, armR);
        }
        if (accum > 0.0) {
            float SA = min(1.0, St + accum * 1.5);
            float thrA = man ? mix(0.62, 0.22, SA) : mix(0.80, 0.42, SA);
            slope = max(slope, smoothstep(thrA - soft, thrA + soft, mix(upR, up * 0.35, armR) + (nz - 0.5) * 0.14) * smoothstep(0.0, 0.15, accum));
        }
    }
    // its lowest part caked whichever way it faces (boots; wheels, tracks, skirts)
    {
        float rubber = 1.0 - smoothstep(0.12, 0.35, lum);
        float wheelR = rest && !man && vSnowBody.w > 4.5 ? min(length(vSnowBody.xy), 1.0) : -1.0;
        if (wheelR >= 0.0) rubber = smoothstep(0.62, 0.92, wheelR + (nz - 0.5) * 0.14);
        float top = man ? 0.06 + 0.12 * min(1.0, Slow + accum) : mix(0.28, 1.15, rubber);
        float above = rest ? vSnowRest.z : vWorldAbs.y - snowObj.y;
        float low = wheelR >= 0.0 ? mix(0.45, 1.0, rubber) : 1.0 - smoothstep(top, top + (man ? 0.15 : 0.35), above);
        float fine = GpSnowNoise(uv * 41.0 + 5.0);
        float caked = man ? low * smoothstep(0.3, 0.65, nz * 0.6 + fine * 0.4 + Slow * 0.25) * mix(0.75, 1.0, Slow) / max(snowK, 0.45)
                          : low * smoothstep(0.5, 0.8, nz * 0.6 + fine * 0.4 + Slow * 0.15 + rubber * 0.3) * mix(wheelR >= 0.0 ? 0.35 : 0.2, 0.8, rubber);
        gpSnowLow = caked * low / max(caked * low + slope * (1.0 - low), 1e-4);
        slope = mix(slope, caked, low);
    }
    float depth = smoothstep(0.0, 0.3, max(Sup, Slow) * 1.25 + (nz - 0.5) * 0.5 - (lum - 0.4) * 0.25);
    return clamp(slope * depth * snowK * (1.0 - inside), 0.0, 1.0);
}
// mud: dark wet earth, the texture's grain a little through it
vec3 GpMudColour(vec3 tex, vec2 uv) {
    float g = GpSnowNoise(uv * 31.0 + 7.0);
    return vec3(0.25, 0.20, 0.14) * (0.75 + 0.35 * g) * (0.9 + 0.2 * dot(tex, vec3(0.30, 0.59, 0.11)));
}
// a man's dirt from lying and kneeling, a military vehicle's mud low down
// (snowDirt): {snow, mud, wet} 0..1
vec3 GpBodyDirt(vec2 uv, float lum) {
    if (seasonSnow.w < 0.5 || thermal.y > 0.5 || snowObj.x < 0.5 || snowObj.w < 2.5 || vSnowRest.x < 0.5) return vec3(0.0);
    if (dot(vWorldRel, vWorldRel) <= 0.0) return vec3(0.0);
    if (vSnowRest.w > 0.99) return vec3(0.0); // (a vehicle's insides)
    float nz = GpSnowNoise(uv * 3.2) * 0.6 + GpSnowNoise(uv * 23.0 + 3.0) * 0.4;
    if (snowObj.w < 3.5) {
        if (vSnowBody.w < 1.5) return vec3(0.0);
        float hip = vSnowBody.w < 3.5 ? clamp(vSnowBody.w - 2.0, 0.0, 1.0) : 0.0;
        float lyingR = max(max(vSnowBody.x, vSnowBody.y), max(vSnowBody.z * 0.9, hip * 0.5));
        float kneelR = max(vSnowBody.y, vSnowBody.x * 0.2);
        float r = max(lyingR, kneelR);
        if (r < 0.02) return vec3(0.0);
        float v = r * 0.65 + nz * 0.45;
        vec2 amt = vec2(max(snowDirt.x * lyingR, snowDirt.y * kneelR) / max(r, 0.02),
                        max(snowDirt.z * lyingR, snowDirt.w * kneelR) / max(r, 0.02));
        vec2 cov = vec2(smoothstep(1.05 - amt.x * 0.6, 1.3 - amt.x * 0.6, v) * step(0.01, amt.x),
                        smoothstep(1.05 - amt.y * 0.6, 1.3 - amt.y * 0.6, v) * step(0.01, amt.y));
        cov.x *= 1.0 - 0.5 * max(seasonSnow2.y, seasonSnow2.z);
        return vec3(cov * smoothstep(0.08, 0.4, r) * 0.6, 0.0);
    }
    float wheelR = vSnowBody.w > 4.5 ? min(length(vSnowBody.xy), 1.0) : -1.0;
    float ring = wheelR >= 0.0 ? smoothstep(0.5, 0.62, wheelR) * (1.0 - smoothstep(0.74, 0.86, wheelR)) : 0.0;
    float thawWet = max(seasonSnow2.y, seasonSnow2.z);
    if (snowDirt.x <= 0.0) return vec3(0.0, 0.0, ring * thawWet * 0.8);
    float rubber = wheelR >= 0.0 ? smoothstep(0.62, 0.92, wheelR + (nz - 0.5) * 0.14) : 1.0 - smoothstep(0.12, 0.35, lum);
    float top = mix(0.28, 1.2, rubber);
    float low = wheelR >= 0.0 ? mix(0.45, 1.0, rubber) : 1.0 - smoothstep(top, top + 0.4, vSnowRest.z);
    float fine = GpSnowNoise(uv * 41.0 + 9.0);
    float m = low * smoothstep(0.45, 0.75, nz * 0.6 + fine * 0.4 + snowDirt.x * 0.25 + rubber * 0.2) * mix(wheelR >= 0.0 ? 0.35 : 0.2, 0.9, rubber);
    if (wheelR < 0.0) m *= 1.0 - smoothstep(0.55, 0.85, vSnowRest.y) * smoothstep(0.5, 0.9, vSnowRest.z);
    m = clamp(m * min(1.0, snowDirt.x * 1.4), 0.0, 1.0);
    float wet = wheelR >= 0.0 ? max(ring * min(1.0, snowDirt.x * 1.4), ring * thawWet) * 0.8
                              : (1.0 - smoothstep(top + 0.05, top + 0.55, vSnowRest.z)) * (1.0 - m) * min(1.0, snowDirt.x * 1.4) * 0.6;
    return vec3(0.0, m, wet);
}
float GpSnowCover(vec2 uv, float lum) {
    float S = seasonSnow.x;
    if (snowObj.w > 2.5) {
        if (seasonSnow.w < 0.5 || snowObj.x < 0.5 || thermal.y > 0.5) return 0.0;
        if (dot(vNormalW, vNormalW) < 0.25 || dot(vWorldRel, vWorldRel) <= 0.0) return 0.0;
        return GpSnowMoving(uv, lum, normalize(vNormalW));
    }
    if (seasonSnow.w < 0.5 || snowObj.x < 0.5 || S <= 0.002 || thermal.y > 0.5) return 0.0;
    if (dot(vNormalW, vNormalW) < 0.25 || dot(vWorldRel, vWorldRel) <= 0.0) return 0.0;
    vec3 n = normalize(vNormalW);
    vec3 wp = vWorldAbs;
    int kind = int(snowObj.w + 0.5);
    if (kind == 2) {
        // (a building: its roof; its floors inside are below its upper part)
        float H = snowObj.z - snowObj.y;
        if (H > 3.0 && wp.y - snowObj.y < max(2.2, 0.55 * H)) return 0.0;
    }
    bool plant = kind == 1;
    if (plant && int(floor(seasonObj.x + 0.01)) == 8) return 0.0; // (a tall narrow crown: its snow its own, GpSeasonFoliage)
    vec2 q = plant ? uv * 9.0 + seasonObj.y * 37.0 : wp.xz;
    float nz = GpSnowNoise(q * 0.35) * 0.6 + GpSnowNoise(q * 2.7 + 3.0) * 0.4;
    float cov;
    if (plant) {
        float clump = smoothstep(0.35, 0.75, GpSnowNoise(q * 0.7)) * smoothstep(0.2, 0.6, GpSnowNoise(q * 2.3 + 1.7)) * 0.8;
        cov = smoothstep(0.1, 0.6, n.y) * clump * smoothstep(0.05, 0.5, S) * 0.85;
    } else {
        float thr = mix(0.80, 0.42, S);
        float slope = smoothstep(thr - 0.05, thr + 0.07, n.y + (nz - 0.5) * 0.14);
        float depth = smoothstep(0.0, 0.3, S * 1.25 + (nz - 0.5) * 0.5 - (lum - 0.4) * 0.25);
        cov = slope * depth;
    }
    if (cov <= 0.0) return 0.0;
    if (seasonSnow.y > 0.0) cov *= 1.0 - seasonSnow.y * smoothstep(0.55, 0.85, nz + 0.3 * (1.0 - S));
    float thaw = seasonSnow.z;
    if (thaw > 0.0 && !plant) {
        float cn = GpSnowNoise(wp.xz * 0.11 + 11.0) * 0.6 + GpSnowNoise(wp.xz * 0.55 + 5.0) * 0.3 + nz * 0.1;
        float t = 0.05 + 0.75 * pow(thaw, 0.8);
        cov *= smoothstep(t, t + 0.08, cn);
    }
    return clamp(cov, 0.0, 1.0);
}
// none where there is next to nothing for it to lie on: a net's holes and thin
// half-clear threads, a leaf's edge, a fence's wire (it made a white film of them)
float GpSnowHolds(float alpha) {
    // (the ground's own, and a road's or a track's edge fading into it: all of it)
    bool flatOnGround = snowObj.w < 0.5 || (snowObj.w > 1.5 && snowObj.w < 2.5 && snowObj.z - snowObj.y < 0.5);
    return flatOnGround ? 1.0 : smoothstep(0.25, 0.85, alpha);
}
// the snow's own colour: a cold white, greyer as it melts, the texture's grain
// faintly through it
vec3 GpSnowColour(vec3 tex) {
    vec3 sn = vec3(0.90, 0.92, 0.96) * (0.93 + 0.14 * dot(tex, vec3(0.30, 0.59, 0.11)));
    if (snowObj.w > 2.5) {
        // (men and vehicles late in the winter: on top wet snow, low down slush then mud)
        float slushK = clamp(seasonSnow2.y * 1.6, 0.0, 1.0);
        vec3 top = mix(sn, sn * vec3(0.80, 0.81, 0.82), slushK);
        if (seasonSnow2.y + seasonSnow2.z > 0.0 && gpSnowLow > 0.0) {
            float g = dot(tex, vec3(0.30, 0.59, 0.11));
            vec3 c = mix(sn, vec3(0.50, 0.47, 0.42) * (0.9 + 0.2 * g), slushK);
            return mix(top, mix(c, vec3(0.25, 0.20, 0.14) * (0.8 + 0.3 * g), smoothstep(0.0, 0.3, seasonSnow2.z)), gpSnowLow);
        }
        return top;
    }
    return mix(sn, sn * vec3(0.78, 0.79, 0.80), seasonSnow.y * 0.6);
}
void main() {
    if (objFade.y > 0.0) {
        // (dissolved pixel by pixel towards the end of their range, not gone at once)
        float gone = clamp((length(vWorldRel) - objFade.x) / (objFade.y - objFade.x), 0.0, 1.0);
        float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
        if (grain < gone) discard;
    }
    // No gl_FragDepth — see PSNormal.
    vec4 t0 = texture(tex0, vUV0);
    t0.rgb = GpSeason(t0.rgb, vUV0); // (the season's colours)
    if (gpLeafGone) discard;
    vec4 t1 = texture(tex1, vUV1);
    vec4 r0 = vColor * t0;
    r0 *= constColor; // per-object IsColored tint (opacity + fade); white = no-op
    r0.rgb *= t1.a * 2.0;
    {
        float sc = GpSnowCover(vUV0, dot(t0.rgb, vec3(0.30, 0.59, 0.11))); // (the snow lying)
        sc *= GpSnowHolds(t0.a);
        if (sc > 0.0) r0.rgb = mix(r0.rgb, vColor.rgb * constColor.rgb * GpSnowColour(t0.rgb) * mix(1.0, t1.a * 2.0, 0.25), sc);
    }
    r0.rgb += vSpecColor.rgb; // (its alpha: the FLIR's hot spots)

    if (shadowCtl.x > 0.5) {
        // Tiered shadow maps: the first omniCount tiers are camera-centred spheres
        // (selected by 3D distance, so a caster in ANY direction around the player —
        // including behind the camera — casts into view); the rest are frustum
        // slices reaching the far view distance (selected by eye-depth). Pick the
        // tightest matching tier, then advance to the first tier whose projection is
        // in bounds (coverage fallthrough, so a too-tight near tier never drops the
        // shadow). 3x3-PCF the layer, cross-fade to the next tier over a band, fade
        // at the far edge, and dim by the fog factor so distant shadows aren't harsh.
        // cascadeCtl = {count, fadeRange, biasBase, omniCount}; cascadeSplits =
        // per-tier select distance (omni: sphere radius; frustum: far eye-depth).
        int nC = int(cascadeCtl.x);
        int omniN = int(cascadeCtl.w);
        float eyeDepth = dot(vWorldRel, camFwd.xyz);
        float dist3D = length(vWorldRel);
        int ci = nC;
        for (int i = 0; i < 4; ++i) {
            if (i >= nC) break;
            float metric = (i < omniN) ? dist3D : eyeDepth;
            if (metric <= cascadeSplits[i]) { ci = i; break; }
        }
        if (ci < nC) {
            float ts = shadowCtl.w;
            float prevEdge = (ci > 0) ? cascadeSplits[ci - 1] : 0.0;
            float ciMetric = (ci < omniN) ? dist3D : eyeDepth;
            float band = (cascadeSplits[ci] - prevEdge) * 0.15;
            float bw = (ci + 1 < nC) ? clamp((ciMetric - (cascadeSplits[ci] - band)) / max(band, 0.001), 0.0, 1.0) : 0.0;
            float litSum = 0.0;
            float wSum = 0.0;
            for (int p = 0; p < 4; ++p) {
                int c = ci + p;
                if (c >= nC) break;
                // p0 = primary, p1 = blend partner; while nothing has covered yet a
                // later p force-samples the next looser tier (coverage fallthrough).
                float w = (p == 0) ? (1.0 - bw) : ((wSum <= 0.0) ? 1.0 : ((p == 1) ? bw : 0.0));
                if (w <= 0.0) continue;
                vec4 cp = cascadeVP[c] * vec4(vWorldRel, 1.0);
                vec3 sc = cp.xyz / cp.w;
                vec2 suv = sc.xy * 0.5 + 0.5;
                if (suv.x > 0.0 && suv.x < 1.0 && suv.y > 0.0 && suv.y < 1.0 && sc.z > 0.0 && sc.z < 1.0) {
                    float bias = cascadeCtl.z * float(c + 1) * float(c + 1);
                    float lit = 0.0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            lit += (sc.z - bias > texture(shadowMap, vec3(suv + vec2(float(dx), float(dy)) * ts, float(c))).r) ? 0.0 : 1.0;
                    litSum += w * (lit / 9.0);
                    wSum += w;
                }
            }
            if (wSum > 0.0) {
                float lit = litSum / wSum;
                float lastSplit = cascadeSplits[nC - 1];
                float fade = clamp((lastSplit - eyeDepth) / max(cascadeCtl.y, 0.001), 0.0, 1.0);
                float strength = (1.0 - lit) * fade * clamp(vFogTC, 0.0, 1.0); // dimmer in fog / far
                r0.rgb *= mix(1.0, shadowCtl.z, strength);
            }
        }
    }

    if (alphaRef.z > 0.5) {
        // Alpha-to-coverage: sharpen alpha around the cutout threshold so the
        // MSAA resolve grades sub-pixel cutout features (fence wire, foliage)
        // instead of the hard test keeping or killing the whole pixel.
        float cov = clamp((r0.a - alphaRef.x) / max(fwidth(r0.a), 1e-4) + 0.5, 0.0, 1.0);
        if (cov <= 0.0) discard;
        r0.a = cov;
    } else if (r0.a - alphaRef.x * alphaRef.y < 0.0) discard;

    // (a cockpit screen's picture: lit from within, as bright as by day, not
    // by the cockpit's light; the owner 11-22)
    bool screenPx = false;
    if (screenLit.x > 0.5) {
        vec4 ra = screenRectA, rb = screenRectB;
        screenPx = (vUV0.x >= ra.x && vUV0.x <= ra.z && vUV0.y >= ra.y && vUV0.y <= ra.w) ||
                   (vUV0.x >= rb.x && vUV0.x <= rb.z && vUV0.y >= rb.y && vUV0.y <= rb.w);
        if (screenPx) r0.rgb = texture(tex0, vUV0).rgb * screenLit.y;
    }
    if (thermal.y > 0.5) {
        // FLIR (as PSNormal)
        float l = dot(r0.rgb, vec3(0.30, 0.59, 0.11));
        if (thermal.x > 0.0 || vSpecColor.a > 0.0) {
            // (warmer where the sun falls on it; a section's own warmth, a
            // track's cooler; its hot spots warmer still)
            float t = dot(texture(tex0, vUV0).rgb, vec3(0.30, 0.59, 0.11));
            float sun = dot(vColor.rgb, vec3(0.30, 0.59, 0.11));
            float heat = thermal.x * (thermal.w > 0.0 ? thermal.w : 1.0) * (0.82 + 0.3 * sun) + vSpecColor.a;
            heat = min(heat, 1.25);
            l = mix(l, heat * (0.95 + 0.3 * t), clamp(heat * 1.5, 0.0, 1.0));
        }
        if (thermal.z > 0.5) {
            l = (1.0 - l) / 1.35; // a sight's overlay under black hot: ApplyThermal turns it back
        }
        r0.rgb = vec3(l);
    }
    float luminance = clamp(dot(r0.rgb, rgbEyeCoef.rgb), 0.0, 1.0);
    float nightBlend = screenPx ? 1.0 : clamp(luminance + rgbEyeCoef.a, 0.0, 1.0);
    r0.rgb = mix(vec3(luminance), r0.rgb, nightBlend);

    r0.rgb = mix(fogColor.rgb, r0.rgb, vFogTC);
    fragColor = alphaRef.w > 0.5 ? vec4(1.0, 0.0, 0.0, 1.0) : r0;
}
)";

// PSGrass — grass blending with alpha from coefficients
static const char s_psGrassGLSL[] = R"(#version 330 core
layout(std140) uniform PSConstants {
    vec4 fogColor;
    vec4 alphaRef;
    vec4 shadowCtl;   // c2: {enable, bias, darkness, texelSize}
    vec4 constColor; // c3: per-object IsColored tint (white = no-op)
    vec4 _pad4;
    vec4 grassCoef1;
    vec4 grassCoef2;
    vec4 _pad7;
    mat4 cascadeVP[4]; // c8-c23: per-cascade light view-projection
    vec4 cascadeSplits;// c24: per-tier select distance (omni: radius; frustum: far eye-depth)
    vec4 cascadeCtl;   // c25: {count, fadeRange, biasBase, omniCount}
    vec4 camFwd;       // c26: camera forward (eye-depth = dot(vWorldRel, camFwd))
    vec4 thermal;      // c27: FLIR {heat, on, 0, 0}
    vec4 screenRectA;  // c28: a cockpit screen's part of the texture bound (u0 v0 u1 v1)
    vec4 screenRectB;  // c29: its second screen's
    vec4 screenLit;    // c30: {on, brightness}: those parts lit from within, as by day
    vec4 seasonScene;  // c31: the seasons: {leaves turned, leaves gone, spring green, grass browned}
    vec4 seasonObj;    // c32: what is drawn: {kind of tree, its own number, how its green browns, needles}
    vec4 seasonSnow;   // c33: the snow: {lying 0..1, melting now, the spring thaw, on}
    vec4 snowObj;      // c34: what is drawn: {takes snow, its bottom (world y), its top, 0 ground 1 plant 2 object, 3 man, 4 vehicle}
    vec4 snowDirt;     // c35: a man's {snow lying, kneeling, mud lying, kneeling}; a vehicle's {mud, 0, 0, 0}
    vec4 seasonSnow2;  // c36: men and vehicles late in the winter: {tops' snow gone, slush, mud, a snowstorm at the start}
    vec4 snowMove;     // c37: a man's or vehicle's snow: {at the mission's start, settled since}
    vec4 objFade;      // c38: objects near as far as they are drawn: {gone from here, to here (0: none)}
};

uniform sampler2D tex0;
uniform sampler2D tex1;

in vec4 vColor;
in vec4 vSpecColor;
in vec2 vUV0;
in vec2 vUV1;
in float vFogTC;

uniform sampler2DArray shadowMap; // unit 2 — cascade depth-map array (unused unless shadowCtl.x>0.5)
in vec3 vWorldRel;
in vec3 vNormalW;
in vec3 vWorldAbs;
in vec4 vSnowRest; // (men and vehicles: the model's own snow data, attribute 3)
in vec4 vSnowBody; // (attribute 4)

out vec4 fragColor;

// Seasons' colours (Season.hpp): the date's (seasonScene) and what is drawn
// (seasonObj). A colour of the same brightness as c, of the hue of t
vec3 GpRetint(vec3 c, vec3 t) {
    const vec3 W = vec3(0.30, 0.59, 0.11);
    return t * (dot(c, W) / max(dot(t, W), 0.02));
}
float GpSeasonHash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
// how green a texel is (leaves and grass against twigs, bark and soil)
float GpGreenness(vec3 c) { return smoothstep(0.012, 0.07, c.g - 0.5 * (c.r + c.b)); }
// Leaves through the year: fresh in spring, turning in the fall by the kind of
// tree (each tree at its own pace, each leaf in turn), then brown and dead as
// they would fall (not a conifer's needles)
// (set when this texel's leaf has fallen: the caller discards it; bare
// trees and bushes in winter, as in the graphics build; the owner 12-09)
bool gpLeafGone = false;
vec3 GpSeasonFoliage(vec3 c, vec2 uv) {
    int kind = int(floor(seasonObj.x + 0.01));
    if (thermal.y > 0.5 || kind <= 1 || seasonObj.w > 0.5) return c;
    float own = seasonObj.y;
    // (the flowering cherry (7): its picture pink all over; its leaves green
    // but in its blossom (seasonObj.x's fraction), mid April to early May)
    if (kind == 7) {
        float blossom = clamp((seasonObj.x - 7.0) / 0.45, 0.0, 1.0);
        float pink = smoothstep(0.015, 0.08, 0.5 * (c.r + c.b) - c.g);
        if (pink > 0.0) c = mix(c, GpRetint(c, vec3(0.30, 0.56, 0.17)), pink * (1.0 - blossom));
    }
    float leafy = GpGreenness(c);
    if (leafy <= 0.0) return c;
    vec2 cell = floor(uv * 48.0); // (each leaf a cell of the texture, its own number)
    float w = GpSeasonHash(cell + 5.1);
    vec3 brown = vec3(0.45, 0.30, 0.14);
    float a = clamp(seasonScene.x * 1.35 - own * 0.35, 0.0, 1.0);
    if (a > 0.0) {
        vec3 yellow = vec3(0.80, 0.66, 0.16), golden = vec3(0.86, 0.55, 0.12), orange = vec3(0.84, 0.38, 0.08);
        vec3 red = vec3(0.64, 0.15, 0.07), russet = vec3(0.56, 0.33, 0.12);
        vec3 t;
        if (kind == 2 || kind == 8) t = mix(yellow, golden, w);
        else if (kind == 3) t = mix(brown, russet, w);
        else if (kind == 4) t = mix(orange, red, w * 0.7);
        else if (kind == 6) t = mix(red, brown, w);
        else t = own < 0.4 ? mix(yellow, golden, w) : own < 0.75 ? mix(orange, brown, w) : mix(red, orange, w);
        // (some leaves turn before the rest; the last ones on the tree are brown)
        float aLeaf = clamp(a * 1.4 - (1.0 - w) * 0.4, 0.0, 1.0);
        t = mix(t, brown, seasonScene.y * 0.6);
        c = mix(c, GpRetint(c, t) * 1.08, aLeaf * leafy);
    }
    // the leaves falling, the trees bare at their own pace, leaf by leaf (twigs
    // and branches stay); the last ones dead and a dull brown
    float dead = clamp(seasonScene.y * 1.2 - 0.1 + (own - 0.5) * 0.3, 0.0, 1.0);
    float v = GpSeasonHash(cell + 0.37);
    if (kind == 8) {
        // (a tall, narrow crown (poplars, firs the names miss): it keeps its
        // crown, a dark dull green-brown; with snow lying the whole crown alike
        // snow-dusted, its lighter texels (the clumps' tops) the most, by the
        // texture itself, not by leaf cells or cards (those came out patchy,
        // card by card; the owner 12-10). Without snow up to a third of its fine
        // texels thin out.)
        float snowy = seasonSnow.w > 0.5 ? smoothstep(0.03, 0.35, seasonSnow.x) * (1.0 - 0.7 * seasonSnow.y) : 0.0;
        float lumC = dot(c, vec3(0.30, 0.59, 0.11));
        float fineV = GpSeasonHash(floor(uv * 256.0) + 0.37);
        if (snowy < 0.05 && leafy > 0.35 && fineV < dead * 0.33) gpLeafGone = true;
        float dull = clamp(dead * 1.5, 0.0, 1.0);
        if (dull > 0.0) c = mix(c, GpRetint(c, vec3(0.24, 0.25, 0.16)) * 0.85, dull);
        if (snowy > 0.0) {
            vec3 sn = vec3(0.88, 0.90, 0.95) * (0.86 + 0.14 * fineV);
            float s = snowy * (0.42 + 0.4 * smoothstep(0.12, 0.5, lumC));
            c = mix(c, sn, clamp(s, 0.0, 0.85));
        }
    } else {
        if (leafy > 0.35 && v < dead * 1.02) gpLeafGone = true;
        if (dead > 0.0) c = mix(c, GpRetint(c, brown) * 0.85, leafy * clamp((dead * 1.02 - v) * 4.0 + dead * 0.5, 0.0, 1.0));
    }
    // spring: fresh, light green
    if (seasonScene.z > 0.0)
        c = mix(c, GpRetint(c, vec3(0.42, 0.78, 0.22)) * 1.1, seasonScene.z * leafy * 0.6);
    return c;
}
// grass and green ground through the year: browning in the fall, fresh in spring
vec3 GpSeasonGrass(vec3 c) {
    float k = seasonObj.z;
    if (thermal.y > 0.5 || k <= 0.0) return c;
    float g = GpGreenness(c);
    if (g <= 0.0) return c;
    c = mix(c, GpRetint(c, vec3(0.64, 0.56, 0.32)), seasonScene.w * k * g);
    if (seasonScene.z > 0.0) c = mix(c, GpRetint(c, vec3(0.42, 0.74, 0.24)), seasonScene.z * 0.78 * k * g);
    return c;
}
vec3 GpSeason(vec3 c, vec2 uv) { return seasonObj.x > 0.5 ? GpSeasonFoliage(c, uv) : GpSeasonGrass(c); }

// Snow lying (Season.hpp), ported from the graphics build on the campaign's
// renderer (the owner 12-08): on what faces up, the deeper the snow the steeper the
// slope it holds on (thin only on the flat, deep to about 60 degrees); patchy
// while thin, the texture's dark hollows first; clumps on a tree's and bush's
// tops; a building's roof, not its floors inside (no cover map here: on a
// tall object only its upper part); melting greyer and broken, the spring
// thaw taking the thin snow first, the drifts last. Not on men, vehicles,
// glass, the screen or through the FLIR.
float GpSnowNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = GpSeasonHash(i), b = GpSeasonHash(i + vec2(1.0, 0.0));
    float c = GpSeasonHash(i + vec2(0.0, 1.0)), d = GpSeasonHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
// Snow on men and vehicles (seasons port step 3, from the graphics build, the owner
// 12-09): by the model's own data (vSnowRest: 1 + his back or 5 his head,
// how much it faces up on the model as made, height above its bottom (10+
// what a man holds), inside; vSnowBody: his knees, elbows, hips, 4 + arm, or
// a wheel's offset from its middle with w 5), so it stays on the same parts
// however he is posed or the vehicle tilts. The snow it had at the mission's
// start (snowMove.x), more on its top while it stood still in falling snow
// (snowMove.y); its lowest part caked (boots, wheels, tracks), going to slush
// and mud late in the winter (seasonSnow2); his face and what he holds clean
// unless the mission began in a snowstorm.
float gpSnowLow = 0.0;
float GpSnowMoving(vec2 uv, float lum, vec3 n) {
    bool man = snowObj.w < 3.5;
    float S = snowMove.x;
    float accum = snowMove.y;
    float Slow = max(S, 0.45 * seasonSnow2.z);
    float snowK = man ? mix(0.45, 1.0, clamp(S + accum, 0.0, 1.0)) : 1.0;
    if (max(S, Slow) + accum <= 0.002) return 0.0;
    bool rest = vSnowRest.x > 0.5;
    float inside = rest ? clamp(vSnowRest.w, 0.0, 1.0) : 0.0;
    if (inside > 0.99) return 0.0;
    vec2 q = uv * 9.0;
    float nz = GpSnowNoise(q * 0.35) * 0.6 + GpSnowNoise(q * 2.7 + 3.0) * 0.4;
    float up = n.y;
    float restUp = vSnowRest.y;
    float Sup = min(1.0, S + accum);
    float thr = mix(0.80, 0.42, Sup);
    float slope = smoothstep(thr - 0.05, thr + 0.07, up + (nz - 0.5) * 0.14);
    if (rest) {
        float St = S * (1.0 - seasonSnow2.x);
        float thrS = man ? mix(0.62, 0.22, St) : mix(0.80, 0.42, St);
        float soft = man ? 0.22 : 0.06;
        float upR = restUp;
        float armR = 0.0;
        if (man) {
            float flag = vSnowRest.x;
            bool held = vSnowRest.z > 9.5;
            float headK = smoothstep(2.1, 4.9, flag);
            if (held) headK = 1.0;
            if (headK > 0.0) {
                snowK *= 1.0 - headK * (seasonSnow2.w < 0.5 ? 1.0 : 0.7);
                if (snowK <= 0.0) return 0.0;
            }
            upR = max(upR, clamp(min(flag, 2.0) - 1.0, 0.0, 1.0) * 0.6 * (1.0 - headK));
            armR = vSnowBody.w > 3.5 ? clamp(vSnowBody.w - 4.0, 0.0, 1.0) : 0.0;
        }
        slope = St > 0.002 ? smoothstep(thrS - soft, thrS + soft, upR + (nz - 0.5) * (man ? 0.3 : 0.14)) : 0.0;
        if (man) {
            slope *= mix(0.45, 1.0, smoothstep(0.35, 0.9, upR)) * mix(0.7, 1.0, nz);
            slope = mix(slope, smoothstep(thrS, thrS + 0.3, up + (nz - 0.5) * 0.3) * 0.35, armR);
        }
        if (accum > 0.0) {
            float SA = min(1.0, St + accum * 1.5);
            float thrA = man ? mix(0.62, 0.22, SA) : mix(0.80, 0.42, SA);
            slope = max(slope, smoothstep(thrA - soft, thrA + soft, mix(upR, up * 0.35, armR) + (nz - 0.5) * 0.14) * smoothstep(0.0, 0.15, accum));
        }
    }
    // its lowest part caked whichever way it faces (boots; wheels, tracks, skirts)
    {
        float rubber = 1.0 - smoothstep(0.12, 0.35, lum);
        float wheelR = rest && !man && vSnowBody.w > 4.5 ? min(length(vSnowBody.xy), 1.0) : -1.0;
        if (wheelR >= 0.0) rubber = smoothstep(0.62, 0.92, wheelR + (nz - 0.5) * 0.14);
        float top = man ? 0.06 + 0.12 * min(1.0, Slow + accum) : mix(0.28, 1.15, rubber);
        float above = rest ? vSnowRest.z : vWorldAbs.y - snowObj.y;
        float low = wheelR >= 0.0 ? mix(0.45, 1.0, rubber) : 1.0 - smoothstep(top, top + (man ? 0.15 : 0.35), above);
        float fine = GpSnowNoise(uv * 41.0 + 5.0);
        float caked = man ? low * smoothstep(0.3, 0.65, nz * 0.6 + fine * 0.4 + Slow * 0.25) * mix(0.75, 1.0, Slow) / max(snowK, 0.45)
                          : low * smoothstep(0.5, 0.8, nz * 0.6 + fine * 0.4 + Slow * 0.15 + rubber * 0.3) * mix(wheelR >= 0.0 ? 0.35 : 0.2, 0.8, rubber);
        gpSnowLow = caked * low / max(caked * low + slope * (1.0 - low), 1e-4);
        slope = mix(slope, caked, low);
    }
    float depth = smoothstep(0.0, 0.3, max(Sup, Slow) * 1.25 + (nz - 0.5) * 0.5 - (lum - 0.4) * 0.25);
    return clamp(slope * depth * snowK * (1.0 - inside), 0.0, 1.0);
}
// mud: dark wet earth, the texture's grain a little through it
vec3 GpMudColour(vec3 tex, vec2 uv) {
    float g = GpSnowNoise(uv * 31.0 + 7.0);
    return vec3(0.25, 0.20, 0.14) * (0.75 + 0.35 * g) * (0.9 + 0.2 * dot(tex, vec3(0.30, 0.59, 0.11)));
}
// a man's dirt from lying and kneeling, a military vehicle's mud low down
// (snowDirt): {snow, mud, wet} 0..1
vec3 GpBodyDirt(vec2 uv, float lum) {
    if (seasonSnow.w < 0.5 || thermal.y > 0.5 || snowObj.x < 0.5 || snowObj.w < 2.5 || vSnowRest.x < 0.5) return vec3(0.0);
    if (dot(vWorldRel, vWorldRel) <= 0.0) return vec3(0.0);
    if (vSnowRest.w > 0.99) return vec3(0.0); // (a vehicle's insides)
    float nz = GpSnowNoise(uv * 3.2) * 0.6 + GpSnowNoise(uv * 23.0 + 3.0) * 0.4;
    if (snowObj.w < 3.5) {
        if (vSnowBody.w < 1.5) return vec3(0.0);
        float hip = vSnowBody.w < 3.5 ? clamp(vSnowBody.w - 2.0, 0.0, 1.0) : 0.0;
        float lyingR = max(max(vSnowBody.x, vSnowBody.y), max(vSnowBody.z * 0.9, hip * 0.5));
        float kneelR = max(vSnowBody.y, vSnowBody.x * 0.2);
        float r = max(lyingR, kneelR);
        if (r < 0.02) return vec3(0.0);
        float v = r * 0.65 + nz * 0.45;
        vec2 amt = vec2(max(snowDirt.x * lyingR, snowDirt.y * kneelR) / max(r, 0.02),
                        max(snowDirt.z * lyingR, snowDirt.w * kneelR) / max(r, 0.02));
        vec2 cov = vec2(smoothstep(1.05 - amt.x * 0.6, 1.3 - amt.x * 0.6, v) * step(0.01, amt.x),
                        smoothstep(1.05 - amt.y * 0.6, 1.3 - amt.y * 0.6, v) * step(0.01, amt.y));
        cov.x *= 1.0 - 0.5 * max(seasonSnow2.y, seasonSnow2.z);
        return vec3(cov * smoothstep(0.08, 0.4, r) * 0.6, 0.0);
    }
    float wheelR = vSnowBody.w > 4.5 ? min(length(vSnowBody.xy), 1.0) : -1.0;
    float ring = wheelR >= 0.0 ? smoothstep(0.5, 0.62, wheelR) * (1.0 - smoothstep(0.74, 0.86, wheelR)) : 0.0;
    float thawWet = max(seasonSnow2.y, seasonSnow2.z);
    if (snowDirt.x <= 0.0) return vec3(0.0, 0.0, ring * thawWet * 0.8);
    float rubber = wheelR >= 0.0 ? smoothstep(0.62, 0.92, wheelR + (nz - 0.5) * 0.14) : 1.0 - smoothstep(0.12, 0.35, lum);
    float top = mix(0.28, 1.2, rubber);
    float low = wheelR >= 0.0 ? mix(0.45, 1.0, rubber) : 1.0 - smoothstep(top, top + 0.4, vSnowRest.z);
    float fine = GpSnowNoise(uv * 41.0 + 9.0);
    float m = low * smoothstep(0.45, 0.75, nz * 0.6 + fine * 0.4 + snowDirt.x * 0.25 + rubber * 0.2) * mix(wheelR >= 0.0 ? 0.35 : 0.2, 0.9, rubber);
    if (wheelR < 0.0) m *= 1.0 - smoothstep(0.55, 0.85, vSnowRest.y) * smoothstep(0.5, 0.9, vSnowRest.z);
    m = clamp(m * min(1.0, snowDirt.x * 1.4), 0.0, 1.0);
    float wet = wheelR >= 0.0 ? max(ring * min(1.0, snowDirt.x * 1.4), ring * thawWet) * 0.8
                              : (1.0 - smoothstep(top + 0.05, top + 0.55, vSnowRest.z)) * (1.0 - m) * min(1.0, snowDirt.x * 1.4) * 0.6;
    return vec3(0.0, m, wet);
}
float GpSnowCover(vec2 uv, float lum) {
    float S = seasonSnow.x;
    if (snowObj.w > 2.5) {
        if (seasonSnow.w < 0.5 || snowObj.x < 0.5 || thermal.y > 0.5) return 0.0;
        if (dot(vNormalW, vNormalW) < 0.25 || dot(vWorldRel, vWorldRel) <= 0.0) return 0.0;
        return GpSnowMoving(uv, lum, normalize(vNormalW));
    }
    if (seasonSnow.w < 0.5 || snowObj.x < 0.5 || S <= 0.002 || thermal.y > 0.5) return 0.0;
    if (dot(vNormalW, vNormalW) < 0.25 || dot(vWorldRel, vWorldRel) <= 0.0) return 0.0;
    vec3 n = normalize(vNormalW);
    vec3 wp = vWorldAbs;
    int kind = int(snowObj.w + 0.5);
    if (kind == 2) {
        // (a building: its roof; its floors inside are below its upper part)
        float H = snowObj.z - snowObj.y;
        if (H > 3.0 && wp.y - snowObj.y < max(2.2, 0.55 * H)) return 0.0;
    }
    bool plant = kind == 1;
    if (plant && int(floor(seasonObj.x + 0.01)) == 8) return 0.0; // (a tall narrow crown: its snow its own, GpSeasonFoliage)
    vec2 q = plant ? uv * 9.0 + seasonObj.y * 37.0 : wp.xz;
    float nz = GpSnowNoise(q * 0.35) * 0.6 + GpSnowNoise(q * 2.7 + 3.0) * 0.4;
    float cov;
    if (plant) {
        float clump = smoothstep(0.35, 0.75, GpSnowNoise(q * 0.7)) * smoothstep(0.2, 0.6, GpSnowNoise(q * 2.3 + 1.7)) * 0.8;
        cov = smoothstep(0.1, 0.6, n.y) * clump * smoothstep(0.05, 0.5, S) * 0.85;
    } else {
        float thr = mix(0.80, 0.42, S);
        float slope = smoothstep(thr - 0.05, thr + 0.07, n.y + (nz - 0.5) * 0.14);
        float depth = smoothstep(0.0, 0.3, S * 1.25 + (nz - 0.5) * 0.5 - (lum - 0.4) * 0.25);
        cov = slope * depth;
    }
    if (cov <= 0.0) return 0.0;
    if (seasonSnow.y > 0.0) cov *= 1.0 - seasonSnow.y * smoothstep(0.55, 0.85, nz + 0.3 * (1.0 - S));
    float thaw = seasonSnow.z;
    if (thaw > 0.0 && !plant) {
        float cn = GpSnowNoise(wp.xz * 0.11 + 11.0) * 0.6 + GpSnowNoise(wp.xz * 0.55 + 5.0) * 0.3 + nz * 0.1;
        float t = 0.05 + 0.75 * pow(thaw, 0.8);
        cov *= smoothstep(t, t + 0.08, cn);
    }
    return clamp(cov, 0.0, 1.0);
}
// none where there is next to nothing for it to lie on: a net's holes and thin
// half-clear threads, a leaf's edge, a fence's wire (it made a white film of them)
float GpSnowHolds(float alpha) {
    // (the ground's own, and a road's or a track's edge fading into it: all of it)
    bool flatOnGround = snowObj.w < 0.5 || (snowObj.w > 1.5 && snowObj.w < 2.5 && snowObj.z - snowObj.y < 0.5);
    return flatOnGround ? 1.0 : smoothstep(0.25, 0.85, alpha);
}
// the snow's own colour: a cold white, greyer as it melts, the texture's grain
// faintly through it
vec3 GpSnowColour(vec3 tex) {
    vec3 sn = vec3(0.90, 0.92, 0.96) * (0.93 + 0.14 * dot(tex, vec3(0.30, 0.59, 0.11)));
    if (snowObj.w > 2.5) {
        // (men and vehicles late in the winter: on top wet snow, low down slush then mud)
        float slushK = clamp(seasonSnow2.y * 1.6, 0.0, 1.0);
        vec3 top = mix(sn, sn * vec3(0.80, 0.81, 0.82), slushK);
        if (seasonSnow2.y + seasonSnow2.z > 0.0 && gpSnowLow > 0.0) {
            float g = dot(tex, vec3(0.30, 0.59, 0.11));
            vec3 c = mix(sn, vec3(0.50, 0.47, 0.42) * (0.9 + 0.2 * g), slushK);
            return mix(top, mix(c, vec3(0.25, 0.20, 0.14) * (0.8 + 0.3 * g), smoothstep(0.0, 0.3, seasonSnow2.z)), gpSnowLow);
        }
        return top;
    }
    return mix(sn, sn * vec3(0.78, 0.79, 0.80), seasonSnow.y * 0.6);
}
void main() {
    // No gl_FragDepth — see PSNormal.
    vec4 t0 = texture(tex0, vUV0);
    t0.rgb = GpSeasonGrass(t0.rgb); // (the season's colours)
    vec4 t1 = texture(tex1, vUV1);

    if (vFogTC < 0.0) discard;

    vec4 r0;
    r0.rgb = vColor.rgb * t0.rgb;
    r0.a = clamp((grassCoef1.a * 2.0 - 1.0) + t1.a, 0.0, 1.0);
    r0.rgb = clamp(r0.rgb * t1.rgb * 2.0, 0.0, 1.0);
    {
        float sc = GpSnowCover(vUV0, dot(t0.rgb, vec3(0.30, 0.59, 0.11))); // (the snow lying)
        if (sc > 0.0) r0.rgb = mix(r0.rgb, clamp(vColor.rgb * GpSnowColour(t0.rgb) * mix(vec3(1.0), t1.rgb * 2.0, 0.25), 0.0, 1.0), sc);
    }
    if (shadowCtl.x > 0.5) {
        // Tiered shadow maps: the first omniCount tiers are camera-centred spheres
        // (selected by 3D distance, so a caster in ANY direction around the player —
        // including behind the camera — casts into view); the rest are frustum
        // slices reaching the far view distance (selected by eye-depth). Pick the
        // tightest matching tier, then advance to the first tier whose projection is
        // in bounds (coverage fallthrough, so a too-tight near tier never drops the
        // shadow). 3x3-PCF the layer, cross-fade to the next tier over a band, fade
        // at the far edge, and dim by the fog factor so distant shadows aren't harsh.
        // cascadeCtl = {count, fadeRange, biasBase, omniCount}; cascadeSplits =
        // per-tier select distance (omni: sphere radius; frustum: far eye-depth).
        int nC = int(cascadeCtl.x);
        int omniN = int(cascadeCtl.w);
        float eyeDepth = dot(vWorldRel, camFwd.xyz);
        float dist3D = length(vWorldRel);
        int ci = nC;
        for (int i = 0; i < 4; ++i) {
            if (i >= nC) break;
            float metric = (i < omniN) ? dist3D : eyeDepth;
            if (metric <= cascadeSplits[i]) { ci = i; break; }
        }
        if (ci < nC) {
            float ts = shadowCtl.w;
            float prevEdge = (ci > 0) ? cascadeSplits[ci - 1] : 0.0;
            float ciMetric = (ci < omniN) ? dist3D : eyeDepth;
            float band = (cascadeSplits[ci] - prevEdge) * 0.15;
            float bw = (ci + 1 < nC) ? clamp((ciMetric - (cascadeSplits[ci] - band)) / max(band, 0.001), 0.0, 1.0) : 0.0;
            float litSum = 0.0;
            float wSum = 0.0;
            for (int p = 0; p < 4; ++p) {
                int c = ci + p;
                if (c >= nC) break;
                // p0 = primary, p1 = blend partner; while nothing has covered yet a
                // later p force-samples the next looser tier (coverage fallthrough).
                float w = (p == 0) ? (1.0 - bw) : ((wSum <= 0.0) ? 1.0 : ((p == 1) ? bw : 0.0));
                if (w <= 0.0) continue;
                vec4 cp = cascadeVP[c] * vec4(vWorldRel, 1.0);
                vec3 sc = cp.xyz / cp.w;
                vec2 suv = sc.xy * 0.5 + 0.5;
                if (suv.x > 0.0 && suv.x < 1.0 && suv.y > 0.0 && suv.y < 1.0 && sc.z > 0.0 && sc.z < 1.0) {
                    float bias = cascadeCtl.z * float(c + 1) * float(c + 1);
                    float lit = 0.0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            lit += (sc.z - bias > texture(shadowMap, vec3(suv + vec2(float(dx), float(dy)) * ts, float(c))).r) ? 0.0 : 1.0;
                    litSum += w * (lit / 9.0);
                    wSum += w;
                }
            }
            if (wSum > 0.0) {
                float lit = litSum / wSum;
                float lastSplit = cascadeSplits[nC - 1];
                float fade = clamp((lastSplit - eyeDepth) / max(cascadeCtl.y, 0.001), 0.0, 1.0);
                float strength = (1.0 - lit) * fade * clamp(vFogTC, 0.0, 1.0); // dimmer in fog / far
                r0.rgb *= mix(1.0, shadowCtl.z, strength);
            }
        }
    }
    r0.a = clamp(grassCoef2.a * r0.a * 2.0, 0.0, 1.0);

    if (alphaRef.z > 0.5) {
        // Alpha-to-coverage: sharpen alpha around the cutout threshold so the
        // MSAA resolve grades sub-pixel cutout features (fence wire, foliage)
        // instead of the hard test keeping or killing the whole pixel.
        float cov = clamp((r0.a - alphaRef.x) / max(fwidth(r0.a), 1e-4) + 0.5, 0.0, 1.0);
        if (cov <= 0.0) discard;
        r0.a = cov;
    } else if (r0.a - alphaRef.x * alphaRef.y < 0.0) discard;

    r0.rgb = mix(fogColor.rgb, r0.rgb, vFogTC);
    fragColor = alphaRef.w > 0.5 ? vec4(1.0, 0.0, 0.0, 1.0) : r0;
}
)";

// PSWater — bump-mapped water with specular from light direction
static const char s_psWaterGLSL[] = R"(#version 330 core
layout(std140) uniform PSConstants {
    vec4 fogColor;
    vec4 alphaRef;    // c1: shared slot; water reads only .w (flatDebug)
    vec4 shadowCtl;   // c2: {enable, bias, darkness, texelSize}
    vec4 constColor;  // c3: per-object IsColored tint (unused by water)
    vec4 lightDir;
    vec4 grassCoef1;
    vec4 grassCoef2;
    vec4 rgbEyeCoef;
};

uniform sampler2D tex0;
uniform sampler2D tex1;

in vec4 vColor;
in vec4 vSpecColor;
in vec2 vUV0;
in vec2 vUV1;
in float vFogTC;

uniform sampler2DArray shadowMap; // unit 2 — cascade depth-map array (unused unless shadowCtl.x>0.5)
in vec3 vWorldRel;

out vec4 fragColor;

void main() {
    vec4 t0 = texture(tex0, vUV0);
    vec4 t1 = texture(tex1, vUV1);
    vec3 bumpNormal = -(t1.xyz * 2.0 - 1.0);
    float spec = clamp(dot(lightDir.xyz, bumpNormal), 0.0, 1.0);
    vec4 r0 = vColor * t0;
    r0.rgb += spec;
    r0.rgb = mix(fogColor.rgb, r0.rgb, vFogTC);
    fragColor = alphaRef.w > 0.5 ? vec4(1.0, 0.0, 0.0, 1.0) : r0;
}
)";

// VSShadow — minimal transform for shadow draws.  No lighting, no specular,
// no fog calculation.  Vertex colour is sourced directly from material.diffuse
// (matches DX8 with-D3DRS_LIGHTING-FALSE behaviour for shadows).  vUV0 carries
// the cutout texture coords so PSShadow can alpha-test through leaf gaps.
static const char s_vsShadowGLSL[] = R"(#version 330 core
layout(std140) uniform VSConstants {
    mat4 proj;          // c0-c3
    mat4 view;          // c4-c7
    mat4 world;         // c8-c11
    vec4 sunDir;        // c12
    vec4 ambient;       // c13
    vec4 diffuse;       // c14
    vec4 emissive;      // c15
    vec4 fogParam;      // c16
    vec4 camPos;        // c17
    vec4 specular;      // c18
    vec4 specEn;        // c19
    vec4 sunEn;         // c20
    vec4 vpScale;       // c21 — VSScreen only, declared for layout parity
    vec4 _pad22;
    vec4 _pad23;
    mat4 texMat0;       // c24-c27
    mat4 texMat1;       // c28-c31
    vec4 texCtrl;       // c32
};

// Per-instance world matrices (perf effort 08). Plain glDrawElements has
// gl_InstanceID == 0, so slot 0 carries the classic single world matrix
// and non-instanced draws are unchanged.
layout(std140) uniform WorldInstances {
    mat4 worldArr[256];
};

layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;

out vec4 vColor;
out vec4 vSpecColor;
out vec2 vUV0;
out vec2 vUV1;
out float vFogTC;
out vec3 vWorldRel;

void main() {
    vec4 worldPos = worldArr[gl_InstanceID] * vec4(pos, 1.0);
    gl_Position   = proj * view * worldPos;
    vColor        = diffuse;        // unlit — direct from material.diffuse
    vSpecColor    = vec4(0.0);
    vUV0          = (texCtrl.x > 0.5) ? (texMat0 * vec4(uv, 0, 1)).xy : uv;
    vUV1          = vUV0;
    vFogTC        = 1.0;            // shadows ignore fog (DX8 D3DRS_FOGENABLE=FALSE)
    vWorldRel     = vec3(0.0);     // shadow casters aren't shadow-mapped receivers
}
)";

// PSShadow — alpha-cutout discard, output constant black + vColor.a,
// for the per-poly shadow blend path.
static const char s_psShadowGLSL[] = R"(#version 330 core
layout(std140) uniform PSConstants {
    vec4 fogColor;
    vec4 alphaRef;      // {ref, enabled, 0, 0}
    vec4 shadowCtl;   // c2: {enable, bias, darkness, texelSize}
    vec4 constColor; // c3: per-object IsColored tint (white = no-op)
    vec4 _pad4;
    vec4 _pad5;
    vec4 _pad6;
    vec4 rgbEyeCoef;
};

uniform sampler2D tex0;

in vec4 vColor;
in vec2 vUV0;

uniform sampler2DArray shadowMap; // unit 2 — cascade depth-map array (unused unless shadowCtl.x>0.5)
in vec3 vWorldRel;

out vec4 fragColor;

void main() {
    // Force late tests via gl_FragDepth — KEPT even with Phase 3's
    // REPLACE 0xFF stencil.  Reason: REPLACE is idempotent across
    // overlapping shadow casters, but NOT across alpha-cutout discard.
    // If early-Z let stencil REPLACE 0xFF fire before the FS discard,
    // foliage leaf gaps would phantom-stamp the stencil mask, and
    // EndShadowPass's fullscreen darken would shadow those gaps.
    // Forcing late tests via gl_FragDepth makes discard properly
    // suppress the stencil write.
    gl_FragDepth = gl_FragCoord.z;

    float a = vColor.a * texture(tex0, vUV0).a;
    if (a - alphaRef.x * alphaRef.y < 0.0) discard;

    fragColor = vec4(0.0, 0.0, 0.0, a);
}
)";

// PSFlat — vertex color passthrough (no texture)
static const char s_psFlatGLSL[] = R"(#version 330 core
in vec4 vColor;
uniform sampler2DArray shadowMap; // unit 2 — cascade depth-map array (unused unless shadowCtl.x>0.5)
in vec3 vWorldRel;

out vec4 fragColor;

void main() {
    fragColor = vColor;
}
)";

// Optional override directory for hot-reload.  Set via --shader-override-dir.
// When set, CompileGLShader looks for `<dir>/<name>.glsl` and prefers its
// contents over the inline `source` argument.  Empty / not-set = use inline
// source as the only path (release behaviour).
static std::string s_shaderOverrideDir;

void SetShaderOverrideDir(const std::string& dir)
{
    s_shaderOverrideDir = dir;
    if (!dir.empty())
        LOG_INFO(Graphics, "GL33: shader override dir = '{}'", dir);
}

// Returns true if an override file was loaded (out=its contents).
// Returns false on any miss / read failure (out untouched).
static bool TryLoadShaderOverride(const char* name, std::string& out)
{
    if (s_shaderOverrideDir.empty())
        return false;
    std::filesystem::path p = std::filesystem::path(s_shaderOverrideDir) / (std::string(name) + ".glsl");
    std::ifstream f(p, std::ios::binary);
    if (!f)
        return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    LOG_INFO(Graphics, "GL33: shader override loaded — {} ({} bytes)", p.string(), out.size());
    return true;
}

static GLuint CompileGLShader(GLenum type, const char* source, const char* name)
{
    std::string overrideSource;
    if (TryLoadShaderOverride(name, overrideSource))
        source = overrideSource.c_str();

    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint status = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (!status)
    {
        char log[1024];
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        LOG_ERROR(Graphics, "GL33: Shader compile error [{}]: {}", name, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint LinkGLProgram(GLuint vs, GLuint fs, const char* name)
{
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);

    GLint status = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &status);
    if (!status)
    {
        char log[1024];
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        LOG_ERROR(Graphics, "GL33: Program link error [{}]: {}", name, log);
        glDeleteProgram(program);
        return 0;
    }
    LOG_DEBUG(Graphics, "GL33: Shader program [{}] OK", name);
    return program;
}

static float s_vsShadow[332] = {}; // 83 vec4 slots — through SlotLightVP (c66-c69), the sway's (c70-c76), the hot spots' (c77-c82)
static float s_psShadow[156] = {}; // 39 vec4 slots (c28-c30 the cockpit screens, c31-c32 the seasons' colours, c33-c37 the snow, c38 the far objects' fade) — c8-c23 cascadeVP[4], c24 splits, c25 ctl, c26 camFwd, c27 thermal

static GLuint s_vsUBO = 0;
static GLuint s_worldUBO = 0;
static GLuint s_psUBO = 0;

void EngineGL33::FlushVSConstants()
{
    if (!s_vsUBO)
        return;
    // glBindBufferBase is sticky — done once at UBO creation in
    // InitVertexShaders.  Per-flush we only update buffer contents.
    glBindBuffer(GL_UNIFORM_BUFFER, s_vsUBO);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(s_vsShadow), s_vsShadow);
}

void EngineGL33::FlushPSConstants()
{
    if (!s_psUBO)
        return;
    // EmitDraw flushes per draw call but PS-side constants rarely change
    // between draws of the same section run — skip the 432-byte upload when
    // the shadow copy matches what the current UBO already holds (a memcmp is
    // ~50 ns vs a glBufferSubData with implicit-sync risk on an in-use buffer).
    // Alt+Enter/reset recreates s_psUBO; the new buffer starts empty even when
    // the CPU shadow copy has not changed, so the cache must be keyed by UBO id.
    static float s_psUploaded[sizeof(s_psShadow) / sizeof(float)] = {};
    static bool s_psEverUploaded = false;
    static GLuint s_psUploadedUBO = 0;
    if (s_psEverUploaded && s_psUploadedUBO == s_psUBO && memcmp(s_psUploaded, s_psShadow, sizeof(s_psShadow)) == 0)
        return;
    glBindBuffer(GL_UNIFORM_BUFFER, s_psUBO);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(s_psShadow), s_psShadow);
    memcpy(s_psUploaded, s_psShadow, sizeof(s_psShadow));
    s_psEverUploaded = true;
    s_psUploadedUBO = s_psUBO;
}

void EngineGL33::UploadPSConstant(int reg, const float* data)
{
    memcpy(s_psShadow + reg * 4, data, 16);
    FlushPSConstants();
}

// Compiled VS objects (GLuint shader IDs, reused across programs)
static GLuint s_vsScreenObj = 0;
static GLuint s_vsTransformObj = 0;
static GLuint s_vsShadowObj = 0;

void EngineGL33::InitVertexShaders()
{
    s_vsScreenObj = CompileGLShader(GL_VERTEX_SHADER, s_vsScreenGLSL, "vsScreen");
    s_vsTransformObj = CompileGLShader(GL_VERTEX_SHADER, s_vsTransformGLSL, "vsTransform");
    s_vsShadowObj = CompileGLShader(GL_VERTEX_SHADER, s_vsShadowGLSL, "vsShadow");

    // Bind the VS UBO to base 0 once; subsequent FlushVSConstants only
    // update buffer contents.
    glGenBuffers(1, &s_vsUBO);
    glBindBuffer(GL_UNIFORM_BUFFER, s_vsUBO);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(s_vsShadow), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, s_vsUBO);

    // WorldInstances array UBO (binding 2) — 256 mat4 = 16 KB, the GL 3.3
    // minimum guaranteed UBO size. Slot 0 = the classic per-draw world
    // matrix; instanced batches fill 0..N-1.
    glGenBuffers(1, &s_worldUBO);
    glBindBuffer(GL_UNIFORM_BUFFER, s_worldUBO);
    glBufferData(GL_UNIFORM_BUFFER, 256 * 64, nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 2, s_worldUBO);

    _vertexShaderSel = VSNone;
}

void EngineGL33::DeinitVertexShaders()
{
    if (s_vsScreenObj)
    {
        glDeleteShader(s_vsScreenObj);
        s_vsScreenObj = 0;
    }
    if (s_vsTransformObj)
    {
        glDeleteShader(s_vsTransformObj);
        s_vsTransformObj = 0;
    }
    if (s_vsShadowObj)
    {
        glDeleteShader(s_vsShadowObj);
        s_vsShadowObj = 0;
    }
    if (s_vsUBO)
    {
        glDeleteBuffers(1, &s_vsUBO);
        s_vsUBO = 0;
    }
}

void EngineGL33::SelectVertexShader(VertexShaderID vs)
{
    if (_vertexShaderSel == vs)
        return;
    _vertexShaderSel = vs;
    // Switch VAO to match vertex layout (like D3D11 switches input layout).
    // VSShadow uses the same mesh-vertex layout as VSTransform.
    GL33Bind::Vao(vs == VSScreen ? _vaoScreen : _vaoMesh);
    // Rebind combined program for the new VS
    DoSelectPixelShader(_pixelShaderSel, _pixelShaderModeSel, _pixelShaderSpecularSel);
}

void EngineGL33::UploadVSScreenConstants()
{
    float vpScale[4] = {2.0f / _w, 2.0f / _h, 0, 0};
    memcpy(s_vsShadow + VSConst::SlotVpScale * 4, vpScale, 16);
    FlushVSConstants();
}

FrameState EngineGL33::BuildFrameState(Camera* camera, LightSun* sun, int bias, const Color& fogColor, bool sunEnabled)
{
    FrameState frame = {};

    ConvertMatrix(frame.view, camera->InverseScaled());
    frame.view._41 = 0;
    frame.view._42 = 0;
    frame.view._43 = 0;

    int projBias = _canZBias ? 0 : bias;
    ConvertProjectionMatrix(frame.projection, camera->ProjectionNormal(), projBias);

    Vector3 pos = camera->Position();
    frame.cameraPos[0] = static_cast<float>(pos.X());
    frame.cameraPos[1] = static_cast<float>(pos.Y());
    frame.cameraPos[2] = static_cast<float>(pos.Z());

    frame.viewport[0] = 0;
    frame.viewport[1] = 0;
    frame.viewport[2] = static_cast<float>(_w);
    frame.viewport[3] = static_cast<float>(_h);

    // Fog parameters — use the scene's actual fog range (driven by weather /
    // rain / clamp), matching what D3D8 set D3DRS_FOGSTART/END from and the
    // per-vertex Fog8/SkyFog8 tables.
    float wFogStart = camera->ClipNear();
    float wFogEnd = camera->ClipFar();
    if (GScene)
    {
        wFogStart = GScene->GetFogMinRange();
        wFogEnd = GScene->GetFogMaxRange();
    }
    float fogInvRange = (wFogEnd > wFogStart) ? 1.0f / (wFogEnd - wFogStart) : 0.0f;
    frame.fogParams[0] = wFogStart;
    frame.fogParams[1] = fogInvRange;
    frame.fogParams[2] = 1.0f; // enabled
    frame.fogParams[3] = 0;

    frame.fogColor[0] = fogColor.R();
    frame.fogColor[1] = fogColor.G();
    frame.fogColor[2] = fogColor.B();
    frame.fogColor[3] = 1.0f;

    Vector3 dir = sun->Direction();
    frame.sunDir[0] = dir.X();
    frame.sunDir[1] = dir.Y();
    frame.sunDir[2] = dir.Z();
    frame.sunDir[3] = 0;
    frame.sunEnabled = sunEnabled;

    return frame;
}

PassState EngineGL33::BuildPassState(const FrameState& frame, PassId passId)
{
    PassState ps;
    ps.projection = frame.projection;

    switch (passId)
    {
        case PassId::Opaque:
            ps.depthMode = DepthModeV4::Normal;
            ps.blendMode = BlendModeV4::Opaque;
            ps.fogMode = FogMode::Enabled;
            ps.shaderPipeline = VSTransform;
            break;

        case PassId::Cutout:
            ps.depthMode = DepthModeV4::Normal;
            ps.blendMode = BlendModeV4::Opaque;
            ps.fogMode = FogMode::Enabled;
            ps.shaderPipeline = VSTransform;
            ps.passFlags = 1;
            break;

        case PassId::Transparent:
            ps.depthMode = DepthModeV4::ReadOnly;
            ps.blendMode = BlendModeV4::AlphaBlend;
            ps.fogMode = FogMode::Enabled;
            ps.shaderPipeline = VSTransform;
            break;

        case PassId::Shadow:
            ps.depthMode = DepthModeV4::Shadow;
            ps.blendMode = BlendModeV4::Shadow;
            ps.fogMode = FogMode::Disabled;
            ps.shaderPipeline = VSTransform;
            break;

        case PassId::Light:
            ps.depthMode = DepthModeV4::ReadOnly;
            ps.blendMode = BlendModeV4::Additive;
            ps.fogMode = FogMode::Disabled;
            ps.shaderPipeline = VSTransform;
            break;

        case PassId::OnSurface:
            ps.depthMode = DepthModeV4::Normal;
            ps.blendMode = BlendModeV4::Opaque;
            ps.fogMode = FogMode::Enabled;
            ps.shaderPipeline = VSTransform;
            break;

        case PassId::Cockpit:
            ps.depthMode = DepthModeV4::Normal;
            ps.blendMode = BlendModeV4::Opaque;
            ps.fogMode = FogMode::Disabled;
            ps.shaderPipeline = VSTransform;
            break;

        case PassId::Sky:
            ps.depthMode = DepthModeV4::Disabled;
            ps.blendMode = BlendModeV4::Opaque;
            ps.fogMode = FogMode::Disabled;
            ps.shaderPipeline = VSTransform;
            break;

        case PassId::Water:
            ps.depthMode = DepthModeV4::Normal;
            ps.blendMode = BlendModeV4::Opaque;
            ps.fogMode = FogMode::Enabled;
            ps.shaderPipeline = VSTransform;
            break;

        case PassId::ScreenSpace:
            ps.depthMode = DepthModeV4::Disabled;
            ps.blendMode = BlendModeV4::AlphaBlend;
            ps.fogMode = FogMode::Disabled;
            ps.shaderPipeline = VSScreen;
            break;
    }

    return ps;
}

void EngineGL33::UploadVSProjection(const FrameState& frame)
{
    memcpy(s_vsShadow + VSConst::SlotProj * 4, &frame.projection, 64);
    FlushVSConstants();
}

void EngineGL33::UpdateShadowMapLitState()
{
    // PS UBO: shadowCtl c2 {enable, 0, darkness, texelSize}; cascadeVP[4] c8-c23;
    // cascadeSplits c24 (per-tier select distance: a camera 3D radius for the first
    // omniCount omni tiers, a far eye-depth for frustum tiers); cascadeCtl c25
    // {count, fadeRange, biasBase, omniCount}; camFwd c26. Disabled default keeps
    // count 0 / darkness 1.0 (no change), so the gate is doubly safe.
    float ctl[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    float splits[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float cascadeCtl[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float camFwd[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    if (_shadowTuning.enabled && _shadowMapActive && _shadowMapTex && _shadowCascades > 0)
    {
        ctl[0] = 1.0f; // enable the per-fragment shadow test
        // Lit-colour multiplier where shadowed, faded toward 1.0 (no shadow) as the
        // sun sets: full darkness in daylight, none at night. _shadowSunFactor is 1
        // by day, 0 at night (Scene drives it from the sun's NightEffect).
        ctl[2] = 1.0f - _shadowSunFactor * (1.0f - _shadowTuning.darkness);
        ctl[3] = (_shadowMapRes > 0) ? (1.0f / static_cast<float>(_shadowMapRes)) : 0.0f; // PCF texel size
        cascadeCtl[0] = static_cast<float>(_shadowCascades);
        cascadeCtl[1] = _shadowTuning.fadeRange;
        cascadeCtl[2] = _shadowTuning.biasBase;
        cascadeCtl[3] = static_cast<float>(_shadowOmniCount); // leading omni (distance-selected) tiers
        for (int i = 0; i < _shadowCascades && i < 4; i++)
        {
            splits[i] = _shadowSplits[i];
        }
        camFwd[0] = _shadowCamFwd[0];
        camFwd[1] = _shadowCamFwd[1];
        camFwd[2] = _shadowCamFwd[2];
        memcpy(s_psShadow + 8 * 4, _shadowMapVP, sizeof(float) * 16 * _shadowCascades);
        GL33Bind::ActiveUnit(2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, _shadowMapTex);
        GL33Bind::ActiveUnit(0);
    }
    memcpy(s_psShadow + 2 * 4, ctl, 16);
    memcpy(s_psShadow + 24 * 4, splits, 16);
    memcpy(s_psShadow + 25 * 4, cascadeCtl, 16);
    memcpy(s_psShadow + 26 * 4, camFwd, 16);
    FlushPSConstants();
}

void EngineGL33::UploadVSViewConstants(const FrameState& frame)
{
    memcpy(s_vsShadow + VSConst::SlotView * 4, &frame.view, 64);
    memcpy(s_vsShadow + VSConst::SlotSunDir * 4, frame.sunDir, 16);
    memcpy(s_vsShadow + VSConst::SlotCamPos * 4, frame.cameraPos, 12);
    s_vsShadow[VSConst::SlotCamPos * 4 + 3] = 0;
    float sunEn[4] = {frame.sunEnabled ? 1.0f : 0.0f, 0, 0, 0};
    memcpy(s_vsShadow + VSConst::SlotSunEn * 4, sunEn, 16);
    FlushVSConstants();
}

void EngineGL33::UploadWorldInstances(const float* matrices, int count)
{
    if (!s_worldUBO || count <= 0)
        return;
    if (count > 256)
        count = 256;
    glBindBuffer(GL_UNIFORM_BUFFER, s_worldUBO);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, count * 64, matrices);
}

// The hot spots (c77..c82), only when they changed.
void EngineGL33::UploadVSHot(const float hot[24])
{
    if (memcmp(s_vsShadow + 77 * 4, hot, 24 * 4) == 0)
    {
        return;
    }
    memcpy(s_vsShadow + 77 * 4, hot, 24 * 4);
    if (s_vsUBO)
    {
        glBindBuffer(GL_UNIFORM_BUFFER, s_vsUBO);
        glBufferSubData(GL_UNIFORM_BUFFER, 77 * 16, 24 * 4, hot);
    }
}

// What air moves the cloth of what is drawn (c23).
void EngineGL33::UploadVSCloth(const float cloth[4])
{
    if (memcmp(s_vsShadow + 23 * 4, cloth, 16) == 0)
    {
        return;
    }
    memcpy(s_vsShadow + 23 * 4, cloth, 16);
    if (s_vsUBO)
    {
        glBindBuffer(GL_UNIFORM_BUFFER, s_vsUBO);
        glBufferSubData(GL_UNIFORM_BUFFER, 23 * 16, 16, cloth);
    }
}

// The vegetation's sway (c22: what is drawn; c70..c76: the scene's), only
// what changed uploaded.
void EngineGL33::UploadVSSway(const float draw[4], const float scene[28])
{
    const bool drawChanged = memcmp(s_vsShadow + 22 * 4, draw, 16) != 0;
    const bool sceneChanged = memcmp(s_vsShadow + 70 * 4, scene, 28 * 4) != 0;
    if (!drawChanged && !sceneChanged)
    {
        return;
    }
    memcpy(s_vsShadow + 22 * 4, draw, 16);
    memcpy(s_vsShadow + 70 * 4, scene, 28 * 4);
    if (s_vsUBO)
    {
        glBindBuffer(GL_UNIFORM_BUFFER, s_vsUBO);
        if (drawChanged)
        {
            glBufferSubData(GL_UNIFORM_BUFFER, 22 * 16, 16, draw);
        }
        if (sceneChanged)
        {
            glBufferSubData(GL_UNIFORM_BUFFER, 70 * 16, 28 * 4, scene);
        }
    }
}

void EngineGL33::UploadVSWorldMatrix(const float worldMatrix[16])
{
    memcpy(s_vsShadow + VSConst::SlotWorld * 4, worldMatrix, 64);
    // Shaders read the world matrix from WorldInstances slot 0 (effort 08);
    // the VSConstants world member stays as std140 padding.
    if (s_worldUBO)
    {
        glBindBuffer(GL_UNIFORM_BUFFER, s_worldUBO);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, 64, worldMatrix);
        return;
    }
    // Per-draw path: only the world matrix changed — upload its 64 bytes
    // instead of the whole 1120-byte block (5k draws/frame at high view
    // distance made the full flush the dominant submission cost). Other
    // writers (materials, lights, cascade VPs) still flush the full block.
    if (!s_vsUBO)
        return;
    glBindBuffer(GL_UNIFORM_BUFFER, s_vsUBO);
    glBufferSubData(GL_UNIFORM_BUFFER, VSConst::SlotWorld * 4 * sizeof(float), 64, s_vsShadow + VSConst::SlotWorld * 4);
}

void EngineGL33::UploadVSMaterialConstants(const TLMaterial& mat, bool sunEnabled)
{
    LightSun* sun = GScene->MainLight();

    Color dif = sun->Diffuse() * mat.diffuse;
    Color amb = sun->Ambient() * mat.ambient + sun->Diffuse() * mat.forcedDiffuse;

    float ambient[4] = {amb.R(), amb.G(), amb.B(), amb.A()};
    float diffuse[4] = {dif.R(), dif.G(), dif.B(), dif.A()};
    // (the inside the camera is in, lit evenly at night: SetInteriorGlow)
    // (its own glow, a shining face's, put out: the interior lit by the glow
    // alone, evenly; the owner 11-22, parts of the M1s' insides stayed lit white)
    const bool glowOn = _interiorGlow[0] + _interiorGlow[1] + _interiorGlow[2] > 0;
    float emissive[4] = {glowOn ? _interiorGlow[0] : mat.emmisive.R(), glowOn ? _interiorGlow[1] : mat.emmisive.G(),
                         glowOn ? _interiorGlow[2] : mat.emmisive.B(), mat.emmisive.A()};

    memcpy(s_vsShadow + VSConst::SlotAmbient * 4, ambient, 16);
    memcpy(s_vsShadow + VSConst::SlotDiffuse * 4, diffuse, 16);
    memcpy(s_vsShadow + VSConst::SlotEmissive * 4, emissive, 16);

    Color specCol = sun->Diffuse() * mat.specular;
    float spec[4] = {specCol.R(), specCol.G(), specCol.B(), static_cast<float>(mat.specularPower)};
    float specEn[4] = {mat.specularPower > 0 ? 1.0f : 0.0f, 0, 0, 0};

    memcpy(s_vsShadow + VSConst::SlotSpecular * 4, spec, 16);
    memcpy(s_vsShadow + VSConst::SlotSpecEn * 4, specEn, 16);
    FlushVSConstants();
}

// Upload the active local (point) lights for per-vertex night illumination.
// Diffuse/ambient are pre-scaled by NightEffect so daytime contributes nothing.
// Positions are stored camera-relative to match the VS world transform, which
// subtracts the camera position (PrepareMeshTLImpl camera-relative rendering).
void EngineGL33::UploadVSLights(const LightList& lights, const TLMaterial& mat, float nightEffect)
{
    const float* camPos = _frameState.cameraPos;
    int n = 0;
    if (nightEffect > 0.0f)
    {
        // Match the legacy ConvertLight: diffuse/ambient are scaled by NightEffect
        // and modulated by the material, so the per-vertex contribution lands in
        // the same space as the sun term (which also folds in mat.diffuse).
        Color matDif = mat.diffuse * nightEffect;
        Color matAmb = mat.ambient * nightEffect;
        for (int i = 0; i < lights.Size() && n < VSConst::MaxLocalLights; i++)
        {
            Light* light = lights[i];
            if (!light)
                continue;
            LightDescription desc;
            light->GetDescription(desc);
            bool isSpot = desc.type == LTSpotLight;
            if (desc.type != LTPoint && !isSpot)
                continue; // point + spot lights; directional (sun) handled separately

            float* p = s_vsShadow + (VSConst::SlotLightPos + n) * 4;
            p[0] = desc.pos.X() - camPos[0];
            p[1] = desc.pos.Y() - camPos[1];
            p[2] = desc.pos.Z() - camPos[2];
            p[3] = desc.startAtten;

            float* dir = s_vsShadow + (VSConst::SlotLightDir + n) * 4;
            Vector3 beam = desc.dir;
            beam.Normalize();
            dir[0] = beam.X();
            dir[1] = beam.Y();
            dir[2] = beam.Z();
            // (w: 0 a point light, 2 a stock spotlight, else its own cone's
            // outer cos^2, the inner in the diffuse's w)
            const bool ownCone = isSpot && desc.coneOuter > 0;
            dir[3] = !isSpot ? 0.0f : ownCone ? Square(std::cos(desc.coneOuter)) : 2.0f;

            Color dif = desc.diffuse * matDif;
            float* df = s_vsShadow + (VSConst::SlotLightDiffuse + n) * 4;
            df[0] = dif.R();
            df[1] = dif.G();
            df[2] = dif.B();
            df[3] = ownCone ? Square(std::cos(desc.coneInner)) : 0.0f;

            Color amb = desc.ambient * matAmb;
            float* am = s_vsShadow + (VSConst::SlotLightAmbient + n) * 4;
            am[0] = amb.R();
            am[1] = amb.G();
            am[2] = amb.B();
            am[3] = 0.0f;

            n++;
        }
    }
    s_vsShadow[VSConst::SlotLightCount * 4] = static_cast<float>(n);
    FlushVSConstants();
}

void EngineGL33::UploadVSTexGenConstants(TexGenMode mode)
{
    static const float identity[16] = {
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    static const float matTrans32[16] = {
        32, 0, 0, 0, 0, 32, 0, 0, 0, 0, 32, 0, 0, 0, 0, 1,
    };
    static const float matTrans64[16] = {
        64, 0, 0, 0, 0, 64, 0, 0, 0, 0, 64, 0, 0, 0, 0, 1,
    };

    if (mode == TGFixed || mode == TGNone)
    {
        float texCtrl[4] = {0, 0, 0, 0};
        memcpy(s_vsShadow + VSConst::SlotTexCtrl * 4, texCtrl, 16);
    }
    else if (mode == TGDetail || mode == TGGrass)
    {
        float texCtrl[4] = {0, 1, 0, 0};
        memcpy(s_vsShadow + VSConst::SlotTexCtrl * 4, texCtrl, 16);
        memcpy(s_vsShadow + VSConst::SlotTexMat1 * 4, matTrans32, 4 * 16);
    }
    else if (mode == TGWater)
    {
        float move[16];
        memcpy(move, identity, sizeof(move));
        float zoomAndMove[16];
        memcpy(zoomAndMove, matTrans64, sizeof(zoomAndMove));

        float mw1 = sin(Glob.time.toFloat() * 0.04f);
        float mw2 = fastFmod(Glob.time.toFloat() * 0.3f + sin(Glob.time.toFloat() * 0.5f) * 0.5f, 2.0f);

        move[8] = mw1 * 0.5f;
        move[9] = mw1;
        zoomAndMove[8] = mw2 * 0.5f;
        zoomAndMove[9] = mw2;

        float texCtrl[4] = {1, 1, 0, 0};
        memcpy(s_vsShadow + VSConst::SlotTexCtrl * 4, texCtrl, 16);
        memcpy(s_vsShadow + VSConst::SlotTexMat0 * 4, move, 4 * 16);
        memcpy(s_vsShadow + VSConst::SlotTexMat1 * 4, zoomAndMove, 4 * 16);
    }

    FlushVSConstants();
}

void EngineGL33::SetShaderFogEnabled(bool enabled)
{
    _frameState.fogParams[2] = enabled ? 1.0f : 0.0f;
    memcpy(s_vsShadow + VSConst::SlotFogParam * 4, _frameState.fogParams, 16);
    FlushVSConstants();
}

void EngineGL33::UploadFrameConstants(const FrameState& frame)
{
    memcpy(s_vsShadow + VSConst::SlotProj * 4, reinterpret_cast<const float*>(&frame.projection), 4 * 16);
    memcpy(s_vsShadow + VSConst::SlotView * 4, reinterpret_cast<const float*>(&frame.view), 4 * 16);

    memcpy(s_vsShadow + VSConst::SlotSunDir * 4, frame.sunDir, 16);

    float sunEn[4] = {frame.sunEnabled ? 1.0f : 0.0f, 0, 0, 0};
    memcpy(s_vsShadow + VSConst::SlotSunEn * 4, sunEn, 16);

    memcpy(s_vsShadow + VSConst::SlotFogParam * 4, frame.fogParams, 16);

    float camPos[4] = {0, 0, 0, 0};
    memcpy(s_vsShadow + VSConst::SlotCamPos * 4, camPos, 16);

    float texCtrl[4] = {0, 0, 0, 0};
    memcpy(s_vsShadow + VSConst::SlotTexCtrl * 4, texCtrl, 16);

    FlushVSConstants();

    UploadPSFogColor(Color(frame.fogColor[0], frame.fogColor[1], frame.fogColor[2], frame.fogColor[3]));
}

void EngineGL33::UploadPassConstants(const PassState& pass)
{
    memcpy(s_vsShadow + VSConst::SlotProj * 4, reinterpret_cast<const float*>(&pass.projection), 4 * 16);
    FlushVSConstants();

    InvalidatePipelineCache();
    ApplyBlendMode(static_cast<BlendMode>(pass.blendMode));
    ApplyDepthMode(static_cast<DepthMode>(pass.depthMode));
    SetShaderFogEnabled(pass.fogMode == FogMode::Enabled);
}

void EngineGL33::UploadObjectConstants(const DrawItem& item)
{
    UploadVSWorldMatrix(reinterpret_cast<const float*>(&item.worldMatrix));
}

// Compiled FS objects
static GLuint s_fsObjects[NPixelShaders] = {};

// Shader binary cache (ARB_get_program_binary).
//
// glLinkProgram for the 2*2*2*5 = 40 pipeline-state programs costs ~100ms+
// of cold start time on a typical desktop driver.  GL 4.1 / ARB_get_program
// _binary lets us pull the linked program back as a driver-specific blob
// and feed it into glProgramBinary on the next launch — saving the link
// pass entirely when the GPU + driver match the cached blob.
//
// File format (little-endian, packed):
//   u32 magic 'SHCH'
//   u32 version
//   u64 source_hash (FNV-1a over all GLSL source bodies)
//   u32 n_programs
//   per program:
//     u32 key (v<<24 | s<<16 | m<<8 | i)
//     u32 binaryFormat
//     u32 blobSize
//     u8[blobSize] blob
//
// Mismatched source hash, magic, or version invalidates the whole file.
// A driver/GPU change produces a wrong binary blob; glProgramBinary then
// fails per-entry and we transparently fall back to compile-from-source
// for that slot, then rewrite the cache.

namespace
{
struct ShaderCacheEntry
{
    GLenum binaryFormat = 0;
    std::vector<uint8_t> blob;
};

constexpr uint32_t kCacheMagic = 0x53484348; // 'SHCH'
constexpr uint32_t kCacheVersion = 1;

uint64_t HashShaderSources()
{
    uint64_t h = 0xcbf29ce484222325ull;
    auto add = [&](const char* s)
    {
        while (*s)
        {
            h ^= static_cast<uint8_t>(*s++);
            h *= 0x100000001b3ull;
        }
    };
    add(s_vsScreenGLSL);
    add(s_vsTransformGLSL);
    add(s_vsShadowGLSL);
    add(s_psNormalGLSL);
    add(s_psDetailGLSL);
    add(s_psGrassGLSL);
    add(s_psWaterGLSL);
    add(s_psFlatGLSL);
    add(s_psShadowGLSL);
    return h;
}

std::string ShaderCachePath()
{
    return GamePaths::Instance().CacheDir() + "gl33_shaders.bin";
}

bool LoadShaderCacheFile(uint64_t expectedHash, std::map<uint32_t, ShaderCacheEntry>& out)
{
    std::ifstream f(ShaderCachePath(), std::ios::binary);
    if (!f)
        return false;
    uint32_t magic = 0, ver = 0, n = 0;
    uint64_t hash = 0;
    f.read(reinterpret_cast<char*>(&magic), 4);
    f.read(reinterpret_cast<char*>(&ver), 4);
    f.read(reinterpret_cast<char*>(&hash), 8);
    f.read(reinterpret_cast<char*>(&n), 4);
    if (!f || magic != kCacheMagic || ver != kCacheVersion || hash != expectedHash)
        return false;
    for (uint32_t i = 0; i < n; ++i)
    {
        uint32_t key = 0, fmt = 0, blobSize = 0;
        f.read(reinterpret_cast<char*>(&key), 4);
        f.read(reinterpret_cast<char*>(&fmt), 4);
        f.read(reinterpret_cast<char*>(&blobSize), 4);
        if (!f || blobSize > (16u * 1024u * 1024u))
            return false; // sanity cap (16 MB per program)
        ShaderCacheEntry e;
        e.binaryFormat = fmt;
        e.blob.resize(blobSize);
        f.read(reinterpret_cast<char*>(e.blob.data()), blobSize);
        if (!f)
            return false;
        out[key] = std::move(e);
    }
    return true;
}

void SaveShaderCacheFile(uint64_t hash, const std::map<uint32_t, ShaderCacheEntry>& entries)
{
    std::error_code ec;
    std::filesystem::create_directories(GamePaths::Instance().CacheDir(), ec);
    std::ofstream f(ShaderCachePath(), std::ios::binary | std::ios::trunc);
    if (!f)
    {
        LOG_DEBUG(Graphics, "GL33: shader cache: cannot open '{}' for write", ShaderCachePath());
        return;
    }
    uint32_t magic = kCacheMagic, ver = kCacheVersion;
    uint32_t n = static_cast<uint32_t>(entries.size());
    f.write(reinterpret_cast<const char*>(&magic), 4);
    f.write(reinterpret_cast<const char*>(&ver), 4);
    f.write(reinterpret_cast<const char*>(&hash), 8);
    f.write(reinterpret_cast<const char*>(&n), 4);
    for (auto& kv : entries)
    {
        uint32_t key = kv.first;
        uint32_t fmt = kv.second.binaryFormat;
        uint32_t sz = static_cast<uint32_t>(kv.second.blob.size());
        f.write(reinterpret_cast<const char*>(&key), 4);
        f.write(reinterpret_cast<const char*>(&fmt), 4);
        f.write(reinterpret_cast<const char*>(&sz), 4);
        f.write(reinterpret_cast<const char*>(kv.second.blob.data()), sz);
    }
}

GLuint TryRestoreProgramFromCache(const ShaderCacheEntry& e)
{
    GLuint prog = glCreateProgram();
    glProgramBinary(prog, e.binaryFormat, e.blob.data(), static_cast<GLsizei>(e.blob.size()));
    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked)
    {
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool CaptureProgramBinary(GLuint prog, ShaderCacheEntry& out)
{
    GLint length = 0;
    glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &length);
    if (length <= 0)
    {
        LOG_DEBUG(Graphics, "GL33: shader cache: GL_PROGRAM_BINARY_LENGTH=0 for prog={}", prog);
        return false;
    }
    out.blob.resize(length);
    GLsizei written = 0;
    glGetProgramBinary(prog, length, &written, &out.binaryFormat, out.blob.data());
    if (written <= 0)
    {
        LOG_DEBUG(Graphics, "GL33: shader cache: glGetProgramBinary returned {} for prog={}", written, prog);
        return false;
    }
    out.blob.resize(written);
    return true;
}

GLuint LinkProgramRetrievable(GLuint vs, GLuint fs, const char* name)
{
    GLuint program = glCreateProgram();
    // Hint must be set before linking for the binary to be retrievable
    glProgramParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    GLint status = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &status);
    if (!status)
    {
        char log[1024];
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        LOG_ERROR(Graphics, "GL33: Program link error [{}]: {}", name, log);
        glDeleteProgram(program);
        return 0;
    }
    LOG_DEBUG(Graphics, "GL33: Shader program [{}] OK", name);
    return program;
}
} // namespace

void EngineGL33::InitPixelShaders()
{
    struct PSCompileInfo
    {
        PixelShaderID id;
        const char* source;
        const char* name;
    };
    PSCompileInfo psInfos[] = {
        {PSNormal, s_psNormalGLSL, "psNormal"}, {PSDetail, s_psDetailGLSL, "psDetail"},
        {PSGrass, s_psGrassGLSL, "psGrass"},    {PSWater, s_psWaterGLSL, "psWater"},
        {PSFlat, s_psFlatGLSL, "psFlat"},       {PSShadow, s_psShadowGLSL, "psShadow"},
    };

    // Try the binary cache first.  Only compile FS objects on miss — we
    // need them only as link inputs, and a fully-cached run skips compile.
    const uint64_t srcHash = HashShaderSources();
    std::map<uint32_t, ShaderCacheEntry> cache;
    const bool cacheLoaded = LoadShaderCacheFile(srcHash, cache);
    if (cacheLoaded)
        LOG_INFO(Graphics, "GL33: shader cache hit ({} entries) — '{}'", cache.size(), ShaderCachePath());
    else
        LOG_INFO(Graphics, "GL33: shader cache miss/invalid — compiling all programs ({})", ShaderCachePath());

    bool anyCompiledFresh = false;
    bool fsCompiled = false;

    auto ensureFsCompiled = [&]()
    {
        if (fsCompiled)
            return;
        fsCompiled = true;
        for (auto& info : psInfos)
            s_fsObjects[info.id] = CompileGLShader(GL_FRAGMENT_SHADER, info.source, info.name);
    };

    auto bindProgramSamplersAndBlocks = [](GLuint prog)
    {
        GLuint wiBlock = glGetUniformBlockIndex(prog, "WorldInstances");
        if (wiBlock != GL_INVALID_INDEX)
            glUniformBlockBinding(prog, wiBlock, 2);
        GLuint vsBlock = glGetUniformBlockIndex(prog, "VSConstants");
        GLuint psBlock = glGetUniformBlockIndex(prog, "PSConstants");
        if (vsBlock != GL_INVALID_INDEX)
            glUniformBlockBinding(prog, vsBlock, 0);
        if (psBlock != GL_INVALID_INDEX)
            glUniformBlockBinding(prog, psBlock, 1);
        glUseProgram(prog);
        GLint loc0 = glGetUniformLocation(prog, "tex0");
        GLint loc1 = glGetUniformLocation(prog, "tex1");
        if (loc0 >= 0)
            glUniform1i(loc0, 0);
        if (loc1 >= 0)
            glUniform1i(loc1, 1);
        GLint locShadow = glGetUniformLocation(prog, "shadowMap");
        if (locShadow >= 0)
            glUniform1i(locShadow, 2); // shadow depth map on texture unit 2
        glUseProgram(0);
    };

    // Build combined programs: one per (vs x specular x mode x shader) = 2*2*2*5 = 40
    GLuint vsObjs[NVertexShaders] = {s_vsScreenObj, s_vsTransformObj, s_vsShadowObj};
    for (int v = 0; v < NVertexShaders; v++)
    {
        if (!vsObjs[v])
            continue;
        for (int s = 0; s < NPixelShaderSpecular; s++)
        {
            for (int m = 0; m < NPixelShaderModes; m++)
            {
                for (int i = 0; i < NPixelShaders; i++)
                {
                    const uint32_t key = (static_cast<uint32_t>(v) << 24) | (static_cast<uint32_t>(s) << 16) |
                                         (static_cast<uint32_t>(m) << 8) | static_cast<uint32_t>(i);
                    GLuint prog = 0;

                    if (cacheLoaded)
                    {
                        auto it = cache.find(key);
                        if (it != cache.end())
                            prog = TryRestoreProgramFromCache(it->second);
                    }

                    if (!prog)
                    {
                        ensureFsCompiled();
                        if (!s_fsObjects[i])
                            continue;
                        char name[64];
                        snprintf(name, sizeof(name), "prog_v%d_s%d_m%d_ps%d", v, s, m, i);
                        prog = LinkProgramRetrievable(vsObjs[v], s_fsObjects[i], name);
                        if (prog)
                        {
                            ShaderCacheEntry e;
                            if (CaptureProgramBinary(prog, e))
                                cache[key] = std::move(e);
                            anyCompiledFresh = true;
                        }
                    }

                    _shaderProgram[v][s][m][i] = prog;
                    if (prog)
                        bindProgramSamplersAndBlocks(prog);
                }
            }
        }
    }

    if (anyCompiledFresh && !cache.empty())
    {
        SaveShaderCacheFile(srcHash, cache);
        LOG_INFO(Graphics, "GL33: shader cache saved ({} entries)", cache.size());
    }

    // Bind the PS UBO to base 1 once; subsequent FlushPSConstants only
    // update buffer contents.
    glGenBuffers(1, &s_psUBO);
    glBindBuffer(GL_UNIFORM_BUFFER, s_psUBO);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(s_psShadow), nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, s_psUBO);

    {
        _psConstants = PSConstants{};
        UploadPSFogColor(_fogColor);
        // The UBO is zero-initialised and the lit shaders multiply by constColor —
        // upload its white default or unset draws (screen/2D, viewer) render black.
        UploadPSConstant(PSConstants::SlotConstColor, _psConstants.constColor);
        UploadPSConstant(PSConstants::SlotRgbEyeCoef, _psConstants.rgbEyeCoef);
        DoSelectPixelShader(PSNormal, PSMDay, PSSNormal);
    }
}

static const char* s_vsGammaGLSL = R"(#version 330 core
out vec2 vUV;
void main()
{
    // Fullscreen triangle from gl_VertexID; no vertex buffer needed.
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

static const char* s_psGammaGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D frame;
uniform float invGamma;
out vec4 fragColor;
void main()
{
    vec3 c = texture(frame, vUV).rgb;
    fragColor = vec4(pow(c, vec3(invGamma)), 1.0);
}
)";

void EngineGL33::DestroyGammaTarget()
{
    if (_gammaTex)
    {
        GL33Bind::OnTexDeleted(_gammaTex);
        glDeleteTextures(1, &_gammaTex);
    }
    if (_gammaVao)
    {
        GL33Bind::OnVaoDeleted(_gammaVao);
        glDeleteVertexArrays(1, &_gammaVao);
    }
    if (_gammaProgram)
        glDeleteProgram(_gammaProgram);
    _gammaTex = _gammaVao = _gammaProgram = 0;
    _gammaInvGammaLoc = -1;
    _gammaTexW = _gammaTexH = 0;
    _gammaUnavailable = false;
}

void EngineGL33::ApplyGammaPass()
{
    if (!_glContext || _gammaUnavailable)
        return;
    if (_gamma > 0.999f && _gamma < 1.001f)
        return;

    int winW = _w, winH = _h;
    if (_sdlWindow)
        SDL_GetWindowSizeInPixels(_sdlWindow, &winW, &winH);
    if (winW <= 0 || winH <= 0)
        return;

    if (!_gammaProgram)
    {
        GLuint vs = CompileGLShader(GL_VERTEX_SHADER, s_vsGammaGLSL, "vsGamma");
        GLuint fs = CompileGLShader(GL_FRAGMENT_SHADER, s_psGammaGLSL, "psGamma");
        if (vs && fs)
            _gammaProgram = LinkGLProgram(vs, fs, "gamma");
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        if (!_gammaProgram)
        {
            LOG_ERROR(Graphics, "GL33: gamma program failed to build, gamma correction disabled");
            _gammaUnavailable = true;
            return;
        }
        glUseProgram(_gammaProgram);
        glUniform1i(glGetUniformLocation(_gammaProgram, "frame"), 0);
        _gammaInvGammaLoc = glGetUniformLocation(_gammaProgram, "invGamma");
        glGenVertexArrays(1, &_gammaVao);
        glGenTextures(1, &_gammaTex);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _gammaTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _gammaTex);
    if (_gammaTexW != winW || _gammaTexH != winH)
    {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, winW, winH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        _gammaTexW = winW;
        _gammaTexH = winH;
    }
    // The default framebuffer cannot be sampled, so copy it into the texture.
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, winW, winH);
    glViewport(0, 0, winW, winH);

    // Depth/blend/cull belong to ApplyPipeline; handed back below.
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);

    glUseProgram(_gammaProgram);
    glUniform1f(_gammaInvGammaLoc, 1.0f / _gamma);
    // Unit 0's sampler object overrides the texture's own parameters; its mipmap
    // min filter would leave this mipmap-less texture incomplete and sampling black.
    glBindSampler(0, 0);
    glBindVertexArray(_gammaVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindSampler(0, _samplerObjects[0]);
    glUseProgram(0);
    // The shader selector short-circuits on its cached selection, so it must be
    // told the bound program is gone or the next frame's sky draws through it.
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

void EngineGL33::DeinitPixelShaders()
{
    glUseProgram(0);
    for (int v = 0; v < NVertexShaders; v++)
        for (int s = 0; s < NPixelShaderSpecular; s++)
            for (int m = 0; m < NPixelShaderModes; m++)
                for (int i = 0; i < NPixelShaders; i++)
                    if (_shaderProgram[v][s][m][i])
                    {
                        glDeleteProgram(_shaderProgram[v][s][m][i]);
                        _shaderProgram[v][s][m][i] = 0;
                    }

    for (int i = 0; i < NPixelShaders; i++)
        if (s_fsObjects[i])
        {
            glDeleteShader(s_fsObjects[i]);
            s_fsObjects[i] = 0;
        }

    if (s_psUBO)
    {
        glDeleteBuffers(1, &s_psUBO);
        s_psUBO = 0;
    }
}

void EngineGL33::DoSelectPixelShader(PixelShaderID ps, PixelShaderMode mode, PixelShaderSpecular spec)
{
    int vs = _vertexShaderSel < NVertexShaders ? _vertexShaderSel : VSTransform;
    if (ps < PSNone && _shaderProgram[vs][spec][mode][ps])
    {
        glUseProgram(_shaderProgram[vs][spec][mode][ps]);
        if (ps == PSGrass)
        {
            DoSetGrassParamsPS();
        }
        else if (ps == PSWater)
        {
            LightSun* sun = GScene->MainLight();
            _psConstants.lightDir[0] = sun->SunDirection().X();
            _psConstants.lightDir[1] = sun->SunDirection().Y();
            _psConstants.lightDir[2] = sun->SunDirection().Z();
            _psConstants.lightDir[3] = 0;
            UploadPSConstant(PSConstants::SlotLightDir, _psConstants.lightDir);
        }
    }
    else
    {
        if (_shaderProgram[vs][spec][mode][PSFlat])
            glUseProgram(_shaderProgram[vs][spec][mode][PSFlat]);
    }
    _pixelShaderSel = ps;
    _pixelShaderModeSel = mode;
    _pixelShaderSpecularSel = spec;
}

void EngineGL33::EnableNightEye(float night)
{
    if (_nightVision)
        night = 0;
    if (fabs(_nightEye - night) < 0.01f)
        return;
    FlushQueues();
    _nightEye = night;
    PixelShaderMode mode = _nightEye > 0.01f ? PSMNight : PSMDay;
    SelectPixelShaderMode(mode);

    if (mode == PSMNight)
    {
        _psConstants.rgbEyeCoef[0] = 0.2f;
        _psConstants.rgbEyeCoef[1] = 0.9f;
        _psConstants.rgbEyeCoef[2] = 0.4f;
        _psConstants.rgbEyeCoef[3] = 1 - _nightEye;
    }
    else
    {
        _psConstants.rgbEyeCoef[0] = 0.0f;
        _psConstants.rgbEyeCoef[1] = 0.0f;
        _psConstants.rgbEyeCoef[2] = 0.0f;
        _psConstants.rgbEyeCoef[3] = 1.0f;
    }
    UploadPSConstant(PSConstants::SlotRgbEyeCoef, _psConstants.rgbEyeCoef);
}

void EngineGL33::UploadPSFogColor(const Color& fogColor)
{
    _psConstants.fogColor[0] = fogColor.R();
    _psConstants.fogColor[1] = fogColor.G();
    _psConstants.fogColor[2] = fogColor.B();
    _psConstants.fogColor[3] = 1.0f;
    UploadPSConstant(PSConstants::SlotFogColor, _psConstants.fogColor);
}
