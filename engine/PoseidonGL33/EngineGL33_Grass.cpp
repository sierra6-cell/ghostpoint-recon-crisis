#include <PoseidonGL33/EngineGL33.hpp>
#include <Poseidon/World/Season.hpp>
#include <Poseidon/World/Terrain/GrassStrips.hpp>
#include <PoseidonGL33/GL33BindCache.hpp>

#include <glad/gl.h>

#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Graphics/Core/GLBlendState.hpp>
#include <Poseidon/Graphics/Core/GLCullState.hpp>
#include <Poseidon/Graphics/Core/GLDepthStencilState.hpp>
#include <Poseidon/Graphics/Core/GLIndexBuffer.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/Graphics/Textures/TextureBump.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <vector>

// Grass: clumps of blades grown on the GPU round the camera.
//
// The CPU hands over a small grid of the ground (GroundClutter.cpp: height,
// cover, blade height, tint per metre); one static clump mesh is drawn
// instanced over a camera-centred lattice of cells, two rings of it (a dense
// near ring of fine clumps, a sparser far one of bigger, simpler clumps,
// cross-faded). Each cell's clump is placed, kept or dropped, shaped and
// coloured from a hash of its world cell, so the grass stays put as the camera
// moves. Blades sway with the vegetation's wind and are thrown by the same
// blasts as the trees. The lit pixel shader everything else uses colours them
// (fog, sun shadow maps, night eye, FLIR).

namespace
{
const char* kGrassVS = R"(#version 330 core
layout(location = 0) in vec3 aBlade; // blade in the clump, t (0 root .. 1 tip), side (-1 / +1)

uniform mat4 uProj;
uniform mat4 uView;       // rotation only: positions are camera-relative
uniform vec4 uCam;        // camera (world xyz), time (s)
uniform vec4 uGrid;       // grid origin x, z (world), cell (m), size (texels)
uniform vec4 uRing;       // cell spacing (m), inner radius, outer radius, clump footprint scale
uniform vec4 uRing2;      // lattice side (cells), cross-fade band (m), draw range (m), 0
uniform ivec4 uStrip;     // the cells of the lattice drawn: first x, first z, cells along x
uniform vec4 uSunDir;     // the sun's light direction (towards the ground)
uniform vec4 uSunEn;      // x: sun lighting on, y: sun scale, z: ambient scale (to sit with the ground)
uniform vec4 uSunDif;
uniform vec4 uAmb;
uniform vec4 uFog;        // start, 1/range, enabled
uniform vec4 uWind;       // wind x, z (m/s)
uniform vec4 uBlastPos[4];// camera-relative xyz, reach (m)
uniform vec4 uBlastThrow; // how far each throws a top just now (m)
uniform sampler2D pushMap; // soldiers and vehicles in the grass (unit 13): rg the way and how far the
                           // blades are pushed aside (0.5 = not), b how flat they are pressed
uniform vec4 uPushMap;     // its origin x, z (world), 1/its size (m), 1 = any
uniform vec4 uWash;       // a rotor's downwash: camera-relative ground under the hub, reach (m)
uniform vec4 uWashK;      // its push (m, 0 = none); the season: grass browned 0..1, grass standing 0..1, 1 = season on
uniform sampler2D grid;

out vec4 vColor;
out vec4 vSpecColor;
out vec2 vUV0;
out vec2 vUV1;
out float vFogTC;
out vec3 vWorldRel;
out vec3 vNormal;
out vec3 vSunCol;
out vec3 vToSun;
out vec3 vLocalTint;
// (the lit pixel shader's snow inputs: grass is neither man nor vehicle)
out vec4 vSnowRest;
out vec4 vSnowBody;
out float vNextFrame;

// the same hash and patch noise as GroundClutterModel.cpp
uint hash2(uint x, uint y) {
    uint h = (x * 0x8da6b343u) ^ (y * 0xd8163841u);
    h ^= h >> 13u;
    h *= 0x5bd1e995u;
    h ^= h >> 15u;
    return h;
}
float h01(int x, int y) { return float(hash2(uint(x), uint(y)) & 0xffffffu) / 16777216.0; }
float patchNoise(vec2 w) {
    vec2 f = w / 6.0;
    vec2 fl = floor(f);
    ivec2 i = ivec2(fl);
    vec2 t = f - fl;
    t = t * t * (3.0 - 2.0 * t);
    float a = h01(i.x, i.y), b = h01(i.x + 1, i.y);
    float c = h01(i.x, i.y + 1), d = h01(i.x + 1, i.y + 1);
    return mix(mix(a, b, t.x), mix(c, d, t.x), t.y);
}
float u16(uint h) { return float(h & 0xffffu) / 65536.0; }
float u16hi(uint h) { return float(h >> 16u) / 65536.0; }

vec4 gridAt(vec2 w) {
    vec2 g = (w - uGrid.xy) / uGrid.z - 0.5;
    vec2 fl = floor(g);
    ivec2 i = ivec2(fl);
    int n = int(uGrid.w);
    if (i.x < 0 || i.y < 0 || i.x >= n - 1 || i.y >= n - 1) return vec4(0.0);
    vec2 t = g - fl;
    vec4 a = texelFetch(grid, i, 0);
    vec4 b = texelFetch(grid, i + ivec2(1, 0), 0);
    vec4 c = texelFetch(grid, i + ivec2(0, 1), 0);
    vec4 d = texelFetch(grid, i + ivec2(1, 1), 0);
    return mix(mix(a, b, t.x), mix(c, d, t.x), t.y);
}

void hide() {
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0); // beyond the far plane: clipped
    vColor = vec4(0.0);
    vSpecColor = vec4(0.0);
    vUV0 = vec2(0.5);
    vUV1 = vec2(0.5);
    vFogTC = 1.0;
    vWorldRel = vec3(0.0);
    vNormal = vec3(0.0, 1.0, 0.0);
    vSunCol = vec3(0.0);
    vToSun = vec3(0.0, 1.0, 0.0);
    vLocalTint = vec3(0.0);
}

void main() {
    vSnowRest = vec4(0.0);
    vSnowBody = vec4(0.0);
    vNextFrame = 0.0;
    int n = int(uRing2.x);
    int ix = uStrip.x + gl_InstanceID % uStrip.z;
    int iz = uStrip.y + gl_InstanceID / uStrip.z;
    float sp = uRing.x;
    ivec2 cell = ivec2(floor(uCam.xz / sp)) + ivec2(ix - n / 2, iz - n / 2);
    uint ring = uint(uRing.w * 16.0);
    uint hc = hash2(uint(cell.x) ^ (ring * 0x9e3779b9u), uint(cell.y));
    vec2 base = (vec2(cell) + vec2(u16(hc), u16hi(hc))) * sp;
    float dist = length(base - uCam.xz);
    float range = uRing2.z;
    float inner = uRing.y, outer = uRing.z, band = uRing2.y;
    if (dist > outer || dist > range) { hide(); return; }
    // the rings cross-fade: the near one thins out as the far one thickens
    float keep = (inner > 0.0 ? smoothstep(inner - band, inner, dist) : 1.0) *
                 (outer < range ? 1.0 - smoothstep(outer - band, outer, dist) : 1.0);
    uint hk = hash2(hc, 0x51u);
    if (u16(hk) >= keep) { hide(); return; }
    vec4 gd = gridAt(base);
    float noise = patchNoise(base);
    // thinning out gradually over the far part of its reach, to nothing at
    // the edge, rather than stopping at a line (the owner 12-19)
    float thin = 1.0 - 0.97 * smoothstep(range * 0.4, range, dist);
    float cover = gd.y * (0.65 + 0.55 * noise) * thin;
    // (the season: thinner and shorter in the fall, none in winter)
    float seasonGrass = uWashK.w > 0.5 ? uWashK.z : 1.0;
    cover *= seasonGrass;
    if (u16hi(hk) >= cover) { hide(); return; }
    // grown out of the ground towards the far edge, not popped in
    // (lower and narrower over the whole far half, as the D: drive build
    // had it, the owner 12-20; to nothing over the last tenth)
    float grow = (1.0 - 0.8 * smoothstep(range * 0.5, range, dist)) * (1.0 - smoothstep(range * 0.9, range, dist));
    float height = gd.z * (0.75 + 0.5 * noise) * grow * (0.55 + 0.45 * seasonGrass);
    if (height < 0.02) { hide(); return; }

    // this blade
    uint h1 = hash2(hc, uint(aBlade.x) * 0x27d4eb2du + 1u);
    uint h2 = hash2(h1, 0x165667b1u);
    float a1 = u16(h1), a2 = u16hi(h1), a3 = u16(h2), a4 = u16hi(h2);
    float ang = a1 * 6.2831853;
    // (the clumps' size going smoothly with the distance, the same either side
    // of a ring's edge, not stepping up where one ring hands over to the next;
    // The owner 12-19)
    float clumpScale = mix(1.0, 2.0, smoothstep(range * 0.15, range * 0.85, dist));
    float rr = 0.13 * clumpScale * sqrt(a2);
    vec2 rootW = base + vec2(cos(ang), sin(ang)) * rr;
    float bh = height * (0.6 + 0.7 * a3);
    float face = a4 * 6.2831853;
    vec2 across = vec2(cos(face), sin(face));
    float halfW = (0.012 + 0.014 * a2) * clumpScale * (0.6 + 0.4 * grow);
    vec2 leanDir = rr > 0.01 ? (rootW - base) / rr : vec2(-across.y, across.x);
    float lean = (0.12 + 0.35 * a3) * bh;
    float t = aBlade.y;
    float bend = t * t;

    // wind, as the trees': a lean with the gusts and a flutter
    float ws = length(uWind.xy);
    vec2 dir = ws > 0.05 ? uWind.xy / ws : vec2(0.8, 0.6);
    float phase = dot(rootW, vec2(0.13, 0.09)) * 3.0;
    float time = uCam.w;
    float gust = 0.65 + 0.35 * sin(time * 0.31 + phase * 0.4);
    float flutter = 0.6 + 0.4 * sin(time * 2.6 + phase);
    vec2 offset = leanDir * lean * bend + dir * ((0.05 + 0.03 * min(ws, 12.0)) * bh * gust * flutter * bend);

    vec3 p = vec3(rootW.x - uCam.x, gd.x - 0.04 - uCam.y, rootW.y - uCam.z);
    // thrown flat by the blasts and springing back
    for (int i = 0; i < 4; i++) {
        if (uBlastThrow[i] == 0.0) continue;
        vec2 away = p.xz - uBlastPos[i].xz;
        float d = length(away);
        float reach = uBlastPos[i].w;
        float nearB = 1.0 / (1.0 + (d * d) / (reach * reach));
        offset += (away / max(d, 0.5)) * (uBlastThrow[i] * nearB * bend * 0.15);
    }
    // parted round the soldiers and pressed down under the vehicles
    // (one look-up in a map of them drawn each frame, not a loop over them)
    float press = 0.0;
    if (uPushMap.w > 0.5) {
        vec2 mp = (rootW - uPushMap.xy) * uPushMap.z;
        if (all(greaterThan(mp, vec2(0.0))) && all(lessThan(mp, vec2(1.0)))) {
            vec3 m = textureLod(pushMap, mp, 0.0).rgb;
            offset += (m.rg * 2.0 - 1.0) * (bh * 0.8 * bend);
            press = m.b;
        }
    }
    // a rotor's downwash: blown flat out from under the hub, in gusting
    // rings running outwards, the blades shivering
    if (uWashK.x > 0.0) {
        vec2 away = p.xz - uWash.xz;
        float d = length(away);
        // (grass feels it out to about two rotor diameters, further than the trees)
        float reach = uWash.w * 2.0;
        if (d < reach) {
            float nearW = (1.0 - smoothstep(reach * 0.2, reach, d)) * min(uWashK.x * 1.2, 1.5);
            float ring = 0.5 + 0.5 * sin(d * 0.9 - time * 7.0 + 1.3 * sin(phase));
            offset += (away / max(d, 0.3)) * (nearW * (0.45 + 0.55 * ring) * bh * 1.1 * bend);
            offset += across * (nearW * bh * 0.15 * sin(time * 23.0 + phase * 3.0) * bend);
            press = max(press, nearW * 0.7 * (1.0 - smoothstep(0.0, reach * 0.6, d)));
        }
    }
    float sideW = halfW * pow(1.0 - t, 0.8);
    p.xz += offset + across * sideW * aBlade.z;
    // a bent blade reaches less high
    float lowered = clamp(length(offset) / max(bh, 0.01), 0.0, 0.9);
    p.y += bh * t * (1.0 - 0.45 * lowered * t) * (1.0 - 0.8 * press);

    // lit like the ground it grows on, the face turned to the sun
    vec3 side = normalize(vec3(-across.y, 0.0, across.x));
    vec3 toSun = -uSunDir.xyz;
    if (dot(side, toSun) < 0.0) side = -side;
    vec3 nrm = normalize(side * 0.45 + vec3(0.0, 1.0, 0.0));
    vec3 green = vec3(0.30, 0.37, 0.15);
    vec3 straw = vec3(0.52, 0.47, 0.27);
    vec3 col = mix(green, straw, clamp(gd.w + (a1 - 0.5) * 0.3 + (uWashK.w > 0.5 ? uWashK.y * 0.75 : 0.0), 0.0, 1.0)) * (0.85 + 0.3 * a4);
    col *= mix(0.45, 1.1, t); // darker in among the stems
    // ambient here, the sun per pixel (where the shadow maps say it reaches)
    vColor = vec4(clamp(col * uAmb.rgb * uSunEn.x * uSunEn.z, 0.0, 1.0), 1.0);
    vNormal = nrm;
    vSunCol = col * uSunDif.rgb * uSunEn.x * uSunEn.y;
    vToSun = toSun;
    vLocalTint = col; // lamps and headlights light the blades too
    vSpecColor = vec4(0.0);
    vUV0 = vec2(0.5);
    vUV1 = vec2(0.5);
    float fd = length(p);
    float fog = clamp(1.0 - (fd - uFog.x) * uFog.y, 0.0, 1.0);
    vFogTC = uFog.z > 0.5 ? fog : 1.0;
    vWorldRel = p;
    gl_Position = uProj * (uView * vec4(p, 1.0));
}
)";

struct ClumpMesh
{
    int firstIndex = 0;
    int indexCount = 0;
};

struct GrassGL
{
    void* context = nullptr;
    GLuint prog = 0;
    GLuint vao = 0, vbo = 0, ebo = 0;
    GLuint gridTex = 0;
    int gridSize = 0;
    unsigned gridVersion = ~0u;
    ClumpMesh nearMesh, farMesh;
    bool failed = false;
    GLint locProj = -1, locView = -1, locCam = -1, locGrid = -1, locRing = -1, locRing2 = -1, locStrip = -1, locSunDir = -1,
          locSunEn = -1, locSunDif = -1, locAmb = -1, locFog = -1, locWind = -1, locBlastPos = -1, locBlastThrow = -1,
          locGridTex = -1, locPushMap = -1, locWash = -1, locWashK = -1;
    GLuint pushTex = 0;
};
GrassGL s_grass;

// blades x segments, as (blade, t, side) vertices and triangles
void AppendClump(std::vector<float>& verts, std::vector<unsigned>& idx, int blades, int segments, ClumpMesh& out)
{
    out.firstIndex = static_cast<int>(idx.size());
    for (int b = 0; b < blades; b++)
    {
        const unsigned first = static_cast<unsigned>(verts.size() / 3);
        for (int s = 0; s <= segments; s++)
        {
            const float t = static_cast<float>(s) / segments;
            for (int side = -1; side <= 1; side += 2)
            {
                verts.push_back(static_cast<float>(b));
                verts.push_back(t);
                verts.push_back(static_cast<float>(side));
            }
        }
        for (int s = 0; s < segments; s++)
        {
            const unsigned v0 = first + s * 2, v1 = v0 + 1, v2 = v0 + 2, v3 = v0 + 3;
            idx.insert(idx.end(), {v0, v1, v2, v1, v3, v2});
        }
    }
    out.indexCount = static_cast<int>(idx.size()) - out.firstIndex;
}

} // namespace

void EngineGL33::DrawGrass(const GrassFrame& frame)
{
    // (not IsIn3DPass(): a 2D draw earlier in the frame, such as a muzzle
    // flash or a blast's, leaves the pass marked as screen space, and all the
    // grass was gone for as long as the flashes went on; as with the rain, the
    // camera and projection are the frame's own, whatever the pass)
    if (!frame.texels || frame.size < 2 || frame.range <= 1)
    {
        return;
    }
    if (s_grass.context != _glContext)
    {
        // a new context (startup, a device reset): its objects anew. The old
        // context's went with it.
        s_grass = GrassGL{};
        s_grass.context = _glContext;
    }
    if (s_grass.failed)
    {
        return;
    }

    GLint prevProg = 0, prevVAO = 0, prevArrayBuf = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArrayBuf);

    if (!s_grass.prog)
    {
        s_grass.prog = LinkWithNormalPixelShader(kGrassVS, "vsGrass");
        if (!s_grass.prog)
        {
            LOG_ERROR(Graphics, "GL33: grass shader failed; grass off");
            s_grass.failed = true;
            return;
        }
        const GLuint p = s_grass.prog;
        s_grass.locProj = glGetUniformLocation(p, "uProj");
        s_grass.locView = glGetUniformLocation(p, "uView");
        s_grass.locCam = glGetUniformLocation(p, "uCam");
        s_grass.locGrid = glGetUniformLocation(p, "uGrid");
        s_grass.locRing = glGetUniformLocation(p, "uRing");
        s_grass.locRing2 = glGetUniformLocation(p, "uRing2");
        s_grass.locStrip = glGetUniformLocation(p, "uStrip");
        s_grass.locSunDir = glGetUniformLocation(p, "uSunDir");
        s_grass.locSunEn = glGetUniformLocation(p, "uSunEn");
        s_grass.locSunDif = glGetUniformLocation(p, "uSunDif");
        s_grass.locAmb = glGetUniformLocation(p, "uAmb");
        s_grass.locFog = glGetUniformLocation(p, "uFog");
        s_grass.locWind = glGetUniformLocation(p, "uWind");
        s_grass.locBlastPos = glGetUniformLocation(p, "uBlastPos");
        s_grass.locBlastThrow = glGetUniformLocation(p, "uBlastThrow");
        s_grass.locPushMap = glGetUniformLocation(p, "uPushMap");
        if (const GLint pm = glGetUniformLocation(p, "pushMap"); pm >= 0)
        {
            glUseProgram(p);
            glUniform1i(pm, 13);
        }
        s_grass.locWash = glGetUniformLocation(p, "uWash");
        s_grass.locWashK = glGetUniformLocation(p, "uWashK");
        s_grass.locGridTex = glGetUniformLocation(p, "grid");
        glUseProgram(p);
        if (s_grass.locGridTex >= 0)
            glUniform1i(s_grass.locGridTex, 3);

        std::vector<float> verts;
        std::vector<unsigned> idx;
        AppendClump(verts, idx, 9, 4, s_grass.nearMesh);
        AppendClump(verts, idx, 7, 2, s_grass.farMesh);
        glGenVertexArrays(1, &s_grass.vao);
        GL33Bind::Vao(s_grass.vao);
        glGenBuffers(1, &s_grass.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, s_grass.vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)), verts.data(),
                     GL_STATIC_DRAW);
        glGenBuffers(1, &s_grass.ebo);
        Poseidon::render::ibo::BindOnActiveVao(s_grass.ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * sizeof(unsigned)), idx.data(),
                     GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
        LOG_INFO(Graphics, "GL33: grass ready ({} + {} triangles a clump)", s_grass.nearMesh.indexCount / 3,
                 s_grass.farMesh.indexCount / 3);
    }

    // the ground grid, when it changed
    if (!s_grass.gridTex)
    {
        glGenTextures(1, &s_grass.gridTex);
    }
    GL33Bind::Tex2D(3, s_grass.gridTex);
    if (s_grass.gridVersion != frame.version || s_grass.gridSize != frame.size)
    {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, frame.size, frame.size, 0, GL_RGBA, GL_FLOAT, frame.texels);
        s_grass.gridVersion = frame.version;
        s_grass.gridSize = frame.size;
    }
    // the sun's shadow maps where the lit shader looks for them
    if (_shadowTuning.enabled && _shadowMapActive && _shadowMapTex)
    {
        GL33Bind::ActiveUnit(2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, _shadowMapTex);
    }
    // blades are coloured by the vertex: a white texture under them
    GL33Bind::Tex2D(0, _fallbackWhiteTex);
    GL33Bind::ActiveUnit(0);

    // the pixel shader's constants for grass: no alpha test, no tint, not warm
    float savedPS[kPSConstantFloats];
    SavePSConstants(savedPS);
    float ps[kPSConstantFloats];
    std::memcpy(ps, savedPS, sizeof(ps));
    const float noAlpha[4] = {0, 0, 0, 0}, white[4] = {1, 1, 1, 1};
    std::memcpy(ps + PSConstants::SlotAlphaRef * 4, noAlpha, 16);
    std::memcpy(ps + PSConstants::SlotConstColor * 4, white, 16);
    // shadowed like the ground under it, whatever pass drew last
    ps[2 * 4] = _shadowReceive ? 1.0f : 0.0f;
    ps[31 * 4] = 0; // blades: no relief
    ps[31 * 4 + 1] = 2.0f * Poseidon::TextureBump::kThermalGrass; // (the FLIR: grass)
    ps[31 * 4 + 2] = 0; // (not metal or glass: the rain wets it, whatever drew last)
    ps[31 * 4 + 3] = 0;
    ps[PSConstants::SlotThermal * 4 + 0] = 0;
    ps[PSConstants::SlotThermal * 4 + 1] = ThermalScene() ? 1.0f : 0.0f;
    ps[PSConstants::SlotThermal * 4 + 3] = 1;
    // (the season's per-object constant: the blades take no snow; GpSeasonGrass
    // leaves their white texture be, the vertex shader browns them)
    ps[6 * 4 + 0] = 0, ps[6 * 4 + 1] = 0, ps[6 * 4 + 2] = 0, ps[6 * 4 + 3] = 1;
    LoadPSConstants(ps);
    // the lamps near the camera, not whichever object was drawn last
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

    glUseProgram(s_grass.prog);
    glUniformMatrix4fv(s_grass.locProj, 1, GL_FALSE, reinterpret_cast<const float*>(&_frameState.projection));
    glUniformMatrix4fv(s_grass.locView, 1, GL_FALSE, reinterpret_cast<const float*>(&_frameState.view));
    glUniform4f(s_grass.locCam, _frameState.cameraPos[0], _frameState.cameraPos[1], _frameState.cameraPos[2],
                _swayScene[2]);
    glUniform4f(s_grass.locGrid, frame.originX, frame.originZ, frame.cell, static_cast<float>(frame.size));
    glUniform4fv(s_grass.locSunDir, 1, _frameState.sunDir);
    // (the blades took the full sun per pixel and came out lighter than the
    // CPU-lit ground they grow on; GHOSTPOINT_GRASS_LIGHT="sun,ambient" to tune)
    static float grassLight[2] = {0.5f, 0.8f};
    static const bool grassLightRead = [] {
        if (const char* e = std::getenv("GHOSTPOINT_GRASS_LIGHT"))
            std::sscanf(e, "%f,%f", &grassLight[0], &grassLight[1]);
        return true;
    }();
    (void)grassLightRead;
    glUniform4f(s_grass.locSunEn, _frameState.sunEnabled ? 1.0f : 0.0f, grassLight[0], grassLight[1], 0);
    glUniform4f(s_grass.locSunDif, frame.sunDiffuse[0], frame.sunDiffuse[1], frame.sunDiffuse[2], 0);
    glUniform4f(s_grass.locAmb, frame.ambient[0], frame.ambient[1], frame.ambient[2], 0);
    glUniform4fv(s_grass.locFog, 1, _frameState.fogParams);
    glUniform4f(s_grass.locWind, _swayScene[0], _swayScene[1], 0, 0);
    // how far a blade may be blown or pushed from its cell (m)
    float lean = 2.0f;
    {
        float pos[16] = {}, thrown[4] = {};
        for (int i = 0; i < VegetationBlasts; i++)
        {
            const VegetationBlast& b = _blasts[i];
            const float age = _swayScene[2] - b.time;
            pos[i * 4 + 0] = b.x - _frameState.cameraPos[0];
            pos[i * 4 + 1] = b.y - _frameState.cameraPos[1];
            pos[i * 4 + 2] = b.z - _frameState.cameraPos[2];
            pos[i * 4 + 3] = std::max(b.reach, 0.1f);
            thrown[i] = age >= 0 && age < 4 ? b.throwTop * std::exp(-age * 1.3f) * std::cos(age * 6.0f) : 0.0f;
            lean += std::fabs(thrown[i]) * 0.15f;
        }
        glUniform4fv(s_grass.locBlastPos, 4, pos);
        glUniform4fv(s_grass.locBlastThrow, 1, thrown);
    }
    {
        // the soldiers and vehicles in it, and a rotor's downwash
        // drawn into a 256 x 256 map, 0.4 m a texel, round the camera
        constexpr int N = 256;
        constexpr float cell = 0.4f;
        static std::vector<float> acc(N * N * 3);
        static std::vector<unsigned char> texels(N * N * 4);
        const float ox = std::floor(_frameState.cameraPos[0] / cell) * cell - N * cell * 0.5f;
        const float oz = std::floor(_frameState.cameraPos[2] / cell) * cell - N * cell * 0.5f;
        const int n = std::min(frame.pusherCount, Engine::GrassFrame::MaxPushers);
        static bool wasEmpty = false;
        if (n > 0 || !wasEmpty)
        {
            std::fill(acc.begin(), acc.end(), 0.0f);
            for (int i = 0; i < n; i++)
            {
                const float* q = frame.pushers[i];
                const float R = q[3], reach = R * 1.8f;
                const int x0 = std::max(0, static_cast<int>((q[0] - reach - ox) / cell)),
                          x1 = std::min(N - 1, static_cast<int>((q[0] + reach - ox) / cell) + 1);
                const int z0 = std::max(0, static_cast<int>((q[2] - reach - oz) / cell)),
                          z1 = std::min(N - 1, static_cast<int>((q[2] + reach - oz) / cell) + 1);
                for (int z = z0; z <= z1; z++)
                    for (int x = x0; x <= x1; x++)
                    {
                        const float dx = ox + (x + 0.5f) * cell - q[0], dz = oz + (z + 0.5f) * cell - q[2];
                        const float d = std::sqrt(dx * dx + dz * dz);
                        if (d > reach)
                            continue;
                        float s = std::clamp((d - R * 0.6f) / (reach - R * 0.6f), 0.0f, 1.0f);
                        const float inf = 1.0f - s * s * (3.0f - 2.0f * s);
                        float* a = &acc[(z * N + x) * 3];
                        const float id = 1.0f / std::max(d, 0.05f);
                        a[0] += dx * id * inf, a[1] += dz * id * inf;
                        a[2] = std::max(a[2], inf * q[4]);
                    }
            }
            for (int i = 0; i < N * N; i++)
            {
                float vx = acc[i * 3], vz = acc[i * 3 + 1];
                const float l = std::sqrt(vx * vx + vz * vz);
                if (l > 1.0f)
                    vx /= l, vz /= l;
                texels[i * 4 + 0] = static_cast<unsigned char>(std::lround((vx * 0.5f + 0.5f) * 255.0f));
                texels[i * 4 + 1] = static_cast<unsigned char>(std::lround((vz * 0.5f + 0.5f) * 255.0f));
                texels[i * 4 + 2] = static_cast<unsigned char>(std::lround(acc[i * 3 + 2] * 255.0f));
                texels[i * 4 + 3] = 255;
            }
            GL33Bind::ActiveUnit(0);
            glActiveTexture(GL_TEXTURE13);
            if (!s_grass.pushTex)
            {
                glGenTextures(1, &s_grass.pushTex);
                glBindTexture(GL_TEXTURE_2D, s_grass.pushTex);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, N, N, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }
            glBindTexture(GL_TEXTURE_2D, s_grass.pushTex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, N, N, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
            glActiveTexture(GL_TEXTURE0);
            wasEmpty = n == 0;
        }
        // (texel centres at ox + (i + 0.5) cell)
        glUniform4f(s_grass.locPushMap, ox, oz, 1.0f / (N * cell), n > 0 && s_grass.pushTex ? 1.0f : 0.0f);
        if (s_grass.pushTex)
        {
            GL33Bind::ActiveUnit(0);
            glActiveTexture(GL_TEXTURE13);
            glBindTexture(GL_TEXTURE_2D, s_grass.pushTex);
            glActiveTexture(GL_TEXTURE0);
        }
        const VegetationBlast& d = _downwash;
        const bool blowing = _swayScene[2] - d.time < 0.3f && d.throwTop > 0;
        glUniform4f(s_grass.locWash, d.x - _frameState.cameraPos[0], d.y - _frameState.cameraPos[1],
                    d.z - _frameState.cameraPos[2], std::max(d.reach, 1.0f));
        const Poseidon::SeasonState& season = Poseidon::Season();
        glUniform4f(s_grass.locWashK, blowing ? d.throwTop : 0.0f, season.grassDry, season.grass, season.on ? 1.0f : 0.0f);
        static const bool dbgWash = std::getenv("GPDBG_WASH") != nullptr;
        static float dbgNext = 0;
        if (dbgWash && _swayScene[2] >= dbgNext)
        {
            dbgNext = _swayScene[2] + 1.0f;
            LOG_INFO(Graphics, "GPDBG wash: blowing {} push {:.2f} reach {:.1f} at {:.1f} m from camera, age {:.2f}",
                     blowing, d.throwTop, d.reach,
                     std::sqrt(Square(d.x - _frameState.cameraPos[0]) + Square(d.z - _frameState.cameraPos[2])),
                     _swayScene[2] - d.time);
        }
    }

    // opaque, both faces, depth-tested and written
    const GLboolean a2c = glIsEnabled(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    render::depthstencil::Normal(_hasStencilBuffer);
    render::blend::Opaque();
    render::cull::None();
    GL33Bind::Vao(s_grass.vao);

    const float range = frame.range;
    const float nearOuter = std::max(12.0f, range * 0.4f);
    // (a wider hand-over between the rings at long reaches: no visible edge)
    const float band = std::max(4.0f, range * 0.08f);
    struct Ring
    {
        const ClumpMesh* mesh;
        float spacing, inner, outer, scale;
    };
    // past ~60% of the range the grass is thinning out anyway: a third ring of
    // sparser, bigger clumps there keeps the longer reach cheap
    const float midOuter = std::max(nearOuter, range * 0.6f);
    const Ring rings[3] = {{&s_grass.nearMesh, 0.25f, 0.0f, std::min(nearOuter, range), 1.0f},
                           {&s_grass.farMesh, 0.45f, nearOuter, std::min(midOuter, range), 1.4f},
                           {&s_grass.farMesh, 0.8f, midOuter, range, 2.0f}};
    for (const Ring& r : rings)
    {
        if (r.outer <= r.inner)
        {
            continue;
        }
        const int side = static_cast<int>(std::ceil(2.0f * r.outer / r.spacing)) + 2;
        glUniform4f(s_grass.locRing, r.spacing, r.inner, r.outer, r.scale);
        glUniform4f(s_grass.locRing2, static_cast<float>(side), band, range, 0);
        // (only the cells in view that can have grass: the shader finds that out
        // clump by clump, after running all their vertices)
        static const bool drawAll = std::getenv("GPDBG_GRASS_ALL") != nullptr; // tests: every cell, as before
        static std::vector<Poseidon::GrassStrips::Strip> strips;
        if (drawAll)
        {
            strips.assign(1, {0, 0, side, side});
        }
        else
        {
            Poseidon::GrassStrips::Ring ring{};
            std::copy_n(_frameState.cameraPos, 3, ring.camera);
            ring.view = reinterpret_cast<const float*>(&_frameState.view);
            ring.proj = reinterpret_cast<const float*>(&_frameState.projection);
            ring.texels = frame.texels, ring.size = frame.size;
            ring.originX = frame.originX, ring.originZ = frame.originZ, ring.cell = frame.cell;
            ring.spacing = r.spacing, ring.side = side, ring.lean = lean;
            ring.inner = r.inner > 0 ? r.inner - band : 0.0f, ring.outer = r.outer;
            Poseidon::GrassStrips::Find(ring, strips);
        }
        for (const auto& s : strips)
        {
            glUniform4i(s_grass.locStrip, s.x0, s.z0, s.w, 0);
            glDrawElementsInstanced(
                GL_TRIANGLES, r.mesh->indexCount, GL_UNSIGNED_INT,
                reinterpret_cast<const void*>(static_cast<uintptr_t>(r.mesh->firstIndex) * sizeof(unsigned)), s.w * s.h);
        }
    }

    // back as it was
    if (a2c)
        glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    glUseProgram(static_cast<GLuint>(prevProg));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(prevArrayBuf));
    GL33Bind::Vao(static_cast<GLuint>(prevVAO));
    LoadPSConstants(savedPS);
    InvalidatePipelineCache();
}
