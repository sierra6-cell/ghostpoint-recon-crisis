#include <Poseidon/Core/Application.hpp>
#include <PoseidonGL33/EngineGL33.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>
#include <PoseidonGL33/TextureGL33.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/Graphics/Core/MatrixConversion.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>
#include <Poseidon/Graphics/Core/GLBlendState.hpp>
#include <Poseidon/Graphics/Core/GLCullState.hpp>
#include <Poseidon/Graphics/Core/GLPipelineState.hpp>
#include <Poseidon/Foundation/Common/GamePaths.hpp>
#include <Poseidon/Graphics/Textures/JpgImport.hpp>
#include <Poseidon/IO/Streams/QBStream.hpp>

#include <SDL3/SDL.h>

#include <Poseidon/World/Season.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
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
out vec3 vNormal;  // world normal (lit per pixel)
out vec3 vSunCol;  // sun diffuse x material, the part shadows and the normal shade
out vec3 vToSun;
out vec3 vLocalTint; // what local lights tint (the material; 0 = not lit by them)

// (the lit pixel shaders' snow inputs: none here)
out vec4 vSnowRest;
out vec4 vSnowBody;
out float vNextFrame; // (a flipbook's puff: how far its frame is into the next, at vUV1: EngineGL33::DrawSprite)
void main() {
    vSnowRest = vec4(0.0);
    vSnowBody = vec4(0.0);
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
    vNormal = vec3(0.0, 1.0, 0.0);
    vSunCol = vec3(0.0);
    vToSun = vec3(0.0, 1.0, 0.0);
    vLocalTint = vec3(0.0);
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
    vec4 seaGrid;       // c23: the near sea's grid (DrawSeaGrid): {1 = this draw, radius (m), 0, 0}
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
    vec4 cloth;             // c83: tents, nets, covers (campaign's ClothMesh): {how hard the air works it, how quick, time, phase}
};

// Per-instance world matrices (perf effort 08). Plain glDrawElements has
// gl_InstanceID == 0, so slot 0 carries the classic single world matrix
// and non-instanced draws are unchanged.
layout(std140) uniform WorldInstances {
    mat4 worldArr[256];
};

// (the sky's constants, as the lit pixel shaders have them: the near sea's
// grid takes the sea level, the island's heights and the waves from them)
layout(std140) uniform SkyConstants {
    vec4 skyToSun;
    vec4 skySunCol;
    vec4 skyCam;
    vec4 skyWorld;
    vec4 skyScreen;
    vec4 skyRefr;
    vec4 skyTerr;
    vec4 skyOcean;
    vec4 skyOceanL;
    vec4 skyGrid;
    vec4 skyTherm;  // (as the pixel shaders': the block must match between stages)
    vec4 skyTherm2;
    mat4 skyRainVP;
    vec4 skyRain;
    vec4 skyRain2;
    mat4 skySsrVP;
    vec4 skySsr;
    vec4 skySsrZ;
    vec4 skySeason;
    vec4 skySeason2;
    vec4 skySeason3;
    vec4 skyCloud;
};
uniform sampler2D terrHeight;    // unit 9
uniform sampler2DArray oceanTex; // unit 12

layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
layout(location = 3) in vec4 snowRest; // (men and vehicles: the snow's data from the model as made)
layout(location = 4) in vec4 snowBody; // (a man's knees, elbows, hips: ComputeSnowBody)
// (cloth: the way each point may go and how far, metres; unbound: 0: ClothMesh)
layout(location = 5) in vec4 aCloth;

out vec4 vSnowRest;
out vec4 vSnowBody;
out float vNextFrame; // (screen draws only)
out vec4 vColor;
out vec4 vSpecColor;
out vec2 vUV0;
out vec2 vUV1;
out float vFogTC;
out vec3 vWorldRel;
out vec3 vNormal;  // world normal (lit per pixel)
out vec3 vSunCol;  // sun diffuse x material, the part shadows and the normal shade
out vec3 vToSun;
out vec3 vLocalTint; // what local lights tint (the material; 0 = not lit by them)

void main() {
    vNextFrame = 0.0;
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
    mat4 placed = worldArr[gl_InstanceID];
    // (its last row: how a forest block folds on the ground (GroundFold.hpp) and
    // its own number for the season against the batch's first one's)
    vec3 fold = vec3(placed[0].w, placed[1].w, placed[2].w);
    vec4 worldPos    = vec4((placed * vec4(madePos, 1.0)).xyz, 1.0);
    worldPos.y += fold.x * max(worldPos.x + worldPos.z - fold.y, 0.0);
    // (a model with no normal on some faces, zero (the ZSU's muzzle flash): up,
    // not normalize(0)'s NaN, which drew them black)
    vec3 worldNormal = mat3(placed) * madeNormal;
    worldNormal = dot(worldNormal, worldNormal) > 1e-12 ? normalize(worldNormal) : vec3(0.0, 1.0, 0.0);
    // the near sea's grid (round the camera, flat in pos.xz): at sea level,
    // raised and lowered by the simulated waves, calmer in the shallows and
    // flat by its edge, where the stock sea takes over
    float gridGround = 0.0;
    if (seaGrid.x > 0.5) {
        vec2 p = pos.xz + skyWorld.xy;
        float r = length(pos.xz);
        float n = max(skyTerr.y, 1.0);
        gridGround = skyTerr.y > 0.5 ? textureLod(terrHeight, (p * skyTerr.x + 0.5) / n, 0.0).r : -50.0;
        float depth = skyCam.w - gridGround;
        float calm = smoothstep(0.3, 3.0, depth) * (1.0 - smoothstep(seaGrid.y * 0.6, seaGrid.y * 0.97, r));
        const mat2 rot0 = mat2(1.0, 0.0, 0.0, 1.0), rot1 = mat2(0.866, 0.5, -0.5, 0.866);
        float h = textureLod(oceanTex, vec3(rot0 * p * skyOceanL.x, 0.0), 0.0).a
                + textureLod(oceanTex, vec3(rot1 * p * skyOceanL.y, 1.0), 0.0).a * (1.0 - smoothstep(30.0, 80.0, r));
        worldPos = vec4(pos.x, skyCam.w - skyCam.x + h * calm * skyOcean.x, pos.z, 1.0);
        worldNormal = vec3(0.0, 1.0, 0.0);
    }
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

    float NdotL = max(0.0, dot(worldNormal, -sunDir.xyz));
    vec4 litColor;
    // the sun's diffuse is added per pixel (normal, shadow), the rest here
    litColor.rgb = emissive.rgb + ambient.rgb * sunEn.x;
    vNormal = worldNormal;
    vSnowRest = snowRest;
    vSnowBody = vec4(snowBody.x + fold.z, snowBody.yzw); // (a tree has no knees: GpOwn)
    // (the sea carries its ground's height in the normal's x, see GpWater;
    // z = 1 marks the near grid's own pixels)
    if (seaGrid.x > 0.5)
        vNormal = vec3(-gridGround * 0.005, 1.0, 1.0);
    vSunCol = diffuse.rgb * sunEn.x;
    vToSun = -sunDir.xyz;
    litColor.a   = emissive.a   + ambient.a   * sunEn.x + diffuse.a   * NdotL * sunEn.x;

    // local lights (street lamps, headlights, flashes): per pixel, see the lit pixel shaders
    vLocalTint = vec3(1.0);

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

    vUV0 = (texCtrl.x > 0.5) ? (texMat0 * vec4(uv, 0, 1)).xy : uv;
    vUV1 = (texCtrl.y > 0.5) ? (texMat1 * vec4(uv, 0, 1)).xy : uv;
}
)";

// Rain on the world (the lit object and ground shaders, after the sky's block
// and their LocalLighting): wet surfaces darker and glossy, mirroring the sky,
// the sun and the lamps; water running down walls in streaks; puddles on flat
// ground and roads with rings where the drops land; all of it only where the
// rain reaches (the cover map seen from the sky, unit 14).
#define GP_WET_GLSL R"(
#ifndef GP_WETCUT
#define GP_WETCUT 0
#endif
const int WC = GP_WETCUT; // (GPDBG_WETCUT bits: what of the wet shading to leave out, to find its cost)
uniform sampler2D rainCover; // unit 14
uniform sampler2DShadow rainCoverCmp; // unit 15: the same, filtered and compared
uniform sampler2D rainWetMap; // unit 7: how wet the ground has got so far (EngineGL33_WetMap.cpp)
// (an integer hash of the float's bits: a fract() hash loses all its precision
// at world coordinates in the tens of thousands, and every cell gets one value)
uint gpHashEnd(uint h) {
    h ^= h >> 16; h *= 0x7feb352du;
    h ^= h >> 15; h *= 0x846ca68bu;
    return h ^ (h >> 16);
}
float gpHash(vec2 p) {
    uvec2 u = floatBitsToUint(p);
    return float(gpHashEnd(u.x * 0x9e3779b9u ^ (u.y + 0x7f4a7c15u) * 0x85ebca6bu) >> 8) * (1.0 / 16777216.0);
}
// (a cell's corners share their columns' and rows' halves of the hash: the
// multiplications are what it costs)
uvec4 gpHashX(vec4 x) { return floatBitsToUint(x) * 0x9e3779b9u; }
uvec4 gpHashY(vec4 y) { return (floatBitsToUint(y) + 0x7f4a7c15u) * 0x85ebca6bu; }
float gpHashOf(uint x, uint y) { return float(gpHashEnd(x ^ y) >> 8) * (1.0 / 16777216.0); }
float gpNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    uvec2 x = floatBitsToUint(vec2(i.x, i.x + 1.0)) * 0x9e3779b9u;
    uvec2 y = (floatBitsToUint(vec2(i.y, i.y + 1.0)) + 0x7f4a7c15u) * 0x85ebca6bu;
    return mix(mix(gpHashOf(x.x, y.x), gpHashOf(x.y, y.x), f.x),
               mix(gpHashOf(x.x, y.y), gpHashOf(x.y, y.y), f.x), f.y);
}
// gradient noise with its gradient (quintic fade): x the value (about -0.7..0.7),
// yz d/dp (value noise's gradient was blocky: its cells showed in the sheen
// as flat rectangles); ga..gd the corners' gradients
vec3 gpNoiseOf(vec2 f, vec2 ga, vec2 gb, vec2 gc, vec2 gd) {
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec2 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    float va = dot(ga, f), vb = dot(gb, f - vec2(1.0, 0.0));
    float vc = dot(gc, f - vec2(0.0, 1.0)), vd = dot(gd, f - vec2(1.0, 1.0));
    float k = va - vb - vc + vd;
    return vec3(va + u.x * (vb - va) + u.y * (vc - va) + u.x * u.y * k,
                ga + u.x * (gb - ga) + u.y * (gc - ga) + u.x * u.y * (ga - gb - gc + gd) +
                    du * (u.yx * k + vec2(vb, vc) - va));
}
vec3 gpNoiseD(vec2 p) {
    vec2 i = floor(p);
    uvec4 x = gpHashX(vec4(i.x, i.x + 1.0, i.x + 31.7, i.x + 32.7));
    uvec4 y = gpHashY(vec4(i.y, i.y + 1.0, i.y + 11.3, i.y + 12.3));
    return gpNoiseOf(p - i, vec2(gpHashOf(x.x, y.x), gpHashOf(x.z, y.z)) * 2.0 - 1.0,
                     vec2(gpHashOf(x.y, y.x), gpHashOf(x.w, y.z)) * 2.0 - 1.0,
                     vec2(gpHashOf(x.x, y.y), gpHashOf(x.z, y.w)) * 2.0 - 1.0,
                     vec2(gpHashOf(x.y, y.y), gpHashOf(x.w, y.w)) * 2.0 - 1.0);
}
// (the same kind of noise, both of a corner's numbers out of one hash: for
// the fine relief, up to five of these a pixel. GPDBG_WETCUT 536870912: gpNoiseD)
vec2 gpHash2Of(uint x, uint y) {
    uint h = gpHashEnd(x ^ y);
    return vec2(float(h >> 16), float(h & 65535u)) * (2.0 / 65536.0) - 1.0;
}
vec3 gpNoiseQ(vec2 p) {
    if ((GP_WETCUT & 536870912) != 0) return gpNoiseD(p);
    vec2 i = floor(p);
    uvec2 x = floatBitsToUint(vec2(i.x, i.x + 1.0)) * 0x9e3779b9u;
    uvec2 y = (floatBitsToUint(vec2(i.y, i.y + 1.0)) + 0x7f4a7c15u) * 0x85ebca6bu;
    return gpNoiseOf(p - i, gpHash2Of(x.x, y.x), gpHash2Of(x.y, y.x), gpHash2Of(x.x, y.y), gpHash2Of(x.y, y.y));
}
// (the blurred view round a scope: without the finest things (EngineGL33::BeginSmallView))
bool GpPlainView() { return skyRain2.y < -0.5; }
// Fine relief made up in the world, not from the texture: asphalt's grain of
// stones and its cracks, the grit and lumps of bare ground, laid on what faces
// up near by. Each size fades before it is under ~3 pixels (no shimmer).
// p camera-relative, px a pixel's size there (m), cls the ThermalClass.
// GPDBG_WETCUT 16777216: off; 33554432 tints what it reaches (GpReliefDbg).
int gpRelDbg = 0;          // (test tint: 1 its class left out, 2 too far or not facing up, 3 laid on)
vec3 gpRelDelta = vec3(0.0); // (test tint: how far it tilted the normal)
vec3 GpMicroRelief(vec3 nrm, vec3 p, float px, int cls) {
    if ((GP_WETCUT & 16777216) != 0 || GpPlainView()) return nrm;
    // (the face itself, not its smoothed normal: an object's sides can carry
    // normals turned up for its lighting, a garden wall's faces among them)
    vec3 fn = cross(dFdx(p), dFdy(p));
    bool asphalt = cls == 1;
    gpRelDbg = 1;
    // (stone, soil and ground only on the ground itself: not roofs or walls)
    bool ground = bumpCtl.w > 0.0 && bumpCtl.w < 100.0;
    if (!(asphalt || (ground && (cls == 2 || cls == 3 || cls == 8)))) return nrm;
    float dist = length(p);
    float far = 1.0 - (asphalt ? smoothstep(45.0, 70.0, dist) : smoothstep(30.0, 45.0, dist));
    gpRelDbg = 2;
    if (far <= 0.0 || nrm.y < 0.5 || abs(fn.y) < 0.7 * length(fn)) return nrm;
    gpRelDbg = 3;
    vec2 w = p.xz + skyWorld.xy;
    // (sizes per m and heights in m: asphalt's stones, chips, patches, swells;
    // ground's grit, lumps, hummocks)
    // (asphalt's middle sizes strong, so the road still reads rough at 5-20 m)
    vec4 fq = asphalt ? vec4(90.0, 30.0, 13.0, 5.0) : vec4(36.0, 11.0, 3.2, 0.9);
    vec4 hm = asphalt ? vec4(0.0035, 0.0065, 0.014, 0.022) : vec4(0.003, 0.007, 0.014, 0.03);
    vec2 g = vec2(0.0);
    mat2 rot = mat2(0.8, 0.6, -0.6, 0.8);
    mat2 acc = mat2(1.0);
    for (int o = 0; o < 4; o++) {
        float keep = 1.0 - (asphalt ? smoothstep(0.22, 0.42, px * fq[o]) : smoothstep(0.18, 0.33, px * fq[o]));
        if (keep <= 0.0) { acc = rot * acc; continue; }
        vec2 q = acc * w * fq[o] + float(o) * 17.3;
        vec3 n = gpNoiseQ(q);
        // (asphalt's stones: sharper tops, the grain of rolled aggregate)
        // (asphalt's stones: the finest two as rounded tops, |n|, the rolled aggregate)
        vec2 gq = asphalt && o < 2 ? n.yz * sign(n.x) * 1.6 : n.yz * 1.4;
        g += (transpose(acc) * gq) * fq[o] * hm[o] * keep;
        acc = rot * acc;
    }
    if (asphalt && px * 3.0 < 1.0) {
        // cracks: thin dark lines where a slow noise crosses its middle
        vec3 c1 = gpNoiseQ(w * 0.9 + 3.7);
        float lineW = 0.025;
        float t = c1.x / lineW;
        float keep = 1.0 - smoothstep(0.12, 0.3, px / (lineW / max(length(c1.yz) * 0.9, 1e-3)));
        // height -0.004 * exp(-t^2): its slope across the crack
        g += -0.005 * exp(-t * t) * (-2.0 * t / lineW) * c1.yz * 0.9 * keep;
    }
    g *= far;
    vec3 G = vec3(g.x, 0.0, g.y);
    vec3 r = normalize(nrm - (G - nrm * dot(nrm, G)));
    gpRelDelta = r - nrm;
    return r;
}
// test tint (GPDBG_WETCUT 33554432): the colour says the surface's class (red
// asphalt, blue stone, yellow soil, green ground, grey other), its brightness
// whether the relief was laid on (full, with the relief shading it), left out
// as too far or not facing up (dim), its class left out (dimmer), or the
// relief never asked for (near black: FLIR, or no sun, rain or lamps);
// detail-textured ground striped. Anything left in its own colours is drawn
// by another shader.
vec3 GpReliefDbg(vec3 c, int cls, bool detail) {
    if ((GP_WETCUT & 33554432) == 0) return c;
    vec3 cc = cls == 1 ? vec3(1.0, 0.15, 0.1) : cls == 2 ? vec3(0.2, 0.4, 1.0) : cls == 3 ? vec3(1.0, 0.9, 0.1)
            : cls == 8 ? vec3(0.15, 1.0, 0.2) : vec3(0.6);
    float k = gpRelDbg == 3 ? clamp(0.75 + 6.0 * (gpRelDelta.x + gpRelDelta.z), 0.3, 1.3)
            : gpRelDbg == 2 ? 0.4 : gpRelDbg == 1 ? 0.18 : 0.05;
    if (detail && fract((gl_FragCoord.x + gl_FragCoord.y) / 24.0) < 0.2) k *= 0.5;
    return cc * k;
}
// how much rain reaches p (camera-relative): 1 in the open, 0 under a roof
// (the snow's: much softer, its sheltered patches only a gentle thinning round
// what stands over them; the owner 12-02)
float gpCoverSoft = 1.0;
float GpRainExposure(vec3 p, bool soft, out float occ) {
    occ = 0.0;
    if (skyRain.w < 0.5) return 1.0;
    vec4 c = skyRainVP * vec4(p, 1.0);
    vec2 uv = c.xy * 0.5 + 0.5;
    vec2 edge = min(uv, 1.0 - uv);
    if (min(edge.x, edge.y) <= 0.0) return 1.0;
    float ts = 1.0 / float(textureSize(rainCover, 0).x);
    float e = 0.0;
    float d0 = texture(rainCover, uv).r;
    occ = max(c.z - d0, 0.0) * 400.0;
    float ref = c.z - skyRain2.x;
    if (!soft) {
        e = texture(rainCoverCmp, vec3(uv, ref)) * 4.0;
    } else {
        // (filtered taps round it, spread wider the higher the cover: soft edges,
        // a roof right overhead still fairly sharp, a house's lee very soft)
        float rad = clamp((1.5 + occ * 0.9) * gpCoverSoft, 1.5 * gpCoverSoft, 14.0 * gpCoverSoft) * ts;
        if (gpCoverSoft > 1.5 && (GP_WETCUT & 2048) == 0) {
            // (the snow's, its taps metres apart: five showed as stepped copies of
            // a crown's cover, square blocks along the snow's edge in the rain;
            // thirteen on two rings, turned by a smooth noise fixed to the
            // ground so the pattern neither steps nor crawls as the eye moves.
            // GPDBG_WETCUT 2048: the five as before)
            vec3 wp = p + vec3(skyWorld.x, skyCam.x, skyWorld.y);
            float a = gpNoise(wp.xz * 0.7) * 6.2831853;
            vec2 r0 = vec2(cos(a), sin(a));
            vec2 r1 = vec2(-r0.y, r0.x);
            float sum = texture(rainCoverCmp, vec3(uv, ref));
            for (int k = 0; k < 6; k++) {
                float t = float(k) * 1.0471976;
                vec2 d = vec2(cos(t), sin(t));
                vec2 o = (r0 * d.x + r1 * d.y);
                vec2 oi = (r0 * (d.x * 0.866 - d.y * 0.5) + r1 * (d.x * 0.5 + d.y * 0.866)) * 0.5;
                sum += texture(rainCoverCmp, vec3(uv + o * rad, ref));
                sum += texture(rainCoverCmp, vec3(uv + oi * rad, ref));
            }
            return mix(1.0, sum / 13.0, clamp(min(edge.x, edge.y) * 25.0, 0.0, 1.0));
        }
        e = texture(rainCoverCmp, vec3(uv, ref)) * 0.8;
        e += texture(rainCoverCmp, vec3(uv + vec2(0.81, 0.31) * rad, ref)) * 0.8;
        e += texture(rainCoverCmp, vec3(uv + vec2(-0.31, 0.81) * rad, ref)) * 0.8;
        e += texture(rainCoverCmp, vec3(uv + vec2(-0.81, -0.31) * rad, ref)) * 0.8;
        e += texture(rainCoverCmp, vec3(uv + vec2(0.31, -0.81) * rad, ref)) * 0.8;
    }
    // (towards the map's edge: as in the open)
    return mix(1.0, e * 0.25, clamp(min(edge.x, edge.y) * 25.0, 0.0, 1.0));
}
// How wet the rain has made what lies low by now (0..1), from the wet map
// round the camera (where the rain reached over the last minutes, only what
// stands still keeping it off), rather than where it falls this moment: as
// the wind turns, a dry patch fills in slowly and doesn't swing round with
// it. Higher up (roofs, walls, a vehicle's top) by the rain now. p camera-
// relative, wp world, q where to look (a little out from a wall).
float GpWetHistory(vec3 p, vec3 wp, vec2 q, bool ground, float expoNow) {
    if (skyRain2.w < 0.5) return expoNow;
    vec2 a = abs(p.xz);
    float inMap = 1.0 - smoothstep(52.0, 60.0, max(a.x, a.y));
    if (inMap <= 0.0) return expoNow;
    float low = 1.0;
    if (!ground && skyTerr.y > 0.5) {
        float hT = textureLod(terrHeight, (wp.xz * skyTerr.x + 0.5) / skyTerr.y, 0.0).r;
        low = 1.0 - smoothstep(0.4, 1.5, wp.y - hT);
    }
    float m = texture(rainWetMap, q / 128.0).r;
    return mix(expoNow, m, low * inMap);
}
// the rings the drops make on standing water: their slope (xz)
vec2 GpRipples(vec2 w, float t) {
    vec2 g = vec2(0.0);
    for (int layer = 0; layer < 2; layer++) {
        vec2 q = w * 4.0 + float(layer) * vec2(0.37, 0.71);
        vec2 cell = floor(q);
        float h = gpHash(cell + float(layer) * 17.0);
        vec2 c = cell + 0.3 + 0.4 * vec2(h, gpHash(cell + 7.31));
        float age = fract(t * 0.9 + h * 7.0);
        vec2 d = q - c;
        float dist = length(d);
        float r = age * 0.3;
        float ring = sin((dist - r) * 40.0) * smoothstep(0.08, 0.0, abs(dist - r)) * (1.0 - age) * (1.0 - age);
        g += d / max(dist, 1e-3) * ring;
    }
    return g;
}
// the lamps' highlights on a wet surface (seen far along a wet road, where the lamp would show in it)
// (a wet road smears a lamp into a long streak towards the eye: the lobe is
// narrow sideways and long up and down; pm 0 wet, 1 standing water)
vec3 GpLocalSpecular(vec3 p, vec3 n, vec3 v, float pm) {
    const float MIN_INSIDE2 = 0.95677279;
    const float MAX_INSIDE2 = 0.98063081;
    vec3 sum = vec3(0.0);
    int nLights = int(ll.lightCount.x);
    for (int i = 0; i < 8; i++) {
        if (i >= nLights) break;
        vec3 toLight = ll.lightPos[i].xyz - p;
        float size2 = dot(toLight, toLight);
        float start2 = ll.lightPos[i].w * ll.lightPos[i].w;
        // (seen in a wet road a lamp shows far from its pool of light: the reflection
        // follows the lamp's brightness, not the light falling on that bit of road)
        float reach2 = max(start2 * 100.0, 3600.0);
        if (size2 >= reach2) continue;
        vec3 l = toLight * inversesqrt(max(size2, 1e-6));
        float cone = 1.0;
        float w = ll.localLightDir[i].w;
        if ((w > 0.5 && w < 1.5) || w > 2.5) {
            // (a street lamp's cone: its bulb is still seen from outside it, dimmer)
            float inside = -dot(l, ll.localLightDir[i].xyz);
            if (inside <= 0.0) continue;
            float c = clamp((inside * inside - MIN_INSIDE2) / (MAX_INSIDE2 - MIN_INSIDE2), 0.0, 1.0);
            cone = 0.35 + 0.65 * c * c * (3.0 - 2.0 * c);
        }
        float atten = clamp(start2 * 6.0 / max(size2, 1e-3), 0.0, 1.0) * clamp(1.0 - size2 / reach2, 0.0, 1.0);
        vec3 rr = reflect(-v, n);
        vec3 side = cross(rr, vec3(0.0, 1.0, 0.0));
        side *= inversesqrt(max(dot(side, side), 1e-6));
        vec3 dl = l - rr;
        float a = dot(dl, side);
        float b = length(dl - side * a);
        // (wider further off: a lobe narrower than a pixel's spread of normals
        // sparkles and flickers as the eye moves)
        float spread = 1.0 + length(p) / 35.0;
        float sh = mix(0.07, 0.02, pm) * spread, sv = mix(0.55, 0.15, pm) * sqrt(spread);
        float lobe = exp(-(a * a) / (sh * sh) - (b * b) / (sv * sv));
        sum += ll.lightDiffuse[i].rgb * (lobe * mix(3.0, 4.5, pm) * atten * cone);
    }
    return sum;
}
// c: the lit colour so far; p camera-relative; nGeo the surface's own normal,
// nrm with its relief; cls its ThermalClass; ground: terrain or a road
// one family of rivulets along a world axis u: columns 18 cm apart, about half
// of them running, 2-8 cm wide, broken along their length (tY), crawling down;
// fw the pixel's width in u. When a rivulet is under ~3 pixels wide it fades to
// its own average, so far walls get an even darkening and no shimmer.
float GpRivulet(float u, float tY, float fw, float seed) {
    const float CW = 0.18;
    float col = floor(u / CW);
    float fu = fract(u / CW) - 0.5;
    float hc = gpHash(vec2(col, 5.1 + seed));
    // (uneven: some columns empty, the rest wide or thin, thinning and swelling
    // as they go and wandering a little from side to side, so no even stripes)
    float hw = mix(0.04, 0.14, gpHash(vec2(col, 2.3 + seed))) * mix(0.5, 1.2, gpNoise(vec2(col * 5.3 + seed, tY * 1.6)));
    float off = (gpHash(vec2(col, 7.9 + seed)) - 0.5) * (0.9 - 2.0 * hw) +
                0.18 * (gpNoise(vec2(col * 3.1 + 11.0 + seed, tY * 2.3)) - 0.5);
    float along = gpNoise(vec2(col * 1.7 + 3.0 + seed, tY + hc * 20.0));
    float on = step(hc, 0.22 + 0.2 * max(skyRain.x, skyRain2.z)) * smoothstep(0.45, 0.65, along);
    float line = 1.0 - smoothstep(hw * 0.55, hw, abs(fu - off));
    float wPix = 2.0 * hw * CW / max(fw, 1e-5);
    float aa = 1.0 - smoothstep(1.5, 4.0, wPix);
    // (and the columns themselves under ~2 pixels: the whole family's average)
    float avg = 0.6 * 2.0 * 0.14 * 0.55;
    float lineAA = mix(line * on, hw * 1.6 * on, aa);
    return mix(lineAA, avg, smoothstep(1.0, 0.4, CW / max(fw, 1e-5) * 0.25));
}
// the face's own normal (camera-relative world), from the screen-space change in
// position; taken in uniform flow, before any branch. Zero when it can't tell.
vec3 GpFaceNormal(vec3 p) {
    vec3 n = cross(dFdx(p), dFdy(p));
    float l = dot(n, n);
    return l > 1e-12 ? n * inversesqrt(l) : vec3(0.0);
}
// the splash where a drop hits: a small crown of water that throws the sky back
// at its outer rim and bends the ground darker inside it for a moment.
// xy: its slope, z: outer rim 0..1, w: inner 0..1
vec4 GpImpacts(vec2 w, float t, float rate) {
    vec4 o = vec4(0.0);
    for (int layer = 0; layer < 2; layer++) {
        vec2 q = w * 5.0 + float(layer) * vec2(0.53, 0.29);
        vec2 cell = floor(q);
        float h = gpHash(cell + float(layer) * 31.0);
        float period = 0.45 + 0.6 * gpHash(cell + 4.7);
        float tt = t / period + h * 9.0;
        // (not every cell every time: lighter rain, fewer)
        if (gpHash(cell + floor(tt) * 1.37) > rate) continue;
        float a = fract(tt) * period / 0.28;
        if (a >= 1.0) continue;
        vec2 c = cell + 0.25 + 0.5 * vec2(gpHash(cell + floor(tt) + 2.3), gpHash(cell + floor(tt) + 8.1));
        vec2 d = (q - c) / 5.0;
        float dist = length(d);
        float r = 0.01 + a * 0.07;
        float k = 1.0 - a;
        // (a crown of droplets, not a drawn circle: broken, uneven, soft)
        float ang = atan(d.y, d.x);
        float broken = smoothstep(0.3, 0.65, gpNoise(vec2(ang * 1.3 + h * 50.0, h * 30.0 + float(layer) * 7.0)));
        float rim = smoothstep(0.013, 0.0, abs(dist - r * (0.9 + 0.2 * broken))) * k * k * (0.55 + 0.45 * broken);
        float inner = smoothstep(r, r * 0.4, dist) * k * (0.6 + 0.4 * smoothstep(0.3, 0.0, a));
        o.xy += d / max(dist, 1e-4) * rim * 0.8;
        o.z = max(o.z, rim);
        o.w = max(o.w, inner);
    }
    return o;
}
// Rain on a window seen from outside (the cockpit's own glass from inside has
// ApplyScreenRain's): beads sitting on it and a few running down with a thin
// wet trail. q: metres on the glass; down: which way is down in q; fw: a
// pixel's size there (m). xy how a drop tilts the glass's normal (in the
// down frame: across, down), z how much it covers.
vec3 GpGlassDrops(vec2 q, vec2 down, float t, float amount, float fw) {
    vec2 dy = down, dx = vec2(-dy.y, dy.x);
    vec2 p = vec2(dot(q, dx), dot(q, dy)) / 0.03; // (3 cm cells)
    vec3 o = vec3(0.0);
    // (the beads' cells turned and warped off the window's lines, each bead
    // anywhere in its cell: no rows)
    vec2 pb = vec2(p.x * 0.86 - p.y * 0.51, p.x * 0.51 + p.y * 0.86);
    pb += 0.45 * vec2(sin(pb.y * 0.37 + 1.3), sin(pb.x * 0.41 + 4.1));
    vec2 id = floor(pb), f = fract(pb) - 0.5;
    float h = gpHash(id + 0.5);
    if (h < amount * 0.8) {
        // (uneven: mostly small, a few big, sagging a little under their weight)
        float hr = gpHash(id + 11.3);
        float r = mix(0.06, 0.34, hr * hr);
        vec2 c = (vec2(gpHash(id + 3.1), gpHash(id + 7.7)) - 0.5) * max(1.0 - 2.0 * r, 0.0);
        vec2 d = (f - c) * vec2(1.0, mix(1.0, 0.8, hr));
        float ang = atan(d.y, d.x);
        float m = smoothstep(r, r * 0.5, length(d) * (1.0 + 0.15 * sin(ang * 3.0 + h * 40.0)));
        o = vec3(d / r * m, m);
    }
    float col = floor(p.x * 0.5);
    float hc = gpHash(vec2(col, 5.0));
    if (hc < amount * 0.8) {
        float yy = p.y * 0.12 - t * (0.25 + 0.5 * hc);
        float cid = floor(yy), fy = fract(yy) - 0.5;
        if (gpHash(vec2(col, cid)) < 0.5) {
            float fx = (fract(p.x * 0.5) - 0.5 - (gpHash(vec2(col, cid + 0.3)) - 0.5) * 0.5 + 0.1 * sin(yy * 9.0 + hc * 6.0)) * 2.0;
            vec2 hd = vec2(fx, (fy - 0.3) / 0.12);
            float head = smoothstep(0.3, 0.18, length(hd * vec2(1.0, 0.8)));
            float trail = smoothstep(0.07, 0.0, abs(fx)) * step(fy, 0.3) * smoothstep(-0.5, 0.3, fy) * 0.5;
            float m = max(head, trail);
            if (m > o.z) o = vec3((head >= trail ? hd / 0.3 : vec2(fx / 0.07, 0.0)) * m, m);
        }
    }
    // (far: too small to see one by one, a fine wet sheen instead)
    float keep = 1.0 - smoothstep(0.15, 0.4, fw / 0.03);
    o.xy *= keep;
    o.z = mix(amount * 0.15, o.z, keep);
    return o;
}
vec3 GpWet(vec3 c, vec3 p, vec3 nGeo, vec3 nFace, vec3 nrm, float sunVis, int cls, bool ground) {
    if (skyRain.x <= 0.002 && skyRain.y <= 0.002) return c;
    if ((WC & 512) != 0) return c * 0.8;
    float dist = length(p);
    if (dist > 900.0) return c;
    vec3 wp = p + vec3(skyWorld.x, skyCam.x, skyWorld.y);
    if (wp.y < skyCam.w - 0.05) return c; // (under the sea)
    // (a forest block's trees: their textures are named for the forest (les...), as
    // the ground's are, so they were wetted as ground, with puddles and what
    // those mirror, on every layer of leaves: 15 ms of a thaw's or late fall's
    // frame inside a forest. As leaves. GPDBG_WETCUT 268435456: as before)
    if ((WC & 268435456) == 0) {
        if (cls == 8 && seasonObj.x > 0.5 && seasonObj.w > 0.5) { cls = 5; ground = false; }
        // (only puddles standing, all else dry: nothing to do where none can)
        if (max(skyRain.x, skyRain2.z) <= 0.002 && skyRain.z <= 0.002 &&
            !((ground || cls == 1 || cls == 3 || cls == 8) && nGeo.y > 0.94)) return c;
    }
    // (grass and leaves past 20 m, most of the overdraw: darker as they wet, no
    // cover test, no glints; out in the rain anyway, and dripping under trees)
    if ((cls == 4 || cls == 5) && dist > 20.0) {
        float w1 = skyRain.x * max(smoothstep(-0.3, 0.6, nGeo.y), 0.5);
        return c * (1.0 - 0.3 * w1) + fogColor.rgb * 0.004 * w1;
    }
    float up = nGeo.y;
    // walls: sample the cover a little out from them, so an eave keeps the wall under it dry
    // (near: soft edges, streaks, ripples, lamps; further out only the cheap part)
    bool near = dist < 45.0;
    float occ;
    // (grass and leaves, most of the overdraw: one filtered tap, and low down as the ground)
    bool foliage = cls == 4 || cls == 5;
    float expo = GpRainExposure(p + nGeo * (abs(up) < 0.6 ? 0.35 : 0.05), dist < 25.0 && !foliage && (WC & 1) == 0 && !GpPlainView(), occ);
    float expoRain = expo; // (where drops really land)
    if ((WC & 1024) != 0) return c * (1.0 - 0.4 * expo * skyRain.x);
    if ((WC & 1) == 0) expo = GpWetHistory(p, wp, wp.xz + (abs(up) < 0.6 ? nGeo.xz * 0.35 : vec2(0.0)), ground || cls == 4, expo);
    // (open ground in a house's lee still takes some wind-blown rain: drier, not dry)
    if (ground) expo = max(expo, 0.4 * smoothstep(2.0, 6.0, occ));
    if (expo <= 0.0) return c;
    // leaves and grass, and anything far that isn't ground: darker and a touch of
    // sheen, no more (they are most of the overdraw)
    if (cls == 4 || cls == 5 || (dist > 160.0 && !ground && cls != 1)) {
        float w0 = skyRain.x * expo * max(smoothstep(-0.3, 0.6, up), 0.5);
        float fr = 0.03 + 0.97 * pow(1.0 - abs(dot(nGeo, normalize(-p))), 5.0);
        vec3 g0 = c * (1.0 - 0.3 * w0) + fogColor.rgb * fr * 0.08 * w0;
        // wet grass and leaves near by: water beads on the blades catch the sun
        // and the lamps in small broken glints
        vec3 cellP = floor(wp * 28.0);
        float bead = dist < 40.0 ? smoothstep(0.78, 0.95, gpHash(cellP.xz + cellP.y * 0.37)) : 0.0;
        if (bead > 0.0 && dist < 20.0) {
            vec3 v0 = normalize(-p);
            vec3 nb = normalize(nrm + vec3(gpHash(cellP.xz + 3.1) - 0.5, 0.2, gpHash(cellP.xz + 7.7) - 0.5) * 1.2);
            float sp = pow(max(dot(nb, normalize(normalize(vToSun) + v0)), 0.0), 40.0) * sunVis;
            vec3 lampG = ll.lightCount.x > 0.5 && dist < 30.0 ? GpLocalSpecular(p, nb, v0, 0.0) : vec3(0.0);
            g0 += (vSunCol * sp * 1.5 + lampG * 0.7 + fogColor.rgb * 0.06) * bead * w0 * (1.0 - smoothstep(25.0, 40.0, dist));
        }
        return g0;
    }
    // water runs down walls in dark streaks that crawl slowly down
    // (walls take the rain too: a soaked wall darkens all over, the streaks darker still)
    float facing = max(smoothstep(-0.3, 0.6, up), 0.5 * (1.0 - smoothstep(0.6, 0.9, abs(up))));
    float streak = 0.0, rivulet = 0.0;
    // (a gable's smooth normal leans into the roof's: still a wall)
    float wallWet = max(skyRain.x, skyRain2.z);
    if ((WC & 128) == 0 && abs(nGeo.y) < 0.7 && dist < 120.0 && thermal.z > 0.5) {
        // (along the wall in the world's own x and z, weighted by which way the
        // wall runs: the columns never depend on a per-pixel normal, so they
        // stay straight down and steady; the smooth normal only weighs them)
        vec2 side = normalize(vec2(-nGeo.z, nGeo.x) + vec2(1e-4, 0.0));
        vec2 wgt = side * side;
        // (a pixel's width on the wall, about 1/1080 of a 70 degree view)
        float fw = dist * 0.0013 / max(abs(dot(nGeo, p / max(dist, 1e-3))), 0.08);
        float tY = wp.y * 0.45 + skyWorld.z * 0.06;
        rivulet = wgt.x * GpRivulet(wp.x, tY, fw * abs(side.x), 0.0) + wgt.y * GpRivulet(wp.z, tY, fw * abs(side.y), 17.0);
        rivulet *= (1.0 - smoothstep(40.0, 60.0, dist)) * (1.0 - smoothstep(0.5, 0.7, abs(nGeo.y)));
        // and broad damp runs under ledges and sills, long and straight down
        // (patchy: broken up along their length too, and lighter than the thin runs)
        float broad = wgt.x * gpNoise(vec2(wp.x * 1.2, wp.y * 0.12 + 1.7)) + wgt.y * gpNoise(vec2(wp.z * 1.2 + 5.0, wp.y * 0.12 + 1.7));
        float patchy = wgt.x * gpNoise(vec2(wp.x * 0.6 + 9.0, wp.y * 0.6)) + wgt.y * gpNoise(vec2(wp.z * 0.6 + 13.0, wp.y * 0.6));
        streak = smoothstep(0.5, 0.85, broad) * smoothstep(0.3, 0.7, patchy) * 0.55 * (1.0 - smoothstep(80.0, 120.0, dist));
        streak = max(streak, rivulet * 0.65) * (0.6 + 0.4 * wallWet);
    }
    // (walls hold their water longer than open ground)
    // (soon soaked: a road in steady rain reads wet all over, not half dry)
    float wet = expo * max(pow(skyRain.x, 0.6) * facing, mix(skyRain.x, wallWet, step(0.5, thermal.z)) * streak * 0.9);
    // what it is made of: how dark and how glossy wetting makes it
    float darkK = 0.45, glossK = 0.55;
    if (cls == 1) { darkK = 0.55; glossK = 0.8; }          // asphalt
    else if (cls == 2) { darkK = 0.4; glossK = 0.6; }      // stone
    else if (cls == 3 || cls == 8) { darkK = 0.5; glossK = 0.45; } // soil, ground
    else if (cls == 4) { darkK = 0.3; glossK = 0.3; }      // grass
    else if (cls == 5) { darkK = 0.25; glossK = 0.35; }    // leaves
    else if (cls == 6) { darkK = 0.45; glossK = 0.4; }     // wood
    else if (cls == 7) { darkK = 0.1; glossK = 0.85; }     // sheet metal
    else if (cls == 9) { darkK = 0.5; glossK = 0.15; }     // cloth
    // puddles: flat ground and roads, in its hollows (a soft noise), filling with the rain
    float puddle = 0.0;
    if ((WC & 2) == 0 && (ground || cls == 1 || cls == 3 || cls == 8) && up > 0.94 && skyRain.y > 0.0) {
        // (gradient noise, round shapes: value noise's cells showed through the
        // sharp edge as stair-stepped outlines a metre across; GPDBG_WETCUT
        // 67108864 the old mask)
        float m;
        float th = 1.0 - skyRain.y * 0.5;
        if ((GP_WETCUT & 67108864) != 0)
            m = gpNoise(wp.xz * 0.21) * 0.65 + (dist < 60.0 ? gpNoise(wp.xz * 1.3 + 3.7) * 0.35 : 0.175);
        else {
            m = (gpNoiseD(wp.xz * 0.21).x * 0.75 + 0.5) * 0.65;
            // (the finer noise adds 0.4375 at the most: not where that makes no puddle)
            if (dist >= 60.0 || GpPlainView()) m += 0.175;
            else if (m + 0.44 > th) m += (gpNoiseD(wp.xz * 1.3 + 3.7).x * 0.75 + 0.5) * 0.35;
        }
        puddle = smoothstep(th, th + 0.08, m) * expo * smoothstep(0.94, 0.985, up);
    }
    // the surface's normal under the water: rings where drops land (while it rains, near)
    vec3 v = normalize(-p);
    // (a thin film keeps the ground's relief, so wet stones and ruts catch the light
    // unevenly; only standing water lies flat)
    // (standing water lies level, whatever the slope under it: straight up, only
    // its ripples on it; the owner 11-30)
    float level = smoothstep(0.0, 0.35, puddle);
    vec3 nW = normalize(mix(nrm, normalize(mix(nGeo, vec3(0.0, 1.0, 0.0), level)), min(0.15 * wet + 0.95 * puddle, 1.0)));
    vec2 rg = vec2(0.0);
    float rip = skyRain.z * expoRain * clamp(1.0 - dist / 40.0, 0.0, 1.0);
    if ((WC & 4) == 0 && near && rip > 0.0 && up > 0.6) {
        rg = GpRipples(wp.xz, skyWorld.z) * rip;
        nW = normalize(nW + vec3(rg.x, 0.0, rg.y) * (0.15 + 0.35 * puddle));
    }
    vec3 nP = normalize(mix(nW, vec3(rg.x * 0.5, 1.0, rg.y * 0.5), level));
    // (a wet wall is rough: it darkens but hardly mirrors; low reflections are of
    // other walls and trees more often than of sky)
    float wall = 1.0 - smoothstep(0.5, 0.9, up);
    float gloss = max(wet * glossK * (1.0 - 0.75 * wall), puddle);
    darkK = min(darkK * (1.0 + 0.4 * wall), 0.7);
    float e = mix(60.0, 900.0, puddle);
    float fres = 0.03 + 0.97 * pow(1.0 - max(dot(nP, v), 0.0), 5.0);
    vec3 r = reflect(-v, nP);
    vec3 sky = (dist < 60.0 && (WC & 16) == 0 ? GpSkyColor(normalize(vec3(r.x, max(r.y, 0.03), r.z)), fogColor.rgb) : fogColor.rgb) * (0.35 + 0.65 * smoothstep(0.0, 0.35, r.y));
    // standing water mirrors what stands round it (screen-space; the sky where
    // the ray finds nothing on screen)
    if (skySsr.y > 0.5 && puddle > 0.05 && dist < 60.0 && r.y > 0.0 && !GpPlainView()) {
        float conf;
        vec3 hit = GpSsr(p + nGeo * 0.03, r, 0.1 + dist * 0.004, 30.0 + dist * 0.5, 10, 0.0, conf);
        sky = mix(sky, hit, conf * smoothstep(0.05, 0.4, puddle) * (1.0 - smoothstep(40.0, 60.0, dist)));
    }
    fres = mix(fres, min(fres, 0.12), wall);
    // (the lamps' highlights take the relief only near by: further off a
    // pixel spans many bumps and a sharp highlight on them flickers as you move)
    vec3 nLamp = normalize(mix(nP, mix(nGeo, vec3(nP.x, max(nP.y, 0.0), nP.z), puddle), smoothstep(6.0, 25.0, dist)));
    vec3 lamps = (WC & 32) == 0 && dist < 250.0 && ll.lightCount.x > 0.5 ? GpLocalSpecular(p, nLamp, v, puddle) * (0.35 + 0.65 * smoothstep(0.6, 0.95, up)) : vec3(0.0);
    vec3 spec = vSunCol * sunVis * pow(max(dot(nP, normalize(normalize(vToSun) + v)), 0.0), e) * (e + 8.0) * 0.006 + lamps;
    if (skyRain2.y > 0.5) return lamps * gloss * 4.0 + vec3(0.0, ll.lightCount.x / 8.0 * 0.25, 0.0);
    vec3 dark = c * (1.0 - darkK * wet) * (1.0 - 0.35 * puddle) * (1.0 - 0.18 * rivulet * expo);
    vec3 col = dark + (sky * fres + spec) * gloss;
    // drops landing (near, on what faces up, while it rains): the rim throws the
    // sky back, inside it the ground shows darker and bent
    if ((WC & 8) == 0 && dist < 22.0 && up > 0.7 && skyRain.z > 0.05 && expoRain > 0.02) {
        // (on a vehicle's or soldier's top: tiny quick splashes, not the ground's rings)
        bool still = ground || thermal.z > 0.5;
        vec4 im = GpImpacts(wp.xz * (still ? 1.0 : 3.5), skyWorld.z * (still ? 1.0 : 1.6), 0.35 + 0.6 * skyRain.z) *
                  expoRain * (1.0 - smoothstep(12.0, 22.0, dist)) * (still ? 1.0 : 0.6);
        vec3 skyUp = GpSkyColor(normalize(vec3(im.x, 1.0, im.y)), fogColor.rgb);
        float onGrass = cls == 4 || cls == 8 ? 0.75 : 1.0; // (lost among the blades)
        col = col * (1.0 - 0.45 * im.w * onGrass) + skyUp * (1.0 * im.z + 0.12 * im.w) * onGrass + spec * im.z * 0.7;
    }
    return col;
}
// The surface's class (its texture's thermal class, TextureBump.hpp), and
// whether it is a conifer's needles (16 added for those)
int GpClsRaw() { return int(floor(bumpCtl.y * 0.5 + 0.01)); }
int GpCls() { int c = GpClsRaw(); return c >= 16 ? c - 16 : c; }
bool GpNeedles() { return GpClsRaw() >= 16; }
// Seasons (Season.hpp: skySeason, skySeason2; what is drawn: seasonObj).
// A colour of the same brightness as c, of the hue of t
vec3 GpRetint(vec3 c, vec3 t) {
    const vec3 W = vec3(0.30, 0.59, 0.11);
    return t * (dot(c, W) / max(dot(t, W), 0.02));
}
// how green a texel is (leaves and grass against twigs, bark and soil)
float GpGreenness(vec3 c) { return smoothstep(0.012, 0.07, c.g - 0.5 * (c.r + c.b)); }
// a tree's own number, 0 to 1 (drawn in a batch: the first one's, and how far from it)
float GpOwn() { return seasonObj.y + vSnowBody.x; }
// Leaves through the year: fresh in spring, turning in the fall (by the kind of
// tree, and each tree at its own pace), then falling leaf by leaf (twigs and
// branches stay). False: this texel's leaf has fallen.
bool GpSeasonFoliage(inout vec3 c, vec2 uv, int cls) {
    if (skySeason2.w < 0.5 || thermal.y > 0.5 || cls != 5 || seasonObj.w < 0.5) return true; // (not what moves: camo nets)
    int kind = int(seasonObj.x + 0.5);
    if (GpNeedles() || kind == 1) return true;
    if (kind == 0) kind = 5;
    float own = GpOwn();
    // (the flowering cherry (7): its picture pink all over; its leaves green
    // but in its blossom (seasonObj.x's fraction), mid April to early May,
    // when its leaves aren't out yet; the owner 12-02)
    if (kind == 7) {
        float blossom = clamp((seasonObj.x - 7.0) / 0.45, 0.0, 1.0);
        float pink = smoothstep(0.015, 0.08, 0.5 * (c.r + c.b) - c.g);
        if (pink > 0.0) c = mix(c, GpRetint(c, vec3(0.30, 0.56, 0.17)), pink * (1.0 - blossom));
    }
    float leafy = GpGreenness(c);
    if (leafy <= 0.0) return true;
    // (each leaf a cell of the texture, its own number)
    vec2 cell = floor(uv * 48.0);
    float v = gpHash(cell + 0.37);
    // falling: the trees bare at their own pace, each leaf in turn
    float loss = clamp(skySeason.y * 1.2 - 0.1 + (own - 0.5) * 0.3, 0.0, 1.0);
    // (a tall, narrow crown (poplars, firs the names miss): at most half its
    // leaves fall, the rest dull brown; with snow lying, snow-laden, the owner 12-10)
    bool tall = kind == 8;
    float snowy = tall ? smoothstep(0.03, 0.35, skySeason.z) * (1.0 - 0.7 * skySeason2.z) : 0.0;
    float fineV = gpHash(floor(uv * 256.0) + 0.37);
    if (leafy > 0.35 && (tall ? snowy < 0.05 && fineV < loss * 0.33 : v < loss * 1.02)) return false;
    // turning
    float a = clamp(skySeason.x * 1.35 - own * 0.35, 0.0, 1.0);
    if (a > 0.0) {
        vec3 yellow = vec3(0.80, 0.66, 0.16), golden = vec3(0.86, 0.55, 0.12), orange = vec3(0.84, 0.38, 0.08);
        vec3 red = vec3(0.64, 0.15, 0.07), brown = vec3(0.45, 0.30, 0.14), russet = vec3(0.56, 0.33, 0.12);
        float w = gpHash(cell + 5.1);
        vec3 t;
        if (kind == 2 || kind == 8) t = mix(yellow, golden, w);
        else if (kind == 3) t = mix(brown, russet, w);
        else if (kind == 4) t = mix(orange, red, w * 0.7);
        else if (kind == 6) t = mix(red, brown, w);
        else t = own < 0.4 ? mix(yellow, golden, w) : own < 0.75 ? mix(orange, brown, w) : mix(red, orange, w);
        // (some leaves turn before the rest; the last ones on the tree are brown)
        float aLeaf = clamp(a * 1.4 - (1.0 - w) * 0.4, 0.0, 1.0);
        t = mix(t, brown, skySeason.y * 0.6);
        c = mix(c, GpRetint(c, t) * 1.08, aLeaf * leafy);
    }
    if (tall && loss > 0.0) {
        // (the whole crown alike, by the texture itself, not by leaf cells or
        // cards: those came out patchy, card by card, the owner 12-10)
        float lumC = dot(c, vec3(0.30, 0.59, 0.11));
        c = mix(c, GpRetint(c, vec3(0.24, 0.25, 0.16)) * 0.85, clamp(loss * 1.5, 0.0, 1.0));
        if (snowy > 0.0) {
            vec3 sn = vec3(0.88, 0.90, 0.95) * (0.86 + 0.14 * fineV);
            c = mix(c, sn, clamp(snowy * (0.42 + 0.4 * smoothstep(0.12, 0.5, lumC)), 0.0, 0.85));
        }
    }
    // spring: fresh, light green
    if (skySeason2.x > 0.0)
        c = mix(c, GpRetint(c, vec3(0.42, 0.78, 0.22)) * 1.1, skySeason2.x * leafy * 0.6);
    return true;
}
// grass and green ground through the year: browning in the fall, fresh in spring
vec3 GpSeasonGrass(vec3 c, int cls) {
    if (skySeason2.w < 0.5 || thermal.y > 0.5 || (cls != 4 && cls != 8 && cls != 0)) return c;
    float g = GpGreenness(c);
    if (g <= 0.0) return c;
    float k = cls == 4 ? 0.6 : cls == 8 ? 0.45 : 0.25;
    c = mix(c, GpRetint(c, vec3(0.64, 0.56, 0.32)), skySeason2.y * k * g);
    if (skySeason2.x > 0.0) c = mix(c, GpRetint(c, vec3(0.42, 0.74, 0.24)), skySeason2.x * 0.35 * g);
    return c;
}
// How much snow lies here 0..1: on what faces up, the more snow the steeper
// the slope it holds on (thin snow only on the flat, deep snow to about 60
// degrees); patchy while it is thin; not under roofs (the rain's cover map),
// thinner under trees; not on men or vehicles (seasonObj.z), nor glass or sea
// (how much of a man's or vehicle's snow here is what is caked low on it, set by
// GpSnowCover for GpSnowColour: only that turns to slush and mud in the spring,
// mud doesn't fall from the sky; the owner 12-02)
float gpSnowLow = 0.0;
float GpSnowCover(vec3 p, vec3 nGeo, vec3 nrm, int cls, bool ground, float lum, vec2 uv, vec3 nFace) {
    // (men and vehicles (seasonObj.w < 0.5): the snow they had at the mission's
    // start (seasonObj.z), not the weather's now; what has settled on them since
    // while they stood still in falling snow (seasonObj.w / 0.45) on top only;
    // The owner 11-30)
    bool moving = seasonObj.w < 0.5;
    float S = moving ? seasonObj.z : skySeason.z;
    float accum = moving ? seasonObj.w / 0.45 : 0.0;
    // (men and vehicles late in the winter: what is caked low on them slush then
    // mud, kept through March after the snow has gone; the owner 12-01)
    float Slow = moving ? max(S, 0.45 * skySeason3.z) : S;
    float snowK = moving ? (seasonObj.x < -0.5 ? mix(0.45, 1.0, clamp(S + accum, 0.0, 1.0)) : 1.0) : seasonObj.z; // (a man: more the deeper it lies; the owner 12-01)
    if (skySeason2.w < 0.5 || max(S, Slow) + accum <= 0.002 || thermal.y > 0.5 || bumpCtl.z > 2.5 || snowK <= 0.0) return 0.0;
    // (men and vehicles: the snow's data from the model as made (vSnowRest: 1,
    // facing up, height above its bottom, inside), so it stays on the same
    // parts however it is posed or tilts; the owner 11-30)
    bool rest = vSnowRest.x > 0.5;
    float inside = rest ? clamp(vSnowRest.w, 0.0, 1.0) : 0.0;
    if (inside > 0.99) return 0.0;
    vec3 wp = p + vec3(skyWorld.x, skyCam.x, skyWorld.y);
    if (wp.y < skyCam.w + 0.15) return 0.0; // (the sea and the wet sand)
    // (a model whose normals point in, a canvas roof's: turned to face the way the
    // face seen does, so it takes the snow its top should)
    float restUp = vSnowRest.y;
    if (dot(nFace, nFace) > 0.5 && dot(nGeo, nFace) < -0.2) { nGeo = -nGeo; nrm = -nrm; restUp = -restUp; }
    float dist = length(p);
    // (a tree or bush sways: its pattern goes by its texture and its own number,
    // which move with it, not by where it is in the world)
    // (and men and vehicles by their texture as they move)
    bool plant = seasonObj.x > 0.5 && !moving;
    vec2 q = plant ? uv * 9.0 + GpOwn() * 37.0 : moving ? uv * 9.0 : wp.xz;
    // (needles and leaves: clumps on the branches' tops)
    // (any tree's or bush's leaves, whatever its texture is called: a flat card of
    // them facing up took a whole sheet of snow; the owner 12-02)
    if (cls == 5 || (plant && cls != 6)) {
        if (plant && int(seasonObj.x + 0.5) == 8) return 0.0; // (a tall narrow crown: its snow its own, GpSeasonFoliage)
        float clump = smoothstep(0.35, 0.75, gpNoise(plant ? q * 0.7 : wp.xz * 6.0 + wp.y * 3.0));
        if (plant) clump *= smoothstep(0.2, 0.6, gpNoise(q * 2.3 + 1.7)) * 0.8;
        return smoothstep(0.1, 0.6, moving && rest ? restUp : nGeo.y) * clump * smoothstep(0.05, 0.5, S + accum) * 0.85 * snowK * (1.0 - inside);
    }
    float nz = gpNoise(q * 0.35) * 0.6 + gpNoise(q * 2.7 + 3.0) * 0.4; // 0..1
    float up = mix(nGeo.y, nrm.y, 0.4);
    float Sup = min(1.0, S + accum); // (what faces up: the settled snow too)
    float thr = mix(0.80, 0.42, Sup); // (thin snow: to about 35 degrees; deep: about 65)
    float slope = smoothstep(thr - 0.05, thr + 0.07, up + (nz - 0.5) * 0.14);
    // (a man or vehicle with the model's data: the start's snow on what faces up
    // on the model as made, wherever that points now; what settled since it
    // stood still on what faces up now)
    // (the snow settling since, while it stood still in the falling snow: on
    // what faces up on the model as made too, adding to the start's, so it
    // doesn't shift as a man changes his stance; the owner 12-01)
    // (a man: from a wider set of angles, his thighs, the back of his vest,
    // his pack's top, not only his head and arms; the owner 12-01)
    // (a man's: by how much each part faces up, thin on what slopes, so not one
    // even white; a little more on his upper back and pack; his arms (made held
    // out, so their faces up on the model are no guide) a little, by which way
    // they face now; his face and what he holds clean, unless the mission began
    // in a snowstorm, and then less; the owner 12-01)
    // (the tops' snow gone late in the winter, as the snowstorms turn to rain:
    // skySeason3.x; the owner 12-01)
    if (moving && rest) {
        bool manR = seasonObj.x < -0.5;
        float St = S * (1.0 - skySeason3.x);
        float thrS = manR ? mix(0.62, 0.22, St) : mix(0.80, 0.42, St);
        float soft = manR ? 0.22 : 0.06;
        float upR = restUp;
        float armR = 0.0;
        if (manR) {
            float flag = vSnowRest.x;
            bool held = vSnowRest.z > 9.5;
            // (his head, 5 (faded over his neck, so no edge), and what he
            // holds: clean; in a snowstorm's start a little; the owner 12-02)
            float headK = smoothstep(2.1, 4.9, flag);
            if (held) headK = 1.0;
            if (headK > 0.0) {
                snowK *= 1.0 - headK * (skySeason3.w < 0.5 ? 1.0 : 0.7);
                if (snowK <= 0.0) return 0.0;
            }
            upR = max(upR, clamp(min(flag, 2.0) - 1.0, 0.0, 1.0) * 0.6 * (1.0 - headK));
            armR = vSnowBody.w > 3.5 ? clamp(vSnowBody.w - 4.0, 0.0, 1.0) : 0.0;
        }
        slope = St > 0.002 ? smoothstep(thrS - soft, thrS + soft, upR + (nz - 0.5) * (manR ? 0.3 : 0.14)) : 0.0;
        if (manR) {
            slope *= mix(0.45, 1.0, smoothstep(0.35, 0.9, upR)) * mix(0.7, 1.0, nz);
            slope = mix(slope, smoothstep(thrS, thrS + 0.3, up + (nz - 0.5) * 0.3) * 0.35, armR);
        }
        if (accum > 0.0) {
            float SA = min(1.0, St + accum * 1.5);
            float thrA = manR ? mix(0.62, 0.22, SA) : mix(0.80, 0.42, SA);
            slope = max(slope, smoothstep(thrA - soft, thrA + soft, mix(upR, up * 0.35, armR) + (nz - 0.5) * 0.14) * smoothstep(0.0, 0.15, accum));
        }
    }
    // (what moves: its lowest part caked whatever way it faces (wheels, tracks,
    // the hull's skirts; a man's boots), seasonObj.y its bottom's height)
    // (a wheel turns: all of it caked, whichever way its faces point now, in a
    // pattern that goes round with it (its texture's), up to above the wheels'
    // tops, then thinning up the hull; the owner 11-30)
    if (moving) {
        bool man = seasonObj.x < -0.5;
        // (patchy, the paint and rubber through it: splashes, not a skirt;
        // The owner 11-30: up to the door handles was too much)
        // (more on the dark rubber of tyres and tracks, what meets the snow;
        // little on a wheel's lighter hub and the paint; the owner 11-30; the rubber's
        // band reaching over a big wheel's top, so none of it slides as it turns)
        float rubber = 1.0 - smoothstep(0.12, 0.35, lum);
        // (a wheel's hub, nearer its middle, cleaner: the paint caked only low
        // down; a wheel found on the model (vSnowRest.w < 0: how far out from
        // its middle) by that: the tyre caked, the hub hardly; the owner 12-01)
        float wheelR = rest && !man && vSnowBody.w > 4.5 ? min(length(vSnowBody.xy), 1.0) : -1.0;
        if (wheelR >= 0.0) rubber = smoothstep(0.62, 0.92, wheelR + (nz - 0.5) * 0.14); // (a ragged edge)
        float top = man ? 0.06 + 0.12 * min(1.0, Slow + accum) : mix(0.28, 1.15, rubber); // (a man's boots: to the ankles, higher when deep)
        float above = rest ? vSnowRest.z : wp.y - seasonObj.y; // (on the model as made: a man lying down keeps it on his boots)
        float low = wheelR >= 0.0 ? mix(0.45, 1.0, rubber) : 1.0 - smoothstep(top, top + (man ? 0.15 : 0.35), above); // (the hub: a little spatter)
        float fine = gpNoise(uv * 41.0 + 5.0);
        float caked = man ? low * smoothstep(0.3, 0.65, nz * 0.6 + fine * 0.4 + Slow * 0.25) * mix(0.75, 1.0, Slow) / max(snowK, 0.45)
                          : low * smoothstep(0.5, 0.8, nz * 0.6 + fine * 0.4 + Slow * 0.15 + rubber * 0.3) * mix(wheelR >= 0.0 ? 0.35 : 0.2, 0.8, rubber); // (hubs: between clean and caked; the owner 12-02)
        gpSnowLow = caked * low / max(caked * low + slope * (1.0 - low), 1e-4);
        slope = mix(slope, caked, low); // (by the wheel's own pattern only: nothing by which way it faces)
    }
    // (thin: in patches, the texture's dark hollows first; deep: all over)
    float depth = smoothstep(0.0, 0.3, (moving ? max(Sup, Slow) : Sup) * 1.25 + (nz - 0.5) * 0.5 - (lum - 0.4) * 0.25);
    float cov = slope * depth;
    if (cov <= 0.0) return 0.0;
    // (roads: driven and walked on, the snow packed down and broken by tracks)
    if (cls == 1) cov *= 0.45 + 0.35 * smoothstep(0.3, 0.7, gpNoise(wp.xz * vec2(0.6, 0.6) + 7.0));
    // (under a roof none; under a tree's crown, thinner; a tree's own crown is
    // in that cover map, and as it sways it would flicker in and out: not trees)
    if (!plant && !moving) {
        float occ;
        gpCoverSoft = 3.0;
        float expo = GpRainExposure(p + nGeo * 0.05, true, occ);
        gpCoverSoft = 1.0;
        expo = smoothstep(0.0, 0.8, expo);
        cov *= ground || cls == 8 || cls == 4 ? mix(0.3, 1.0, expo) : expo;
    }
    // (melting: greyer, broken up, the dark ground coming through)
    if (skySeason2.z > 0.0 && !moving) cov *= 1.0 - skySeason2.z * smoothstep(0.55, 0.85, nz + 0.3 * (1.0 - S));
    // (the spring thaw (skySeason2.w: 1 + it): the thin snow goes first, the
    // thick clumps (drifts, hollows, a few metres across) last, through March;
    // The owner 12-01)
    float thaw = clamp(skySeason2.w - 1.0, 0.0, 1.0);
    if (thaw > 0.0 && !moving) {
        float cn = gpNoise(wp.xz * 0.11 + 11.0) * 0.6 + gpNoise(wp.xz * 0.55 + 5.0) * 0.3 + nz * 0.1;
        float thr = 0.05 + 0.75 * pow(thaw, 0.8); // (1 March: the thin half gone; clumps to the first days of April)
        cov *= smoothstep(thr, thr + 0.08, cn);
    }
    return clamp(cov * snowK * (1.0 - inside), 0.0, 1.0);
}
// the snow's own colour (a cold white; greyer and wetter as it melts), with the
// texture's grain faintly through it
// (a vehicle's, through the spring: slush, grey-brown and wet; the owner 12-01)
vec3 GpSnowColour(vec3 tex, vec3 p) {
    vec3 sn = vec3(0.90, 0.92, 0.96) * (0.93 + 0.14 * dot(tex, vec3(0.30, 0.59, 0.11)));
    // (men and vehicles late in the winter: slush, then mud; the owner 12-01)
    if (seasonObj.w < 0.5 && skySeason3.y + skySeason3.z > 0.0 && gpSnowLow > 0.0) {
        float g = dot(tex, vec3(0.30, 0.59, 0.11));
        vec3 top = mix(sn, sn * vec3(0.80, 0.81, 0.82), clamp(skySeason3.y * 1.6, 0.0, 1.0)); // (on top: wet snow, still white)
        vec3 c = mix(sn, vec3(0.50, 0.47, 0.42) * (0.9 + 0.2 * g), clamp(skySeason3.y * 1.6, 0.0, 1.0));
        return mix(top, mix(c, vec3(0.25, 0.20, 0.14) * (0.8 + 0.3 * g), smoothstep(0.0, 0.3, skySeason3.z)), gpSnowLow);
    }
    if (seasonObj.w < 0.5 && skySeason3.y > 0.0) return mix(sn, sn * vec3(0.80, 0.81, 0.82), clamp(skySeason3.y * 1.6, 0.0, 1.0));
    return mix(sn, sn * vec3(0.78, 0.79, 0.80), seasonObj.w < 0.5 ? 0.0 : skySeason2.z * 0.6);
}
// mud: dark wet earth, the texture's grain a little through it
vec3 GpMudColour(vec3 tex, vec2 uv) {
    float g = gpNoise(uv * 31.0 + 7.0);
    return vec3(0.25, 0.20, 0.14) * (0.75 + 0.35 * g) * (0.9 + 0.2 * dot(tex, vec3(0.30, 0.59, 0.11)));
}
// a man's and a vehicle's dirt (seasonObj2), {snow, mud} 0..1: a man's knees
// and elbows from lying (his hips and belly less, never his face, chest or
// shoulders), his right knee from kneeling, in snow or mud (ComputeSnowBody,
// StanceDirtOn); a military vehicle's running gear and low down muddied
// (VehicleDirtOn); patchy, the core first, its edges going first as it falls
// off (the owner 12-01)
vec3 GpBodyDirt(vec2 uv, float lum) {
    if (skySeason2.w < 0.5 || thermal.y > 0.5 || bumpCtl.z > 2.5 || seasonObj.w > 0.5 || vSnowRest.x < 0.5) return vec3(0.0);
    if (vSnowRest.w > 0.99) return vec3(0.0); // (a vehicle's insides)
    float nz = gpNoise(uv * 3.2) * 0.6 + gpNoise(uv * 23.0 + 3.0) * 0.4;
    if (seasonObj.x < -0.5) {
        if (vSnowBody.w < 1.5) return vec3(0.0);
        float hip = vSnowBody.w < 3.5 ? clamp(vSnowBody.w - 2.0, 0.0, 1.0) : 0.0;
        float lyingR = max(max(vSnowBody.x, vSnowBody.y), max(vSnowBody.z * 0.9, hip * 0.5));
        float kneelR = max(vSnowBody.y, vSnowBody.x * 0.2);
        float r = max(lyingR, kneelR);
        if (r < 0.02) return vec3(0.0);
        float v = r * 0.65 + nz * 0.45;
        vec2 amt = vec2(max(seasonObj2.x * lyingR, seasonObj2.y * kneelR) / max(r, 0.02),
                        max(seasonObj2.z * lyingR, seasonObj2.w * kneelR) / max(r, 0.02));
        // (subtler, the owner 12-05: smaller patches with softer edges, and see-through,
        // never a solid white or brown pad)
        vec2 cov = vec2(smoothstep(1.05 - amt.x * 0.6, 1.3 - amt.x * 0.6, v) * step(0.01, amt.x),
                        smoothstep(1.05 - amt.y * 0.6, 1.3 - amt.y * 0.6, v) * step(0.01, amt.y));
        cov.x *= 1.0 - 0.5 * max(skySeason3.y, skySeason3.z); // (thaw slush on the white: half again, the owner 12-06)
        return vec3(cov * smoothstep(0.08, 0.4, r) * 0.6, 0.0);
    }
    // (a wheel found on the model: wet round its rim, as the thaw goes and in
    // the mud; the owner 12-01)
    float wheelR = vSnowBody.w > 4.5 ? min(length(vSnowBody.xy), 1.0) : -1.0;
    float ring = wheelR >= 0.0 ? smoothstep(0.5, 0.62, wheelR) * (1.0 - smoothstep(0.74, 0.86, wheelR)) : 0.0;
    float thawWet = max(skySeason3.y, skySeason3.z);
    if (seasonObj2.x <= 0.0) return vec3(0.0, 0.0, ring * thawWet * 0.8);
    // (a vehicle: its wheels and tracks (the dark rubber) to above their tops,
    // its paint to the skirts, splashed)
    float rubber = wheelR >= 0.0 ? smoothstep(0.62, 0.92, wheelR + (nz - 0.5) * 0.14) : 1.0 - smoothstep(0.12, 0.35, lum);
    // (the tyres' outsides as before; the hubs, nearer the middle, cleaner: the
    // paint muddied only low down; wet round the mud; the owner 12-01)
    float top = mix(0.28, 1.2, rubber);
    float low = wheelR >= 0.0 ? mix(0.45, 1.0, rubber) : 1.0 - smoothstep(top, top + 0.4, vSnowRest.z); // (the hub: a little spatter)
    float fine = gpNoise(uv * 41.0 + 9.0);
    float m = low * smoothstep(0.45, 0.75, nz * 0.6 + fine * 0.4 + seasonObj2.x * 0.25 + rubber * 0.2) * mix(wheelR >= 0.0 ? 0.35 : 0.2, 0.9, rubber);
    // (not on its tops above the running gear: mud is thrown up, it doesn't
    // fall; the owner 12-02)
    if (wheelR < 0.0) m *= 1.0 - smoothstep(0.55, 0.85, vSnowRest.y) * smoothstep(0.5, 0.9, vSnowRest.z);
    m = clamp(m * min(1.0, seasonObj2.x * 1.4), 0.0, 1.0);
    float wet = wheelR >= 0.0 ? max(ring * min(1.0, seasonObj2.x * 1.4), ring * thawWet) * 0.8
                              : (1.0 - smoothstep(top + 0.05, top + 0.55, vSnowRest.z)) * (1.0 - m) * min(1.0, seasonObj2.x * 1.4) * 0.6;
    return vec3(0.0, m, wet);
}
// snow's own light: the sun through its grains (lighting it softer and wider
// round than paint, a little blue in the shade, glowing faintly at its edges
// against the light) and the sparkle of its crystals in the sun, close by
// (the owner 12-01)
vec3 GpSnowLit(vec3 lit, vec3 nrm, vec3 p, float sunVis, vec3 toSun, vec3 sunCol, bool still) {
    if (dot(sunCol, sunCol) <= 0.0 || dot(toSun, toSun) <= 0.0) return lit * vec3(0.95, 0.98, 1.05);
    vec3 L = normalize(toSun);
    vec3 V = -normalize(p);
    float nl = dot(nrm, L);
    float wrap = clamp((nl + 0.45) / 1.45, 0.0, 1.0);
    vec3 c = lit + sunCol * sunVis * max(0.0, wrap - max(nl, 0.0)) * 0.55;
    // (in the shade: the sky's blue in it)
    c *= mix(vec3(0.94, 0.98, 1.07), vec3(1.0), sunVis * smoothstep(0.0, 0.4, nl));
    // (against the light: its rim lit through)
    c += sunCol * sunVis * pow(clamp(dot(-V, L), 0.0, 1.0), 5.0) * (1.0 - abs(nl)) * 0.3;
    if (still && sunVis > 0.0) {
        float d = length(p);
        if (d < 45.0) {
            vec3 wp = p + vec3(skyWorld.x, skyCam.x, skyWorld.y);
            ivec3 cell = ivec3(floor(wp * 40.0));
            uint h = uint(cell.x) * 1597334677u ^ uint(cell.y) * 3812015801u ^ uint(cell.z) * 2798796415u;
            h = (h ^ (h >> 16)) * 2246822519u;
            h ^= h >> 13;
            float hv = float(h & 65535u) / 65535.0;
            if (hv > 0.94) {
                vec3 rnd = vec3(float((h >> 4) & 255u), float((h >> 12) & 255u), float((h >> 20) & 255u)) / 255.0 - 0.5;
                vec3 nf = normalize(nrm + rnd * 1.4);
                float g = pow(max(0.0, dot(nf, normalize(L + V))), 500.0);
                c += sunCol * sunVis * g * 7.0 * (1.0 - smoothstep(18.0, 45.0, d));
            }
        }
    }
    return c;
}
)"

// The sky's colour, shared by the sky itself and the distant fog so the two
// meet at the horizon: the scene's own horizon colour (sky texture, time of
// day, weather, the goggles), a deeper blue overhead, a warm band round the
// sun's side of the horizon when it is low, a glow round the sun.
// The clouds' noise (an integer hash: a float one loses its precision far
// from the origin and cut the clouds along straight lines), shared by the
// sky, the ground's cloud shadows and the sun's rays.
#define GP_CLOUD_GLSL R"(
float GpCHash(vec2 p) {
    ivec2 k = ivec2(floor(p + 0.5));
    uint h = uint(k.x) * 0x8da6b343u ^ uint(k.y) * 0xd8163841u;
    h ^= h >> 13u; h *= 0x5bd1e995u; h ^= h >> 15u;
    return float(h & 0xffffffu) / 16777216.0;
}
float GpCNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(GpCHash(i), GpCHash(i + vec2(1, 0)), f.x), mix(GpCHash(i + vec2(0, 1)), GpCHash(i + vec2(1, 1)), f.x), f.y);
}
float GpCFbm(vec2 p, int oct) {
    float a = 0.5, v = 0.0;
    mat2 r = mat2(0.8, -0.6, 0.6, 0.8);
    for (int i = 0; i < oct; i++) {
        v += a * GpCNoise(p);
        p = r * p * 2.03 + 17.1;
        a *= 0.5;
    }
    return v;
}
float GpCPuffs(vec2 p, int oct) {
    float v = 0.0, a = 0.55;
    for (int i = 0; i < oct; i++) {
        float n = GpCNoise(p);
        v += a * (1.0 - abs(2.0 * n - 1.0));
        p = mat2(0.8, -0.6, 0.6, 0.8) * p * 2.1 + 9.7;
        a *= 0.48;
    }
    return v;
}
// how much cloud stands over a place, 0..1 (detail 0: the broad shapes
// only, cheap, for shadows and rays; 1: as the sky draws them)
float GpCloudHeap(vec2 p, float cover, int detail) {
    float big = GpCNoise(p * 0.42 + 3.1) * 0.65 + GpCNoise(p * 0.95 + 11.0) * 0.35; // (where the heaps gather, and the gaps)
    float f = detail > 0 ? mix(GpCFbm(p * 1.25, 5), 1.0 - 0.95 * GpCPuffs(p * 1.7, 5), 0.35)
                         : mix(GpCFbm(p * 1.25, 3), 1.0 - 0.95 * GpCPuffs(p * 1.7, 2), 0.35);
    float n = big * 0.62 + f * 0.48;
    return smoothstep(0.0, 0.30, n - (1.0 - cover) * 0.92);
}
)"
#define GP_SKY_GLSL R"(
#ifndef GP_WETCUT
#define GP_WETCUT 0
#endif
layout(std140) uniform SkyConstants {
    vec4 skyToSun;  // towards the sun; w: day 0..1
    vec4 skySunCol; // the sun's light; w: overcast 0..1
    vec4 skyCam;    // camera height (m), fog height falloff (1/m), on, sea level (m)
    vec4 skyWorld;  // camera x, z (m), time (s), 1 when the sea's maps are loaded
    vec4 skyScreen; // 1/width, 1/height, viewport x, y (for the sea's refraction)
    vec4 skyRefr;   // 1 when the scene under the sea was copied this frame; the projection's A, B, W2 (W2 0: no depth copy)
    vec4 skyTerr;   // 1/terrain grid (m), terrain size, 1/land cell (m), cells; 0 = no island maps
    vec4 skyOcean;  // 1 when the ocean waves are on, whitecaps 0..1, significant wave height (m), wind x
    vec4 skyOceanL; // 1/size (m) of its three tiles, wind z
    vec4 skyGrid;   // the near sea's grid: radius (m), 1 = drawn (the stock sea is left out inside it)
    vec4 skyTherm;  // the FLIR's day: sun on the ground now, heat stored since noon, clear night's chill, wet
    vec4 skyTherm2; // the air's temperature, the sun's (lagged: thick things), contrast, 1 = on
    mat4 skyRainVP; // the rain's cover map (unit 14): camera-relative world to its depth
    vec4 skyRain;   // how wet the world is 0..1, how full its puddles 0..1, rain falling now 0..1, 1 = cover map on
    vec4 skyRain2;  // cover map depth bias (under cover past it), GPDBG_WETLAMP (-1: the blurred view round a scope), walls' wetness (dries slower), 1 = wet map on (unit 7)
    mat4 skySsrVP;  // reflections: camera-relative world (now) to last frame's clip space
    vec4 skySsr;    // 1 = the sea's reflections on, 1 = puddles' on, 0, 0
    vec4 skySsrZ;   // last frame's projection: A, B, W2, W3 (depth back to view distance)
    vec4 skySeason; // the season (Season.hpp): leaves turned, leaves fallen, snow lying, snow falling now
    vec4 skySeason2;// fresh spring green, grass browned, the snow melting, 1 = seasons on
    vec4 skySeason3;// men and vehicles: their tops' snow gone, what is caked low on them slush, mud; 1 = the mission began in a snowstorm
    vec4 skyCloud;  // the clouds' drift (noise units), 0, how dark their shadows on the ground 0..1 (0 = none)
};
// How warm a surface looks through the FLIR (0..1, white hot) with no heat
// of its own: from what it is made of (its texture's ThermalClass; the
// terrain told apart by its colour), how much sun falls on it, the time of
// day (roads stay warm into the night, bare earth cools fast, grass and
// leaves sit near the air's temperature; at dawn and dusk everything passes
// it and the picture goes flat) and the weather (rain evens it all out).
float GpThermal(int cls, vec3 tc, vec3 tcLow, float lit, float metal) {
    float air = skyTherm2.x, sunN = skyTherm.x, sunL = skyTherm2.y, stored = skyTherm.y, cold = skyTherm.z;
    float dry = 1.0 - 0.7 * skyTherm.w;
    float rGrass = air + (0.06 * sunN * lit - 0.05 * cold) * dry;
    float rSoil = air + (0.24 * sunN * lit + 0.03 * stored - 0.07 * cold) * dry;
    float rStone = air + (0.16 * sunL * (0.4 + 0.6 * lit) + 0.07 * stored - 0.03 * cold) * dry;
    float rAsph = air + (0.26 * sunL * (0.5 + 0.5 * lit) + 0.12 * stored - 0.02 * cold) * dry;
    float rFol = air + (0.025 * sunN * lit - 0.03 * cold) * dry;
    float rWood = air + (0.09 * sunN * lit + 0.03 * stored - 0.04 * cold) * dry;
    float rSheet = air + (0.30 * sunN * lit - 0.12 * cold) * dry;
    float rDef = air + (0.12 * sunN * lit + 0.06 * stored - 0.03 * cold) * dry;
    float T = rDef;
    if (cls == 8) {
        // terrain: grass green, earth and sand brown, rock grey, the forest floor dark green
        float mx = max(tcLow.r, max(tcLow.g, tcLow.b)), mn = min(tcLow.r, min(tcLow.g, tcLow.b));
        float sat = (mx - mn) / max(mx, 0.05);
        float green = clamp((tcLow.g - max(tcLow.r, tcLow.b)) * 10.0 + 0.35, 0.0, 1.0);
        float grey = 1.0 - smoothstep(0.1, 0.28, sat);
        float wStone = grey * (1.0 - green);
        float wGreen = green * (1.0 - grey);
        float wSoil = max(1.0 - wStone - wGreen, 0.0);
        float dark = 1.0 - smoothstep(0.16, 0.34, mx);
        T = wGreen * mix(rGrass, rFol, dark) + wSoil * rSoil + wStone * rStone;
    }
    else if (cls == 1) T = rAsph;
    else if (cls == 2) T = rStone;
    else if (cls == 3) T = rSoil;
    else if (cls == 4) T = rGrass;
    else if (cls == 5 || cls == 9) T = rFol;
    else if (cls == 6) T = rWood;
    else if (cls == 7) T = rSheet;
    // glass shows the cold sky; the sea is cooler than the land by day, warmer by night
    float skyT = air - 0.22 * (1.0 - 0.7 * skySunCol.w);
    if (metal > 2.5 && metal < 4.5) T = mix(T, skyT, 0.7);
    if (metal > 4.5) T = 0.5 - 0.03 * sunN + 0.05 * (1.0 - skyToSun.w);
    // a little of the texture (what it is painted or made of)
    float lum = dot(tc, vec3(0.30, 0.59, 0.11));
    T += (lum - 0.45) * ((cls == 4 || cls == 5) ? 0.02 : 0.06);
    return clamp(0.34 + (T - 0.5) * 2.0 * skyTherm2.z, 0.03, 0.9);
}
uniform sampler2DArray oceanTex; // the sea's waves: slope x, z, whitecap, height per tile (unit 12)
uniform sampler2D waterNrm;  // the sea's small-wave normal map (unit 5)
uniform sampler2D waterFoam; // the shore's foam (unit 6)
uniform sampler2D waterRefr; // the scene drawn before the sea, i.e. the sea floor (unit 8)
uniform sampler2D waterRefrDepth; // and its depth (unit 18)
uniform sampler2D terrHeight; // the island's heights, one texel per terrain vertex (unit 9)
uniform sampler2D terrCells;  // each land cell's texture's average colour (unit 10)
// The sea's depth (m) at world p from the island's heights, smooth (a cubic
// B-spline over the terrain grid), the same however coarse the mesh drawn
// there is; off the map it is deep. < 0 = not available.
float GpSeaDepth(vec2 p) {
    if (skyTerr.y < 0.5)
        return -1.0;
    float n = skyTerr.y;
    vec2 g = p * skyTerr.x;                 // (in terrain vertices)
    vec2 i = floor(g), f = g - i;
    // a cubic B-spline over the 4x4 vertices round it, read one by one: the
    // usual trick of 4 filtered taps leans on the card's filtering, whose
    // weights have only 8 bits, and the depth came out in fine steps that
    // showed in the shallows as a grid of dots and dashes and arcs in the glint
    vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0;
    vec2 w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
    vec2 w3 = f * f * f / 6.0;
    vec2 w2 = 1.0 - w0 - w1 - w3;
    vec4 wx = vec4(w0.x, w1.x, w2.x, w3.x), wy = vec4(w0.y, w1.y, w2.y, w3.y);
    ivec2 base = ivec2(i) - 1;
    int last = int(n) - 1;
    float h = 0.0;
    for (int y = 0; y < 4; y++) {
        int ty = clamp(base.y + y, 0, last);
        float row = 0.0;
        for (int x = 0; x < 4; x++)
            row += wx[x] * texelFetch(terrHeight, ivec2(clamp(base.x + x, 0, last), ty), 0).r;
        h += wy[y] * row;
    }
    float depth = skyCam.w - h;
    vec2 out2 = max(-g, g - (n - 1.0));
    float off = smoothstep(0.0, 2.0, max(out2.x, out2.y));
    return mix(depth, max(depth, 8.0), off);
}
// The ground's colour faded across the land cells' texture borders: near a
// border (within ~15 m, along a wandering line) the texture is recoloured
// towards the neighbouring cell's average, so a painted beach turns into the
// ground inland gradually instead of along the grid's straight lines.
vec3 GpCellBlend(vec3 c, vec2 p, vec3 ownAvg) {
    if (skyTerr.w < 0.5)
        return c;
    float inv = skyTerr.z;
    vec2 wob = vec2(sin(dot(p, vec2(0.031, 0.017)) + 1.3 * sin(dot(p, vec2(-0.011, 0.023)))) + 0.5 * sin(dot(p, vec2(0.09, -0.07))),
                    sin(dot(p, vec2(-0.019, 0.029)) + 1.1 * sin(dot(p, vec2(0.013, 0.008)))) + 0.5 * sin(dot(p, vec2(0.06, 0.11))));
    vec2 q = p * inv + wob * 0.12;
    vec2 qc = q - 0.5;
    ivec2 i = ivec2(floor(qc));
    vec2 f = smoothstep(0.2, 0.8, fract(qc));
    int m = int(skyTerr.w) - 1;
    // (this cell's own: its texture's smallest mip, as drawn, so a cell
    // among others of the same texture is left exactly as it is)
    vec4 mine = vec4(ownAvg, 1.0);
    vec4 a00 = texelFetch(terrCells, clamp(i, ivec2(0), ivec2(m)), 0);
    vec4 a10 = texelFetch(terrCells, clamp(i + ivec2(1, 0), ivec2(0), ivec2(m)), 0);
    vec4 a01 = texelFetch(terrCells, clamp(i + ivec2(0, 1), ivec2(0), ivec2(m)), 0);
    vec4 a11 = texelFetch(terrCells, clamp(i + ivec2(1, 1), ivec2(0), ivec2(m)), 0);
    // (cells whose colour isn't known count as this one's)
    a00 = a00.a > 0.5 ? a00 : mine; a10 = a10.a > 0.5 ? a10 : mine;
    a01 = a01.a > 0.5 ? a01 : mine; a11 = a11.a > 0.5 ? a11 : mine;
    vec3 blend = mix(mix(a00.rgb, a10.rgb, f.x), mix(a01.rgb, a11.rgb, f.x), f.y);
    vec3 ratio = clamp((blend + 0.06) / (mine.rgb + 0.06), vec3(0.65), vec3(1.5));
    return c * ratio;
}
vec3 GpSkyColor(vec3 dir, vec3 horizon) {
    float ov = skySunCol.w, day = skyToSun.w;
    float h = clamp(dir.y, 0.0, 1.0);
    // (the stock haze colour leans brown-yellow; pull that cast towards a
    // neutral, slightly cool grey of the same brightness, more so the more
    // overcast, so sky and fog read grey-blue rather than brown)
    float lum = dot(horizon, vec3(0.299, 0.587, 0.114));
    float warm = clamp((horizon.r + horizon.g * 0.5 - horizon.b * 1.5) / max(lum, 0.02), 0.0, 1.0);
    horizon = mix(horizon, lum * vec3(0.96, 1.0, 1.06), warm * mix(0.35, 0.6, ov));
    vec3 zen = horizon * mix(vec3(0.52, 0.70, 1.12), vec3(0.94), ov);
    vec3 c = mix(horizon, zen, pow(h, 0.45));
    float mu = max(dot(dir, skyToSun.xyz), 0.0);
    float low = 1.0 - smoothstep(0.0, 0.35, skyToSun.y);
    float band = clamp(low * (1.0 - 0.8 * ov) * pow(1.0 - h, 4.0) * (0.3 + 0.7 * pow(mu, 3.0)) * day, 0.0, 1.0);
    c = mix(c, c * vec3(1.35, 0.97, 0.72) + skySunCol.rgb * 0.08, band);
    c += skySunCol.rgb * (pow(mu, 12.0) * 0.16 + pow(mu, 220.0) * 0.45) * (1.0 - 0.85 * ov) * day;
    return c;
}
// Fog: the distance fog's amount (fogTC, 1 = clear), thinner high up and
// thicker in the low ground, coloured by the sky in that direction. The far
// end stays fully fogged, so nothing pops in at the view distance.
vec3 GpFog(vec3 col, float fogTC, vec3 worldRel, vec3 horizon) {
    if (skyCam.z < 0.5 || dot(worldRel, worldRel) <= 0.0)
        return mix(horizon, col, fogTC);
    float f = 1.0 - fogTC;
    float k = skyCam.y;
    float dy = worldRel.y;
    float y0 = max(skyCam.x, 0.0);
    float kd = k * dy;
    float avg = exp(-k * y0) * (abs(kd) > 1e-3 ? (1.0 - exp(-kd)) / kd : 1.0 - 0.5 * kd);
    float factor = clamp(avg / exp(-k * 40.0), 0.35, 1.6);
    // (eased back to the plain amount towards the far end: no seam where they meet)
    float fh = mix(clamp(f * factor, 0.0, 1.0), f, smoothstep(0.55, 1.0, f));
    vec3 dir = normalize(vec3(worldRel.x, max(worldRel.y, 0.0) * 0.25, worldRel.z));
    return mix(GpSkyColor(dir, horizon), col, 1.0 - fh);
}
// Screen-space reflections, from last frame's picture of the opaque scene
// and its depth (CaptureReflections, units 16 and 17), so houses, trees,
// hills and vehicles show in the sea and in puddles; whatever the ray can't
// find on screen keeps the sky's reflection. p camera-relative, r the
// reflected direction, len how far to look (m), n steps. conf 0..1: how much
// to trust the colour returned (none off screen, fading towards its edges
// and the end of the ray).
uniform sampler2D ssrColor; // unit 16
uniform sampler2D ssrDepth; // unit 17
vec2 GpSsrProject(vec3 q, out float d, out float w) {
    vec4 c = skySsrVP * vec4(q, 1.0);
    w = c.w;
    d = c.z / max(abs(c.w), 1e-4);
    return c.xy / max(abs(c.w), 1e-4) * 0.5 + 0.5;
}
float GpSsrViewW(float d) {
    float z = (skySsrZ.y - d * skySsrZ.w) / (d * skySsrZ.z - skySsrZ.x);
    return skySsrZ.z * z + skySsrZ.w;
}
vec3 GpSsr(vec3 p, vec3 r, float t0, float len, int n, float rise, out float conf) {
    conf = 0.0;
    // (a different start per pixel, so the steps' bands turn into fine noise)
    // (half a step at most: more and it scatters into speckles and blocks)
    float jit = 0.5 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float tPrev = t0, wPrev = -1.0;
    for (int i = 0; i < 32; i++) {
        if (i >= n) break;
        // (closer together near the start: near things need the finer steps)
        float s = (float(i) + jit) / float(n);
        float t = t0 + len * s * s;
        float d, w;
        vec2 uv = GpSsrProject(p + r * t, d, w);
        if (w < 0.2 || uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) return vec3(0.0);
        float ds = textureLod(ssrDepth, uv, 0.0).r;
        if (d > ds && ds < 0.9999) {
            // (how far the step went away from the eye, not along the ray: a ray
            // climbing towards the sky moves little in depth, and a loose
            // allowance there makes it 'hit' near things it only passes over)
            float thick = (wPrev > 0.0 ? abs(w - wPrev) * 1.3 : 0.5) + 0.15 + 0.004 * w;
            if (w - GpSsrViewW(ds) < thick) {
                // (narrowed down to where the ray meets what it hit)
                float a = tPrev, b = t;
                for (int k = 0; k < 4; k++) {
                    float m = 0.5 * (a + b);
                    float dm, wm;
                    vec2 um = GpSsrProject(p + r * m, dm, wm);
                    if (dm > textureLod(ssrDepth, um, 0.0).r) b = m; else a = m;
                }
                uv = GpSsrProject(p + r * b, d, w);
                vec2 e = min(uv, 1.0 - uv);
                conf = smoothstep(0.0, 0.07, min(e.x, e.y)) * (1.0 - smoothstep(0.7, 1.0, (b - t0) / len));
                // (rise > 0: hits barely above where the ray set off are only the
                // tops of a beach or foam seen from above, not their sides facing
                // it: none)
                if (rise > 0.0) conf *= smoothstep(rise * 0.2, rise, r.y * b);
                return textureLod(ssrColor, uv, 0.0).rgb;
            }
            // (passed behind something thin, a pole or a tree: on past it)
        }
        tPrev = t;
        wPrev = w;
    }
    return vec3(0.0);
}
// The sea (bumpCtl.z = 5 on its texture): waves from a few wind-driven
// swells of different lengths (moving at their real speeds), calmer with
// distance; the sky reflected by Fresnel (see-through looking down, a mirror
// at grazing angles) and the sun's glint path.
// How far (as depth, m) to pull the shoreline seawards here: a smooth,
// irregular 0-9 m across the ground, turned into depth by the ground's own
// slope (from the depth's change between neighbouring pixels), so the
// waterline curves as much on a steep shore as on a flat beach instead of
// following the ground's straight grid lines. Shared by the sea and the
// shore ground so the foam, the fade and the wet sand line up.
// How steeply the island's ground rises here (m per m), from the same B-spline
// as GpSeaDepth (its derivative); -1 where the map isn't there
float GpSeaSlope(vec2 p) {
    if (skyTerr.y < 0.5)
        return -1.0;
    float n = skyTerr.y;
    vec2 g = p * skyTerr.x;
    vec2 i = floor(g), f = g - i;
    vec2 w0 = (1.0 - f) * (1.0 - f) * (1.0 - f) / 6.0;
    vec2 w1 = (4.0 - 6.0 * f * f + 3.0 * f * f * f) / 6.0;
    vec2 w3 = f * f * f / 6.0;
    vec2 w2 = 1.0 - w0 - w1 - w3;
    vec2 d0 = -0.5 * (1.0 - f) * (1.0 - f);
    vec2 d1 = -2.0 * f + 1.5 * f * f;
    vec2 d3 = 0.5 * f * f;
    vec2 d2 = -(d0 + d1 + d3);
    vec4 wx = vec4(w0.x, w1.x, w2.x, w3.x), wy = vec4(w0.y, w1.y, w2.y, w3.y);
    vec4 dx = vec4(d0.x, d1.x, d2.x, d3.x), dy = vec4(d0.y, d1.y, d2.y, d3.y);
    ivec2 base = ivec2(i) - 1;
    int last = int(n) - 1;
    vec2 grad = vec2(0.0);
    for (int y = 0; y < 4; y++) {
        int ty = clamp(base.y + y, 0, last);
        float rowW = 0.0, rowD = 0.0;
        for (int x = 0; x < 4; x++) {
            float h = texelFetch(terrHeight, ivec2(clamp(base.x + x, 0, last), ty), 0).r;
            rowW += wx[x] * h;
            rowD += dx[x] * h;
        }
        grad += vec2(wy[y] * rowD, dy[y] * rowW);
    }
    return length(grad) * skyTerr.x;
}
// how far the waterline wanders in (m of depth) for a slope (m per m)
float GpShoreShiftS(vec2 p, float slope) {
    float wob = 0.45 + 0.25 * sin(dot(p, vec2(0.21, 0.13)) + 1.7 * sin(dot(p, vec2(-0.07, 0.11))))
                     + 0.18 * sin(dot(p, vec2(-0.37, 0.29)) + 1.2 * sin(p.x * 0.05 + p.y * 0.03))
                     + 0.12 * sin(dot(p, vec2(0.043, -0.061)) + 2.0 * sin(dot(p, vec2(0.017, 0.023))));
    return clamp(slope, 0.03, 0.8) * 9.0 * wob;
}
// (the slope from the island's heights where they are loaded: taken from the
// screen's pixel-to-pixel differences it was noisy, by 2x2 pixel blocks, and
// with up to 7 m of shift per unit of slope that noise drew fine rings and
// arcs over the shallows; GPDBG_WETCUT 8388608 the old screen-difference slope)
float GpShoreShift(vec2 p, float depth) {
    float sl = (GP_WETCUT & 8388608) != 0 ? -1.0 : GpSeaSlope(p);
    if (sl < 0.0) {
        float grad = length(vec2(dFdx(depth), dFdy(depth)));
        float px = max(max(length(dFdx(p)), length(dFdy(p))), 1e-3);
        sl = grad / px;
    }
    return GpShoreShiftS(p, sl);
}
// How shallow the sea is here (0 deep .. 1 at the waterline) for GpWater.
// The near sea's grid is round the camera, its long thin spokes fanning out
// from under it: its ground height carried per corner and stretched across
// those spokes showed as a fan of dark and light streaks in the shallows, so
// on the grid it comes from the island's heights per pixel instead (the
// stock sea's own meshes keep their corners', which match the ground drawn).
float GpWaterShallow(vec3 worldRel, bool grid, float cornerShallow) {
    if (grid && (GP_WETCUT & 524288) == 0) {
        float d = GpSeaDepth(worldRel.xz + skyWorld.xy);
        if (d > -0.5)
            return clamp(1.0 - d / 4.0, 0.0, 1.0);
    }
    return cornerShallow;
}
vec4 GpWater(vec4 col, vec3 light, vec3 worldRel, float sunVis, float shallow) {
    float dist = max(length(worldRel), 0.01);
    vec2 p = worldRel.xz + skyWorld.xy;
    float t = skyWorld.z;
    // the waterline wanders (GpShoreShift) and laps in and out a little
    float lap = 0.08 * sin(t * 0.7 + dot(p, vec2(0.05, 0.04)));
    // (the mesh's depth reaches 0 exactly where the sea meets the drawn
    // ground, so the edge's fade keeps it; the colours use the island's
    // smooth depth, free of the far meshes' straight steps)
    // (from ~1.5 m deep out; nearer the shore the mesh's own depth, which
    // matches the drawn ground, so the beach under the sea's thin edge keeps
    // one even colour)
    float meshDepth = 4.0 * (1.0 - shallow);
    float mapDepth = GpSeaDepth(p);
    if (mapDepth > -0.5)
        shallow = clamp(1.0 - mix(meshDepth, max(mapDepth, 0.0), smoothstep(0.6, 1.6, meshDepth)) / 4.0, 0.0, 1.0);
    float shoreSl = (GP_WETCUT & 8388608) != 0 ? -1.0 : GpSeaSlope(p);
    float shiftS = shoreSl >= 0.0 ? GpShoreShiftS(p, shoreSl) : GpShoreShift(p, 4.0 * (1.0 - shallow));
    float shiftE = shoreSl >= 0.0 ? shiftS : GpShoreShift(p, meshDepth);
    shallow = clamp(shallow - (shiftS + lap) / 4.0, 0.0, 1.0);
    float edgeShallow = clamp(1.0 - meshDepth / 4.0 - (shiftE + lap) / 4.0, 0.0, 1.0);
    vec2 slope = vec2(0.0);
    float whitecap = 0.0, crest = 0.0;
    if (skyOcean.x > 0.5) {
        // the simulated sea (UpdateOcean): three tiles, turned against each
        // other so their repeats never line up; the smaller ones fade out
        // with distance before they would only shimmer
        const mat2 rot[3] = mat2[3](mat2(1.0, 0.0, 0.0, 1.0), mat2(0.866, 0.5, -0.5, 0.866), mat2(0.391, -0.921, 0.921, 0.391));
        const vec2 fade[3] = vec2[3](vec2(4000.0, 9000.0), vec2(500.0, 1400.0), vec2(90.0, 300.0));
        for (int i = 0; i < 3; i++) {
            float keep = 1.0 - smoothstep(fade[i].x, fade[i].y, dist);
            if (keep <= 0.0) continue;
            vec4 o = texture(oceanTex, vec3(rot[i] * p * skyOceanL[i], float(i)));
            // (far out, where a pixel spans several waves, gentler: no bands at the horizon)
            float farCalm = i == 0 ? 1.0 - 0.5 * smoothstep(1200.0, 4000.0, dist) : 1.0;
            slope += (transpose(rot[i]) * o.rg) * keep * farCalm; // (back into the world's axes)
            whitecap = max(whitecap, o.b * keep);
            crest += o.a * keep;
        }
    } else {
        const vec2 dirs[5] = vec2[5](vec2(0.80, 0.60), vec2(0.30, 0.95), vec2(0.97, -0.24), vec2(-0.45, 0.89), vec2(0.62, -0.78));
        const float lens[5] = float[5](23.0, 9.0, 5.3, 2.9, 1.7);
        const float amps[5] = float[5](0.15, 0.10, 0.06, 0.035, 0.02); // (long swell stronger, short chop calmer)
        for (int i = 0; i < 5; i++) {
            float k = 6.2831853 / lens[i];
            float w = sqrt(9.81 * k);
            // the short ones fade first with distance (they would only shimmer)
            float keep = 1.0 - smoothstep(lens[i] * 25.0, lens[i] * 90.0, dist);
            // (each swell comes and goes over the sea in slow patches, so the
            // crests cross and break up instead of running in parallel stripes)
            float patchy = 0.45 + 0.55 * sin(dot(p, vec2(0.0131, 0.0097) * float(i + 1)) + float(i) * 1.7 + t * 0.03)
                                      * sin(dot(p, vec2(-0.0083, 0.0117)) * (1.0 + 0.3 * float(i)) + float(i) * 2.9);
            // the crests bend: each swell runs over a gently warped sea (by up to
            // half its length, over a few lengths), and is short-crested (it
            // rises and falls along its own crest), so no long straight lines
            float wf = k * 0.3;
            vec2 q = p + lens[i] * 0.5 * vec2(sin(dot(p, vec2(0.83, 0.56) * wf) + float(i) * 1.3 + 0.05 * t),
                                              sin(dot(p, vec2(-0.47, 0.88) * wf) + float(i) * 2.1 - 0.04 * t));
            float crest = sin(dot(vec2(-dirs[i].y, dirs[i].x), q) * k * 0.35 + float(i) * 0.9);
            crest = 0.15 + 0.85 * smoothstep(-0.3, 0.6, crest * (0.7 + 0.3 * sin(dot(q, dirs[i]) * k * 0.13 + float(i)))); // (crests in separate stretches)
            float ph = dot(dirs[i], q) * k - w * t + 1.3 * sin(dot(p, vec2(0.021, -0.017)) + float(i));
            slope += dirs[i] * (amps[i] * keep * crest * (0.55 + 0.45 * patchy) * cos(ph));
        }
    }
    // the small waves: the normal map twice, at two sizes, drifting in
    // opposite directions so the ripples never just slide along
    float hasMaps = skyWorld.w;
    if (hasMaps > 0.5 && (GP_WETCUT & 262144) == 0) {
        float smallKeep = 1.0 - smoothstep(60.0, 260.0, dist);
        vec2 uvA = p / 9.0 + vec2(0.021, 0.013) * t;
        vec2 uvB = mat2(0.6, -0.8, 0.8, 0.6) * p / 5.5 - vec2(0.017, 0.026) * t;
        vec2 nA = texture(waterNrm, uvA).rg * 2.0 - 1.0;
        vec2 nB = texture(waterNrm, uvB).rg * 2.0 - 1.0;
        nB = mat2(0.6, 0.8, -0.8, 0.6) * nB; // (back into the world's axes)
        // (with the simulated sea it only adds the finest ripples)
        slope += (nA * 0.16 + nB * 0.12) * smallKeep * (skyOcean.x > 0.5 ? 0.45 : 1.0);
        // and once much larger, slowly, out to the middle distance, to break
        // up the swells' regular pattern
        vec2 uvC = mat2(0.8, 0.6, -0.6, 0.8) * p / 31.0 + vec2(0.007, -0.005) * t;
        vec2 nC = mat2(0.8, -0.6, 0.6, 0.8) * (texture(waterNrm, uvC).rg * 2.0 - 1.0);
        slope += nC * 0.10 * (1.0 - smoothstep(250.0, 650.0, dist)) * (1.0 - skyOcean.x);
    }
    slope *= 1.0 - 0.5 * shallow; // (calmer in the shallows)
    vec3 n = normalize(vec3(-slope.x, 1.0, -slope.y));
    vec3 view = -worldRel / dist;
    float cosV = max(dot(n, view), 0.0);
    float fres = 0.02 + 0.98 * pow(1.0 - cosV, 5.0);
    vec3 rdir = reflect(-view, n);
    rdir.y = max(rdir.y, 0.02);
    vec3 refl = GpSkyColor(normalize(rdir), fogColor.rgb);
    // what stands round the sea shows in it (screen-space; where the ray finds
    // nothing on screen, the sky as before). Only where the reflection shows
    // at all, and not so far out that a pixel spans whole waves.
    float ssrW = smoothstep(0.05, 0.12, fres * (1.0 - 0.4 * shallow)) * (1.0 - smoothstep(900.0, 1400.0, dist));
    if (skySsr.x > 0.5 && ssrW > 0.0) {
        // (the waves bend it less than they do the sky: a calmer normal, or it shatters)
        vec3 rS = normalize(reflect(-view, normalize(mix(n, vec3(0.0, 1.0, 0.0), 0.55))));
        rS.y = max(rS.y, 0.01);
        float conf;
        vec3 hit = GpSsr(worldRel + vec3(0.0, 0.15, 0.0), rS, 0.5 + dist * 0.01, min(150.0 + dist * 1.5, 1000.0), 14, 1.2, conf);
        refl = mix(refl, hit, conf * ssrW);
    }
    // (the water's own colour, lit like the ground: no stock texture; a
    // little slow variation so the open sea isn't one flat tint)
    float tintVar = 0.92 + 0.08 * sin(dot(p, vec2(0.011, 0.007)) + 0.6 * sin(dot(p, vec2(-0.004, 0.009))));
    vec3 body = light * vec3(0.12, 0.28, 0.33) * tintVar;
    vec3 hv = normalize(skyToSun.xyz + view);
    float nh = max(dot(n, hv), 0.0);
    // the glint widens with distance into a path of sparkles towards the sun
    float far = clamp(dist / 600.0, 0.0, 1.0);
    float e = mix(400.0, 50.0, far);
    // (a lobe sharper than the spread of the normals inside one pixel only
    // aliases: on the calm shallows it drew fine fingerprint rings and arcs.
    // Widen it by that spread and lower its peak to match, so a pixel shows
    // the average of its glints; GPDBG_WETCUT 131072 the old sharp glint)
    float peak = mix(5.0, 3.0, far);
    if ((GP_WETCUT & 131072) == 0) {
        vec3 dn = fwidth(n);
        float eAA = e / (1.0 + e * dot(dn, dn) * 0.5);
        peak *= (eAA + 2.0) / (e + 2.0);
        e = eAA;
    }
    float glint = (pow(nh, e) * peak + pow(nh, e * 0.15) * 0.3) * skyToSun.w * (1.0 - 0.9 * skySunCol.w) * sunVis;
    // the shore: lighter, greener shallows and a band of moving foam along
    // the waterline (where the water meets the beach)
    // light through the thin tops of the waves: the crests greener
    body += light * vec3(0.015, 0.075, 0.065) * smoothstep(0.0, skyOcean.z * 0.5, crest) * skyOcean.x * (1.0 - far);
    body = mix(body, light * vec3(0.27, 0.45, 0.42), shallow * shallow);
    // under an overcast or rainy sky the sea goes grey: no blue sky to give it
    // colour, only the grey above it
    float gloom = clamp(max(skySunCol.w, skyRain.z * 1.5), 0.0, 1.0);
    float bodyL = dot(body, vec3(0.30, 0.59, 0.11));
    body = mix(body, vec3(bodyL) * vec3(0.95, 1.0, 1.02) * 0.9, gloom * 0.8);
    // refraction: in the shallows the sea floor shows through, bent by the
    // waves and fading with depth (red goes first, so it turns teal)
    if (skyRefr.x > 0.5) {
        float d = 4.0 * (1.0 - shallow);
        vec2 suv0 = (gl_FragCoord.xy - skyScreen.zw) * skyScreen.xy;
        vec2 suv = suv0 + n.xz * ((GP_WETCUT & 4194304) != 0 ? 0.0 : 0.07) * clamp(d * 1.5, 0.0, 1.0) * (1.0 - far);
        // how much water really lies in front of what is under this pixel:
        // a wading man's legs or a hull just under the surface show through
        // even where the sea floor is far down (the map's depth alone hid them)
        if (skyRefr.w != 0.0) {
            float ws = skyRefr.w * skyRefr.z / (gl_FragCoord.z * skyRefr.w - skyRefr.x);
            float db = textureLod(waterRefrDepth, suv, 0.0).r;
            float wb = skyRefr.w * skyRefr.z / (db * skyRefr.w - skyRefr.x);
            if (wb < ws) {
                // (the bent look-up landed on something above the water: look
                // straight behind instead, so the waterline doesn't smear)
                suv = suv0;
                db = textureLod(waterRefrDepth, suv, 0.0).r;
                wb = skyRefr.w * skyRefr.z / (db * skyRefr.w - skyRefr.x);
            }
            // (view distance to along-the-ray length; a little water always)
            float path = max(wb - ws, 0.0) * dist / max(ws, 0.01);
            if (db < 0.9999) d = min(d, path);
        }
        vec3 refr = texture(waterRefr, suv).rgb;
        vec3 trans = exp(-d * vec3(0.85, 0.32, 0.26)) * (1.0 - smoothstep(1.3, 2.6, d));
        body = mix(body, refr * vec3(0.86, 1.0, 0.97), trans);
    }
    vec3 c = mix(body, refl, fres * (1.0 - 0.4 * shallow)) + skySunCol.rgb * glint;
    float surge = 0.5 + 0.5 * sin(dot(p, vec2(0.35, 0.27)) - t * 1.4);
    float foam;
    if (hasMaps > 0.5 && (GP_WETCUT & 4096) == 0) {
        // the foam texture shows through more of itself the nearer the
        // waterline (and as each little surge comes in), so it thins out
        // into broken patches towards open water
        // (a little blurred, a coarser mip: the foam picture is a JPEG, and the
        // sharp threshold below turned its 8-pixel blocks into a regular grid
        // of dots and dashes; GPDBG_WETCUT 65536 the old sharp look-up)
        float fBias = (GP_WETCUT & 65536) != 0 ? 0.0 : 1.5;
        float fa = texture(waterFoam, p / 17.0 + vec2(0.012, -0.008) * t, fBias).r;
        float fb = texture(waterFoam, mat2(0.8, 0.6, -0.6, 0.8) * p / 11.0 - vec2(0.009, 0.014) * t, fBias).r;
        float ft = fa * 0.6 + fb * 0.4;
        float band = smoothstep(0.62, 1.0, shallow) * (0.65 + 0.35 * surge); // (the last 1.5 m of depth)
        float soft = (GP_WETCUT & 65536) != 0 ? 0.18 : 0.3;
        foam = smoothstep(1.0 - band, 1.0 - band + soft, ft + 0.25 * band);
    } else {
        float ripple = 0.5 + 0.5 * sin(p.x * 1.3 + t * 1.1) * sin(p.y * 1.7 - t * 0.9);
        foam = smoothstep(0.65, 0.99, shallow) * smoothstep(0.35, 0.85, ripple * 0.6 + surge * 0.6);
        foam = max(foam, smoothstep(0.975, 1.0, shallow) * 0.85);
    }
    // foam waves: broken lines of surf rolling in towards the beach over
    // the shallows (one every 0.8 m of depth, from ~3.8 m deep inwards)
    {
        float d = 4.0 * (1.0 - shallow);
        float zone = smoothstep(0.15, 0.5, d) * (1.0 - smoothstep(2.8, 3.8, d)) * (1.0 - smoothstep(150.0, 400.0, dist));
        // (broken into separate stretches, 5-20 m long, each arriving in
        // its own time, rather than unbroken lines along the whole shore)
        float roll = d * (6.2831853 / 0.8) + t * 0.9 + 0.8 * sin(dot(p, vec2(0.09, 0.07)))
                   + 2.6 * sin(dot(p, vec2(0.061, -0.047)) + 1.9 * sin(dot(p, vec2(0.033, 0.052))));
        float seg = sin(dot(p, vec2(0.23, 0.17)) + 0.25 * t) * sin(dot(p, vec2(-0.13, 0.29)) + 1.3)
                  + 0.5 * sin(dot(p, vec2(0.41, -0.33)) - 0.2 * t);
        float line = pow(max(sin(roll), 0.0), 6.0) * smoothstep(-0.05, 0.35, seg);
        float broken = hasMaps > 0.5 ? smoothstep(0.25, 0.65, texture(waterFoam, p / 13.0 + vec2(-0.01, 0.011) * t, (GP_WETCUT & 65536) != 0 ? 0.0 : 1.5).r)
                                     : 0.5 + 0.5 * sin(p.x * 0.9 + t * 0.3) * sin(p.y * 1.1 - t * 0.2);
        if ((GP_WETCUT & 8192) == 0) foam = max(foam, line * broken * zone * 0.8);
    }
    // whitecaps: the crests breaking out at sea, in a stronger wind (torn
    // into streaks by the foam texture where it is loaded)
    if (skyOcean.y > 0.0 && (GP_WETCUT & 16384) == 0) {
        // (streaked out along the wind: the foam texture stretched downwind)
        vec2 wd = normalize(vec2(skyOcean.w, skyOceanL.w) + vec2(1e-4, 0.0));
        vec2 sp = vec2(dot(p, wd) / 14.0, dot(p, vec2(-wd.y, wd.x)) / 2.5);
        float tear = hasMaps > 0.5 ? smoothstep(0.25, 0.75, texture(waterFoam, sp + vec2(0.004, 0.0) * t, (GP_WETCUT & 65536) != 0 ? 0.0 : 1.0).r)
                                   : 0.5 + 0.5 * sin(sp.y * 6.0 + 2.0 * sin(sp.x * 3.0));
        foam = max(foam, smoothstep(0.1, 0.8, whitecap) * skyOcean.y * tear * (1.0 - 0.6 * shallow));
    }
    vec3 foamCol = fogColor.rgb * 0.75 + skySunCol.rgb * 0.55 * skyToSun.w * (0.4 + 0.6 * sunVis);
    if ((GP_WETCUT & 32768) != 0) foam = 0.0;
    c = mix(c, foamCol, foam * 0.85);
    // the edge: the water fades out over its last 0.7 m of depth, so the
    // beach under it shows through instead of a hard line (the sea is
    // otherwise opaque)
    float depth = 4.0 * (1.0 - max(shallow, edgeShallow));
    return vec4(c, smoothstep(0.0, 0.7, depth));
}
// The ground at the shore (terrain textures only): under the sea it turns
// into one even, lit sand-and-silt tone with depth, so the sea floor's
// painted texture borders (straight along the terrain grid) don't show
// through the shallows; just above the waterline it is darker and wet.
// (the sea floor painted with the sea's own texture shares its water code:
// it is the ground wherever it isn't at sea level)
bool GpOffSeaLevel(vec3 worldRel) {
    return abs(skyCam.x + worldRel.y - skyCam.w) > 0.12;
}
vec3 GpShoreGround(vec3 c, vec3 light, vec3 worldRel, vec3 ownAvg) {
    vec2 p = worldRel.xz + skyWorld.xy;
    float d = skyCam.w - (skyCam.x + worldRel.y); // depth under the sea (m), < 0 above it
    if (d < -30.0)
        return c; // (well above the sea: nothing to do)
    // the beach and the ground behind it fade into each other across the
    // cells' texture borders (fully up to 15 m above the sea, gone by 30 m)
    c = mix(c, GpCellBlend(c, p, ownAvg), 1.0 - smoothstep(15.0, 30.0, -d));
    if (d < -2.6)
        return c;
    d -= GpShoreShift(p, d); // (the same wandering waterline as the sea's)
    float var = 0.9 + 0.1 * sin(dot(p, vec2(0.13, 0.09)) + 1.5 * sin(dot(p, vec2(-0.05, 0.07))));
    float under = smoothstep(-0.3, 1.2, d);
    c = mix(c, light * vec3(0.58, 0.54, 0.43) * var, under * 0.9);
    float wet = 1.0 - smoothstep(0.0, 1.6, -d + 0.3 * var);
    c *= 1.0 - 0.32 * wet * (1.0 - under);
    return c;
}
)" GP_CLOUD_GLSL R"(
// The heaped clouds over a place: where the sky draws them, the ground's
// shadow and the sun's rays agree. Their base 1300 m up; p in noise units
// (0.55 per km of the world, anchored to it, plus the wind's drift).
const float kGpCloudBase = 1300.0;
float GpCloudCover() { return clamp(0.36 + 0.42 * skySunCol.w, 0.0, 0.9); }
float GpCloudClosed() { return smoothstep(0.55, 0.95, skySunCol.w); }
vec2 GpCloudP(vec2 worldXZ) { return worldXZ * 0.00055 + skyCloud.xy; }
// how much of the sun's light the clouds let through to a point (camera-relative)
float GpCloudSunAt(vec3 worldRel, int detail) {
    float sy = skyToSun.y;
    if (skyCloud.w <= 0.0 || sy < 0.04) return 1.0;
    float k = skyCloud.w * (1.0 - GpCloudClosed()) * smoothstep(0.04, 0.22, sy) * skyToSun.w;
    if (k <= 0.0) return 1.0;
    float y = skyCam.x + worldRel.y;
    vec2 xz = skyWorld.xy + worldRel.xz + skyToSun.xz * (max(kGpCloudBase - y, 50.0) / sy);
    float d = GpCloudHeap(GpCloudP(xz), GpCloudCover(), detail);
    return 1.0 - k * smoothstep(0.05, 0.65, d);
}
float GpCloudSun(vec3 worldRel) { return GpCloudSunAt(worldRel, 0); }
)"

// PSNormal — diffuse * texture + specular + fog + night vision
static const char s_psNormalGLSL[] = R"(#version 330 core
layout(std140) uniform PSConstants {
    vec4 fogColor;    // c0
    vec4 alphaRef;    // c1: {ref, enabled, alphaToCoverage, flatDebug}
    vec4 shadowCtl;   // c2: {enable, bias, darkness, texelSize}
    vec4 constColor; // c3: per-object IsColored tint (white = no-op)
    vec4 _pad4;
    vec4 seasonObj2;  // c5: dirt: a man's {snow lying, kneeling, mud lying, kneeling}; a vehicle's {mud, slush, 0, 0} (grassCoef1 in PSGrass)
    vec4 seasonObj;   // c6: the season: kind of tree, its own number, snow it takes, 1 (grassCoef2 in PSGrass)
    vec4 rgbEyeCoef;  // c7
    mat4 cascadeVP[4]; // c8-c23: per-cascade light view-projection
    vec4 cascadeSplits;// c24: per-tier select distance (omni: radius; frustum: far eye-depth)
    vec4 cascadeCtl;   // c25: {count, fadeRange, biasBase, omniCount}
    vec4 camFwd;       // c26: camera forward (eye-depth = dot(vWorldRel, camFwd))
    vec4 thermal;      // c27: FLIR {heat, on, 0, 0}
    vec4 screenRectA;  // c28: a cockpit screen's part of the texture bound (u0 v0 u1 v1)
    vec4 screenRectB;  // c29: its second screen's
    vec4 screenLit;    // c30: {on, brightness}: those parts lit from within, as by day
    vec4 bumpCtl;      // c31: {relief strength (0 = flat), height map bound, metal, relief fade-out distance (m)}
    vec4 objFade;      // c32: objects near as far as they are drawn: {gone from here, to here (0: none)}
};

uniform sampler2D tex0;

in vec4 vColor;
in vec4 vSpecColor;
in vec2 vUV0;
in vec2 vUV1;
in float vFogTC;

uniform sampler2D heightMap;     // unit 4 — relief height map (bumpCtl.y > 0.5)
uniform sampler2DArray shadowMap; // unit 2 — cascade depth-map array (unused unless shadowCtl.x>0.5)
in vec3 vWorldRel;
in vec4 vSnowRest;
in vec4 vSnowBody;
in float vNextFrame; // (a flipbook puff: how far into the frame at vUV1)
in vec3 vNormal;
in vec3 vSunCol;
in vec3 vToSun;
// the VS constants' local lights, read here too (same buffer, binding 0)
layout(std140) uniform LocalLights {
    vec4 _llPad[33];        // c0-c32: the VS's transforms, sun, fog, textures
    vec4 lightCount;        // c33: x = active local light count
    vec4 lightPos[8];       // c34-c41: xyz camera-relative pos, w = startAtten
    vec4 lightDiffuse[8];   // c42-c49
    vec4 lightAmbient[8];   // c50-c57
    vec4 localLightDir[8];  // c58-c65: xyz beam dir, w = isSpot
} ll;
in vec3 vLocalTint;

// street lamps, headlights, flashes, per pixel: the legacy LightPoint /
// LightReflector falloff (quadratic past startAtten), reaching 5x startAtten
// (the legacy 10x floods a lit street: every pixel within 10x got light),
// spot cone full inside 8 deg, none outside 12 deg. Street lamps' ambient
// glow is kept low so headlights still show under them.
vec3 LocalLighting(vec3 p, vec3 n) {
    const float MIN_INSIDE2 = 0.95677279; // (cos 12deg)^2
    const float MAX_INSIDE2 = 0.98063081; // (cos 8deg)^2
    vec3 sum = vec3(0.0);
    int nLights = int(ll.lightCount.x);
    for (int i = 0; i < 8; i++) {
        if (i >= nLights) break;
        vec3 toLight = ll.lightPos[i].xyz - p;
        float size2 = dot(toLight, toLight);
        float startAtten2 = ll.lightPos[i].w * ll.lightPos[i].w;
        if (size2 >= startAtten2 * 25.0) continue;
        float cone = 1.0;
        float lw = ll.localLightDir[i].w;
        if ((lw > 0.5 && lw < 1.5) || lw > 2.5) {
            float inside = -dot(toLight, ll.localLightDir[i].xyz);
            if (inside <= 0.0) continue;
            float cos2 = (inside * inside) / size2;
            // (its own cone (the goggles' illuminator): wide and soft; the owner 12-09)
            float outer2 = lw > 2.5 ? lw - 3.0 : MIN_INSIDE2;
            float inner2 = lw > 2.5 ? ll.lightDiffuse[i].w : MAX_INSIDE2;
            if (cos2 < outer2) continue;
            cone = clamp((cos2 - outer2) / max(inner2 - outer2, 1e-5), 0.0, 1.0);
            cone = cone * cone * (3.0 - 2.0 * cone); // a soft edge
        }
        if (lw > 1.5 && lw < 2.5) {
            // street lamp under its shade: full within ~60 deg of straight
            // down, fading out by ~88 deg (it still reaches across the street),
            // some spill above
            float down = dot(-toLight, ll.localLightDir[i].xyz) * inversesqrt(max(size2, 1e-6));
            float c = clamp((down - 0.035) / (0.5 - 0.035), 0.0, 1.0);
            cone = 0.15 + 0.85 * c * c * (3.0 - 2.0 * c);
        }
        float atten = (size2 >= startAtten2) ? (startAtten2 / size2) : 1.0;
        // fade to nothing at the cut-off instead of a hard ring
        atten *= clamp(1.0 - size2 / (startAtten2 * 25.0), 0.0, 1.0);
        // (a light of its own cone a short one: gone by 2.5 times its
        // full-strength distance, fading from 1.5 times it; the goggles'
        // illuminator, the owner 12-09)
        if (lw > 2.5) atten *= 1.0 - smoothstep(2.25 * startAtten2, 6.25 * startAtten2, size2);
        float cosFi = max(0.0, dot(toLight, n)) * inversesqrt(max(size2, 1e-6));
        float glow = ((lw > 0.5 && lw < 1.5) || lw > 2.5) ? 1.0 : 0.3; // spots keep theirs
        sum += (ll.lightDiffuse[i].rgb * cosFi + ll.lightAmbient[i].rgb * glow) * (atten * cone);
    }
    return sum;
}

out vec4 fragColor;

)" GP_SKY_GLSL GP_WET_GLSL R"(
// Raindrops on a surface seen from outside (glass, and a vehicle's steep
// sides: the owner 12-21), laid out in metres on it by its texture's own mapping,
// so they sit on it however the vehicle moves; from the cockpit
// ApplyScreenRain's drops are on the glass instead. gloss: 1 glass, less on
// paint. Returns the colour with the drops on it.
vec4 GpSurfaceDrops(vec4 r0, vec3 nrm, vec3 viewDir, vec3 sunL, float sunVis, float gloss) {
    float gDist = length(vWorldRel);
    float gAmt = clamp(max(skyRain.z, skyRain.x * 0.6), 0.0, 1.0);
    // (none while it snows, nor while snow lies and no rain falls; the owner 11-30)
    if (skySeason2.w > 0.5 && (skySeason.w > 0.01 || (skySeason.z > 0.05 && skyRain.z < 0.02))) gAmt = 0.0;
    vec3 gdp = dFdx(vWorldRel), gdq = dFdy(vWorldRel);
    vec2 gux = dFdx(vUV0), guy = dFdy(vUV0);
    if ((WC & 256) == 0 && gAmt > 0.02 && screenLit.z < 0.5 && gDist < 70.0) {
        float det = gux.x * guy.y - gux.y * guy.x;
        if (abs(det) > 1e-12) {
            vec3 dPdu = (gdp * guy.y - gdq * gux.y) / det;
            vec3 dPdv = (gdq * gux.x - gdp * guy.x) / det;
            float su = length(dPdu), sv = length(dPdv);
            vec3 eu = dPdu / max(su, 1e-6), ev = dPdv / max(sv, 1e-6);
            vec2 dn = vec2(-eu.y, -ev.y);
            float occG;
            float gExpo = GpRainExposure(vWorldRel + nrm * 0.35, false, occG);
            if (length(dn) > 0.2 && gExpo > 0.02) {
                dn = normalize(dn);
                vec2 gq = vec2(vUV0.x * su, vUV0.y * sv);
                vec3 gd = GpGlassDrops(gq, dn, skyWorld.z, gAmt * gExpo, gDist * 0.0013);
                vec2 gx = vec2(-dn.y, dn.x);
                vec3 wdx = gx.x * eu + gx.y * ev, wdy = dn.x * eu + dn.y * ev;
                vec3 nD = normalize(nrm + (gd.x * wdx + gd.y * wdy) * 0.9);
                vec3 rD = reflect(-viewDir, nD);
                vec3 skyD = GpSkyColor(normalize(vec3(rD.x, max(rD.y, 0.03), rD.z)), fogColor.rgb);
                float frD = 0.04 + 0.96 * pow(1.0 - max(dot(nD, viewDir), 0.0), 5.0);
                float glD = pow(max(dot(nD, normalize(normalize(vToSun) + viewDir)), 0.0), 120.0) * 3.0;
                float rimD = smoothstep(0.5, 1.0, length(gd.xy));
                vec3 dropC = r0.rgb * (0.85 - 0.35 * rimD) + skyD * (0.08 + frD * 0.45) * gloss + sunL * (sunVis * glD);
                float mD = gd.z * (1.0 - smoothstep(45.0, 70.0, gDist));
                // (a texture mapping too stretched or squashed to lay drops on: none)
                bool sane = su > 0.02 && su < 30.0 && sv > 0.02 && sv < 30.0 &&
                            !any(isnan(dropC)) && !any(isinf(dropC)) && !isnan(mD);
                if (sane) {
                    r0.rgb = mix(r0.rgb, min(dropC, vec3(1.5)), clamp(mD, 0.0, 1.0));
                    r0.a = clamp(r0.a + clamp(mD, 0.0, 1.0) * 0.35 * gloss, 0.0, 1.0);
                }
            }
        }
    }
    return r0;
}

// How much of the pixel a cutout keeps, by its alpha a (w: how fast that changes
// from pixel to pixel); 0: nothing.
float GpCutout(float a, float w) {
    // Alpha-to-coverage: sharpen alpha around the cutout threshold so the
    // MSAA resolve grades sub-pixel cutout features (fence wire, foliage)
    // instead of the hard test keeping or killing the whole pixel.
    if (alphaRef.z > 0.5) return clamp((a - alphaRef.x) / max(w, 1e-4) + 0.5, 0.0, 1.0);
    return a - alphaRef.x * alphaRef.y < 0.0 ? 0.0 : 1.0;
}

void main() {
    vec4 t0s = texture(tex0, vUV0);
    // The clear parts of leaves, grass and wire go first, before the shadows,
    // relief, season and wet are worked out for them: most of a forest's pixels.
    // For what stands still and isn't glass: nothing further down changes its
    // alpha, so this is the test, and its result serves at the end too (worked out
    // again there, next to pixels already gone, it came out differently).
    // (GPDBG_WETCUT 134217728: all at the end, as before)
    bool early = (GP_WETCUT & 134217728) == 0 && vNextFrame <= 0.0 && seasonObj.w > 0.5 && bumpCtl.z < 2.5;
    float earlyA = vColor.a * t0s.a * constColor.a;
    float cov = GpCutout(earlyA, fwidth(earlyA));
    if (early && cov <= 0.0) discard;
    // (only its depth wanted, its colour not written: SetDepthOnly)
    // (what is dropped further down is dropped here too: the end of its range,
    // fallen leaves)
    if (early && objFade.z > 0.5 && objFade.y <= 0.0) {
        vec3 leaf = t0s.rgb;
        if (skySeason2.w > 0.5 && dot(vWorldRel, vWorldRel) > 0.0 && dot(vNormal, vNormal) > 0.0 &&
            !GpSeasonFoliage(leaf, vUV0, GpCls())) discard;
        fragColor = vec4(0.0, 0.0, 0.0, cov); // (alpha-to-coverage: the same part of the pixel)
        return;
    }
    // (the face as seen, for the snow: which way it really faces, whatever its
    // normals say; taken here, in uniform flow)
    vec3 gpSnowFace = GpFaceNormal(vWorldRel);
    if (dot(gpSnowFace, vWorldRel) > 0.0) gpSnowFace = -gpSnowFace;
    // how much of the sun reaches this pixel
    float sunVis = 1.0;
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
                    // 3x3 tent filter over 4x4 texels, weighted by where in
                    // its texel the point falls: soft edges, no stair steps
                    vec2 tcf = suv / ts - 0.5;
                    vec2 fr = fract(tcf);
                    vec2 tb = (floor(tcf) + 0.5) * ts;
                    for (int dy = -1; dy <= 2; ++dy) {
                        float wy = dy == -1 ? 1.0 - fr.y : (dy == 2 ? fr.y : 1.0);
                        for (int dx = -1; dx <= 2; ++dx) {
                            float wx = dx == -1 ? 1.0 - fr.x : (dx == 2 ? fr.x : 1.0);
                            float d = texture(shadowMap, vec3(tb + vec2(float(dx), float(dy)) * ts, float(c))).r;
                            lit += (sc.z - bias > d ? 0.0 : 1.0) * wx * wy;
                        }
                    }
                    litSum += w * (lit / 9.0);
                    wSum += w;
                }
            }
            if (wSum > 0.0) {
                float lit = litSum / wSum;
                float lastSplit = cascadeSplits[nC - 1];
                float fade = clamp((lastSplit - eyeDepth) / max(cascadeCtl.y, 0.001), 0.0, 1.0);
                float strength = (1.0 - lit) * fade * clamp(vFogTC, 0.0, 1.0); // dimmer in fog / far
                sunVis = 1.0 - strength;
            }
        }
    }
    // the sun lit per pixel: interpolated normal, shadowed
    vec3 nrm = normalize(vNormal);
    // relief from the texture's own brightness (dark = dents), lit by the
    // sun: the height's screen gradient bends the normal (Mikkelsen's
    // surface-gradient bump mapping, no tangents needed)
    vec2 bumpDx = dFdx(vUV0), bumpDy = dFdy(vUV0);
    vec3 bumpSx = dFdx(vWorldRel), bumpSy = dFdy(vWorldRel);
    // fades out by 150 m (ground 60 m): far off it only streaks and blotches
    float bumpFade = bumpCtl.w > 1.0 ? bumpCtl.w : 150.0; // (ground 60 m, else 150 m)
    float bumpK = bumpCtl.x * clamp((bumpFade - length(vWorldRel)) / (bumpFade * 0.667), 0.0, 1.0);
    if (bumpK > 0.0 && (dot(vSunCol, vSunCol) > 0.0 || skyRain.x > 0.02)) { // (wet ground shows its relief under a grey sky too)
        vec2 tsz = vec2(textureSize(tex0, 0));
        vec2 dxT = bumpDx * tsz, dyT = bumpDy * tsz;
        float lod = max(0.0, 0.5 * log2(max(max(dot(dxT, dxT), dot(dyT, dyT)), 1e-8)));
        float mipTexel = exp2(lod);
        vec2 stepUV = mipTexel / tsz;
        const vec3 W = vec3(0.30, 0.59, 0.11);
        // a made-ahead height map (same layout as tex0), else tex0's brightness
        float h0, hu, hv;
        if (mod(bumpCtl.y, 2.0) > 0.5) {
            h0 = textureGrad(heightMap, vUV0, bumpDx, bumpDy).r;
            hu = textureGrad(heightMap, vUV0 + vec2(stepUV.x, 0.0), bumpDx, bumpDy).r;
            hv = textureGrad(heightMap, vUV0 + vec2(0.0, stepUV.y), bumpDx, bumpDy).r;
        } else {
            h0 = dot(textureGrad(tex0, vUV0, bumpDx, bumpDy).rgb, W);
            hu = dot(textureGrad(tex0, vUV0 + vec2(stepUV.x, 0.0), bumpDx, bumpDy).rgb, W);
            hv = dot(textureGrad(tex0, vUV0 + vec2(0.0, stepUV.y), bumpDx, bumpDy).rgb, W);
        }
        vec2 g = vec2(hu - h0, hv - h0);               // per mip texel
        vec2 dxM = dxT / mipTexel, dyM = dyT / mipTexel; // mip texels per pixel
        // metres a mip texel: the smaller of the two screen directions' (a face
        // whose picture barely changes along one blew up there: dark bars, the owner 12-19)
        float texelW = min(length(bumpSx) / max(length(dxM), 1e-4), length(bumpSy) / max(length(dyM), 1e-4));
        float k = bumpK * texelW;
        float dBs = dot(g, dxM) * k, dBt = dot(g, dyM) * k;
        vec3 r1 = cross(bumpSy, nrm), r2 = cross(nrm, bumpSx);
        float det = dot(bumpSx, r1);
        if (abs(det) > 1e-12) {
            vec3 grad = sign(det) * (dBs * r1 + dBt * r2);
            nrm = normalize(abs(det) * nrm - grad);
        }
    }
    // made-up fine relief for asphalt and bare ground (near by, facing up)
    if (thermal.y < 0.5 && (dot(vSunCol, vSunCol) > 0.0 || skyRain.x > 0.02 || ll.lightCount.x > 0.5))
        nrm = GpMicroRelief(nrm, vWorldRel, max(length(bumpSx), length(bumpSy)), GpCls());
    // the season: the leaves' colour or their fall, the grass browning; snow
    // lying on what faces up (smoothing the relief under it)
    if (objFade.y > 0.0) {
        // (dissolved pixel by pixel towards the end of their range, not gone at once; campaign)
        float gone = clamp((length(vWorldRel) - objFade.x) / (objFade.y - objFade.x), 0.0, 1.0);
        float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
        if (grain < gone) discard;
    }
    if (vNextFrame > 0.0) {
        // (each frame's colour by how much of it there is)
        vec4 t1s = texture(tex0, vUV1);
        float a = mix(t0s.a, t1s.a, vNextFrame);
        t0s = vec4(mix(t0s.rgb * t0s.a, t1s.rgb * t1s.a, vNextFrame) / max(a, 0.0001), a);
    }
    float snowCov = 0.0;
    if (skySeason2.w > 0.5 && dot(vWorldRel, vWorldRel) > 0.0 && dot(vNormal, vNormal) > 0.0) {
        if (!GpSeasonFoliage(t0s.rgb, vUV0, GpCls())) discard;
        t0s.rgb = GpSeasonGrass(t0s.rgb, GpCls());
        snowCov = GpSnowCover(vWorldRel, normalize(vNormal), nrm, GpCls(), bumpCtl.w > 0.0 && bumpCtl.w < 100.0,
                              dot(t0s.rgb, vec3(0.30, 0.59, 0.11)), vUV0, gpSnowFace);
        // (as see-through as the picture: a camo net's thin, half-clear threads
        // took as much snow as its solid parts, a white film over its holes;
        // The owner 12-19. Solid pictures (alpha 1) as they were)
        snowCov *= smoothstep(0.2, 0.8, t0s.a);
        if (snowCov > 0.0) nrm = normalize(mix(nrm, normalize(vNormal), snowCov * 0.75));
    }
    // the sky's light comes from above: relief tilted up catches more of it,
    // so it shows in shade and under head-on sun too (flat surfaces: x1)
    float skyTilt = (0.7 + 0.3 * nrm.y) / max(0.7 + 0.3 * normalize(vNormal).y, 0.1);
    vec3 local = dot(vLocalTint, vLocalTint) > 0.0 ? LocalLighting(vWorldRel, nrm) * vLocalTint : vec3(0.0);
    sunVis *= GpCloudSun(vWorldRel); // (the clouds' shadows drifting over)
    vec4 lc = vec4(clamp(vColor.rgb * skyTilt + vSunCol * (max(0.0, dot(nrm, normalize(vToSun))) * sunVis) + local, 0.0, 1.0), vColor.a);
    // No gl_FragDepth — opaque draws use DepthMode::Normal (stencil
    // ALWAYS+REPLACE 0).  Even if early-Z fires the stencil write
    // before discard, REPLACE 0 to a stencil already 0 (cleared at
    // frame start, never written non-zero outside the shadow
    // accumulator pass) is idempotent.  Removing the late-test forcing
    // lets early-Z and hierarchical-Z work — meaningful perf win on
    // opaque-heavy scenes.
    vec4 r0 = lc * t0s;
    r0 *= constColor; // per-object IsColored tint (opacity + fade); white = no-op
    if (((bumpCtl.z < 0.5 && bumpCtl.w > 0.0 && bumpCtl.w < 100.0) || (bumpCtl.z > 4.5 && GpOffSeaLevel(vWorldRel))) && skyCam.z > 0.5 && thermal.y < 0.5 && dot(vWorldRel, vWorldRel) > 0.0)
        r0.rgb = GpShoreGround(r0.rgb, lc.rgb * constColor.rgb, vWorldRel, textureLod(tex0, vUV0, 16.0).rgb); // (ground textures: relief fades by 60 m; or the sea floor)
    vec3 dirt = vec3(0.0);
    if (skySeason2.w > 0.5 && dot(vWorldRel, vWorldRel) > 0.0) dirt = GpBodyDirt(vUV0, dot(t0s.rgb, vec3(0.30, 0.59, 0.11)));
    if (dirt.z > 0.0) r0.rgb *= 1.0 - 0.3 * dirt.z; // (wet: darker)
    if (dirt.y > 0.0) r0.rgb = mix(r0.rgb, lc.rgb * constColor.rgb * GpMudColour(t0s.rgb, vUV0), dirt.y);
    snowCov = max(snowCov, dirt.x);
    if (snowCov > 0.0) r0.rgb = mix(r0.rgb, GpSnowLit(lc.rgb, nrm, vWorldRel, sunVis, vToSun, vSunCol, seasonObj.w > 0.5) * constColor.rgb * GpSnowColour(t0s.rgb, vWorldRel), snowCov);
    r0.rgb += vSpecColor.rgb * sunVis;
    // rain: wet where it falls (not the sea, glass, the FLIR, the pre-transformed queue)
    vec3 faceN = vec3(0.0);
    vec3 preWet = r0.rgb;
    if (thermal.y < 0.5 && bumpCtl.z < 2.5 && dot(vWorldRel, vWorldRel) > 0.0 && dot(vNormal, vNormal) > 0.0)
        r0.rgb = GpWet(r0.rgb, vWorldRel, normalize(vNormal), faceN, nrm, sunVis, GpCls(),
                       bumpCtl.w > 0.0 && bumpCtl.w < 100.0);
    if (snowCov > 0.0) r0.rgb = mix(r0.rgb, preWet, snowCov * 0.85); // (snow isn't wet and glossy)
    if ((GP_WETCUT & 33554432) != 0 && thermal.y < 0.5 && bumpCtl.z < 2.5)
        r0.rgb = GpReliefDbg(r0.rgb, GpCls(), false);
    // a vehicle's steep and upright sides (not men; not glass, which has its
    // own above): drops on the paint too, a little less glossy (the owner 12-21)
    if (seasonObj.w < 0.5 && seasonObj.x > -0.5 && bumpCtl.z < 2.5 && thermal.y < 0.5 &&
        dot(vWorldRel, vWorldRel) > 0.0 && dot(vNormal, vNormal) > 0.0 && abs(normalize(vNormal).y) < 0.75) {
        vec3 vdV = normalize(-vWorldRel);
        float steep = 1.0 - smoothstep(0.55, 0.75, abs(normalize(vNormal).y));
        vec4 wetV = GpSurfaceDrops(r0, nrm, vdV, vSunCol, sunVis, 0.7);
        r0 = mix(r0, wetV, steep);
    }
    // metal on guns: a sun glint and a sheen of the sky at grazing angles,
    // only where the texture is dark and grey (blued or parkerised steel,
    // black finish), not wood, paint or cloth; glass glints all over
    if (bumpCtl.z > 0.0 && bumpCtl.z < 4.5 && dot(vWorldRel, vWorldRel) > 0.0 && thermal.y < 0.5) { // (not seen through the FLIR)
        vec3 tc = texture(tex0, vUV0).rgb;
        float mx = max(tc.r, max(tc.g, tc.b));
        // (over a floor: near-black texels read as grey, not as strongly coloured)
        float sat = (mx - min(tc.r, min(tc.g, tc.b))) / max(mx, 0.25);
        vec3 viewDir = normalize(-vWorldRel);
        float nh = max(dot(nrm, normalize(normalize(vToSun) + viewDir)), 0.0);
        float fres = pow(1.0 - max(dot(nrm, viewDir), 0.0), 4.0);
        if (bumpCtl.z > 2.5) {
            // glass (bumpCtl.z = 3): all of it, a small hard glint, the sky at grazing angles
            float glint = pow(nh, 90.0) * 4.0 + pow(nh, 16.0) * 0.5; // wide enough to catch in play
            // (glass materials often have no diffuse: the daylight comes from the sky's level then)
            vec3 glassSun = max(vSunCol, vec3(clamp(dot(vColor.rgb, vec3(0.333)) * 2.5, 0.0, 1.0)));
            vec3 refl = glassSun * (sunVis * glint) + vColor.rgb * (0.08 + fres * 0.6);
            r0.rgb += refl;
            r0.a = clamp(r0.a + dot(refl, vec3(0.33)), 0.0, 1.0); // seen on clear glass too
            // rain on it (seen from outside; from the cockpit ApplyScreenRain's
            // drops are on it)
            r0 = GpSurfaceDrops(r0, nrm, viewDir, glassSun, sunVis, 1.0);
        } else {
            float metal = bumpCtl.z * (1.0 - smoothstep(0.12, 0.35, sat)) * (1.0 - smoothstep(0.45, 0.8, mx));
            // (above 1, a broader sheen too: the M60 MG)
            float glint = pow(nh, 60.0) * 2.5 + pow(nh, 12.0) * 0.25 + max(bumpCtl.z - 1.0, 0.0) * pow(nh, 6.0) * 0.3;
            vec3 tint = mix(vec3(1.0), tc / max(mx, 1e-3), 0.3);
            r0.rgb += metal * (vSunCol * (sunVis * glint) * tint + vColor.rgb * (fres * 0.35));
        }
    }
    // glass drawn through the pre-transformed queue (no world position or
    // normal there, so no true glint): a cool sheen that follows the sky level
    else if (bumpCtl.z > 2.5 && bumpCtl.z < 4.5 && thermal.y < 0.5) {
        float sky = clamp(dot(vColor.rgb, vec3(0.333)) * 1.6, 0.0, 1.0);
        vec3 sheen = vec3(0.85, 0.92, 1.0) * sky * 0.14;
        r0.rgb += sheen;
        r0.a = clamp(r0.a + 0.10 * sky, 0.0, 1.0);
    }


    float lateCov = GpCutout(r0.a, fwidth(r0.a));
    if (!early) cov = lateCov;
    if (cov <= 0.0) discard;
    if (alphaRef.z > 0.5) r0.a = cov;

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
        if (skyTherm2.w > 0.5)
            l = GpThermal(GpCls(), texture(tex0, vUV0).rgb, textureLod(tex0, vUV0, 4.0).rgb,
                          max(0.0, dot(nrm, normalize(vToSun))) * sunVis * skyToSun.w, bumpCtl.z);
        if (thermal.x > 0.0 || vSpecColor.a > 0.0) {
            // (warmer where the sun falls on it; a section's own warmth, a
            // track's cooler; its hot spots warmer still)
            float t = dot(texture(tex0, vUV0).rgb, vec3(0.30, 0.59, 0.11));
            float sun = dot(lc.rgb, vec3(0.30, 0.59, 0.11));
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
    // (what lamps, flashes and fires light keeps its colour: the eye sees colour in their light)
    nightBlend = max(nightBlend, clamp(max(local.r, max(local.g, local.b)) * 2.5, 0.0, 1.0));
    r0.rgb = mix(vec3(luminance), r0.rgb, nightBlend);

    r0.rgb = GpFog(r0.rgb, vFogTC, vWorldRel, fogColor.rgb);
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
    vec4 seasonObj2;  // c5: dirt (see PSNormal)
    vec4 seasonObj;   // c6: the season (see PSNormal)
    vec4 rgbEyeCoef;
    mat4 cascadeVP[4]; // c8-c23: per-cascade light view-projection
    vec4 cascadeSplits;// c24: per-tier select distance (omni: radius; frustum: far eye-depth)
    vec4 cascadeCtl;   // c25: {count, fadeRange, biasBase, omniCount}
    vec4 camFwd;       // c26: camera forward (eye-depth = dot(vWorldRel, camFwd))
    vec4 thermal;      // c27: FLIR {heat, on, 0, 0}
    vec4 screenRectA;  // c28: a cockpit screen's part of the texture bound (u0 v0 u1 v1)
    vec4 screenRectB;  // c29: its second screen's
    vec4 screenLit;    // c30: {on, brightness}: those parts lit from within, as by day
    vec4 bumpCtl;      // c31: {relief strength (0 = flat), height map bound, metal, relief fade-out distance (m)}
    vec4 objFade;      // c32: objects near as far as they are drawn: {gone from here, to here (0: none)}
};

uniform sampler2D tex0;
uniform sampler2D tex1;

in vec4 vColor;
in vec4 vSpecColor;
in vec2 vUV0;
in vec2 vUV1;
in float vFogTC;

uniform sampler2D heightMap;     // unit 4 — relief height map (bumpCtl.y > 0.5)
uniform sampler2DArray shadowMap; // unit 2 — cascade depth-map array (unused unless shadowCtl.x>0.5)
in vec3 vWorldRel;
in vec4 vSnowRest;
in vec4 vSnowBody;
in vec3 vNormal;
in vec3 vSunCol;
in vec3 vToSun;
// the VS constants' local lights, read here too (same buffer, binding 0)
layout(std140) uniform LocalLights {
    vec4 _llPad[33];        // c0-c32: the VS's transforms, sun, fog, textures
    vec4 lightCount;        // c33: x = active local light count
    vec4 lightPos[8];       // c34-c41: xyz camera-relative pos, w = startAtten
    vec4 lightDiffuse[8];   // c42-c49
    vec4 lightAmbient[8];   // c50-c57
    vec4 localLightDir[8];  // c58-c65: xyz beam dir, w = isSpot
} ll;
in vec3 vLocalTint;

// street lamps, headlights, flashes, per pixel: the legacy LightPoint /
// LightReflector falloff (quadratic past startAtten), reaching 5x startAtten
// (the legacy 10x floods a lit street: every pixel within 10x got light),
// spot cone full inside 8 deg, none outside 12 deg. Street lamps' ambient
// glow is kept low so headlights still show under them.
vec3 LocalLighting(vec3 p, vec3 n) {
    const float MIN_INSIDE2 = 0.95677279; // (cos 12deg)^2
    const float MAX_INSIDE2 = 0.98063081; // (cos 8deg)^2
    vec3 sum = vec3(0.0);
    int nLights = int(ll.lightCount.x);
    for (int i = 0; i < 8; i++) {
        if (i >= nLights) break;
        vec3 toLight = ll.lightPos[i].xyz - p;
        float size2 = dot(toLight, toLight);
        float startAtten2 = ll.lightPos[i].w * ll.lightPos[i].w;
        if (size2 >= startAtten2 * 25.0) continue;
        float cone = 1.0;
        float lw = ll.localLightDir[i].w;
        if ((lw > 0.5 && lw < 1.5) || lw > 2.5) {
            float inside = -dot(toLight, ll.localLightDir[i].xyz);
            if (inside <= 0.0) continue;
            float cos2 = (inside * inside) / size2;
            // (its own cone (the goggles' illuminator): wide and soft; the owner 12-09)
            float outer2 = lw > 2.5 ? lw - 3.0 : MIN_INSIDE2;
            float inner2 = lw > 2.5 ? ll.lightDiffuse[i].w : MAX_INSIDE2;
            if (cos2 < outer2) continue;
            cone = clamp((cos2 - outer2) / max(inner2 - outer2, 1e-5), 0.0, 1.0);
            cone = cone * cone * (3.0 - 2.0 * cone); // a soft edge
        }
        if (lw > 1.5 && lw < 2.5) {
            // street lamp under its shade: full within ~60 deg of straight
            // down, fading out by ~88 deg (it still reaches across the street),
            // some spill above
            float down = dot(-toLight, ll.localLightDir[i].xyz) * inversesqrt(max(size2, 1e-6));
            float c = clamp((down - 0.035) / (0.5 - 0.035), 0.0, 1.0);
            cone = 0.15 + 0.85 * c * c * (3.0 - 2.0 * c);
        }
        float atten = (size2 >= startAtten2) ? (startAtten2 / size2) : 1.0;
        // fade to nothing at the cut-off instead of a hard ring
        atten *= clamp(1.0 - size2 / (startAtten2 * 25.0), 0.0, 1.0);
        // (a light of its own cone a short one: gone by 2.5 times its
        // full-strength distance, fading from 1.5 times it; the goggles'
        // illuminator, the owner 12-09)
        if (lw > 2.5) atten *= 1.0 - smoothstep(2.25 * startAtten2, 6.25 * startAtten2, size2);
        float cosFi = max(0.0, dot(toLight, n)) * inversesqrt(max(size2, 1e-6));
        float glow = ((lw > 0.5 && lw < 1.5) || lw > 2.5) ? 1.0 : 0.3; // spots keep theirs
        sum += (ll.lightDiffuse[i].rgb * cosFi + ll.lightAmbient[i].rgb * glow) * (atten * cone);
    }
    return sum;
}

out vec4 fragColor;

)" GP_SKY_GLSL GP_WET_GLSL R"(
void main() {
    // (only its depth wanted, its colour not written: SetDepthOnly; the ground,
    // which has no holes. All else goes through what follows, which drops some)
    if (objFade.z > 0.5 && objFade.y <= 0.0 && bumpCtl.z < 0.5 && alphaRef.y < 0.5 && alphaRef.z < 0.5 &&
        (skySeason2.w <= 0.5 || GpCls() != 5)) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    // (the face as seen, for the snow: which way it really faces, whatever its
    // normals say; taken here, in uniform flow)
    vec3 gpSnowFace = GpFaceNormal(vWorldRel);
    if (dot(gpSnowFace, vWorldRel) > 0.0) gpSnowFace = -gpSnowFace;
    // how much of the sun reaches this pixel
    float sunVis = 1.0;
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
                    // 3x3 tent filter over 4x4 texels, weighted by where in
                    // its texel the point falls: soft edges, no stair steps
                    vec2 tcf = suv / ts - 0.5;
                    vec2 fr = fract(tcf);
                    vec2 tb = (floor(tcf) + 0.5) * ts;
                    for (int dy = -1; dy <= 2; ++dy) {
                        float wy = dy == -1 ? 1.0 - fr.y : (dy == 2 ? fr.y : 1.0);
                        for (int dx = -1; dx <= 2; ++dx) {
                            float wx = dx == -1 ? 1.0 - fr.x : (dx == 2 ? fr.x : 1.0);
                            float d = texture(shadowMap, vec3(tb + vec2(float(dx), float(dy)) * ts, float(c))).r;
                            lit += (sc.z - bias > d ? 0.0 : 1.0) * wx * wy;
                        }
                    }
                    litSum += w * (lit / 9.0);
                    wSum += w;
                }
            }
            if (wSum > 0.0) {
                float lit = litSum / wSum;
                float lastSplit = cascadeSplits[nC - 1];
                float fade = clamp((lastSplit - eyeDepth) / max(cascadeCtl.y, 0.001), 0.0, 1.0);
                float strength = (1.0 - lit) * fade * clamp(vFogTC, 0.0, 1.0); // dimmer in fog / far
                sunVis = 1.0 - strength;
            }
        }
    }
    // the sun lit per pixel: interpolated normal, shadowed
    vec3 nrm = normalize(vNormal);
    // relief from the texture's own brightness (dark = dents), lit by the
    // sun: the height's screen gradient bends the normal (Mikkelsen's
    // surface-gradient bump mapping, no tangents needed)
    vec2 bumpDx = dFdx(vUV0), bumpDy = dFdy(vUV0);
    vec3 bumpSx = dFdx(vWorldRel), bumpSy = dFdy(vWorldRel);
    // fades out by 150 m (ground 60 m): far off it only streaks and blotches
    float bumpFade = bumpCtl.w > 1.0 ? bumpCtl.w : 150.0; // (ground 60 m, else 150 m)
    float bumpK = bumpCtl.x * clamp((bumpFade - length(vWorldRel)) / (bumpFade * 0.667), 0.0, 1.0);
    bool underSea = vWorldRel.y + skyCam.x < skyCam.w - 0.05;
    if ((GP_WETCUT & 1048576) != 0 && underSea) bumpK = 0.0; // (test: no relief on the sea floor)
    if (bumpK > 0.0 && (dot(vSunCol, vSunCol) > 0.0 || skyRain.x > 0.02)) { // (wet ground shows its relief under a grey sky too)
        vec2 tsz = vec2(textureSize(tex0, 0));
        vec2 dxT = bumpDx * tsz, dyT = bumpDy * tsz;
        float lod = max(0.0, 0.5 * log2(max(max(dot(dxT, dxT), dot(dyT, dyT)), 1e-8)));
        float mipTexel = exp2(lod);
        vec2 stepUV = mipTexel / tsz;
        const vec3 W = vec3(0.30, 0.59, 0.11);
        // a made-ahead height map (same layout as tex0), else tex0's brightness
        float h0, hu, hv;
        if (mod(bumpCtl.y, 2.0) > 0.5) {
            h0 = textureGrad(heightMap, vUV0, bumpDx, bumpDy).r;
            hu = textureGrad(heightMap, vUV0 + vec2(stepUV.x, 0.0), bumpDx, bumpDy).r;
            hv = textureGrad(heightMap, vUV0 + vec2(0.0, stepUV.y), bumpDx, bumpDy).r;
        } else {
            h0 = dot(textureGrad(tex0, vUV0, bumpDx, bumpDy).rgb, W);
            hu = dot(textureGrad(tex0, vUV0 + vec2(stepUV.x, 0.0), bumpDx, bumpDy).rgb, W);
            hv = dot(textureGrad(tex0, vUV0 + vec2(0.0, stepUV.y), bumpDx, bumpDy).rgb, W);
        }
        vec2 g = vec2(hu - h0, hv - h0);               // per mip texel
        vec2 dxM = dxT / mipTexel, dyM = dyT / mipTexel; // mip texels per pixel
        // metres a mip texel: the smaller of the two screen directions' (a face
        // whose picture barely changes along one blew up there: dark bars, the owner 12-19)
        float texelW = min(length(bumpSx) / max(length(dxM), 1e-4), length(bumpSy) / max(length(dyM), 1e-4));
        float k = bumpK * texelW;
        float dBs = dot(g, dxM) * k, dBt = dot(g, dyM) * k;
        vec3 r1 = cross(bumpSy, nrm), r2 = cross(nrm, bumpSx);
        float det = dot(bumpSx, r1);
        if (abs(det) > 1e-12) {
            vec3 grad = sign(det) * (dBs * r1 + dBt * r2);
            nrm = normalize(abs(det) * nrm - grad);
        }
    }
    // the ground's fine relief from its detail texture too (tex1: its alpha is
    // the grain, pebbles and ruts laid over the coarse ground texture), near
    // by: it is what catches the light on wet ground
    vec2 detDx = dFdx(vUV1), detDy = dFdy(vUV1);
    if (bumpCtl.z < 0.5 && bumpCtl.w > 0.0 && bumpCtl.w < 100.0 && (dot(vSunCol, vSunCol) > 0.0 || skyRain.x > 0.02) &&
        vWorldRel.y + skyCam.x > skyCam.w) { // (not on the sea floor)
        float kd = bumpCtl.x * 0.7 * (1.0 - smoothstep(18.0, 40.0, length(vWorldRel)));
        if (kd > 0.0) {
            vec2 tsz1 = vec2(textureSize(tex1, 0));
            vec2 dxT1 = detDx * tsz1, dyT1 = detDy * tsz1;
            float lod1 = max(0.0, 0.5 * log2(max(max(dot(dxT1, dxT1), dot(dyT1, dyT1)), 1e-8)));
            float mip1 = exp2(lod1);
            vec2 st1 = mip1 / tsz1;
            float d0 = textureGrad(tex1, vUV1, detDx, detDy).a;
            float du = textureGrad(tex1, vUV1 + vec2(st1.x, 0.0), detDx, detDy).a;
            float dv = textureGrad(tex1, vUV1 + vec2(0.0, st1.y), detDx, detDy).a;
            vec2 g1 = vec2(du - d0, dv - d0);
            vec2 dxM1 = dxT1 / mip1, dyM1 = dyT1 / mip1;
            float k1 = kd * length(bumpSx) / max(length(dxM1), 1e-4);
            float b1s = dot(g1, dxM1) * k1, b1t = dot(g1, dyM1) * k1;
            vec3 q1 = cross(bumpSy, nrm), q2 = cross(nrm, bumpSx);
            float det1 = dot(bumpSx, q1);
            if (abs(det1) > 1e-12)
                nrm = normalize(abs(det1) * nrm - sign(det1) * (b1s * q1 + b1t * q2));
        }
    }
    // made-up fine relief for asphalt and bare ground (near by, facing up)
    if (thermal.y < 0.5 && (dot(vSunCol, vSunCol) > 0.0 || skyRain.x > 0.02 || ll.lightCount.x > 0.5))
        nrm = GpMicroRelief(nrm, vWorldRel, max(length(bumpSx), length(bumpSy)), GpCls());
    // the season (as PSNormal): the ground's grass browning, snow lying
    if (objFade.y > 0.0) {
        // (dissolved pixel by pixel towards the end of their range, not gone at once; campaign)
        float gone = clamp((length(vWorldRel) - objFade.x) / (objFade.y - objFade.x), 0.0, 1.0);
        float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
        if (grain < gone) discard;
    }
    vec4 t0 = texture(tex0, vUV0);
    float snowCov = 0.0;
    if (skySeason2.w > 0.5 && !underSea && dot(vWorldRel, vWorldRel) > 0.0 && dot(vNormal, vNormal) > 0.0 && bumpCtl.z < 4.5) {
        if (!GpSeasonFoliage(t0.rgb, vUV0, GpCls())) discard;
        t0.rgb = GpSeasonGrass(t0.rgb, GpCls() == 0 ? 8 : GpCls());
        snowCov = GpSnowCover(vWorldRel, normalize(vNormal), nrm, GpCls(), true, dot(t0.rgb, vec3(0.30, 0.59, 0.11)), vUV0, gpSnowFace);
        if (snowCov > 0.0) nrm = normalize(mix(nrm, normalize(vNormal), snowCov * 0.75));
    }
    // the sky's light comes from above: relief tilted up catches more of it,
    // so it shows in shade and under head-on sun too (flat surfaces: x1)
    float skyTilt = (0.7 + 0.3 * nrm.y) / max(0.7 + 0.3 * normalize(vNormal).y, 0.1);
    vec3 local = dot(vLocalTint, vLocalTint) > 0.0 ? LocalLighting(vWorldRel, nrm) * vLocalTint : vec3(0.0);
    sunVis *= GpCloudSun(vWorldRel); // (the clouds' shadows drifting over)
    vec4 lc = vec4(clamp(vColor.rgb * skyTilt + vSunCol * (max(0.0, dot(nrm, normalize(vToSun))) * sunVis) + local, 0.0, 1.0), vColor.a);
    // No gl_FragDepth — see PSNormal.
    vec4 t1 = texture(tex1, vUV1);
    vec4 r0 = lc * t0;
    r0 *= constColor; // per-object IsColored tint (opacity + fade); white = no-op
    r0.rgb *= ((GP_WETCUT & 2097152) != 0 && underSea) ? 1.0 : t1.a * 2.0; // (test: no detail texture on the sea floor)
    if (bumpCtl.z < 0.5 && bumpCtl.w > 0.0 && bumpCtl.w < 100.0 && skyCam.z > 0.5 && thermal.y < 0.5 && dot(vWorldRel, vWorldRel) > 0.0)
        r0.rgb = GpShoreGround(r0.rgb, lc.rgb * constColor.rgb * t1.a * 2.0, vWorldRel, textureLod(tex0, vUV0, 16.0).rgb); // (ground textures: relief fades by 60 m)
    if (snowCov > 0.0)
        r0.rgb = mix(r0.rgb, GpSnowLit(lc.rgb, nrm, vWorldRel, sunVis, vToSun, vSunCol, true) * constColor.rgb * GpSnowColour(t0.rgb, vWorldRel) * mix(1.0, t1.a * 2.0, 0.25), snowCov);
    r0.rgb += vSpecColor.rgb * sunVis; // (its alpha: the FLIR's hot spots)
    // rain: wet ground where it falls (not the sea)
    vec3 faceN = vec3(0.0);
    vec3 preWet = r0.rgb;
    if (thermal.y < 0.5 && bumpCtl.z < 2.5 && dot(vWorldRel, vWorldRel) > 0.0 && dot(vNormal, vNormal) > 0.0)
        r0.rgb = GpWet(r0.rgb, vWorldRel, normalize(vNormal), faceN, nrm, sunVis, GpCls(), true);
    if (snowCov > 0.0) r0.rgb = mix(r0.rgb, preWet, snowCov * 0.85); // (snow isn't wet and glossy)
    if ((GP_WETCUT & 33554432) != 0 && thermal.y < 0.5 && bumpCtl.z < 2.5)
        r0.rgb = GpReliefDbg(r0.rgb, GpCls(), true);
    if (bumpCtl.z > 4.5) {
        // (near the camera the waves' own grid draws the sea: the stock sea's surface is left out there)
        bool grid = vNormal.z > 0.5;
        if (!grid && skyGrid.y > 0.5 && dot(vWorldRel.xz, vWorldRel.xz) < skyGrid.x * skyGrid.x * 0.985 && !GpOffSeaLevel(vWorldRel))
            discard;
        // (the sea is drawn blended, for its soft edge: opaque unless GpWater fades it)
        if (skyCam.z > 0.5 && thermal.y < 0.5 && dot(vWorldRel, vWorldRel) > 0.0 && !grid && GpOffSeaLevel(vWorldRel)) {
            r0.rgb = GpShoreGround(r0.rgb, lc.rgb * constColor.rgb * t1.a * 2.0, vWorldRel, textureLod(tex0, vUV0, 16.0).rgb); // (the sea floor)
            r0.a = 1.0;
        } else if (skyCam.z > 0.5 && thermal.y < 0.5 && dot(vWorldRel, vWorldRel) > 0.0)
            r0 = GpWater(r0, lc.rgb * constColor.rgb, vWorldRel, // (not the ground's fine detail texture: on the sea it tiled into a grid and, further off, curved moire bands)
                          sunVis, GpWaterShallow(vWorldRel, grid, clamp(1.0 - (skyCam.w + vNormal.x / (abs(vNormal.y) > 1e-4 ? vNormal.y : -1e-4) / 0.005) / 4.0, 0.0, 1.0)));
        else
            r0.a = 1.0;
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
        if (skyTherm2.w > 0.5)
            l = GpThermal(GpCls(), texture(tex0, vUV0).rgb, textureLod(tex0, vUV0, 4.0).rgb,
                          max(0.0, dot(nrm, normalize(vToSun))) * sunVis * skyToSun.w, bumpCtl.z);
        if (thermal.x > 0.0 || vSpecColor.a > 0.0) {
            // (warmer where the sun falls on it; a section's own warmth, a
            // track's cooler; its hot spots warmer still)
            float t = dot(texture(tex0, vUV0).rgb, vec3(0.30, 0.59, 0.11));
            float sun = dot(lc.rgb, vec3(0.30, 0.59, 0.11));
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
    // (what lamps, flashes and fires light keeps its colour: the eye sees colour in their light)
    nightBlend = max(nightBlend, clamp(max(local.r, max(local.g, local.b)) * 2.5, 0.0, 1.0));
    r0.rgb = mix(vec3(luminance), r0.rgb, nightBlend);

    r0.rgb = GpFog(r0.rgb, vFogTC, vWorldRel, fogColor.rgb);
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
in vec3 vNormal;
in vec3 vSunCol;
in vec3 vToSun;
// the VS constants' local lights, read here too (same buffer, binding 0)
layout(std140) uniform LocalLights {
    vec4 _llPad[33];        // c0-c32: the VS's transforms, sun, fog, textures
    vec4 lightCount;        // c33: x = active local light count
    vec4 lightPos[8];       // c34-c41: xyz camera-relative pos, w = startAtten
    vec4 lightDiffuse[8];   // c42-c49
    vec4 lightAmbient[8];   // c50-c57
    vec4 localLightDir[8];  // c58-c65: xyz beam dir, w = isSpot
} ll;
in vec3 vLocalTint;

// street lamps, headlights, flashes, per pixel: the legacy LightPoint /
// LightReflector falloff (quadratic past startAtten), reaching 5x startAtten
// (the legacy 10x floods a lit street: every pixel within 10x got light),
// spot cone full inside 8 deg, none outside 12 deg. Street lamps' ambient
// glow is kept low so headlights still show under them.
vec3 LocalLighting(vec3 p, vec3 n) {
    const float MIN_INSIDE2 = 0.95677279; // (cos 12deg)^2
    const float MAX_INSIDE2 = 0.98063081; // (cos 8deg)^2
    vec3 sum = vec3(0.0);
    int nLights = int(ll.lightCount.x);
    for (int i = 0; i < 8; i++) {
        if (i >= nLights) break;
        vec3 toLight = ll.lightPos[i].xyz - p;
        float size2 = dot(toLight, toLight);
        float startAtten2 = ll.lightPos[i].w * ll.lightPos[i].w;
        if (size2 >= startAtten2 * 25.0) continue;
        float cone = 1.0;
        float lw = ll.localLightDir[i].w;
        if ((lw > 0.5 && lw < 1.5) || lw > 2.5) {
            float inside = -dot(toLight, ll.localLightDir[i].xyz);
            if (inside <= 0.0) continue;
            float cos2 = (inside * inside) / size2;
            // (its own cone (the goggles' illuminator): wide and soft; the owner 12-09)
            float outer2 = lw > 2.5 ? lw - 3.0 : MIN_INSIDE2;
            float inner2 = lw > 2.5 ? ll.lightDiffuse[i].w : MAX_INSIDE2;
            if (cos2 < outer2) continue;
            cone = clamp((cos2 - outer2) / max(inner2 - outer2, 1e-5), 0.0, 1.0);
            cone = cone * cone * (3.0 - 2.0 * cone); // a soft edge
        }
        if (lw > 1.5 && lw < 2.5) {
            // street lamp under its shade: full within ~60 deg of straight
            // down, fading out by ~88 deg (it still reaches across the street),
            // some spill above
            float down = dot(-toLight, ll.localLightDir[i].xyz) * inversesqrt(max(size2, 1e-6));
            float c = clamp((down - 0.035) / (0.5 - 0.035), 0.0, 1.0);
            cone = 0.15 + 0.85 * c * c * (3.0 - 2.0 * c);
        }
        float atten = (size2 >= startAtten2) ? (startAtten2 / size2) : 1.0;
        // fade to nothing at the cut-off instead of a hard ring
        atten *= clamp(1.0 - size2 / (startAtten2 * 25.0), 0.0, 1.0);
        // (a light of its own cone a short one: gone by 2.5 times its
        // full-strength distance, fading from 1.5 times it; the goggles'
        // illuminator, the owner 12-09)
        if (lw > 2.5) atten *= 1.0 - smoothstep(2.25 * startAtten2, 6.25 * startAtten2, size2);
        float cosFi = max(0.0, dot(toLight, n)) * inversesqrt(max(size2, 1e-6));
        float glow = ((lw > 0.5 && lw < 1.5) || lw > 2.5) ? 1.0 : 0.3; // spots keep theirs
        sum += (ll.lightDiffuse[i].rgb * cosFi + ll.lightAmbient[i].rgb * glow) * (atten * cone);
    }
    return sum;
}

out vec4 fragColor;

)" GP_SKY_GLSL R"(
void main() {
    // how much of the sun reaches this pixel
    float sunVis = 1.0;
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
                    // 3x3 tent filter over 4x4 texels, weighted by where in
                    // its texel the point falls: soft edges, no stair steps
                    vec2 tcf = suv / ts - 0.5;
                    vec2 fr = fract(tcf);
                    vec2 tb = (floor(tcf) + 0.5) * ts;
                    for (int dy = -1; dy <= 2; ++dy) {
                        float wy = dy == -1 ? 1.0 - fr.y : (dy == 2 ? fr.y : 1.0);
                        for (int dx = -1; dx <= 2; ++dx) {
                            float wx = dx == -1 ? 1.0 - fr.x : (dx == 2 ? fr.x : 1.0);
                            float d = texture(shadowMap, vec3(tb + vec2(float(dx), float(dy)) * ts, float(c))).r;
                            lit += (sc.z - bias > d ? 0.0 : 1.0) * wx * wy;
                        }
                    }
                    litSum += w * (lit / 9.0);
                    wSum += w;
                }
            }
            if (wSum > 0.0) {
                float lit = litSum / wSum;
                float lastSplit = cascadeSplits[nC - 1];
                float fade = clamp((lastSplit - eyeDepth) / max(cascadeCtl.y, 0.001), 0.0, 1.0);
                float strength = (1.0 - lit) * fade * clamp(vFogTC, 0.0, 1.0); // dimmer in fog / far
                sunVis = 1.0 - strength;
            }
        }
    }
    // the sun lit per pixel: interpolated normal, shadowed
    vec3 nrm = normalize(vNormal);
    vec3 local = dot(vLocalTint, vLocalTint) > 0.0 ? LocalLighting(vWorldRel, nrm) * vLocalTint : vec3(0.0);
    sunVis *= GpCloudSun(vWorldRel); // (the clouds' shadows drifting over)
    vec4 lc = vec4(clamp(vColor.rgb + vSunCol * (max(0.0, dot(nrm, normalize(vToSun))) * sunVis) + local, 0.0, 1.0), vColor.a);
    // No gl_FragDepth — see PSNormal.
    vec4 t0 = texture(tex0, vUV0);
    vec4 t1 = texture(tex1, vUV1);

    if (vFogTC < 0.0) discard;

    vec4 r0;
    r0.rgb = lc.rgb * t0.rgb;
    r0.a = clamp((grassCoef1.a * 2.0 - 1.0) + t1.a, 0.0, 1.0);
    r0.rgb = clamp(r0.rgb * t1.rgb * 2.0, 0.0, 1.0);
    r0.a = clamp(grassCoef2.a * r0.a * 2.0, 0.0, 1.0);

    if (alphaRef.z > 0.5) {
        // Alpha-to-coverage: sharpen alpha around the cutout threshold so the
        // MSAA resolve grades sub-pixel cutout features (fence wire, foliage)
        // instead of the hard test keeping or killing the whole pixel.
        float cov = clamp((r0.a - alphaRef.x) / max(fwidth(r0.a), 1e-4) + 0.5, 0.0, 1.0);
        if (cov <= 0.0) discard;
        r0.a = cov;
    } else if (r0.a - alphaRef.x * alphaRef.y < 0.0) discard;

    r0.rgb = GpFog(r0.rgb, vFogTC, vWorldRel, fogColor.rgb);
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

)" GP_SKY_GLSL R"(
void main() {
    vec4 t0 = texture(tex0, vUV0);
    vec4 t1 = texture(tex1, vUV1);
    vec4 r0 = vColor * t0;
    if (skyCam.z > 0.5 && dot(vWorldRel, vWorldRel) > 0.0) {
        // two wave layers moving differently (the wave map along its own
        // scroll, and again larger along the base texture's), the sky
        // reflected by Fresnel (see-through looking down, a mirror at grazing
        // angles), a sun glint path; calmer far off, where the map would shimmer
        vec3 w1 = texture(tex1, vUV1).xyz * 2.0 - 1.0;
        vec3 w2 = texture(tex1, vUV0 * 0.37 + vec2(0.31, 0.17)).xyz * 2.0 - 1.0;
        float dist = length(vWorldRel);
        float calm = mix(0.55, 0.12, clamp(dist / 1500.0, 0.0, 1.0));
        vec2 slope = (w1.xy + w2.xy * 0.7) * calm;
        vec3 n = normalize(vec3(slope.x, 1.0, slope.y));
        vec3 view = -vWorldRel / dist;
        float cosV = max(dot(n, view), 0.0);
        float fres = 0.02 + 0.98 * pow(1.0 - cosV, 5.0);
        vec3 rdir = reflect(-view, n);
        rdir.y = max(rdir.y, 0.02);
        vec3 refl = GpSkyColor(normalize(rdir), fogColor.rgb);
        vec3 body = r0.rgb * vec3(0.55, 0.78, 0.82);
        vec3 hv = normalize(skyToSun.xyz + view);
        float nh = max(dot(n, hv), 0.0);
        float glint = (pow(nh, 400.0) * 5.0 + pow(nh, 60.0) * 0.35) * skyToSun.w * (1.0 - 0.9 * skySunCol.w);
        r0.rgb = mix(body, refl, fres) + skySunCol.rgb * glint;
        r0.a = mix(r0.a, 1.0, fres);
    } else {
        vec3 bumpNormal = -(t1.xyz * 2.0 - 1.0);
        float spec = clamp(dot(lightDir.xyz, bumpNormal), 0.0, 1.0);
        r0.rgb += spec;
    }
    r0.rgb = GpFog(r0.rgb, vFogTC, vWorldRel, fogColor.rgb);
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
out vec3 vNormal;  // world normal (lit per pixel)
out vec3 vSunCol;  // sun diffuse x material, the part shadows and the normal shade
out vec3 vToSun;
out vec3 vLocalTint; // what local lights tint (the material; 0 = not lit by them)

// (the lit pixel shaders' snow inputs: none here)
out vec4 vSnowRest;
out vec4 vSnowBody;
out float vNextFrame; // (screen draws only)
void main() {
    vNextFrame = 0.0;
    vSnowRest = vec4(0.0);
    vSnowBody = vec4(0.0);
    vec4 worldPos = vec4((worldArr[gl_InstanceID] * vec4(pos, 1.0)).xyz, 1.0);
    gl_Position   = proj * view * worldPos;
    vColor        = diffuse;        // unlit — direct from material.diffuse
    vSpecColor    = vec4(0.0);
    vUV0          = (texCtrl.x > 0.5) ? (texMat0 * vec4(uv, 0, 1)).xy : uv;
    vUV1          = vUV0;
    vFogTC        = 1.0;            // shadows ignore fog (DX8 D3DRS_FOGENABLE=FALSE)
    vWorldRel     = vec3(0.0);     // shadow casters aren't shadow-mapped receivers
    vNormal       = vec3(0.0, 1.0, 0.0);
    vSunCol       = vec3(0.0);
    vToSun        = vec3(0.0, 1.0, 0.0);
    vLocalTint    = vec3(0.0);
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

    // GPDBG_WETCUT=n: the wet shading built without some of its parts (GP_WET_GLSL's WC bits)
    std::string cutSource;
    if (const char* cut = std::getenv("GPDBG_WETCUT"))
    {
        const std::string src(source);
        const size_t eol = src.find('\n');
        if (src.find("GP_WETCUT") != std::string::npos && eol != std::string::npos)
        {
            cutSource = src.substr(0, eol + 1) + "#define GP_WETCUT " + std::to_string(std::atoi(cut)) + "\n" +
                        src.substr(eol + 1);
            source = cutSource.c_str();
            LOG_INFO(Graphics, "GL33: {} built with GP_WETCUT {}", name, std::atoi(cut));
        }
    }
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

static float s_vsShadow[336] = {}; // 84 vec4 slots — through SlotLightVP (c66-c69), the sway's (c70-c76), the hot spots' (c77-c82), the cloth's (c83)
static float s_psShadow[132] = {}; // 33 vec4 slots — c8-c23 cascadeVP[4], c24 splits, c25 ctl, c26 camFwd, c27 thermal, c28-c30 the cockpit screens, c31 relief/metal (bumpCtl), c32 the far objects' fade

// The draw about to go out is glass (its texture's MetalForTexture class 3, in
// bumpCtl.z): its pixels get stencil 0x40 in the cockpit pass, where the
// rain on the glass is drawn (ApplyScreenRain). Only over the normal stencil
// (ALWAYS, REPLACE 0) so the shadow accumulator's own use is left alone.
bool EngineGL33::BeginGlassMark()
{
    const float metal = s_psShadow[31 * 4 + 2];
    if (!_hasStencilBuffer || metal < 2.5f || metal > 4.5f || !glIsEnabled(GL_STENCIL_TEST))
        return false;
    GLint func = 0, ref = 0, pass = 0;
    glGetIntegerv(GL_STENCIL_FUNC, &func);
    glGetIntegerv(GL_STENCIL_REF, &ref);
    glGetIntegerv(GL_STENCIL_PASS_DEPTH_PASS, &pass);
    if (func != GL_ALWAYS || ref != 0 || pass != GL_REPLACE)
        return false;
    glStencilFunc(GL_ALWAYS, 0x40, 0xFF);
    return true;
}

void EngineGL33::EndGlassMark(bool marked)
{
    if (marked)
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
}

static GLuint s_vsUBO = 0;
static GLuint s_worldUBO = 0;
static GLuint s_psUBO = 0;
static GLuint s_skyUBO = 0; // SkyConstants (binding 3)

// Screen-space reflections (GpSsr): last frame's picture of the opaque scene
// and its depth, on units 16 and 17, and how that frame saw the world.
struct GpSsrState
{
    GLuint colTex = 0, depTex = 0, fbo = 0;
    int w = 0, h = 0;
    void* context = nullptr;
    bool failed = false;
    uint32_t frame = 0;     // the frame it was taken in (0: none yet)
    uint32_t seaFrame = 0;  // the last frame with the sea drawn
    float pv[16] = {};      // that frame's projection x view (camera-relative)
    float z[4] = {};        // its projection's A, B, W2, W3
    double cam[3] = {};     // its camera
};
static GpSsrState s_ssr;
static int s_ssrUnits = -1;

// the reflections need texture units 16 and 17 in the pixel shaders
static bool GpSsrUnitsOk()
{
    if (s_ssrUnits < 0)
    {
        GLint n = 0;
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &n);
        s_ssrUnits = n;
        if (n < 18)
            LOG_WARN(Graphics, "GL33: only {} texture units; no screen-space reflections", n);
    }
    return s_ssrUnits >= 18;
}

// The world's wetness (skyRain): wets up over a minute or two of rain, dries
// over ten minutes after it (faster in sunshine); puddles fill over a few
// minutes of heavy rain and take much longer to dry. Game time, so paused
// games and skipped time behave. GHOSTPOINT_WET=wet,puddles forces them,
// GHOSTPOINT_NO_WET turns it all off.
namespace
{
struct GpRainState
{
    float wet = 0, puddles = 0, rainNow = 0;
    float walls = 0; // (walls and their streaks: dry over half an hour, not ten minutes)
    float lastTime = -1;
    uint32_t coverFrame = 0;
    bool coverOn = false;
    float coverVP[16] = {};
    float coverBias = 0;
} s_gpRain;

void GpUpdateWetness(float rain, float sunNow, float gameTime)
{
    const Poseidon::SeasonState& season = Poseidon::Season();
    // (the season's wet spells keep the puddles; melting snow fills them)
    const float hold = 1.0f - 0.97f * season.persistPuddles;
    // (and the spring thaw's by the calendar: wetter, the puddles growing as it goes; the owner 12-01)
    const float meltWater = std::max(season.melt * std::min(1.0f, season.snow * 2.0f + 0.3f), season.meltWet * 0.85f);
    static const bool off = std::getenv("GHOSTPOINT_NO_WET") != nullptr;
    static float forceWet = -1, forcePuddles = -1;
    static const bool forced = [] {
        const char* e = std::getenv("GHOSTPOINT_WET");
        if (!e)
            return false;
        float w = -1, p = -1;
        if (std::sscanf(e, "%f,%f", &w, &p) < 1)
            return false;
        forceWet = std::clamp(w, 0.0f, 1.0f);
        forcePuddles = p >= 0 ? std::clamp(p, 0.0f, 1.0f) : forceWet;
        return true;
    }();
    GpRainState& g = s_gpRain;
    g.rainNow = off ? 0.0f : std::clamp(rain, 0.0f, 1.0f);
    if (off)
    {
        g.wet = g.puddles = g.walls = 0;
        return;
    }
    if (forced)
    {
        g.wet = forceWet;
        g.puddles = forcePuddles;
        g.walls = forceWet;
        return;
    }
    float dt = g.lastTime < 0 ? -1.0f : gameTime - g.lastTime;
    g.lastTime = gameTime;
    static float startTime = -1;
    if (dt < 0 || dt > 600)
        startTime = gameTime;
    // (a mission starting, or time skipped: as wet as the rain has made it by
    // now, with its puddles already full. The weather only reaches its rain
    // over the first seconds, so for the first two minutes the ground keeps
    // up with whatever rain has arrived, rather than starting to wet from dry)
    if (startTime >= 0 && gameTime - startTime < 120.0f)
    {
        // (a wet spell's puddles, or melting snow's, already standing)
        const float wetNow = std::max(g.rainNow > 0.1f ? std::min(1.0f, g.rainNow * 1.6f) : 0.0f, meltWater);
        const float puddlesNow = std::max(std::clamp((g.rainNow - 0.2f) * 1.4f, 0.0f, 1.0f),
                                          std::max(meltWater * 0.9f, season.persistPuddles * 0.6f));
        if (dt < 0 || dt > 600)
            g.wet = g.puddles = 0;
        g.wet = std::max(g.wet, wetNow);
        g.puddles = std::max(g.puddles, puddlesNow);
        g.walls = std::max(g.walls, g.wet);
        return;
    }
    const float wetTarget = std::min(1.0f, std::max(g.rainNow * 1.6f, meltWater * 1.2f));
    if (g.rainNow > 0.05f && g.wet < wetTarget)
        g.wet = std::min(wetTarget, g.wet + dt * (0.3f + g.rainNow) / 120.0f);
    else if (meltWater > 0.05f && g.wet < wetTarget)
        g.wet = std::min(wetTarget, g.wet + dt * meltWater / 300.0f);
    else if (g.rainNow < 0.05f && g.wet > wetTarget)
        g.wet = std::max(wetTarget, g.wet - dt * (1.0f + 2.0f * sunNow) * std::max(hold, 0.25f) / 600.0f);
    const float puddleTarget = std::max(std::clamp((g.rainNow - 0.25f) * 1.4f, 0.0f, 1.0f), meltWater * 0.9f);
    if (g.puddles < puddleTarget)
        g.puddles = std::min(puddleTarget, g.puddles + dt * std::max(g.rainNow, meltWater * 0.5f) / 300.0f);
    else if (g.rainNow < 0.2f)
        g.puddles = std::max(puddleTarget, g.puddles - dt * (1.0f + sunNow) * hold / 1800.0f);
    if (g.wet >= g.walls)
        g.walls = g.wet;
    else
        g.walls = std::max(g.wet, g.walls - dt * (1.0f + sunNow) / 1800.0f);
}
} // namespace

namespace Poseidon
{
bool GpRainWanted()
{
    return s_gpRain.wet > 0.001f || s_gpRain.puddles > 0.001f || s_gpRain.rainNow > 0.001f ||
           Poseidon::Season().snow > 0.001f || Poseidon::Season().snowing > 0.001f;
}

// while snow lies and no rain falls: the cover map is the snow's shelter, fixed
// (straight down, what stands still only: no snow-free patch going about under
// men and vehicles)
float GpRainNow();
bool SnowCoverFixed()
{
    const Poseidon::SeasonState& season = Poseidon::Season();
    return season.on && season.snow > 0.01f && (season.snowPrecip || GpRainNow() < 0.02f);
}

void GpRainFallDirection(float out3[3])
{
    // (the drops' own fall: EngineGL33_Rain's uFall)
    // (while snow lies, straight down: the shelter it leaves under roofs and
    // trees stays put as the wind turns, set for the mission; the owner 11-30)
    if (SnowCoverFixed())
    {
        out3[0] = 0, out3[1] = -1, out3[2] = 0;
        return;
    }
    const Vector3 wind = GLandscape ? GLandscape->GetWind() : Vector3(0, 0, 0);
    float f[3] = {wind.X() * 0.85f, -8.0f + wind.Y() * 0.5f, wind.Z() * 0.85f};
    const float l = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int i = 0; i < 3; i++)
        out3[i] = f[i] / l;
}

// skyRain2.y: -1 in the blurred view round a scope; 1 with GPDBG_WETLAMP: wet
// surfaces show only the lamps' reflections (white) over how many lamps their
// draw was given (green, 8 = full)
static bool s_gpPlainView = false;
static float GpViewFlag()
{
    static const float dbgLamp = std::getenv("GPDBG_WETLAMP") ? 1.0f : 0.0f;
    return s_gpPlainView ? -1.0f : dbgLamp;
}

void GpSetRainCover(const float* vp16, float bias, bool on)
{
    if (!s_skyUBO)
        return;
    s_gpRain.coverOn = on;
    s_gpRain.coverFrame = GEngine ? GEngine->GetFrameCounter() : 0;
    if (on && vp16)
    {
        std::memcpy(s_gpRain.coverVP, vp16, sizeof(s_gpRain.coverVP));
        s_gpRain.coverBias = bias;
    }
    glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
    if (on && vp16)
        glBufferSubData(GL_UNIFORM_BUFFER, 48 * sizeof(float), 16 * sizeof(float), vp16);
    const float flag = on ? 1.0f : 0.0f;
    glBufferSubData(GL_UNIFORM_BUFFER, 67 * sizeof(float), sizeof(float), &flag);
    if (!on)
    {
        const float zero = 0.0f; // (no cover map: no wet map either)
        glBufferSubData(GL_UNIFORM_BUFFER, 71 * sizeof(float), sizeof(float), &zero);
    }
    const float ctl2[2] = {bias, GpViewFlag()};
    glBufferSubData(GL_UNIFORM_BUFFER, 68 * sizeof(float), sizeof(ctl2), ctl2);
}

// the blurred view round a scope (GpPlainView), or not any more
void GpSetPlainView(bool on)
{
    s_gpPlainView = on;
    if (!s_skyUBO)
        return;
    const float flag = GpViewFlag();
    glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
    glBufferSubData(GL_UNIFORM_BUFFER, 69 * sizeof(float), sizeof(float), &flag);
}

// the wet map (EngineGL33_WetMap.cpp) is there this frame, on unit 7
void GpSetWetMapOn(bool on)
{
    if (!s_skyUBO)
        return;
    const float flag = on ? 1.0f : 0.0f;
    glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
    glBufferSubData(GL_UNIFORM_BUFFER, 71 * sizeof(float), sizeof(float), &flag);
}

float GpRainNow()
{
    return s_gpRain.rainNow;
}

// for the rain's drops (EngineGL33_Rain.cpp): the cover map and how to read it
const float* GpRainCover(float& bias)
{
    bias = s_gpRain.coverBias;
    return s_gpRain.coverOn ? s_gpRain.coverVP : nullptr;
}
} // namespace Poseidon

// the local-light slots as they are up now (SetMaterial's cache checks them)
// the material's slots as they are up now
void GpVsMatSlots(float out[20])
{
    const int slot[5] = {VSConst::SlotAmbient, VSConst::SlotDiffuse, VSConst::SlotEmissive, VSConst::SlotSpecular,
                         VSConst::SlotSpecEn};
    for (int k = 0; k < 5; k++)
        std::memcpy(out + k * 4, s_vsShadow + slot[k] * 4, 16);
}
const float* GpVsLightBlock(int& count)
{
    count = (VSConst::SlotLightVP - VSConst::SlotLightCount) * 4;
    return s_vsShadow + VSConst::SlotLightCount * 4;
}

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

// The sea's normal and foam maps sit on units 5 and 6 (see BindWaterMaps).
static void BindWaterSamplers(GLuint prog)
{
    const GLint nrm = glGetUniformLocation(prog, "waterNrm");
    if (nrm >= 0)
        glUniform1i(nrm, 5);
    const GLint foam = glGetUniformLocation(prog, "waterFoam");
    if (foam >= 0)
        glUniform1i(foam, 6);
    const GLint refr = glGetUniformLocation(prog, "waterRefr");
    if (refr >= 0)
        glUniform1i(refr, 8);
    const GLint refrD = glGetUniformLocation(prog, "waterRefrDepth");
    if (refrD >= 0)
        glUniform1i(refrD, 18);
    const GLint terrH = glGetUniformLocation(prog, "terrHeight");
    if (terrH >= 0)
        glUniform1i(terrH, 9);
    const GLint terrC = glGetUniformLocation(prog, "terrCells");
    if (terrC >= 0)
        glUniform1i(terrC, 10);
    const GLint ocean = glGetUniformLocation(prog, "oceanTex");
    if (ocean >= 0)
        glUniform1i(ocean, 12);
    const GLint cover = glGetUniformLocation(prog, "rainCover");
    if (cover >= 0)
        glUniform1i(cover, 14);
    const GLint coverCmp = glGetUniformLocation(prog, "rainCoverCmp");
    if (coverCmp >= 0)
        glUniform1i(coverCmp, 15);
    const GLint wetMap = glGetUniformLocation(prog, "rainWetMap");
    if (wetMap >= 0)
        glUniform1i(wetMap, 7);
    // (the reflections' picture and depth: past the 16 units GL 3.3 promises,
    // so only where the card has them; otherwise they stay off)
    if (GpSsrUnitsOk())
    {
        const GLint ssrC = glGetUniformLocation(prog, "ssrColor");
        if (ssrC >= 0)
            glUniform1i(ssrC, 16);
        const GLint ssrD = glGetUniformLocation(prog, "ssrDepth");
        if (ssrD >= 0)
            glUniform1i(ssrD, 17);
    }
}

// Grass (EngineGL33_Grass.cpp): its own vertex shader with the lit pixel
// shader everything else uses, so fog, shadow maps, night eye and FLIR treat
// it like the rest of the scene.
unsigned EngineGL33::LinkWithNormalPixelShader(const char* vsSource, const char* name)
{
    GLuint vs = CompileGLShader(GL_VERTEX_SHADER, vsSource, name);
    GLuint fs = CompileGLShader(GL_FRAGMENT_SHADER, s_psNormalGLSL, "psNormal");
    GLuint prog = (vs && fs) ? LinkGLProgram(vs, fs, name) : 0;
    if (vs)
        glDeleteShader(vs);
    if (fs)
        glDeleteShader(fs);
    if (!prog)
        return 0;
    GLuint psBlock = glGetUniformBlockIndex(prog, "PSConstants");
    if (psBlock != GL_INVALID_INDEX)
        glUniformBlockBinding(prog, psBlock, 1);
    GLuint llBlock = glGetUniformBlockIndex(prog, "LocalLights");
    if (llBlock != GL_INVALID_INDEX)
        glUniformBlockBinding(prog, llBlock, 0);
    GLuint skyBlock = glGetUniformBlockIndex(prog, "SkyConstants");
    if (skyBlock != GL_INVALID_INDEX)
        glUniformBlockBinding(prog, skyBlock, 3);
    GLint prev = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prev);
    glUseProgram(prog);
    GLint loc0 = glGetUniformLocation(prog, "tex0");
    if (loc0 >= 0)
        glUniform1i(loc0, 0);
    GLint locShadow = glGetUniformLocation(prog, "shadowMap");
    if (locShadow >= 0)
        glUniform1i(locShadow, 2);
    GLint locHeight = glGetUniformLocation(prog, "heightMap");
    if (locHeight >= 0)
        glUniform1i(locHeight, 4);
    BindWaterSamplers(prog);
    glUseProgram(static_cast<GLuint>(prev));
    return prog;
}

void EngineGL33::SavePSConstants(float out[kPSConstantFloats]) const
{
    static_assert(sizeof(s_psShadow) == kPSConstantFloats * sizeof(float));
    memcpy(out, s_psShadow, sizeof(s_psShadow));
}

void EngineGL33::LoadPSConstants(const float in[kPSConstantFloats])
{
    memcpy(s_psShadow, in, sizeof(s_psShadow));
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

    // the sky's constants (binding 3): all zero = the plain distance fog
    {
        const float zero[112] = {};
        glGenBuffers(1, &s_skyUBO);
        glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(zero), zero, GL_DYNAMIC_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, 3, s_skyUBO);
    }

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
    // GHOSTPOINT_NO_SHADOWS: no sun shadows (a test); GHOSTPOINT_SHADOW_BIAS=k scales their depth bias
    static const bool noShadows = std::getenv("GHOSTPOINT_NO_SHADOWS") != nullptr;
    static const float biasScale = [] {
        const char* e = std::getenv("GHOSTPOINT_SHADOW_BIAS");
        return e ? static_cast<float>(std::atof(e)) : 1.0f;
    }();
    if (!noShadows && _shadowTuning.enabled && _shadowMapActive && _shadowMapTex && _shadowCascades > 0)
    {
        ctl[0] = 1.0f; // enable the per-fragment shadow test
        // Lit-colour multiplier where shadowed, faded toward 1.0 (no shadow) as the
        // sun sets: full darkness in daylight, none at night. _shadowSunFactor is 1
        // by day, 0 at night (Scene drives it from the sun's NightEffect).
        ctl[2] = 1.0f - _shadowSunFactor * (1.0f - _shadowTuning.darkness);
        ctl[3] = (_shadowMapRes > 0) ? (1.0f / static_cast<float>(_shadowMapRes)) : 0.0f; // PCF texel size
        cascadeCtl[0] = static_cast<float>(_shadowCascades);
        cascadeCtl[1] = _shadowTuning.fadeRange;
        cascadeCtl[2] = _shadowTuning.biasBase * biasScale;
        cascadeCtl[3] = static_cast<float>(_shadowOmniCount); // leading omni (distance-selected) tiers
        for (int i = 0; i < _shadowCascades && i < 4; i++)
        {
            splits[i] = _shadowSplits[i];
        }
        camFwd[0] = _shadowCamFwd[0];
        camFwd[1] = _shadowCamFwd[1];
        camFwd[2] = _shadowCamFwd[2];
        // The map was drawn round the camera of the frame it was rendered in
        // (the lit shaders sample last frame's), and positions are relative to
        // this frame's camera: move them back by how far the camera has gone,
        // VP' = VP * T(now - then), or shadows slide as the camera moves.
        const float sx = _frameState.cameraPos[0] - _shadowCamPos[0];
        const float sy = _frameState.cameraPos[1] - _shadowCamPos[1];
        const float sz = _frameState.cameraPos[2] - _shadowCamPos[2];
        for (int c = 0; c < _shadowCascades; c++)
        {
            float m[16];
            memcpy(m, _shadowMapVP + c * 16, sizeof(m));
            for (int r = 0; r < 4; r++)
            {
                m[12 + r] += m[r] * sx + m[4 + r] * sy + m[8 + r] * sz;
            }
            memcpy(s_psShadow + (8 + c * 4) * 4, m, sizeof(m));
        }
        GL33Bind::ActiveUnit(2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, _shadowMapTex);
        GL33Bind::ActiveUnit(0);
    }
    _shadowReceive = ctl[0] > 0.5f;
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
// What air moves the cloth of what is drawn (c83; the campaign's c23).
void EngineGL33::UploadVSCloth(const float cloth[4])
{
    if (memcmp(s_vsShadow + 83 * 4, cloth, 16) == 0)
    {
        return;
    }
    memcpy(s_vsShadow + 83 * 4, cloth, 16);
    if (s_vsUBO)
    {
        glBindBuffer(GL_UNIFORM_BUFFER, s_vsUBO);
        glBufferSubData(GL_UNIFORM_BUFFER, 83 * 16, 16, cloth);
    }
}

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

    Color specCol = sun->Diffuse() * mat.specular;
    float spec[4] = {specCol.R(), specCol.G(), specCol.B(), static_cast<float>(mat.specularPower)};
    float specEn[4] = {mat.specularPower > 0 ? 1.0f : 0.0f, 0, 0, 0};

    // (sent only when they differ from what is up: see UploadVSLights)
    const int slot[5] = {VSConst::SlotAmbient, VSConst::SlotDiffuse, VSConst::SlotEmissive, VSConst::SlotSpecular,
                         VSConst::SlotSpecEn};
    const float* val[5] = {ambient, diffuse, emissive, spec, specEn};
    bool changed = false;
    for (int k = 0; k < 5; k++)
    {
        if (std::memcmp(s_vsShadow + slot[k] * 4, val[k], 16) != 0)
        {
            std::memcpy(s_vsShadow + slot[k] * 4, val[k], 16);
            changed = true;
        }
    }
    if (changed)
        FlushVSConstants();
}

// Upload the active local (point) lights for per-vertex night illumination.
// Diffuse/ambient are pre-scaled by NightEffect so daytime contributes nothing.
// Positions are stored camera-relative to match the VS world transform, which
// subtracts the camera position (PrepareMeshTLImpl camera-relative rendering).
void EngineGL33::UploadVSLights(const LightList& lights, const TLMaterial& mat, float nightEffect)
{
    const float* camPos = _frameState.cameraPos;
    // (built into a copy of the light slots and sent only when it differs from
    // what is up: SetMaterial no longer trusts a cache of what was sent last,
    // which some pass invalidated behind its back, a road piece then drawn
    // for a frame with no lamps at all)
    constexpr int kFirst = VSConst::SlotLightCount * 4, kEnd = VSConst::SlotLightVP * 4;
    float blk[kEnd - kFirst];
    std::memcpy(blk, s_vsShadow + kFirst, sizeof(blk));
    float* const base = blk - kFirst; // (indexed like s_vsShadow)
    int n = 0;
    {
        // Match the legacy ConvertLight: diffuse/ambient are scaled by NightEffect
        // and modulated by the material, so the per-vertex contribution lands in
        // the same space as the sun term (which also folds in mat.diffuse).
        // Muzzle flashes, blasts and fires keep part of their light by day
        // (their DayStrength): an orange flick on the shaded side.
        for (int i = 0; i < lights.Size() && n < VSConst::MaxLocalLights; i++)
        {
            Light* light = lights[i];
            if (!light)
                continue;
            const float strength = std::max(nightEffect, light->DayStrength());
            if (strength <= 0.0f)
                continue;
            Color matDif = mat.diffuse * strength;
            Color matAmb = mat.ambient * strength;
            LightDescription desc;
            light->GetDescription(desc);
            bool isSpot = desc.type == LTSpotLight;
            if (desc.type != LTPoint && !isSpot)
                continue; // point + spot lights; directional (sun) handled separately

            float* p = base + (VSConst::SlotLightPos + n) * 4;
            p[0] = desc.pos.X() - camPos[0];
            p[1] = desc.pos.Y() - camPos[1];
            p[2] = desc.pos.Z() - camPos[2];
            p[3] = desc.startAtten;

            float* dir = base + (VSConst::SlotLightDir + n) * 4;
            Vector3 beam = desc.dir;
            beam.Normalize();
            dir[0] = beam.X();
            dir[1] = beam.Y();
            dir[2] = beam.Z();
            // (w: 0 a point light, 1 a stock spotlight, 2 a street lamp's
            // downward cone, 3 + its own cone's outer cos^2 (the inner in
            // the diffuse's w): the goggles' illuminator; the owner 12-09)
            const bool ownCone = isSpot && desc.coneOuter > 0;
            dir[3] = !isSpot ? 0.0f : ownCone ? 3.0f + Square(std::cos(desc.coneOuter)) : 1.0f;
            if (isSpot)
                p[3] = std::min(p[3], 30.0f); // headlights: legacy 110-200 m at full strength, then fall off
            if (!isSpot && light->Downward())
            {
                // a street lamp: a wide cone straight down (see LocalLighting).
                // Its legacy start radius is 50 m (full strength across a whole
                // field); a real lamp lights the street and house fronts beside it, then falls off.
                dir[0] = 0.0f, dir[1] = -1.0f, dir[2] = 0.0f, dir[3] = 2.0f;
                p[3] = std::min(p[3], 14.0f);
            }

            Color dif = desc.diffuse * matDif;
            float* df = base + (VSConst::SlotLightDiffuse + n) * 4;
            df[0] = dif.R();
            df[1] = dif.G();
            df[2] = dif.B();
            df[3] = ownCone ? Square(std::cos(desc.coneInner)) : 0.0f;

            Color amb = desc.ambient * matAmb;
            float* am = base + (VSConst::SlotLightAmbient + n) * 4;
            am[0] = amb.R();
            am[1] = amb.G();
            am[2] = amb.B();
            am[3] = 0.0f;

            n++;
        }
    }
    base[VSConst::SlotLightCount * 4] = static_cast<float>(n);
    if (std::memcmp(blk, s_vsShadow + kFirst, sizeof(blk)) == 0)
        return;
    std::memcpy(s_vsShadow + kFirst, blk, sizeof(blk));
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

void EngineGL33::SetShadowReceive(bool receive)
{
    const float want = (receive && _shadowReceive) ? 1.0f : 0.0f;
    if (s_psShadow[2 * 4] != want)
    {
        s_psShadow[2 * 4] = want;
        FlushPSConstants();
    }
}

void EngineGL33::BindBump(const BumpEntry& bump)
{
    // the height map on unit 4 (white when the texture's own brightness is used)
    // (y: the height map bound, plus twice the texture's thermal class)
    const float fromMap = (bump.heightMap ? 1.0f : 0.0f) + 2.0f * static_cast<float>(bump.thermal);
    GL33Bind::Tex2D(4, bump.heightMap ? bump.heightMap : _fallbackWhiteTex);
    GL33Bind::ActiveUnit(0);
    if (s_psShadow[31 * 4 + 1] != fromMap)
    {
        s_psShadow[31 * 4 + 1] = fromMap;
        s_psShadow[31 * 4] = -1; // forces the flush below
    }
    if (s_psShadow[31 * 4 + 2] != bump.metal)
    {
        s_psShadow[31 * 4 + 2] = bump.metal;
        s_psShadow[31 * 4] = -1; // forces the flush below
    }
    if (s_psShadow[31 * 4 + 3] != bump.fadeEnd)
    {
        s_psShadow[31 * 4 + 3] = bump.fadeEnd;
        s_psShadow[31 * 4] = -1; // forces the flush below
    }
    SetBumpStrength(bump.strength);
}

void EngineGL33::SetBumpStrength(float strength)
{
    if (s_psShadow[31 * 4] != strength)
    {
        s_psShadow[31 * 4] = strength;
        FlushPSConstants();
    }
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
    // (the test switches change what is compiled: a cache built with one
    // GPDBG_WETCUT must not be reused under another, or under none)
    if (const char* cut = std::getenv("GPDBG_WETCUT"))
    {
        add("GP_WETCUT=");
        add(std::to_string(std::atoi(cut)).c_str());
    }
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
        GLuint llBlock = glGetUniformBlockIndex(prog, "LocalLights");
        if (llBlock != GL_INVALID_INDEX)
            glUniformBlockBinding(prog, llBlock, 0); // the VS constants' local lights, read per pixel
        if (psBlock != GL_INVALID_INDEX)
            glUniformBlockBinding(prog, psBlock, 1);
        GLuint skyBlock = glGetUniformBlockIndex(prog, "SkyConstants");
        if (skyBlock != GL_INVALID_INDEX)
            glUniformBlockBinding(prog, skyBlock, 3);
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
        GLint locHeight = glGetUniformLocation(prog, "heightMap");
        if (locHeight >= 0)
            glUniform1i(locHeight, 4); // relief height map (TextureBump) on unit 4
        BindWaterSamplers(prog);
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

// ---------------------------------------------------------------------------
// Scene grade: a gentle tone curve and a soft glow (bloom) on the finished 3D
// picture, before the HUD. The frame is 8-bit (lighting already clamped), so
// the curve shapes contrast rather than mapping HDR; the glow comes from the
// brightest parts (lamps, flares, fires, flashes, sun-lit cloud) blurred at a
// quarter size and screened on top. Strong at night, faint by day; off through
// night vision and the FLIR (they have their own look).

// how strong the sun shafts are (x sun colour, x how well the sun is placed)
static constexpr float kSunShaftStrength = 1.1f;

static const char* s_psGradeBrightGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D src;
uniform vec2 texel;   // one source texel (UV)
uniform vec2 thr;     // x threshold, y soft knee
out vec4 fragColor;
vec3 brightTap(vec2 uv)
{
    vec3 c = texture(src, uv).rgb;
    float l = max(c.r, max(c.g, c.b));
    float s = clamp(l - thr.x + thr.y, 0.0, 2.0 * thr.y);
    s = s * s / (4.0 * thr.y + 1e-4);
    float w = max(s, l - thr.x) / max(l, 1e-4);
    return c * w;
}
void main()
{
    vec3 sum = brightTap(vUV + vec2(-texel.x, -texel.y)) + brightTap(vUV + vec2(texel.x, -texel.y)) +
               brightTap(vUV + vec2(-texel.x, texel.y)) + brightTap(vUV + vec2(texel.x, texel.y));
    fragColor = vec4(sum * 0.25, 1.0);
}
)";

static const char* s_psGradeBlurGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D src;
uniform vec2 dir;     // one texel along the blur axis (UV), scaled for width
out vec4 fragColor;
void main()
{
    // 9-tap Gaussian folded into 5 bilinear taps
    vec3 sum = texture(src, vUV).rgb * 0.2270270;
    sum += (texture(src, vUV + dir * 1.3846154).rgb + texture(src, vUV - dir * 1.3846154).rgb) * 0.3162162;
    sum += (texture(src, vUV + dir * 3.2307692).rgb + texture(src, vUV - dir * 3.2307692).rgb) * 0.0702703;
    fragColor = vec4(sum, 1.0);
}
)";

static const char* s_psGradeCompositeGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D scene;
uniform sampler2D bloom;
uniform vec4 grade;   // x tone-curve amount, y saturation, z glow strength
out vec4 fragColor;
void main()
{
    vec3 c = texture(scene, vUV).rgb;
    // soft S-curve: a little deeper shadow, highlights eased toward white
    vec3 sCurve = c * c * (3.0 - 2.0 * c);
    c = mix(c, sCurve, grade.x);
    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = clamp(mix(vec3(lum), c, grade.y), 0.0, 1.0);
    // screen the glow on: brightens without clipping to flat white
    vec3 glow = clamp(texture(bloom, vUV).rgb * grade.z, 0.0, 1.0);
    c = 1.0 - (1.0 - c) * (1.0 - glow);
    fragColor = vec4(c, 1.0);
}
)";

static const char* s_psShaftMaskGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D src;
uniform vec4 sun;     // xy sun on screen (uv), z width/height, w brightness threshold
uniform vec3 uDir, uAside, uUp; // the view's rays, as the sky's (per unit of the screen)
uniform vec4 uCloudA; // camera x, z (m), the clouds' drift (noise units)
uniform vec4 uCloudB; // cover, camera height (m), 1 = the clouds block the rays, 0
out vec4 fragColor;
)" GP_CLOUD_GLSL R"(
void main()
{
    // what can shine through: bright sky and cloud, most near the sun
    vec3 c = texture(src, vUV).rgb;
    float l = max(c.r, max(c.g, c.b));
    float m = smoothstep(sun.w, sun.w + 0.35, l);
    vec2 d = (vUV - sun.xy) * vec2(sun.z, 1.0);
    m *= exp(-dot(d, d) * 1.5);
    // the heaped clouds block it (the same clouds the sky draws, at their
    // broad shapes): the light comes through their gaps and thin edges
    if (uCloudB.z > 0.5 && m > 0.0) {
        vec3 dir = normalize(uDir + (vUV.x * 2.0 - 1.0) * uAside + (vUV.y * 2.0 - 1.0) * uUp);
        if (dir.y > 0.004) {
            float base = max(1300.0 - uCloudB.y, 200.0);
            float t = base / (dir.y + 0.045 * exp(-dir.y * 14.0));
            float k = GpCloudHeap((uCloudA.xy + dir.xz * t) * 0.00055 + uCloudA.zw, uCloudB.x, 0);
            m *= 1.0 - 0.92 * smoothstep(0.08, 0.6, k) * smoothstep(0.004, 0.03, dir.y);
        }
    }
    fragColor = vec4(c * m, 1.0);
}
)";

static const char* s_psShaftRaysGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D src;
uniform vec2 sun;     // sun on screen (uv)
uniform vec4 col;     // rgb: sun colour x strength, a: decay per step
out vec4 fragColor;
void main()
{
    // light smeared out from the sun: march toward it, gaps let it through
    const int N = 64;
    vec2 delta = (vUV - sun) * (0.95 / float(N));
    vec2 uv = vUV;
    float decay = 1.0;
    vec3 sum = vec3(0.0);
    for (int i = 0; i < N; i++) {
        uv -= delta;
        sum += texture(src, uv).rgb * decay;
        decay *= col.a;
    }
    fragColor = vec4(sum * (3.0 / float(N)) * col.rgb, 1.0);
}
)";

void EngineGL33::DestroySceneGradeTargets()
{
    for (unsigned int& t : _gradeTex)
    {
        if (t)
        {
            GL33Bind::OnTexDeleted(t);
            glDeleteTextures(1, &t);
        }
        t = 0;
    }
    for (unsigned int& f : _gradeFbo)
    {
        if (f)
            glDeleteFramebuffers(1, &f);
        f = 0;
    }
    _gradeW = _gradeH = 0;
}

void EngineGL33::DestroySceneGrade()
{
    DestroySceneGradeTargets();
    if (_gradeVao)
    {
        GL33Bind::OnVaoDeleted(_gradeVao);
        glDeleteVertexArrays(1, &_gradeVao);
    }
    for (unsigned int& p : _gradeProg)
    {
        if (p)
            glDeleteProgram(p);
        p = 0;
    }
    _gradeVao = 0;
    _gradeUnavailable = false;
}

bool EngineGL33::BuildSceneGradePrograms()
{
    const char* ps[5] = {s_psGradeBrightGLSL, s_psGradeBlurGLSL, s_psGradeCompositeGLSL, s_psShaftMaskGLSL,
                         s_psShaftRaysGLSL};
    const char* names[5] = {"gradeBright", "gradeBlur", "gradeComposite", "shaftMask", "shaftRays"};
    for (int i = 0; i < 5; i++)
    {
        GLuint vs = CompileGLShader(GL_VERTEX_SHADER, s_vsGammaGLSL, "vsGrade");
        GLuint fs = CompileGLShader(GL_FRAGMENT_SHADER, ps[i], names[i]);
        if (vs && fs)
            _gradeProg[i] = LinkGLProgram(vs, fs, names[i]);
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        if (!_gradeProg[i])
            return false;
    }
    glUseProgram(_gradeProg[0]);
    glUniform1i(glGetUniformLocation(_gradeProg[0], "src"), 0);
    _gradeLocTexel = glGetUniformLocation(_gradeProg[0], "texel");
    _gradeLocThr = glGetUniformLocation(_gradeProg[0], "thr");
    glUseProgram(_gradeProg[1]);
    glUniform1i(glGetUniformLocation(_gradeProg[1], "src"), 0);
    _gradeLocDir = glGetUniformLocation(_gradeProg[1], "dir");
    glUseProgram(_gradeProg[2]);
    glUniform1i(glGetUniformLocation(_gradeProg[2], "scene"), 0);
    glUniform1i(glGetUniformLocation(_gradeProg[2], "bloom"), 1);
    _gradeLocGrade = glGetUniformLocation(_gradeProg[2], "grade");
    glUseProgram(_gradeProg[3]);
    glUniform1i(glGetUniformLocation(_gradeProg[3], "src"), 0);
    _gradeLocShaftSun = glGetUniformLocation(_gradeProg[3], "sun");
    glUseProgram(_gradeProg[4]);
    glUniform1i(glGetUniformLocation(_gradeProg[4], "src"), 0);
    _gradeLocRaySun = glGetUniformLocation(_gradeProg[4], "sun");
    _gradeLocRayCol = glGetUniformLocation(_gradeProg[4], "col");
    glGenVertexArrays(1, &_gradeVao);
    return true;
}

bool EngineGL33::EnsureSceneGradeTargets(int w, int h)
{
    if (_gradeW == w && _gradeH == h && _gradeFbo[0])
        return true;
    DestroySceneGradeTargets();
    const int bw = std::max(1, w / 4), bh = std::max(1, h / 4);
    glGenTextures(3, _gradeTex);
    glGenFramebuffers(3, _gradeFbo);
    for (int i = 0; i < 3; i++)
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _gradeTex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, i == 0 ? w : bw, i == 0 ? h : bh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, _gradeFbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, _gradeTex[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            glBindTexture(GL_TEXTURE_2D, 0);
            DestroySceneGradeTargets();
            return false;
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    _gradeW = w;
    _gradeH = h;
    return true;
}

static const char* s_vsSkyGLSL = R"(#version 330 core
uniform vec3 uDir;   // the camera's view direction
uniform vec3 uAside; // its right, per unit of the screen's x
uniform vec3 uUp;    // its up, per unit of the screen's y
out vec3 vRay;
void main()
{
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2.0 - 1.0;
    vRay = uDir + p.x * uAside + p.y * uUp;
    gl_Position = vec4(p, 1.0, 1.0);
}
)";

static const char s_psSkyGLSL[] = R"(#version 330 core
uniform vec3 uHorizon;
#define fogColor vec4(uHorizon, 1.0)
uniform vec4 uCloud; // (unused: the drift is skyCloud's)
in vec3 vRay;
out vec4 fragColor;
)" GP_SKY_GLSL R"(
// Painted rather than photographed, but alive (the owner 12-21): thin high streaks
// combed out by the wind; heaped clouds 1.3 km up, lit from the sun's side
// and flat grey beneath, with a bright rim towards the sun; a closed sky one
// soft ceiling with slow darker bellies and torn scraps under it. The heaps
// stand over fixed places (GpCloudHeap), so their shadows on the ground and
// the rays of light through their gaps line up with them.
void main()
{
    vec3 dir = normalize(vRay);
    vec3 hz = uHorizon;
    vec3 c = GpSkyColor(dir, hz);
    if (dir.y > 0.004) {
        float ov = skySunCol.w, day = skyToSun.w;
        float closed = GpCloudClosed();
        float white = clamp(max(skySeason.z, skySeason.w), 0.0, 1.0);
        float g = dot(hz, vec3(0.3, 0.59, 0.11));
        float mu = max(dot(dir, skyToSun.xyz), 0.0);
        float low = 1.0 - smoothstep(0.0, 0.35, skyToSun.y);
        float fadeH = smoothstep(0.015, 0.16, dir.y);
        // where the ray meets the clouds' base (bent near the horizon so the
        // far clouds don't stretch out to nothing)
        float base = max(kGpCloudBase - skyCam.x, 200.0);
        float t = base / (dir.y + 0.045 * exp(-dir.y * 14.0));
        vec2 p = GpCloudP(skyWorld.xy + dir.xz * t);
        vec3 heaps = c;
        if (closed < 0.999) {
            // high thin streaks, combed out by the wind, drifting slower
            vec2 hp = dir.xz * (8.0 / (dir.y + 0.06)) * 0.16 + skyCloud.xy * 0.25;
            hp = mat2(0.86, -0.5, 0.5, 0.86) * hp;
            float st = GpCFbm(vec2(hp.x * 0.55, hp.y * 2.6) + vec2(GpCFbm(hp * 0.7, 3) * 1.6, 0.0), 5);
            float wisps = smoothstep(0.50, 0.86, st) * (1.0 - closed) * fadeH * 0.42;
            vec3 wc = mix(hz * 1.18, skySunCol.rgb * vec3(0.98, 0.97, 0.96), (0.35 + 0.3 * low) * day);
            heaps = mix(heaps, wc, wisps);
            // heaped clouds: lit from the sun's side, flat and grey beneath
            float cover = GpCloudCover();
            float d = GpCloudHeap(p, cover, 1);
            if (d > 0.001) {
                vec2 sd = normalize(skyToSun.xz + 1e-4) * (0.10 + 0.16 * low);
                float shade = 0.5 * GpCloudHeap(p + sd, cover, 1) + 0.5 * GpCloudHeap(p + sd * 2.4, cover, 0);
                float thick = d * d;
                float lit = clamp(1.0 - 0.85 * shade * (0.35 + 0.65 * thick) - 0.25 * thick, 0.0, 1.0);
                vec3 under = mix(hz, vec3(g) * vec3(0.95, 0.98, 1.05), 0.6) * mix(0.80, 0.70, ov);
                vec3 sunGrey = mix(skySunCol.rgb, vec3(dot(skySunCol.rgb, vec3(0.3, 0.59, 0.11))), 0.45 * low);
                vec3 top = mix(hz * 1.22, sunGrey * vec3(0.99, 0.97, 0.94), (0.62 - 0.15 * low) * day);
                vec3 cl = mix(under, top, lit);
                cl += skySunCol.rgb * pow(mu, 10.0) * (1.0 - d) * d * 1.3 * day; // (the rim towards the sun)
                cl = mix(cl, cl * vec3(1.12, 0.90, 0.74), low * day * lit * (0.2 + 0.8 * mu) * 0.4);
                heaps = mix(heaps, cl, smoothstep(0.02, 0.75, d) * fadeH * 0.95);
            }
        }
        vec3 shut = c;
        if (closed > 0.001) {
            // a closed sky: one soft ceiling with slow, darker bellies, and torn scraps below it
            float bel = GpCFbm(p * 0.55 + vec2(GpCFbm(p * 0.4, 3) * 1.1, 3.0), 4), fine = GpCFbm(p * 1.9 + 7.0, 3);
            vec3 ceil_ = hz * (mix(1.10, 0.74, smoothstep(0.28, 0.74, bel)) + 0.10 * (fine - 0.5));
            float scr = smoothstep(0.52, 0.78, GpCFbm(vec2(p.x * 1.5, p.y * 2.3) + skyCloud.xy * 1.0 + 21.0, 4)) * (1.0 - 0.75 * white);
            ceil_ = mix(ceil_, hz * vec3(0.62, 0.645, 0.68), scr * 0.55);
            shut = mix(c, ceil_, smoothstep(0.004, 0.24, dir.y));
        }
        c = mix(heaps, shut, closed);
        // rays of light slanting down through the gaps (crepuscular rays):
        // the air under the clouds, in and out of their shadows, along the
        // ray; brightest looking towards a low sun, none under a closed sky
        float beamK = skyCloud.w * (1.0 - closed) * day * smoothstep(0.04, 0.12, skyToSun.y);
        if (beamK > 0.0) {
            const int N = 6;
            float far = min(t, 7000.0);
            float jit = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
            float lit = 0.0;
            for (int i = 0; i < N; i++) {
                float s = far * (float(i) + jit) / float(N);
                lit += GpCloudSunAt(dir * s, 0);
            }
            lit /= float(N);
            float phase = 0.15 + 1.4 * pow(mu, 6.0) + 0.6 * low * pow(mu, 2.0);
            // (eased in just above the horizon: no line where the sky starts;
            // round a half-lit baseline, so they read as light, not a dim band)
            c += skySunCol.rgb * phase * (lit - 0.5) * 0.30 * beamK * (1.0 - fadeH * 0.4) * smoothstep(0.004, 0.04, dir.y);
        }
    }
    fragColor = vec4(max(c, vec3(0.0)), 1.0);
}
)";

namespace
{
GLuint s_skyProg = 0, s_skyVao = 0;
GLint s_skyLocDir = -1, s_skyLocAside = -1, s_skyLocUp = -1, s_skyLocHorizon = -1, s_skyLocCloud = -1;
float s_cloudX = 0, s_cloudZ = 0, s_cloudTime = -1;
bool s_skyFailed = false;
void* s_skyContext = nullptr;

// The sea's small-wave normal map and the shore's foam, from the mod's
// water\ folder (water_normal / water_foam, .jpg or .png); without them
// the sea keeps its procedural waves and foam.
GLuint s_waterNrmTex = 0, s_waterFoamTex = 0;
void* s_waterContext = nullptr;
bool s_waterTried = false;

GLuint LoadWaterMap(const char* stem)
{
    for (const char* ext : {".jpg", ".png"})
    {
        const std::string rel = std::string("water\\") + stem + ext;
        std::string path = Poseidon::ResolveModOverride(rel.c_str());
        if (path.empty() && std::filesystem::exists(rel))
            path = rel;
        std::vector<uint8_t> rgba;
        constexpr int kSize = 1024;
        if (path.empty() || !Poseidon::LoadImageFileRGBA(path.c_str(), kSize, rgba))
            continue;
        GLuint tex = 0;
        glGenTextures(1, &tex);
        GL33Bind::Tex2D(5, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        LOG_INFO(Graphics, "GL33: sea map '{}' loaded", path);
        return tex;
    }
    LOG_INFO(Graphics, "GL33: no sea map water\\{} (.jpg/.png) in the mod; procedural instead", stem);
    return 0;
}

// Loads the maps once per GL context and keeps them on units 5 and 6.
// True when both are there.
bool BindWaterMaps(void* context)
{
    if (s_waterContext != context)
    {
        s_waterContext = context;
        s_waterNrmTex = s_waterFoamTex = 0;
        s_waterTried = false;
    }
    if (!s_waterTried)
    {
        s_waterTried = true;
        s_waterNrmTex = LoadWaterMap("water_normal");
        s_waterFoamTex = LoadWaterMap("water_foam");
    }
    if (!s_waterNrmTex || !s_waterFoamTex)
        return false;
    GL33Bind::Tex2D(5, s_waterNrmTex);
    GL33Bind::Tex2D(6, s_waterFoamTex);
    GL33Bind::ActiveUnit(0);
    return true;
}
} // namespace

namespace
{
// The island for the sea and shore shaders, kept on units 9 and 10 (outside
// the bind cache's units):
// - its heights (R32F, one texel per terrain vertex), so the sea's depth is
//   smooth everywhere instead of following each landscape segment's mesh
//   (whose coarser far LODs left straight steps in the shallows' colour);
// - each land cell's texture's average colour (RGBA8), so the shore ground
//   can fade between neighbouring cells' textures instead of changing along
//   the grid's straight lines.
// Rebuilt when the island changes (a cheap sampled checksum each frame).
GLuint s_terrHeightTex = 0, s_terrCellTex = 0;
void* s_terrContext = nullptr;
const void* s_terrLand = nullptr;
uint64_t s_terrSum = 0;
float s_terrParams[4] = {0, 0, 0, 0};

int s_terrUnknown = 0, s_terrRetryFrame = 0;
std::map<const Texture*, std::array<uint8_t, 4>> s_terrAvg; // (known averages, per ground texture)

// A ground texture's average colour as the GPU draws it: the smallest mip
// level of its GL texture, read back once. (The textures' stored averages
// can't be trusted: many have none.) False while it isn't loaded.
bool GroundTextureAverage(Texture* t, std::array<uint8_t, 4>& out)
{
    auto known = s_terrAvg.find(t);
    if (known != s_terrAvg.end())
    {
        out = known->second;
        return true;
    }
    auto* gl = dynamic_cast<TextureGL33*>(t);
    const GLuint handle = gl ? gl->GetHandle() : 0;
    if (!handle)
        return false;
    GL33Bind::ActiveUnit(0);
    glActiveTexture(GL_TEXTURE11);
    glBindTexture(GL_TEXTURE_2D, handle);
    int level = 0, w = 0, h = 0;
    for (int l = 0; l < 16; l++)
    {
        GLint lw = 0, lh = 0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_WIDTH, &lw);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, l, GL_TEXTURE_HEIGHT, &lh);
        if (lw <= 0 || lh <= 0)
            break;
        level = l, w = lw, h = lh;
        if (lw == 1 && lh == 1)
            break;
    }
    bool ok = false;
    if (w > 0 && h > 0 && w * h <= 512 * 512)
    {
        std::vector<uint8_t> px(size_t(w) * h * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glGetTexImage(GL_TEXTURE_2D, level, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        uint64_t sum[3] = {0, 0, 0};
        for (size_t i = 0; i < size_t(w) * h; i++)
            for (int c = 0; c < 3; c++)
                sum[c] += px[i * 4 + c];
        const uint64_t n = uint64_t(w) * h;
        out = {uint8_t(sum[0] / n), uint8_t(sum[1] / n), uint8_t(sum[2] / n), 255};
        ok = true;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    if (ok)
        s_terrAvg.emplace(t, out);
    return ok;
}

// Each land cell's texture's average colour; alpha 0 where not known yet.
// Returns how many cells are still unknown.
int BuildCellColours(const Landscape& land, std::vector<uint8_t>& cells)
{
    const int ln = land.GetLandRange();
    cells.assign(size_t(ln) * ln * 4, 0);
    int unknown = 0;
    std::map<const Texture*, int> missing; // (0 not a GL texture, 1 not loaded)
    for (int z = 0; z < ln; z++)
        for (int x = 0; x < ln; x++)
        {
            Texture* t = land.ClippedTexture(z, x);
            std::array<uint8_t, 4> c{};
            if (!t || !GroundTextureAverage(t, c))
            {
                unknown++;
                if (t)
                    missing[t] = dynamic_cast<TextureGL33*>(t) ? 1 : 0;
                continue;
            }
            memcpy(&cells[(size_t(z) * ln + x) * 4], c.data(), 4);
        }
    int notGL = 0;
    for (const auto& m : missing)
        notGL += m.second == 0;
    LOG_INFO(Graphics, "GL33: island cell colours: {} textures known, {} not loaded yet, {} not GL textures; {} cells unknown",
             s_terrAvg.size(), missing.size() - notGL, notGL, unknown);
    return unknown;
}

uint64_t TerrainChecksum(const Landscape& land)
{
    const int tn = land.GetTerrainRange(), ln = land.GetLandRange();
    uint64_t h = 1469598103934665603ull ^ (uint64_t(tn) << 20) ^ uint64_t(ln);
    auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    for (int i = 0; i < 1024; i++)
    {
        const int x = (i * 37) % std::max(tn, 1), z = (i * 101 + i / 7) % std::max(tn, 1);
        float v = land.ClippedData(z, x);
        uint32_t bits = 0;
        memcpy(&bits, &v, 4);
        mix(bits);
    }
    for (int i = 0; i < 256; i++)
    {
        const int x = (i * 13) % std::max(ln, 1), z = (i * 29 + i / 5) % std::max(ln, 1);
        mix(uint64_t(uint32_t(land.ClippedTextureIndex(z, x))));
    }
    return h;
}

// Builds the maps when needed, binds them, and returns the shaders'
// skyTerr constants (1/terrain grid, terrain size, 1/cell size, cell count;
// all 0 = no maps).
const float* UpdateTerrainMaps(void* context)
{
    if (s_terrContext != context)
    {
        s_terrContext = context;
        s_terrHeightTex = s_terrCellTex = 0;
        s_terrLand = nullptr;
        s_terrAvg.clear();
    }
    static const bool off = std::getenv("GHOSTPOINT_NO_TERRAIN_MAPS") != nullptr;
    if (off || !GLandscape)
    {
        s_terrParams[0] = s_terrParams[1] = s_terrParams[2] = s_terrParams[3] = 0;
        return s_terrParams;
    }
    const Landscape& land = *GLandscape;
    const int tn = land.GetTerrainRange(), ln = land.GetLandRange();
    if (tn <= 0 || ln <= 0 || tn > 8192 || ln > 8192)
    {
        s_terrParams[0] = s_terrParams[1] = s_terrParams[2] = s_terrParams[3] = 0;
        return s_terrParams;
    }
    const uint64_t sum = TerrainChecksum(land);
    if (s_terrLand != &land || s_terrSum != sum || !s_terrHeightTex)
    {
        s_terrLand = &land;
        s_terrSum = sum;
        std::vector<float> heights(size_t(tn) * tn);
        for (int z = 0; z < tn; z++)
            for (int x = 0; x < tn; x++)
                heights[size_t(z) * tn + x] = land.ClippedData(z, x);
        std::vector<uint8_t> cells;
        s_terrUnknown = BuildCellColours(land, cells);
        s_terrRetryFrame = 0;
        GL33Bind::ActiveUnit(0);
        if (!s_terrHeightTex)
            glGenTextures(1, &s_terrHeightTex);
        if (!s_terrCellTex)
            glGenTextures(1, &s_terrCellTex);
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, s_terrHeightTex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, tn, tn, 0, GL_RED, GL_FLOAT, heights.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glActiveTexture(GL_TEXTURE10);
        glBindTexture(GL_TEXTURE_2D, s_terrCellTex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ln, ln, 0, GL_RGBA, GL_UNSIGNED_BYTE, cells.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glActiveTexture(GL_TEXTURE0);
        LOG_INFO(Graphics, "GL33: island maps for the sea and shore: {}x{} heights, {}x{} cells ({} ground textures not loaded yet)",
                 tn, tn, ln, ln, s_terrUnknown);
    }
    else if (s_terrUnknown > 0 && ++s_terrRetryFrame % 180 == 0 && s_terrRetryFrame <= 180 * 40)
    {
        // (ground textures load as they come into view: fill their colours in)
        std::vector<uint8_t> cells;
        const int unknown = BuildCellColours(land, cells);
        if (unknown < s_terrUnknown)
        {
            LOG_INFO(Graphics, "GL33: island cell colours: {} of {} cells still unknown", unknown, ln * ln);
            s_terrUnknown = unknown;
            glActiveTexture(GL_TEXTURE10);
            glBindTexture(GL_TEXTURE_2D, s_terrCellTex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ln, ln, GL_RGBA, GL_UNSIGNED_BYTE, cells.data());
            glActiveTexture(GL_TEXTURE0);
        }
    }
    // (kept bound on 9 and 10 every frame: nothing else uses those units)
    glActiveTexture(GL_TEXTURE9);
    glBindTexture(GL_TEXTURE_2D, s_terrHeightTex);
    glActiveTexture(GL_TEXTURE10);
    glBindTexture(GL_TEXTURE_2D, s_terrCellTex);
    glActiveTexture(GL_TEXTURE0);
    s_terrParams[0] = 1.0f / land.GetTerrainGrid();
    s_terrParams[1] = static_cast<float>(tn);
    s_terrParams[2] = 1.0f / land.GetLandGrid();
    s_terrParams[3] = static_cast<float>(ln);
    return s_terrParams;
}

GLuint s_refrTex = 0, s_refrFbo = 0;
int s_refrW = 0, s_refrH = 0;
void* s_refrContext = nullptr;
bool s_refrFailed = false;
// and its depth (unit 18), so the sea knows how much water lies in front of
// what is under it: a wading soldier's legs or a boat's hull show through the
// water even where the sea is deep. GHOSTPOINT_NO_SEA_DEPTH: by the map only.
GLuint s_refrDepTex = 0, s_refrDepFbo = 0;
int s_refrDepW = 0, s_refrDepH = 0;
bool s_refrDepFailed = false;
} // namespace

namespace Poseidon
{
// the island's heights (unit 9) and the shaders' skyTerr constants, for the wet map
GLuint GpTerrainHeights(const float*& params)
{
    params = s_terrParams;
    return s_terrParams[1] > 0.5f ? s_terrHeightTex : 0;
}
} // namespace Poseidon

// The depth under the sea, next to its picture (unit 18). False when it can't
// be copied (too few texture units, or the window's depth is in another
// format), and the sea then goes by the map's depth alone.
bool EngineGL33::CopyWaterRefractionDepth(const int* vp, int drawFbo)
{
    static const bool off = std::getenv("GHOSTPOINT_NO_SEA_DEPTH") != nullptr;
    static int units = -1;
    if (units < 0)
    {
        GLint n = 0;
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &n);
        units = n;
    }
    if (off || units < 19 || s_refrDepFailed)
        return false;
    // (the small view round a scope takes a corner of the full one's)
    const bool corner = _smallView && vp[2] <= s_refrDepW && vp[3] <= s_refrDepH;
    if (!s_refrDepTex || (!corner && (s_refrDepW != vp[2] || s_refrDepH != vp[3])))
    {
        if (!s_refrDepTex)
            glGenTextures(1, &s_refrDepTex);
        if (!s_refrDepFbo)
            glGenFramebuffers(1, &s_refrDepFbo);
        s_refrDepW = vp[2];
        s_refrDepH = vp[3];
        glActiveTexture(GL_TEXTURE18);
        glBindTexture(GL_TEXTURE_2D, s_refrDepTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, s_refrDepW, s_refrDepH, 0, GL_DEPTH_STENCIL,
                     GL_UNSIGNED_INT_24_8, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        glActiveTexture(GL_TEXTURE0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_refrDepFbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s_refrDepTex, 0);
        glDrawBuffer(GL_NONE);
        const bool ok = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
        if (!ok)
        {
            LOG_ERROR(Graphics, "GL33: sea depth target incomplete; sea by map depth only");
            s_refrDepFailed = true;
            return false;
        }
    }
    // (a blit also resolves a multisampled depth; the scissor would clip it)
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    while (glGetError() != GL_NO_ERROR)
    {
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_refrDepFbo);
    glBlitFramebuffer(vp[0], vp[1], vp[0] + vp[2], vp[1] + vp[3], 0, 0, vp[2], vp[3],
                      GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    const bool blitOk = glGetError() == GL_NO_ERROR;
    if (scissor)
        glEnable(GL_SCISSOR_TEST);
    if (!blitOk)
    {
        LOG_ERROR(Graphics, "GL33: could not copy the depth under the sea; sea by map depth only");
        s_refrDepFailed = true;
        return false;
    }
    // on unit 18 (outside the bind cache's units; the active unit is put back)
    glActiveTexture(GL_TEXTURE18);
    glBindTexture(GL_TEXTURE_2D, s_refrDepTex);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

// Before the first sea draw of a frame: copy what is drawn so far (the sea
// floor, the beach, the sky) into a texture on unit 8, for the sea's
// refraction. A framebuffer blit, so it also resolves a multisampled target.
void EngineGL33::CopyWaterRefraction()
{
    _waterRefrPending = false;
    s_ssr.seaFrame = GetFrameCounter(); // (the sea is on screen: worth its reflections)
    if (!s_skyUBO)
        return;
    if (s_refrContext != _glContext)
    {
        s_refrContext = _glContext;
        s_refrTex = s_refrFbo = 0;
        s_refrW = s_refrH = 0;
        s_refrFailed = false;
        s_refrDepTex = s_refrDepFbo = 0;
        s_refrDepW = s_refrDepH = 0;
        s_refrDepFailed = false;
    }
    if (s_refrFailed)
        return;
    GLint vp[4] = {};
    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0)
        return;
    GLint drawFbo = 0, readFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);

    GL33Bind::ActiveUnit(0);
    const bool corner = _smallView && vp[2] <= s_refrW && vp[3] <= s_refrH;
    if (!s_refrTex || (!corner && (s_refrW != vp[2] || s_refrH != vp[3])))
    {
        if (!s_refrTex)
            glGenTextures(1, &s_refrTex);
        if (!s_refrFbo)
            glGenFramebuffers(1, &s_refrFbo);
        s_refrW = vp[2];
        s_refrH = vp[3];
        glActiveTexture(GL_TEXTURE8);
        glBindTexture(GL_TEXTURE_2D, s_refrTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s_refrW, s_refrH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glActiveTexture(GL_TEXTURE0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_refrFbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_refrTex, 0);
        if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            LOG_ERROR(Graphics, "GL33: sea refraction target incomplete; no refraction");
            s_refrFailed = true;
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
            return;
        }
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_refrFbo);
    glBlitFramebuffer(vp[0], vp[1], vp[0] + vp[2], vp[1] + vp[3], 0, 0, vp[2], vp[3], GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    const bool depthOk = CopyWaterRefractionDepth(vp, drawFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));

    // on unit 8 (outside the bind cache's units; the active unit is put back)
    glActiveTexture(GL_TEXTURE8);
    glBindTexture(GL_TEXTURE_2D, s_refrTex);
    glActiveTexture(GL_TEXTURE0);

    // skyRefr: 1, then the projection's A, B and W2 (depth back to view
    // distance; W2 0 when there is no depth copy)
    const float* P = reinterpret_cast<const float*>(&_frameState.projection);
    const bool perspective = depthOk && P[11] != 0.0f && P[15] == 0.0f;
    const float screen[8] = {1.0f / static_cast<float>(s_refrW),
                             1.0f / static_cast<float>(s_refrH),
                             static_cast<float>(vp[0]),
                             static_cast<float>(vp[1]),
                             1.0f,
                             perspective ? P[10] : 0.0f,
                             perspective ? P[14] : 0.0f,
                             perspective ? P[11] : 0.0f};
    glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
    glBufferSubData(GL_UNIFORM_BUFFER, 16 * sizeof(float), sizeof(screen), screen);
}

void EngineGL33::BeginWaterDraws()
{
    // (all the ground is drawn by now: the first sea draw copies it)
    _waterRefrPending = _waterRefrAllowed;
    // (and the near sea's grid goes in with the first of them: not with the
    // sea floor's ground draws before, which share the sea's texture)
    _seaGridPending = _seaGridArmed;
    _seaGridArmed = false;
}

// The open sea's waves: an ocean simulated from a wind-sea spectrum
// (Tessendorf's method), on the CPU, every frame. Three tiles of different
// sizes (211, 47 and 9.3 m, each holding its own band of wave lengths, turned
// against each other so their repeats never line up), each 64x64: the
// surface's slope, whitecaps where the crests are steep enough to break
// (where the choppy surface folds) and the height, into a texture array on
// unit 12. The sea state follows the wind (and the weather): its strength
// sets the waves' size and length, its direction the way they run. Waves
// move at their real speeds (deep water). GHOSTPOINT_NO_OCEAN: the old waves.
namespace
{
constexpr int kOceanN = 64;
constexpr int kOceanCascades = 3;
constexpr float kOceanL[kOceanCascades] = {211.0f, 47.0f, 9.3f};
// each tile's band of wave numbers (rad/m): no wave is in two tiles
constexpr float kOceanBand[kOceanCascades + 1] = {0.0f, 0.6f, 3.5f, 1e9f};

using Cpx = std::complex<float>;

void Fft64(Cpx* a, int stride)
{
    // in place, inverse (e^{+i}), unnormalised; radix 2 (plain float maths:
    // std::complex multiplies call a slow NaN-checking routine)
    static float tw[kOceanN][2];
    static int rev[kOceanN];
    static const bool init = [] {
        for (int i = 0; i < kOceanN; i++)
        {
            tw[i][0] = std::cos(6.2831853f * i / kOceanN), tw[i][1] = std::sin(6.2831853f * i / kOceanN);
            int r = 0;
            for (int b = 1, v = i; b < kOceanN; b <<= 1, v >>= 1)
                r = (r << 1) | (v & 1);
            rev[i] = r;
        }
        return true;
    }();
    (void)init;
    float re[kOceanN], im[kOceanN];
    for (int i = 0; i < kOceanN; i++)
    {
        const Cpx& z = a[rev[i] * stride];
        re[i] = z.real(), im[i] = z.imag();
    }
    for (int len = 2, step = kOceanN / 2; len <= kOceanN; len <<= 1, step >>= 1)
    {
        const int half = len / 2;
        for (int i = 0; i < kOceanN; i += len)
            for (int j = 0; j < half; j++)
            {
                const float wr = tw[j * step][0], wi = tw[j * step][1];
                const int p = i + j, q = p + half;
                const float tr = re[q] * wr - im[q] * wi, ti = re[q] * wi + im[q] * wr;
                re[q] = re[p] - tr, im[q] = im[p] - ti;
                re[p] += tr, im[p] += ti;
            }
    }
    for (int i = 0; i < kOceanN; i++)
        a[i * stride] = Cpx(re[i], im[i]);
}

void Fft2D(Cpx* a)
{
    for (int r = 0; r < kOceanN; r++)
        Fft64(a + r * kOceanN, 1);
    for (int c = 0; c < kOceanN; c++)
        Fft64(a + c, kOceanN);
}

struct OceanState
{
    void* context = nullptr;
    GLuint tex = 0;
    bool failed = false;
    // per tile: the fixed random pairs, the spectrum's amplitudes for the
    // present wind (h0(k) and conj(h0(-k)))
    std::vector<Cpx> gauss[kOceanCascades];
    std::vector<Cpx> h0[kOceanCascades], h0mc[kOceanCascades];
    float builtWind = -1.0f, builtDirX = 0.0f, builtDirZ = 0.0f;
    float hs = 0.5f; // significant wave height (m)
    std::vector<uint16_t> texels;
    std::future<void> job; // the next frame's sea, being worked out
    float ubo[8] = {};
};
OceanState s_ocean;

// wave number of FFT index n (natural FFT order: 0..N/2-1, then the negative ones)
inline float OceanK(int n, float L)
{
    return 6.2831853f * static_cast<float>(n < kOceanN / 2 ? n : n - kOceanN) / L;
}

void OceanBuildSpectrum(float wind, float dirX, float dirZ)
{
    const float g = 9.81f;
    const float Lw = wind * wind / g; // the largest waves this wind raises
    double slopeVar = 0.0, heightVar = 0.0;
    for (int c = 0; c < kOceanCascades; c++)
    {
        const float L = kOceanL[c];
        const float dk = 6.2831853f / L;
        auto& gs = s_ocean.gauss[c];
        if (gs.empty())
        {
            // fixed per run: the same sea, only its state changes with the wind
            uint32_t seed = 0x9E3779B9u * static_cast<uint32_t>(c + 1);
            auto rnd = [&seed] {
                seed = seed * 1664525u + 1013904223u;
                return (static_cast<float>(seed >> 8) + 0.5f) / 16777216.0f;
            };
            gs.resize(kOceanN * kOceanN);
            for (Cpx& z : gs)
            {
                const float r = std::sqrt(-2.0f * std::log(rnd())), a = 6.2831853f * rnd();
                z = Cpx(r * std::cos(a), r * std::sin(a)) * 0.70710678f;
            }
        }
        auto amp = [&](float kx, float kz) {
            const float k = std::sqrt(kx * kx + kz * kz);
            if (k < 1e-6f || k < kOceanBand[c] || k >= kOceanBand[c + 1])
                return 0.0f;
            // Phillips spectrum: k^-4 with the long cut-off this wind sets,
            // small ripples left to the normal map; most of it downwind, a
            // little across and against it (so crests stay short and broken)
            const float c2 = (kx * dirX + kz * dirZ) / k;
            const float spread = 0.75f * std::pow(std::max(c2, 0.0f), 4.0f) + 0.2f * c2 * c2 + 0.05f;
            const float P = std::exp(-1.0f / (k * k * Lw * Lw)) / (k * k * k * k) * spread *
                            std::exp(-k * k * 0.0004f);
            return std::sqrt(P * 0.5f) * dk; // (relative; scaled to the wind below)
        };
        auto& h = s_ocean.h0[c];
        auto& hm = s_ocean.h0mc[c];
        h.resize(kOceanN * kOceanN);
        hm.resize(kOceanN * kOceanN);
        for (int z = 0; z < kOceanN; z++)
            for (int x = 0; x < kOceanN; x++)
            {
                const float kx = OceanK(x, L), kz = OceanK(z, L);
                const int i = z * kOceanN + x;
                const int mx = (kOceanN - x) % kOceanN, mz = (kOceanN - z) % kOceanN;
                h[i] = gs[i] * amp(kx, kz);
                hm[i] = std::conj(gs[mz * kOceanN + mx] * amp(-kx, -kz));
                const double a2 = std::norm(h[i]) + std::norm(hm[i]);
                slopeVar += a2 * (kx * kx + kz * kz);
                heightVar += a2;
            }
    }
    // scaled so the slopes match the sea's measured roughness for this wind
    // (Cox and Munk: mean square slope 0.003 + 0.00512 x wind, of which the
    // smallest ripples, in the normal map, take a third)
    const double target = (0.003 + 0.00512 * wind) * 0.67;
    const float scale = slopeVar > 0 ? static_cast<float>(std::sqrt(target / slopeVar)) : 0.0f;
    for (int c = 0; c < kOceanCascades; c++)
    {
        for (Cpx& z : s_ocean.h0[c])
            z *= scale;
        for (Cpx& z : s_ocean.h0mc[c])
            z *= scale;
    }
    s_ocean.hs = 4.0f * static_cast<float>(std::sqrt(heightVar)) * scale;
    s_ocean.builtWind = wind, s_ocean.builtDirX = dirX, s_ocean.builtDirZ = dirZ;
}

uint16_t ToHalf(float f)
{
    uint32_t x;
    std::memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000u;
    int e = static_cast<int>((x >> 23) & 0xff) - 127 + 15;
    uint32_t m = x & 0x7fffffu;
    if (e <= 0)
        return static_cast<uint16_t>(sign);
    if (e >= 31)
        return static_cast<uint16_t>(sign | 0x7bffu);
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(e) << 10) | (m >> 13));
}

// The sea at time t into s_ocean.texels (on a worker thread, see UpdateOcean)
void OceanSimulate(float wind, float dirX, float dirZ, float t)
{
    if (std::fabs(wind - s_ocean.builtWind) > 0.02f * wind || dirX * s_ocean.builtDirX + dirZ * s_ocean.builtDirZ < 0.999f)
        OceanBuildSpectrum(wind, dirX, dirZ);

    // the sea at time t: three fields per tile (slopes, choppy derivatives, height)
    static std::vector<Cpx> fs, fd, fh;
    fs.resize(kOceanN * kOceanN), fd.resize(kOceanN * kOceanN), fh.resize(kOceanN * kOceanN);
    auto& tx = s_ocean.texels;
    tx.resize(static_cast<size_t>(kOceanN) * kOceanN * 4 * kOceanCascades);
    const float chop = 1.0f;
    for (int c = 0; c < kOceanCascades; c++)
    {
        const float L = kOceanL[c];
        const auto& h0 = s_ocean.h0[c];
        const auto& hm = s_ocean.h0mc[c];
        for (int z = 0; z < kOceanN; z++)
            for (int x = 0; x < kOceanN; x++)
            {
                const int i = z * kOceanN + x;
                const float kx = OceanK(x, L), kz = OceanK(z, L);
                const float k = std::sqrt(kx * kx + kz * kz);
                if (h0[i] == Cpx(0.0f, 0.0f) && hm[i] == Cpx(0.0f, 0.0f))
                {
                    fs[i] = fd[i] = fh[i] = Cpx(0.0f, 0.0f); // (outside this tile's band)
                    continue;
                }
                const float w = std::sqrt(9.81f * k) * t;
                // (e^{-iwt} on h0: its waves run along k, i.e. downwind)
                const float cw = std::cos(w), sw = std::sin(w);
                const float hr = h0[i].real() * cw + h0[i].imag() * sw + hm[i].real() * cw - hm[i].imag() * sw;
                const float hi = h0[i].imag() * cw - h0[i].real() * sw + hm[i].imag() * cw + hm[i].real() * sw;
                const float ik = k > 1e-6f ? 1.0f / k : 0.0f;
                // slope x + i slope z = i kx h - kz h
                fs[i] = Cpx(-kx * hi - kz * hr, kx * hr - kz * hi);
                // Dxx + i Dzz
                const float a = kx * kx * ik, b = kz * kz * ik;
                fd[i] = Cpx(a * hr - b * hi, a * hi + b * hr);
                // Dxz + i height
                const float d = kx * kz * ik;
                fh[i] = Cpx(d * hr - hi, d * hi + hr);
            }
        Fft2D(fs.data());
        Fft2D(fd.data());
        Fft2D(fh.data());
        uint16_t* out = tx.data() + static_cast<size_t>(c) * kOceanN * kOceanN * 4;
        // where the choppy surface folds over most (its Jacobian lowest) the
        // crests break: as much of the sea as is seen white at this wind
        // (Monahan: 3.84e-6 x wind^3.41, doubled to read from a distance)
        static float J[kOceanN * kOceanN];
        double sum = 0.0, sum2 = 0.0;
        for (int i = 0; i < kOceanN * kOceanN; i++)
        {
            const float dxx = fd[i].real(), dzz = fd[i].imag(), dxz = fh[i].real();
            J[i] = (1.0f - chop * dxx) * (1.0f - chop * dzz) - chop * chop * dxz * dxz;
            sum += J[i], sum2 += J[i] * J[i];
        }
        const float mean = static_cast<float>(sum / (kOceanN * kOceanN));
        const float sigma = std::sqrt(std::max(static_cast<float>(sum2 / (kOceanN * kOceanN)) - mean * mean, 1e-8f));
        const float cover = std::clamp(2.0f * 3.84e-6f * std::pow(wind, 3.41f), 1e-5f, 0.1f);
        const float tq = std::sqrt(-2.0f * std::log(cover)); // (normal quantile, Abramowitz and Stegun)
        const float zq = tq - (2.515517f + 0.802853f * tq + 0.010328f * tq * tq) /
                                  (1.0f + 1.432788f * tq + 0.189269f * tq * tq + 0.001308f * tq * tq * tq);
        const float jt = mean - zq * sigma, jw = 0.6f * sigma;
        for (int i = 0; i < kOceanN * kOceanN; i++)
        {
            const float foam = std::clamp((jt + jw - J[i]) / (2.0f * jw), 0.0f, 1.0f);
            out[i * 4 + 0] = ToHalf(fs[i].real());
            out[i * 4 + 1] = ToHalf(fs[i].imag());
            out[i * 4 + 2] = ToHalf(foam);
            out[i * 4 + 3] = ToHalf(fh[i].imag());
        }
    }

}

// Advances the sea to time t and uploads it; returns the shaders' skyOcean
// constants (on, whitecaps, significant height, 0; 1/tile sizes, 0), all 0 = off.
const float* UpdateOcean(void* context, float windX, float windZ, float overcast, float t)
{
    static const bool envOff = std::getenv("GHOSTPOINT_NO_OCEAN") != nullptr;
    static float windOverride = -1.0f;
    static const bool windRead = [] {
        if (const char* e = std::getenv("GHOSTPOINT_SEA_WIND"))
            windOverride = static_cast<float>(std::atof(e));
        return true;
    }();
    (void)windRead;
    static const float zero[8] = {};
    if (s_ocean.context != context)
    {
        if (s_ocean.job.valid())
            s_ocean.job.wait();
        s_ocean.context = context;
        s_ocean.tex = 0;
        s_ocean.failed = false;
    }
    if (envOff || s_ocean.failed)
        return zero;
    // (worked out on another thread during the frame before, for this frame's
    // time; the first frame waits for it)
    static float lastT = -1.0f;
    auto& job = s_ocean.job;
    // (a scope's or a screen's picture of the same moment, or the game paused:
    // the same sea; working it out again made that picture wait for it)
    if (s_ocean.tex && t == lastT)
    {
        glActiveTexture(GL_TEXTURE12);
        glBindTexture(GL_TEXTURE_2D_ARRAY, s_ocean.tex);
        glActiveTexture(GL_TEXTURE0);
        return s_ocean.ubo;
    }

    // the wind at the sea: the game's (m/s), but at least a fresh breeze's
    // worth of waves (the open sea is seldom glassy; the clear-weather wind is 2), rougher under heavy cloud
    float speed = std::sqrt(windX * windX + windZ * windZ);
    float dirX = speed > 0.05f ? windX / speed : 0.8f, dirZ = speed > 0.05f ? windZ / speed : 0.6f;
    float wind = std::clamp(std::max(speed, 5.5f) + 4.0f * overcast * overcast, 5.5f, 14.0f);
    if (windOverride >= 0.0f)
        wind = std::clamp(windOverride, 0.5f, 25.0f);
    if (!job.valid())
        job = std::async(std::launch::async, OceanSimulate, wind, dirX, dirZ, t);
    job.wait();
    job.get();
    const float simWind = wind;
    const auto& tx = s_ocean.texels;
    GL33Bind::ActiveUnit(0);
    glActiveTexture(GL_TEXTURE12);
    if (!s_ocean.tex)
    {
        glGenTextures(1, &s_ocean.tex);
        glBindTexture(GL_TEXTURE_2D_ARRAY, s_ocean.tex);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA16F, kOceanN, kOceanN, kOceanCascades, 0, GL_RGBA, GL_HALF_FLOAT,
                     tx.data());
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
        // (seen at a slant out to the horizon: anisotropic, or it blurs into bands)
        float maxAniso = 1.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
        glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(maxAniso, 16.0f));
        if (glGetError() != GL_NO_ERROR)
        {
            LOG_ERROR(Graphics, "GL33: ocean wave texture failed; the old waves");
            s_ocean.failed = true;
            glActiveTexture(GL_TEXTURE0);
            return zero;
        }
        LOG_INFO(Graphics, "GL33: ocean waves on (wind {:.1f} m/s, significant height {:.2f} m)", simWind, s_ocean.hs);
    }
    else
    {
        glBindTexture(GL_TEXTURE_2D_ARRAY, s_ocean.tex);
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, kOceanN, kOceanN, kOceanCascades, GL_RGBA, GL_HALF_FLOAT,
                        tx.data());
    }
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    glActiveTexture(GL_TEXTURE0);
    // and the next frame's, meanwhile
    const float dt = lastT < 0.0f ? 1.0f / 60.0f : std::clamp(t - lastT, 0.0f, 0.1f);
    lastT = t;
    job = std::async(std::launch::async, OceanSimulate, wind, dirX, dirZ, t + dt);

    float* u = s_ocean.ubo;
    u[0] = 1.0f;
    u[1] = std::clamp((wind - 3.0f) / 3.0f, 0.0f, 1.0f); // whitecaps from a gentle breeze (Beaufort 3) up
    u[2] = std::max(s_ocean.hs, 0.05f);
    u[3] = dirX; // the wind's direction, for the whitecaps' streaks
    for (int c = 0; c < kOceanCascades; c++)
        u[4 + c] = 1.0f / kOceanL[c];
    u[7] = dirZ;
    return u;
}
} // namespace

float SeaGridRadius();

// The near sea: a round grid about the camera (fine near it, coarser out to
// its edge), drawn with the sea's own shader and state just after the first
// stock sea draw of each scene (EmitDraw), and raised and lowered there by
// the simulated waves (the vertex shader's seaGrid branch). Inside it the
// stock sea's surface is left out. GHOSTPOINT_SEA_GRID=metres sets its
// radius, 0 turns it off.
namespace
{
constexpr int kGridRings = 160, kGridSpokes = 256;
GLuint s_gridVao = 0, s_gridVbo = 0, s_gridIbo = 0;
GLsizei s_gridIndices = 0;
void* s_gridContext = nullptr;
float s_gridBuiltR = 0.0f;
} // namespace

float SeaGridRadius()
{
    static const float r = [] {
        if (const char* e = std::getenv("GHOSTPOINT_SEA_GRID"))
            return std::clamp(static_cast<float>(std::atof(e)), 0.0f, 2000.0f);
        return 600.0f;
    }();
    return r;
}

void EngineGL33::DrawSeaGrid()
{
    _seaGridPending = false;
    const float R = SeaGridRadius();
    if (s_gridContext != _glContext)
    {
        s_gridContext = _glContext;
        s_gridVao = s_gridVbo = s_gridIbo = 0;
        s_gridBuiltR = 0.0f;
    }
    if (!s_gridVao || s_gridBuiltR != R)
    {
        // pos (xz round the camera), normal, uv: the stock meshes' layout
        std::vector<float> v;
        v.reserve(static_cast<size_t>(kGridRings + 1) * kGridSpokes * 8);
        for (int j = 0; j <= kGridRings; j++)
        {
            const float f = static_cast<float>(j) / kGridRings;
            const float r = R * std::pow(f, 1.7f); // (0.07 m apart at the middle, ~6 m at the edge)
            for (int a = 0; a < kGridSpokes; a++)
            {
                const float ang = 6.2831853f * static_cast<float>(a) / kGridSpokes;
                const float x = r * std::cos(ang), z = r * std::sin(ang);
                const float vert[8] = {x, 0.0f, z, 0.0f, 1.0f, 0.0f, x / 20.0f, z / 20.0f};
                v.insert(v.end(), vert, vert + 8);
            }
        }
        std::vector<uint16_t> idx;
        idx.reserve(static_cast<size_t>(kGridRings) * kGridSpokes * 6);
        for (int j = 0; j < kGridRings; j++)
            for (int a = 0; a < kGridSpokes; a++)
            {
                const int b = (a + 1) % kGridSpokes;
                const uint16_t i00 = static_cast<uint16_t>(j * kGridSpokes + a), i01 = static_cast<uint16_t>(j * kGridSpokes + b);
                const uint16_t i10 = static_cast<uint16_t>((j + 1) * kGridSpokes + a), i11 = static_cast<uint16_t>((j + 1) * kGridSpokes + b);
                // (wound as the stock meshes are, clockwise seen from above)
                const uint16_t tri[6] = {i00, i01, i10, i01, i11, i10};
                idx.insert(idx.end(), tri, tri + 6);
            }
        if (!s_gridVao)
        {
            glGenVertexArrays(1, &s_gridVao);
            glGenBuffers(1, &s_gridVbo);
            glGenBuffers(1, &s_gridIbo);
        }
        GL33Bind::Vao(s_gridVao);
        glBindBuffer(GL_ARRAY_BUFFER, s_gridVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(float)), v.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s_gridIbo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * sizeof(uint16_t)), idx.data(),
                     GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<void*>(12));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<void*>(24));
        s_gridIndices = static_cast<GLsizei>(idx.size());
        s_gridBuiltR = R;
        LOG_INFO(Graphics, "GL33: near sea grid {} m ({} triangles)", R, s_gridIndices / 3);
    }
    // the sea's state stays as its draw left it; only the grid's own world
    // (none: it is laid out round the camera already) and its flag
    static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const int prevInst = _instCount;
    _instCount = 1;
    float on[4] = {1.0f, R, 0.0f, 0.0f};
    memcpy(s_vsShadow + 23 * 4, on, 16);
    UploadVSWorldMatrix(identity);
    FlushVSConstants(); // (the world upload alone does not send the flag)
    GL33Bind::Vao(s_gridVao);
    const bool cull = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_CULL_FACE); // (seen from above only, whichever way it winds)
    glDrawElements(GL_TRIANGLES, s_gridIndices, GL_UNSIGNED_SHORT, nullptr);
    if (cull)
        glEnable(GL_CULL_FACE);
    ++Poseidon::gPerfDrawCalls;
    const float off[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    memcpy(s_vsShadow + 23 * 4, off, 16);
    FlushVSConstants();
    _instCount = prevInst;
}

void EngineGL33::PrepareSky()
{
    _skyPreparedShader = UploadSkyConstants();
    _skyPrepared = true;
    // (it binds textures and buffers of its own)
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
}

bool EngineGL33::UploadSkyConstants()
{
    static const bool stockSkyEnv = std::getenv("GHOSTPOINT_STOCK_SKY") != nullptr;
    if (!_glContext || !GScene || !GScene->MainLight() || !GScene->GetCamera() || !s_skyUBO)
        return false;
    const Camera* cam = GScene->GetCamera();
    LightSun* sun = GScene->MainLight();
    // (through the FLIR: the stock sky and the plain grey fog, as the thermal picture expects)
    const bool stockSky = stockSkyEnv || ThermalScene();

    // the sky's constants, for the sky and for every lit shader's fog this frame
    {
        Vector3 toSun = -sun->SunDirection(); // (the light's travel, away from the sun)
        toSun.Normalize();
        const float day = std::clamp((toSun.Y() + 0.12f) / 0.2f, 0.0f, 1.0f);
        const Color accom = GetAccomodateEye();
        const Color dif = sun->Diffuse();
        const bool waterMaps = BindWaterMaps(_glContext);
        const float overcast = GLandscape ? std::clamp(1.0f - GLandscape->SkyThrough(), 0.0f, 1.0f) : 0.0f;
        const float sky[16] = {toSun.X(), toSun.Y(), toSun.Z(), day * day * (3 - 2 * day),
                               std::min(dif.R() * accom.R(), 1.5f), std::min(dif.G() * accom.G(), 1.5f),
                               std::min(dif.B() * accom.B(), 1.5f), overcast,
                               static_cast<float>(cam->Position().Y()), 1.0f / 300.0f, stockSky ? 0.0f : 1.0f,
                               GLandscape ? GLandscape->GetSeaLevel() : 0.0f,
                               static_cast<float>(cam->Position().X()), static_cast<float>(cam->Position().Z()),
                               std::fmod(Glob.time.toFloat(), 3600.0f), waterMaps ? 1.0f : 0.0f};
        glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(sky), sky);
        // (no copy of the sea floor yet this frame: the first sea draw makes it)
        const float noRefr[4] = {0, 0, 0, 0};
        glBufferSubData(GL_UNIFORM_BUFFER, 20 * sizeof(float), sizeof(noRefr), noRefr);
        // (the island's maps for the sea's depth and the shore's texture blend)
        const float* terr = UpdateTerrainMaps(_glContext);
        glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
        glBufferSubData(GL_UNIFORM_BUFFER, 24 * sizeof(float), 4 * sizeof(float), terr);
        // (the open sea's waves for this moment, from the wind)
        {
            const Vector3 wind = GLandscape ? GLandscape->GetWind() : Vector3(0, 0, 0);
            const float* ocean = UpdateOcean(_glContext, wind.X(), wind.Z(), overcast, Glob.time.toFloat());
            glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
            glBufferSubData(GL_UNIFORM_BUFFER, 28 * sizeof(float), 8 * sizeof(float), ocean);
            // (and the near sea's grid, when the waves and the island's heights are there to raise it)
            const float gridR = SeaGridRadius();
            const bool grid = !stockSky && ocean[0] > 0.5f && terr[1] > 0.5f && gridR > 0.0f;
            const float skyGrid[4] = {gridR, grid ? 1.0f : 0.0f, 0.0f, 0.0f};
            glBufferSubData(GL_UNIFORM_BUFFER, 36 * sizeof(float), 4 * sizeof(float), skyGrid);
            _seaGridArmed = grid;
            _seaGridPending = false; // (from the sea's own draws on: BeginWaterDraws)
        }
        // (the FLIR's day: see GpThermal; GHOSTPOINT_STOCK_THERMAL the old grey picture)
        {
            static const bool stockThermal = std::getenv("GHOSTPOINT_STOCK_THERMAL") != nullptr;
            static float contrast = [] {
                const char* e = std::getenv("GHOSTPOINT_THERMAL_CONTRAST");
                return e ? static_cast<float>(std::atof(e)) : 1.0f;
            }();
            const float hour = 24.0f * Glob.clock.GetTimeOfDay();
            const float pi = 3.14159265f;
            const float clouds = 1.0f - 0.7f * overcast;
            const float sunNow = std::max(0.0f, std::sin(pi * (hour - 6.0f) / 12.0f)) * clouds;
            const float sunLag = std::max(0.0f, std::sin(pi * (hour - 7.5f) / 13.0f)) * clouds;
            const float stored = (0.5f + 0.5f * std::cos(2 * pi * (hour - 15.5f) / 24.0f)) * (1.0f - 0.5f * overcast);
            const float clearNight = (1.0f - overcast) * (1.0f - day);
            const float wet = GLandscape ? std::clamp(GLandscape->GetRainDensity(), 0.0f, 1.0f) : 0.0f;
            const float air = 0.5f + 0.06f * std::cos(2 * pi * (hour - 15.0f) / 24.0f) * (1.0f - 0.6f * overcast);
            const float therm[8] = {sunNow, stored, clearNight, wet, air, sunLag, contrast, stockThermal ? 0.0f : 1.0f};
            glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
            glBufferSubData(GL_UNIFORM_BUFFER, 40 * sizeof(float), sizeof(therm), therm);
            // (rain: how wet the world is; the cover map's flag goes off when it was not drawn lately)
            Poseidon::UpdateSeason(wet, sunNow, overcast, Glob.time.toFloat());
            const Poseidon::SeasonState& season = Poseidon::Season();
            // (snow falling: no rain wetting; the season's state for the shaders)
            GpUpdateWetness(season.snowPrecip ? 0.0f : wet, sunNow, Glob.time.toFloat());
            {
                const float seasonUbo[12] = {season.autumn, season.leafLoss, season.snow, season.snowing,
                                             season.springGreen, season.grassDry, season.melt, season.on ? 1.0f + season.thaw : 0.0f, // (w: 1 + the thaw)
                                             season.topGone, season.slush, season.mud, season.stormStart ? 1.0f : 0.0f};
                glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
                glBufferSubData(GL_UNIFORM_BUFFER, 96 * sizeof(float), sizeof(seasonUbo), seasonUbo);
            }
            const uint32_t frameNow = GetFrameCounter();
            if (s_gpRain.coverOn && frameNow - s_gpRain.coverFrame > 2)
                Poseidon::GpSetRainCover(nullptr, 0, false);
            const float rainCtl[3] = {s_gpRain.wet, s_gpRain.puddles, s_gpRain.rainNow};
            glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
            glBufferSubData(GL_UNIFORM_BUFFER, 64 * sizeof(float), sizeof(rainCtl), rainCtl);
            glBufferSubData(GL_UNIFORM_BUFFER, 70 * sizeof(float), sizeof(float), &s_gpRain.walls);
        }
        // the clouds drift with the wind (faster up there), carried on from
        // frame to frame so a change of wind does not jump them; in the
        // clouds' noise units (0.55 per km), wrapped far out (about 3,600 km)
        {
            const float now = Glob.time.toFloat();
            const float dt = s_cloudTime < 0 ? 0.0f : std::clamp(now - s_cloudTime, 0.0f, 1.0f);
            s_cloudTime = now;
            if (GLandscape)
            {
                const Vector3 wind = GLandscape->GetWind();
                s_cloudX = std::fmod(s_cloudX - wind.X() * 3.0f * 0.00055f * dt, 2000.0f);
                s_cloudZ = std::fmod(s_cloudZ - wind.Z() * 3.0f * 0.00055f * dt, 2000.0f);
            }
            // how dark the clouds' shadows on the ground are (and the rays
            // through their gaps); GHOSTPOINT_CLOUD_SHADOW overrides, 0 = off
            static const float shadowK = [] {
                const char* e = std::getenv("GHOSTPOINT_CLOUD_SHADOW");
                return e ? std::clamp(static_cast<float>(std::atof(e)), 0.0f, 1.0f) : 0.75f;
            }();
            const float cloud[4] = {s_cloudX, s_cloudZ, 0.0f, stockSky ? 0.0f : shadowK};
            glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
            glBufferSubData(GL_UNIFORM_BUFFER, 108 * sizeof(float), sizeof(cloud), cloud);
        }
        _waterRefrPending = false;
        _waterRefrAllowed = !stockSky;
        UploadReflectionConstants(!stockSky);
    }
    return !stockSky;
}

bool EngineGL33::DrawSkyBackground(bool behindDepth)
{
    const bool shaderSky = _skyPrepared ? _skyPreparedShader : UploadSkyConstants();
    _skyPrepared = false;
    if (!shaderSky)
        return false;
    const Camera* cam = GScene->GetCamera();

    if (s_skyContext != _glContext)
    {
        s_skyContext = _glContext;
        s_skyProg = 0;
        s_skyVao = 0;
        s_skyFailed = false;
    }
    if (s_skyFailed)
        return false;
    if (!s_skyProg)
    {
        GLuint vs = CompileGLShader(GL_VERTEX_SHADER, s_vsSkyGLSL, "vsSky");
        GLuint fs = CompileGLShader(GL_FRAGMENT_SHADER, s_psSkyGLSL, "psSky");
        if (vs && fs)
            s_skyProg = LinkGLProgram(vs, fs, "sky");
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        if (!s_skyProg)
        {
            LOG_ERROR(Graphics, "GL33: sky shader failed; the stock sky dome instead");
            s_skyFailed = true;
            return false;
        }
        const GLuint block = glGetUniformBlockIndex(s_skyProg, "SkyConstants");
        if (block != GL_INVALID_INDEX)
            glUniformBlockBinding(s_skyProg, block, 3);
        s_skyLocDir = glGetUniformLocation(s_skyProg, "uDir");
        s_skyLocAside = glGetUniformLocation(s_skyProg, "uAside");
        s_skyLocUp = glGetUniformLocation(s_skyProg, "uUp");
        s_skyLocHorizon = glGetUniformLocation(s_skyProg, "uHorizon");
        s_skyLocCloud = glGetUniformLocation(s_skyProg, "uCloud");
        glGenVertexArrays(1, &s_skyVao);
        LOG_INFO(Graphics, "GL33: shader sky ready");
    }

    GLint prevProg = 0, prevVao = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    // behind everything: drawn first, not written in depth; at the far end of
    // the depth range, so it is left out where something already stands
    if (behindDepth)
        Poseidon::render::depthstencil::ReadOnly(_hasStencilBuffer);
    else
        Poseidon::render::depthstencil::Disabled(_hasStencilBuffer);
    Poseidon::render::blend::Opaque();
    Poseidon::render::cull::None();
    glUseProgram(s_skyProg);
    const Vector3 d = cam->Direction(), a = cam->DirectionAside(), u = cam->DirectionUp();
    const float il = cam->InvLeft() != 0 ? 1.0f / cam->InvLeft() : 1.0f;
    const float it = cam->InvTop() != 0 ? 1.0f / cam->InvTop() : 1.0f;
    glUniform3f(s_skyLocDir, d.X(), d.Y(), d.Z());
    glUniform3f(s_skyLocAside, a.X() * il, a.Y() * il, a.Z() * il);
    glUniform3f(s_skyLocUp, u.X() * it, u.Y() * it, u.Z() * it);
    glUniform3f(s_skyLocHorizon, _frameState.fogColor[0], _frameState.fogColor[1], _frameState.fogColor[2]);
    GL33Bind::Vao(s_skyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    GL33Bind::Vao(static_cast<GLuint>(prevVao));
    glUseProgram(static_cast<GLuint>(prevProg));
    InvalidatePipelineCache();
    return true;
}

void EngineGL33::ApplySceneGrade()
{
    static const bool envOff = std::getenv("GHOSTPOINT_NO_GRADE") != nullptr;
    if (!_glContext || _gradeUnavailable || envOff || GetNightVision() || GetThermal() != 0)
        return;
    int w = 0, h = 0;
    RenderTargetSize(w, h);
    if (w < 16 || h < 16)
        return;

    if (!_gradeProg[0] && !BuildSceneGradePrograms())
    {
        LOG_ERROR(Graphics, "GL33: scene grade shaders failed; tone curve and glow off");
        DestroySceneGrade();
        _gradeUnavailable = true;
        return;
    }
    GLint targetFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &targetFbo);
    if (!EnsureSceneGradeTargets(w, h))
    {
        LOG_ERROR(Graphics, "GL33: scene grade targets incomplete; tone curve and glow off");
        _gradeUnavailable = true;
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
        return;
    }
    const int bw = std::max(1, w / 4), bh = std::max(1, h / 4);

    // Day 0 .. night 1: the glow is what lamps, flares and fires do at night.
    float night = 0.0f;
    if (GScene && GScene->MainLight())
        night = std::clamp(GScene->MainLight()->NightEffect(), 0.0f, 1.0f);
    auto lerp = [night](float day, float nite) { return day + (nite - day) * night; };
    const float threshold = lerp(0.90f, 0.55f);
    const float knee = lerp(0.08f, 0.20f);
    const float glow = lerp(0.30f, 0.90f);

    // Depth/blend/cull belong to ApplyPipeline; handed back below.
    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);

    // the finished 3D picture (resolved if multisampled)
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, _gradeFbo[0]);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glBindVertexArray(_gradeVao);
    glBindSampler(0, 0);
    glBindSampler(1, 0);
    glActiveTexture(GL_TEXTURE0);

    // bright parts at a quarter size
    glBindFramebuffer(GL_FRAMEBUFFER, _gradeFbo[1]);
    glViewport(0, 0, bw, bh);
    glUseProgram(_gradeProg[0]);
    glUniform2f(_gradeLocTexel, 1.0f / w, 1.0f / h);
    glUniform2f(_gradeLocThr, threshold, knee);
    glBindTexture(GL_TEXTURE_2D, _gradeTex[0]);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // blurred twice, the second time wider
    glUseProgram(_gradeProg[1]);
    for (int pass = 0; pass < 2; pass++)
    {
        const float step = pass == 0 ? 1.0f : 2.5f;
        glBindFramebuffer(GL_FRAMEBUFFER, _gradeFbo[2]);
        glUniform2f(_gradeLocDir, step / bw, 0.0f);
        glBindTexture(GL_TEXTURE_2D, _gradeTex[1]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindFramebuffer(GL_FRAMEBUFFER, _gradeFbo[1]);
        glUniform2f(_gradeLocDir, 0.0f, step / bh);
        glBindTexture(GL_TEXTURE_2D, _gradeTex[2]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    // sun shafts: when the sun is on or near the screen by day, the bright
    // sky round it is smeared out from it (what stands in front blocks it)
    // and added to the glow
    float sunU = 0, sunV = 0, shaft = 0;
    Color sunCol(1, 1, 1);
    if (GScene && GScene->MainLight() && GScene->GetCamera())
    {
        LightSun* sun = GScene->MainLight();
        const Camera* cam = GScene->GetCamera();
        const Vector3 toSun = -sun->SunDirection(); // (SunDirection is the light's travel, away from the sun; measured on the PC)
        const float z = toSun.DotProduct(cam->Direction());
        if (z > 0.05f && toSun.Y() > -0.03f)
        {
            const float x = toSun.DotProduct(cam->DirectionAside()) / z * cam->InvLeft();
            const float y = toSun.DotProduct(cam->DirectionUp()) / z * cam->InvTop();
            sunU = 0.5f + 0.5f * x;
            sunV = 0.5f + 0.5f * y;
            const float off = std::max(std::fabs(x), std::fabs(y)); // 1 = the screen's edge
            shaft = (1.0f - night) * std::clamp(1.8f - off, 0.0f, 1.0f) * std::clamp(z * 2.0f, 0.0f, 1.0f) *
                    std::clamp(toSun.Y() * 15.0f + 0.5f, 0.0f, 1.0f);
            sunCol = sun->SunColor();
            // (a closed sky lets no rays through: the owner 12-21, the gaps do)
            if (GLandscape)
            {
                const float ov = std::clamp(1.0f - GLandscape->SkyThrough(), 0.0f, 1.0f);
                const float t = std::clamp((ov - 0.55f) / 0.4f, 0.0f, 1.0f);
                shaft *= 1.0f - t * t * (3.0f - 2.0f * t);
            }
        }
    }
    // strength, brightness threshold, decay per step; GHOSTPOINT_SHAFTS="s,t,d"
    // overrides them for tuning (read once)
    static float shaftTune[3] = {kSunShaftStrength, 0.35f, 0.96f};
    static const bool shaftTuneRead = [] {
        if (const char* e = std::getenv("GHOSTPOINT_SHAFTS"))
            std::sscanf(e, "%f,%f,%f", &shaftTune[0], &shaftTune[1], &shaftTune[2]);
        return true;
    }();
    (void)shaftTuneRead;
    if (shaft > 0.01f)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, _gradeFbo[2]);
        glUseProgram(_gradeProg[3]);
        glUniform4f(_gradeLocShaftSun, sunU, sunV, static_cast<float>(w) / h, shaftTune[1]);
        {
            // (the sky's clouds, so the rays come through their gaps)
            static GLuint locProg = 0;
            static GLint locDir = -1, locAside = -1, locUp = -1, locA = -1, locB = -1;
            if (locProg != _gradeProg[3])
            {
                locProg = _gradeProg[3];
                locDir = glGetUniformLocation(locProg, "uDir");
                locAside = glGetUniformLocation(locProg, "uAside");
                locUp = glGetUniformLocation(locProg, "uUp");
                locA = glGetUniformLocation(locProg, "uCloudA");
                locB = glGetUniformLocation(locProg, "uCloudB");
            }
            const Camera* cam = GScene->GetCamera();
            const Vector3 d = cam->Direction(), a = cam->DirectionAside(), u = cam->DirectionUp();
            const float il = cam->InvLeft() != 0 ? 1.0f / cam->InvLeft() : 1.0f;
            const float it = cam->InvTop() != 0 ? 1.0f / cam->InvTop() : 1.0f;
            const Vector3 pos = cam->Position();
            const float overcast = GLandscape ? std::clamp(1.0f - GLandscape->SkyThrough(), 0.0f, 1.0f) : 0.0f;
            const bool clouds = !std::getenv("GHOSTPOINT_STOCK_SKY") && !ThermalScene();
            glUniform3f(locDir, d.X(), d.Y(), d.Z());
            glUniform3f(locAside, a.X() * il, a.Y() * il, a.Z() * il);
            glUniform3f(locUp, u.X() * it, u.Y() * it, u.Z() * it);
            glUniform4f(locA, static_cast<float>(pos.X()), static_cast<float>(pos.Z()), s_cloudX, s_cloudZ);
            glUniform4f(locB, std::clamp(0.36f + 0.42f * overcast, 0.0f, 0.9f), static_cast<float>(pos.Y()),
                        clouds ? 1.0f : 0.0f, 0.0f);
        }
        glBindTexture(GL_TEXTURE_2D, _gradeTex[0]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        // added onto the glow, which the composite scales by its strength
        glBindFramebuffer(GL_FRAMEBUFFER, _gradeFbo[1]);
        Poseidon::render::blend::Additive();
        glUseProgram(_gradeProg[4]);
        const float k = shaftTune[0] * shaft / std::max(glow, 0.05f);
        glUniform2f(_gradeLocRaySun, sunU, sunV);
        glUniform4f(_gradeLocRayCol, sunCol.R() * k, sunCol.G() * k, sunCol.B() * k, shaftTune[2]);
        glBindTexture(GL_TEXTURE_2D, _gradeTex[2]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        Poseidon::render::blend::Opaque();
    }

    // graded picture + glow back into the frame
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(targetFbo));
    glViewport(0, 0, w, h);
    glUseProgram(_gradeProg[2]);
    // (saturation: a touch up in dull light, down a little in bright sun, where
    // the sunlit greens and the tone curve already read strong; the owner 11-30)
    float sunny = 0.0f;
    if (GScene && GScene->MainLight() && GLandscape)
    {
        const float up = std::clamp(-GScene->MainLight()->SunDirection().Y() * 4.0f, 0.0f, 1.0f);
        sunny = (1.0f - night) * up * std::clamp(GLandscape->SkyThrough(), 0.0f, 1.0f);
    }
    static const float satTune = std::getenv("GHOSTPOINT_SATURATION") ? static_cast<float>(std::atof(std::getenv("GHOSTPOINT_SATURATION"))) : -1.0f;
    // (under cloud and in the rain: duller and flatter, as an overcast day is;
    // the boost for dull light was for dusk, not for grey weather; the owner 12-02)
    const float cloud = GLandscape ? (1.0f - night) * (1.0f - std::clamp(GLandscape->SkyThrough(), 0.0f, 1.0f)) : 0.0f;
    const float sat = satTune >= 0 ? satTune : 1.06f - 0.16f * sunny - 0.24f * cloud;
    glUniform4f(_gradeLocGrade, 0.20f - 0.12f * cloud, sat, glow, 0.0f);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, _gradeTex[1]);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, _gradeTex[0]);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glBindSampler(0, _samplerObjects[0]);
    glBindSampler(1, _samplerObjects[0]); // unit 1 keeps linear-repeat (CreateSamplerStates), not clamp-U
    glUseProgram(0);
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
    BindFrameRenderTarget();
    if (IsIn3DPass())
    {
        // as BeginPass leaves it, for any 3D drawn after (camera effects)
        Poseidon::render::cull::Back();
        Poseidon::render::cull::FrontFaceCW();
        Poseidon::render::pipeline::EnableDepthTest();
        ApplyWorldViewport();
    }
}

// ---------------------------------------------------------------------------
// Ambient occlusion: once the opaque world and the grass are drawn (before the
// alpha objects, smoke and the sea's surface effects), corners, the ground
// under vehicles, where walls meet the ground and the foot of the grass are
// darkened from the depth buffer. Half-size pass, then a depth-aware blur that
// multiplies the picture. GHOSTPOINT_NO_AO turns it off; GHOSTPOINT_AO=
// "radius,strength,fadeEnd" tunes it (metres, 0..1, metres).
namespace
{
static const char* s_psAoGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D depthTex;
uniform mat4 proj;
uniform vec4 ao;     // radius (m), strength, fade start (m), fade end (m)
uniform vec4 texel;  // 1/full width, 1/full height
out vec4 fragColor;
vec3 ViewPos(vec2 uv) {
    float d = textureLod(depthTex, uv, 0.0).r;
    float A = proj[2][2], B = proj[3][2], W2 = proj[2][3], W3 = proj[3][3];
    float z = (B - d * W3) / (d * W2 - A);
    float w = W2 * z + W3;
    vec2 ndc = uv * 2.0 - 1.0;
    return vec3((ndc.x * w - proj[2][0] * z) / proj[0][0], (ndc.y * w - proj[2][1] * z) / proj[1][1], z);
}
void main() {
    // (on the centre of one full-size depth texel: a half-size pixel's own
    // centre falls on the line between two, and which of them a look-up took
    // flipped from row to row with rounding, so in some rows the neighbours
    // below or beside were the pixel itself, the surface's slope came out
    // wrong and flat ground was darkened in thin lines across the screen)
    vec2 uv = (floor(gl_FragCoord.xy) * 2.0 + 0.5) * texel.xy;
    float d = textureLod(depthTex, uv, 0.0).r;
    if (d >= 0.99999) { fragColor = vec4(1.0); return; } // sky
    vec3 p = ViewPos(uv);
    float z = abs(p.z);
    float fade = (1.0 - smoothstep(ao.z, ao.w, z)) * smoothstep(0.3, 1.2, z); // none on the weapon in hand
    if (fade <= 0.0) { fragColor = vec4(1.0); return; }
    // the surface's normal from the neighbours on the nearer side (no halo at edges)
    vec3 px1 = ViewPos(uv + vec2(texel.x, 0.0)), px0 = ViewPos(uv - vec2(texel.x, 0.0));
    vec3 py1 = ViewPos(uv + vec2(0.0, texel.y)), py0 = ViewPos(uv - vec2(0.0, texel.y));
    vec3 dx = abs(px1.z - p.z) < abs(p.z - px0.z) ? px1 - p : p - px0;
    vec3 dy = abs(py1.z - p.z) < abs(p.z - py0.z) ? py1 - p : p - py0;
    vec3 nc = cross(dx, dy);
    if (dot(nc, nc) < 1e-12) { fragColor = vec4(1.0, z, 0.0, 1.0); return; } // (no slope to go by)
    vec3 n = normalize(nc);
    if (dot(n, p) > 0.0) n = -n;
    // a spiral of taps in a disc of the radius as seen at this depth, turned per pixel
    float R = ao.x;
    vec2 screenR = R * 0.5 * abs(vec2(proj[0][0], proj[1][1])) / z;
    screenR *= min(1.0, 0.12 / screenR.x);
    float ign = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    const int N = 12;
    float occ = 0.0;
    for (int i = 0; i < N; i++) {
        float t = (float(i) + 0.5) / float(N);
        float a = (float(i) * 2.39996 + ign * 6.28318);
        vec2 off = vec2(cos(a), sin(a)) * screenR * sqrt(t);
        vec3 v = ViewPos(uv + off) - p;
        float vv = dot(v, v);
        float c = clamp(dot(v, n) * inversesqrt(vv + 1e-4) - 0.12, 0.0, 1.0);
        occ += c * clamp(1.0 - vv / (R * R * 2.0), 0.0, 1.0);
    }
    float aoV = 1.0 - ao.y * fade * occ / float(N) * 1.6;
    fragColor = vec4(clamp(aoV, 0.0, 1.0), z, 0.0, 1.0);
}
)";

static const char* s_psAoApplyGLSL = R"(#version 330 core
in vec2 vUV;
uniform sampler2D aoTex;    // half size: r = occlusion, g = distance
uniform sampler2D depthTex; // full size
uniform mat4 proj;
uniform vec4 texel;         // 1/half width, 1/half height
out vec4 fragColor;
void main() {
    float d = textureLod(depthTex, vUV, 0.0).r;
    if (d >= 0.99999) { fragColor = vec4(1.0); return; }
    float A = proj[2][2], B = proj[3][2], W2 = proj[2][3], W3 = proj[3][3];
    float z = abs((B - d * W3) / (d * W2 - A));
    // 4x4 blur, only across what lies at about the same distance
    float sum = 0.0, wsum = 0.0;
    for (int y = -2; y < 2; y++)
        for (int x = -2; x < 2; x++) {
            vec2 s = textureLod(aoTex, vUV + (vec2(x, y) + 0.5) * texel.xy, 0.0).rg;
            float w = 1.0 / (1e-3 + abs(s.g - z) / max(z, 0.5) * 40.0);
            sum += s.r * w;
            wsum += w;
        }
    float a = wsum > 0.0 ? sum / wsum : 1.0;
    fragColor = vec4(vec3(a), 1.0);
}
)";

GLuint s_aoProg[2] = {};
GLint s_aoLoc[6] = {}; // ao: proj, ao, texel; apply: proj, texel
GLuint s_aoVao = 0;
GLuint s_aoDepthTex = 0, s_aoDepthFbo = 0, s_aoTex = 0, s_aoFbo = 0;
int s_aoW = 0, s_aoH = 0;
void* s_aoContext = nullptr;
bool s_aoFailed = false;
} // namespace

void EngineGL33::ApplyAmbientOcclusion()
{
    static const bool envOff = std::getenv("GHOSTPOINT_NO_AO") != nullptr;
    static float tune[3] = {0.9f, 0.7f, 90.0f};
    static const bool tuneRead = [] {
        if (const char* e = std::getenv("GHOSTPOINT_AO"))
            std::sscanf(e, "%f,%f,%f", &tune[0], &tune[1], &tune[2]);
        return true;
    }();
    (void)tuneRead;
    if (!_glContext || envOff || GetThermal() != 0)
        return;
    if (s_aoContext != _glContext)
    {
        // a new context: the old names are gone with it
        s_aoContext = _glContext;
        for (GLuint& p : s_aoProg)
            p = 0;
        s_aoVao = s_aoDepthTex = s_aoDepthFbo = s_aoTex = s_aoFbo = 0;
        s_aoW = s_aoH = 0;
        s_aoFailed = false;
    }
    if (s_aoFailed)
        return;

    GLint vp[4] = {};
    glGetIntegerv(GL_VIEWPORT, vp);
    int rw = 0, rh = 0;
    RenderTargetSize(rw, rh);
    // only the main view (not the sights' and screens' pictures)
    if (vp[2] < 16 || vp[3] < 16 || vp[2] != rw || vp[3] != rh)
        return;
    const int w = vp[2], h = vp[3], hw = std::max(1, w / 2), hh = std::max(1, h / 2);

    if (!s_aoProg[0])
    {
        const char* ps[2] = {s_psAoGLSL, s_psAoApplyGLSL};
        const char* names[2] = {"ambientOcclusion", "ambientOcclusionApply"};
        for (int i = 0; i < 2; i++)
        {
            GLuint vs = CompileGLShader(GL_VERTEX_SHADER, s_vsGammaGLSL, "vsAO");
            GLuint fs = CompileGLShader(GL_FRAGMENT_SHADER, ps[i], names[i]);
            if (vs && fs)
                s_aoProg[i] = LinkGLProgram(vs, fs, names[i]);
            if (vs)
                glDeleteShader(vs);
            if (fs)
                glDeleteShader(fs);
            if (!s_aoProg[i])
            {
                LOG_ERROR(Graphics, "GL33: ambient occlusion shaders failed; off");
                s_aoFailed = true;
                return;
            }
        }
        glUseProgram(s_aoProg[0]);
        glUniform1i(glGetUniformLocation(s_aoProg[0], "depthTex"), 0);
        s_aoLoc[0] = glGetUniformLocation(s_aoProg[0], "proj");
        s_aoLoc[1] = glGetUniformLocation(s_aoProg[0], "ao");
        s_aoLoc[2] = glGetUniformLocation(s_aoProg[0], "texel");
        glUseProgram(s_aoProg[1]);
        glUniform1i(glGetUniformLocation(s_aoProg[1], "aoTex"), 0);
        glUniform1i(glGetUniformLocation(s_aoProg[1], "depthTex"), 1);
        s_aoLoc[3] = glGetUniformLocation(s_aoProg[1], "proj");
        s_aoLoc[4] = glGetUniformLocation(s_aoProg[1], "texel");
        glGenVertexArrays(1, &s_aoVao);
    }

    GLint drawFbo = 0, readFbo = 0, prevProg = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);

    GL33Bind::ActiveUnit(0);
    glActiveTexture(GL_TEXTURE0);
    if (s_aoW != w || s_aoH != h)
    {
        if (!s_aoDepthTex)
            glGenTextures(1, &s_aoDepthTex), glGenTextures(1, &s_aoTex);
        if (!s_aoDepthFbo)
            glGenFramebuffers(1, &s_aoDepthFbo), glGenFramebuffers(1, &s_aoFbo);
        glBindTexture(GL_TEXTURE_2D, s_aoDepthTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, w, h, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        glBindTexture(GL_TEXTURE_2D, s_aoTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, hw, hh, 0, GL_RG, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, s_aoDepthFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s_aoDepthTex, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        const bool depthOk = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, s_aoFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_aoTex, 0);
        const bool aoOk = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));
        if (!depthOk || !aoOk)
        {
            LOG_ERROR(Graphics, "GL33: ambient occlusion targets incomplete; off");
            s_aoFailed = true;
            return;
        }
        s_aoW = w, s_aoH = h;
    }

    // this frame's depth so far (a blit also resolves a multisampled one)
    while (glGetError() != GL_NO_ERROR)
    {
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_aoDepthFbo);
    glBlitFramebuffer(vp[0], vp[1], vp[0] + w, vp[1] + h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    if (glGetError() != GL_NO_ERROR)
    {
        // the window's depth is in another format than ours
        LOG_ERROR(Graphics, "GL33: could not copy the depth buffer; ambient occlusion off");
        s_aoFailed = true;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));
        return;
    }

    float night = 0.0f;
    if (GScene && GScene->MainLight())
        night = std::clamp(GScene->MainLight()->NightEffect(), 0.0f, 1.0f);
    const float strength = tune[1] * (1.0f - 0.4f * night);
    const float* proj = reinterpret_cast<const float*>(&_frameState.projection);

    Poseidon::render::depthstencil::Disabled(/*hasStencil*/ false);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glBindVertexArray(s_aoVao);
    glBindSampler(0, 0);
    glBindSampler(1, 0);

    // the occlusion, half size
    glBindFramebuffer(GL_FRAMEBUFFER, s_aoFbo);
    glViewport(0, 0, hw, hh);
    glUseProgram(s_aoProg[0]);
    glUniformMatrix4fv(s_aoLoc[0], 1, GL_FALSE, proj);
    glUniform4f(s_aoLoc[1], tune[0], strength, tune[2] * 0.45f, tune[2]);
    glUniform4f(s_aoLoc[2], 1.0f / w, 1.0f / h, 0.0f, 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_aoDepthTex);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // blurred and multiplied into the picture (alpha kept)
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));
    glViewport(vp[0], vp[1], w, h);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
    glBlendEquation(GL_FUNC_ADD);
    glUseProgram(s_aoProg[1]);
    glUniformMatrix4fv(s_aoLoc[3], 1, GL_FALSE, proj);
    glUniform4f(s_aoLoc[4], 1.0f / hw, 1.0f / hh, 0.0f, 0.0f);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_aoDepthTex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_aoTex);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisable(GL_BLEND);

    // handed back as the 3D passes expect it
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glBindSampler(0, _samplerObjects[0]);
    glBindSampler(1, _samplerObjects[0]);
    glUseProgram(static_cast<GLuint>(prevProg));
    _pixelShaderSel = PSNone;
    GL33Bind::Invalidate();
    InvalidatePipelineCache();
    BindFrameRenderTarget();
    Poseidon::render::cull::Back();
    Poseidon::render::cull::FrontFaceCW();
    Poseidon::render::pipeline::EnableDepthTest();
    ApplyWorldViewport();
}

// For the screen-space reflections (GpSsr) next frame: a copy of the opaque
// scene as drawn so far (after the ambient occlusion, before the see-through
// things, the smoke and the cockpit) and its depth, with how this frame saw
// the world. Only when the sea was drawn lately or there are puddles.
// GHOSTPOINT_NO_SSR: none.
void EngineGL33::CaptureReflections()
{
    static const bool envOff = std::getenv("GHOSTPOINT_NO_SSR") != nullptr;
    if (!_glContext || envOff || GetThermal() != 0 || !GScene || !GScene->GetCamera() || !s_skyUBO)
        return;
    if (s_ssr.context != _glContext)
    {
        s_ssr = GpSsrState{};
        s_ssr.context = _glContext;
    }
    if (s_ssr.failed || !GpSsrUnitsOk())
        return;
    const uint32_t frameNow = GetFrameCounter();
    const bool seaLately = s_ssr.seaFrame != 0 && frameNow - s_ssr.seaFrame < 30;
    if (!seaLately && s_gpRain.puddles <= 0.02f)
    {
        s_ssr.frame = 0;
        return;
    }

    GLint vp[4] = {};
    glGetIntegerv(GL_VIEWPORT, vp);
    int rw = 0, rh = 0;
    RenderTargetSize(rw, rh);
    // only the main view (not the sights' and screens' pictures)
    if (vp[2] < 16 || vp[3] < 16 || vp[2] != rw || vp[3] != rh)
        return;
    const int w = vp[2], h = vp[3];

    GLint drawFbo = 0, readFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    GL33Bind::ActiveUnit(0);
    if (s_ssr.w != w || s_ssr.h != h)
    {
        if (!s_ssr.colTex)
            glGenTextures(1, &s_ssr.colTex), glGenTextures(1, &s_ssr.depTex);
        if (!s_ssr.fbo)
            glGenFramebuffers(1, &s_ssr.fbo);
        glActiveTexture(GL_TEXTURE16);
        glBindTexture(GL_TEXTURE_2D, s_ssr.colTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glActiveTexture(GL_TEXTURE17);
        glBindTexture(GL_TEXTURE_2D, s_ssr.depTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, w, h, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        glActiveTexture(GL_TEXTURE0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_ssr.fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_ssr.colTex, 0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s_ssr.depTex, 0);
        const bool ok = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
        if (!ok)
        {
            LOG_ERROR(Graphics, "GL33: reflection targets incomplete; no screen-space reflections");
            s_ssr.failed = true;
            return;
        }
        s_ssr.w = w, s_ssr.h = h;
    }

    // (a blit also resolves a multisampled picture; the scissor would clip it)
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    while (glGetError() != GL_NO_ERROR)
    {
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_ssr.fbo);
    glBlitFramebuffer(vp[0], vp[1], vp[0] + w, vp[1] + h, 0, 0, w, h, GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT,
                      GL_NEAREST);
    const bool blitOk = glGetError() == GL_NO_ERROR;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));
    if (scissor)
        glEnable(GL_SCISSOR_TEST);
    if (!blitOk)
    {
        // the window's picture or depth is in another format than ours
        LOG_ERROR(Graphics, "GL33: could not copy the picture for reflections; no screen-space reflections");
        s_ssr.failed = true;
        s_ssr.frame = 0;
        return;
    }

    // how this frame saw the world (camera-relative), for next frame's rays
    const float* P = reinterpret_cast<const float*>(&_frameState.projection);
    const float* V = reinterpret_cast<const float*>(&_frameState.view);
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++)
        {
            float sum = 0;
            for (int k = 0; k < 4; k++)
                sum += P[k * 4 + r] * V[c * 4 + k];
            s_ssr.pv[c * 4 + r] = sum;
        }
    s_ssr.z[0] = P[10], s_ssr.z[1] = P[14], s_ssr.z[2] = P[11], s_ssr.z[3] = P[15];
    const Camera* cam = GScene->GetCamera();
    s_ssr.cam[0] = cam->Position().X(), s_ssr.cam[1] = cam->Position().Y(), s_ssr.cam[2] = cam->Position().Z();
    s_ssr.frame = frameNow;

    // on units 16 and 17 (outside the bind cache's units; the active unit is put back)
    glActiveTexture(GL_TEXTURE16);
    glBindTexture(GL_TEXTURE_2D, s_ssr.colTex);
    glActiveTexture(GL_TEXTURE17);
    glBindTexture(GL_TEXTURE_2D, s_ssr.depTex);
    glActiveTexture(GL_TEXTURE0);
}

// The reflections' constants for this frame (SkyConstants 72-95): from where
// the camera is now into last frame's picture. Off with no picture from the
// last two frames. GHOSTPOINT_NO_SSR_SEA / GHOSTPOINT_NO_SSR_PUDDLES: one of
// them off.
void EngineGL33::UploadReflectionConstants(bool allowed)
{
    static const bool noSea = std::getenv("GHOSTPOINT_NO_SSR_SEA") != nullptr;
    static const bool noPuddles = std::getenv("GHOSTPOINT_NO_SSR_PUDDLES") != nullptr;
    float c[24] = {};
    const uint32_t frameNow = GetFrameCounter();
    const bool valid = allowed && s_ssr.frame != 0 && s_ssr.context == _glContext && !s_ssr.failed &&
                       frameNow - s_ssr.frame <= 2 && GScene && GScene->GetCamera();
    if (valid)
    {
        const Camera* cam = GScene->GetCamera();
        const float d[3] = {static_cast<float>(cam->Position().X() - s_ssr.cam[0]),
                            static_cast<float>(cam->Position().Y() - s_ssr.cam[1]),
                            static_cast<float>(cam->Position().Z() - s_ssr.cam[2])};
        // (last frame's projection x view, after a move by the camera's travel since)
        std::memcpy(c, s_ssr.pv, sizeof(s_ssr.pv));
        for (int r = 0; r < 4; r++)
            c[12 + r] = s_ssr.pv[r] * d[0] + s_ssr.pv[4 + r] * d[1] + s_ssr.pv[8 + r] * d[2] + s_ssr.pv[12 + r];
        c[16] = noSea ? 0.0f : 1.0f;
        c[17] = noPuddles ? 0.0f : 1.0f;
        std::memcpy(c + 20, s_ssr.z, sizeof(s_ssr.z));
    }
    glBindBuffer(GL_UNIFORM_BUFFER, s_skyUBO);
    glBufferSubData(GL_UNIFORM_BUFFER, 72 * sizeof(float), sizeof(c), c);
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
