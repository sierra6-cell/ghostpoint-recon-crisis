#include <PoseidonGL33/EngineGL33.hpp>
#include <Poseidon/Graphics/Core/GLPipelineState.hpp>
#include <Poseidon/Graphics/Core/MatrixConversion.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>

void EngineGL33::PrepareMesh(const Poseidon::render::LegacySpec& /*spec*/)
{
    BeginScreenPass();
    ChangeClipPlanes();
}

void EngineGL33::BeginMesh(TLVertexTable& mesh, const Poseidon::render::LegacySpec& /*spec*/)
{
    BeginScreenPass();
    _mesh = &mesh;

    AddVertices(mesh.VertexData(), mesh.NVertex());
}

void EngineGL33::EndMesh(TLVertexTable& mesh)
{
    _mesh = nullptr;
}

void EngineGL33::UpdateProjection()
{
    if (IsIn3DPass())
    {
        // Flush is the load-bearing step: pending draws must commit with the old
        // projection before the change. (_drawItems is the per-frame draw recording
        // the flush appends to — not a pending-draw count — so it is legitimately
        // non-empty mid-pass.)
        FlushAndFreeAllQueues(_queueNo, true);
        Camera* camera = GScene->GetCamera();
        int projBias = _canZBias ? 0 : _bias;
        ConvertProjectionMatrix(_frameState.projection, camera->ProjectionNormal(), projBias);
        UploadVSProjection(_frameState);
    }
}

void EngineGL33::SetDepthOnly(bool on)
{
    if (on == _depthOnly)
    {
        return;
    }
    FlushAndFreeAllQueues(_queueNo, true); // (what waits keeps its colour)
    _depthOnly = on;
    Poseidon::render::pipeline::SetColorMask(!on);
    // (each model sets this for itself; the sprites of the sky, drawn next, don't)
    _psConstants.objFade[2] = on ? 1.0f : 0.0f;
    UploadPSConstant(PSConstants::SlotObjFade, _psConstants.objFade);
}

bool EngineGL33::FoldsOnGround() const
{
    static const bool off = std::getenv("GPDBG_CPU_FOLD") != nullptr; // tests: bent point by point, as before
    return !off;
}

// (in the matrix's last row, else 0 0 0 1: the vertex shader takes them out)
static void PutFold(GfxMatrix& m, float rise, double line, const float cameraPos[3], float own)
{
    m._14 = rise;
    m._24 = rise != 0 ? static_cast<float>(line - cameraPos[0] - cameraPos[2]) : 0.0f;
    m._34 = own;
}

bool EngineGL33::InstancedRunAdd(const Matrix4& modelToWorld, float rise, double line, float own)
{
    if (_instPending >= 256)
        return false;
    GfxMatrix& m = _instArray[_instPending];
    ConvertMatrix(m, modelToWorld);
    m._41 -= _frameState.cameraPos[0];
    m._42 -= _frameState.cameraPos[1];
    m._43 -= _frameState.cameraPos[2];
    PutFold(m, rise, line, _frameState.cameraPos, own);
    ++_instPending;
    return true;
}

void EngineGL33::BeginInstancedRunUpload()
{
    UploadWorldInstances(reinterpret_cast<const float*>(_instArray), _instPending);
    BeginInstancedRun(_instPending);
}

void EngineGL33::PrepareMeshTL(const LightList& lights, const Matrix4& modelToWorld, const Poseidon::render::LegacySpec& spec)
{
    FlushAndFreeAllQueues(_queueNo, true);
    BeginPass(SpecToPassId(spec));
    PrepareMeshTLImpl(_frameState, modelToWorld, spec);
}

void EngineGL33::PrepareMeshTLImpl(const FrameState& frame, const Matrix4& modelToWorld, const Poseidon::render::LegacySpec& spec)
{
    EnableSunLight(!Poseidon::render::Has(spec.material, Poseidon::render::Material::DisableSun));
    ChangeClipPlanes();

    GfxMatrix worldMatrix;
    ConvertMatrix(worldMatrix, modelToWorld);
    // Camera-relative rendering
    worldMatrix._41 -= frame.cameraPos[0];
    worldMatrix._42 -= frame.cameraPos[1];
    worldMatrix._43 -= frame.cameraPos[2];
    worldMatrix._41 += _meshCorrection[0];
    worldMatrix._42 += _meshCorrection[1];
    worldMatrix._43 += _meshCorrection[2];
    PutFold(worldMatrix, _drawFoldRise, _drawFoldLine, frame.cameraPos, 0);

    _currentDrawItem = DrawItem{};
    _currentDrawItem.worldMatrix = worldMatrix;
    _currentDrawItem.specFlags = spec;
    _currentDrawItem.bias = _bias;

    UploadObjectConstants(_currentDrawItem);
    // vegetation's sway: what is drawn, and the scene's (the wind, the time, the
    // camera, the last blasts each thrown as far as its spring-back has it now)
    {
        float scene[28] = {};
        scene[0] = _swayScene[0], scene[1] = _swayScene[1], scene[2] = _swayScene[2];
        scene[4] = frame.cameraPos[0], scene[5] = frame.cameraPos[1], scene[6] = frame.cameraPos[2];
        for (int i = 0; i < VegetationBlasts; i++)
        {
            const VegetationBlast& b = _blasts[i];
            const float age = _swayScene[2] - b.time;
            scene[8 + i * 4] = b.x - frame.cameraPos[0];
            scene[9 + i * 4] = b.y - frame.cameraPos[1];
            scene[10 + i * 4] = b.z - frame.cameraPos[2];
            scene[11 + i * 4] = b.reach;
            scene[24 + i] = age >= 0 && age < 4 ? b.throwTop * std::exp(-age * 1.3f) * std::cos(age * 6.0f) : 0.0f;
        }
        // (the last slot: a rotor's downwash, held out while it blows, buffeting)
        if (const VegetationBlast& d = _downwash; _swayScene[2] - d.time < 0.3f && d.throwTop > 0)
        {
            const int i = VegetationBlasts - 1;
            const float t = _swayScene[2];
            scene[8 + i * 4] = d.x - frame.cameraPos[0];
            scene[9 + i * 4] = d.y - frame.cameraPos[1];
            scene[10 + i * 4] = d.z - frame.cameraPos[2];
            scene[11 + i * 4] = d.reach;
            scene[24 + i] = d.throwTop * (0.8f + 0.12f * std::sin(t * 11.0f) + 0.08f * std::sin(t * 23.0f + 1.3f));
        }
        UploadVSSway(_drawSway, scene);
        UploadVSCloth(_drawCloth);
    }
    // its hot spots (FLIR): camera-relative, a's then b's
    {
        float hot[24] = {};
        for (int i = 0; i < 3; i++)
        {
            const float* h = _drawHot + i * 8;
            if (h[7] == 0)
            {
                continue;
            }
            hot[i * 4 + 0] = h[0] - frame.cameraPos[0];
            hot[i * 4 + 1] = h[1] - frame.cameraPos[1];
            hot[i * 4 + 2] = h[2] - frame.cameraPos[2];
            hot[i * 4 + 3] = h[3];
            hot[12 + i * 4 + 0] = h[4] - frame.cameraPos[0];
            hot[12 + i * 4 + 1] = h[5] - frame.cameraPos[1];
            hot[12 + i * 4 + 2] = h[6] - frame.cameraPos[2];
            hot[12 + i * 4 + 3] = h[7];
        }
        UploadVSHot(hot);
    }

    // IsColored objects carry their opacity + fade in the scene constant colour;
    // mirror the software path (TransLight.cpp) or they render at texture alpha.
    float constColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    if (GScene && Poseidon::render::Has(spec.routing, Poseidon::render::Routing::IsColored))
    {
        ColorVal cc = GScene->GetConstantColor();
        constColor[0] = cc.R();
        constColor[1] = cc.G();
        constColor[2] = cc.B();
        constColor[3] = cc.A();
    }
    if (memcmp(constColor, _psConstants.constColor, sizeof(constColor)) != 0)
    {
        memcpy(_psConstants.constColor, constColor, sizeof(constColor));
        UploadPSConstant(PSConstants::SlotConstColor, _psConstants.constColor);
    }
    // (an object near the end of its range: dissolving)
    const float objFade[4] = {0.88f * _objectRange, _objectRange, _depthOnly ? 1.0f : 0.0f, 0.0f};
    if (memcmp(objFade, _psConstants.objFade, sizeof(objFade)) != 0)
    {
        memcpy(_psConstants.objFade, objFade, sizeof(objFade));
        UploadPSConstant(PSConstants::SlotObjFade, _psConstants.objFade);
    }
    // the season: its kind of tree, its own number, the snow it takes
    UploadSeasonObject(_drawSeason);
    UploadSeasonObject2(_drawSeason2);
    // FLIR: what is drawn, its heat
    const bool thermalOn = ThermalScene();
    // (z: it stands still, so the rain may streak down it; not through the FLIR,
    // where z = 1 means a sight's overlay drawn inverted)
    const float thermal[4] = {thermalOn ? _drawHeat : 0.0f, thermalOn ? 1.0f : 0.0f,
                              !thermalOn && _drawStatic ? 1.0f : 0.0f, 1.0f};
    if (memcmp(thermal, _psConstants.thermal, sizeof(thermal)) != 0)
    {
        memcpy(_psConstants.thermal, thermal, sizeof(thermal));
        UploadPSConstant(PSConstants::SlotThermal, _psConstants.thermal);
    }
}

// the season's per-object constant (c6): the grass shader uses the slot too
void EngineGL33::UploadSeasonObject(const float v[4])
{
    if (memcmp(v, _seasonObjSent, sizeof(_seasonObjSent)) != 0)
    {
        memcpy(_seasonObjSent, v, sizeof(_seasonObjSent));
        UploadPSConstant(6, _seasonObjSent);
    }
}

// and its dirt (c5): the grass shader's grassCoef1 slot
void EngineGL33::UploadSeasonObject2(const float v[4])
{
    if (memcmp(v, _seasonObj2Sent, sizeof(_seasonObj2Sent)) != 0)
    {
        memcpy(_seasonObj2Sent, v, sizeof(_seasonObj2Sent));
        UploadPSConstant(5, _seasonObj2Sent);
    }
}

// a section's warmth against its object's (FLIR: a track's links cooler)
void EngineGL33::SetSectionHeat(float factor)
{
    if (_psConstants.thermal[3] != factor)
    {
        _psConstants.thermal[3] = factor;
        UploadPSConstant(PSConstants::SlotThermal, _psConstants.thermal);
    }
}

void EngineGL33::SetFlatHeat(float heat)
{
    if (!ThermalScene())
        return;
    BeginScreenPass(); // (it sets none)
    FlushAndFreeAllQueues(_queueNo, true); // (what is queued keeps its own)
    const float thermal[4] = {heat, 1.0f, 0.0f, 1.0f};
    memcpy(_psConstants.thermal, thermal, sizeof(thermal));
    UploadPSConstant(PSConstants::SlotThermal, _psConstants.thermal);
}

void EngineGL33::BeginMeshTL(const Shape& sMesh, int spec, bool dynamic)
{
    sMesh.GetVertexBuffer()->Update(sMesh, dynamic);
}

void EngineGL33::EndMeshTL(const Shape& sMesh)
{
    ClearLights();
}
