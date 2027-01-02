#ifdef _MSC_VER
#pragma once
#endif

#ifndef __ENGINE_HPP
#define __ENGINE_HPP

#include <Poseidon/Core/Types.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Graphics/Rendering/Colors.hpp>
#include <Poseidon/Graphics/Rendering/Draw/Font.hpp>
#include <Poseidon/Graphics/Rendering/RenderFlags.hpp>
#include <Poseidon/Graphics/Rendering/RenderPassDescriptor.hpp>
#include <Poseidon/Graphics/Rendering/Shape/ClipShape.hpp>
#include <Poseidon/Graphics/Rendering/Font/Pactext.hpp>
#include <Poseidon/Graphics/IGraphicsEngine.hpp>

#include <Poseidon/Foundation/Containers/Array.hpp>
#include <memory>
#include <string>
#include <vector>

#include <Poseidon/Graphics/Core/RenderState.hpp> // DrawItem (for GetRecordedDraws())

// Forward-decl for `EmitDraw` — the frame layer's `Draw` value (full param-pack
// for `glDrawElements`).  Keeps the frame-layer header out of the Core
// base; the GL33 override pulls it in `.cpp`.

namespace Poseidon
{
class LightList;

// Night vision: where unlit ground sits (of full brightness) before the
// goggles' shader brings the picture up by 1 / this, the room left for lights.
constexpr float NightVisionHeadroom = 0.42f;


// Per-frame draw-call counter — incremented at the GL emission seams,
// consumed + reset by World::Simulate's FrameProfiler EndFrame.
extern int gPerfDrawCalls;
namespace render
{
namespace frame
{
struct Draw;
}
} // namespace render

class Counter
{
  private:
    int _count;

  public:
    Counter() { _count = 0; }
    void operator+=(int a) { _count += a; }
    operator int() const { return _count; }
    void Reset() { _count = 0; }
    int Count() const { return _count; }
};

#define PERF_STATS 1

struct TextInfo
{
    int _handle;
    DWORD _hideTime;
    Ref<Font> _font;
    PackedColor _color;
    float _size;      // size - relative to default size
    float _x, _y;     // relative position
    Temp<char> _text; // remmember text

    TextInfo() {}
    TextInfo(int handle, Engine* engine, DWORD hideTime, Font* font, PackedColor color, float size, float x, float y,
             const char* text);
    TextInfo(const TextInfo& src);
    TextInfo& operator=(const TextInfo& src);
};

struct Draw2DPars
{
    MipInfo mip; // which texture
    PackedColor colorTL, colorTR, colorBL, colorBR;
    void SetColor(PackedColor c) { colorTL = colorTR = colorBL = colorBR = c; }
    int spec;                 // which specflags are used
    float uTL, vTL, uTR, vTR; // u,v range
    float uBL, vBL, uBR, vBR; // u,v range
    void SetU(float u0, float u1) { uTL = uBL = u0, uTR = uBR = u1; }
    void SetV(float v0, float v1) { vTL = vTR = v0, vBL = vBR = v1; }
    void Init();
};

} // namespace Poseidon
#include <Poseidon/Foundation/Strings/Mbcs.hpp>
namespace Poseidon
{

class FontCache
{
    // remmember chars to avoid loading/unloading too often
    struct CachedChar
    {
        Ref<Texture> _texture;
        Font* _font; // will be removed when font is destroyed
        RStringB _c;
    };

    AutoArray<CachedChar> _lastChars;
    RefArray<Font> _fonts;

  public:
    Font* Load(FontID id);
    Texture* Load(Font* font, RStringB name);
    void RemoveFont(Font* font);
    void Clear();
    // Re-resolve each cached Font's FreeType renderer pointer against the
    // active mapping table.  Used by the SCROLL LOCK debug toggle so existing
    // Font instances pick up the swapped renderer without dangling.
    void RefreshAllFonts();
};

struct ResolutionInfo
{
    int w, h, bpp;
    bool operator==(const ResolutionInfo& info) const { return w == info.w && h == info.h && bpp == info.bpp; }
};

struct MonitorInfo
{
    int index;    // SDL display ID / index
    RString name; // Friendly name from the OS (e.g. "DELL U2723QE")
    int w, h;     // Native resolution (current desktop mode)
    int refresh;  // Current refresh rate
};

} // namespace Poseidon
#include <Poseidon/Graphics/Shared/WindowMode.hpp>
namespace Poseidon
{

const int DefSpecFlags2D = NoZBuf | IsAlpha | ClampU | ClampV | IsAlphaFog;

struct Char3DContext
{
    Vector3 dir;
    Vector3 up;
    Font* font;
    Object* obj;
    float z2;
    float x1c;
    float x2c;
    float y1c;
    float y2c;
    ClipFlags clip;
    int spec;
};

//! logical viewport (viewport containing usefull information) settings
struct AspectSettings
{
    //@{ wide screen settings (ratio world to screen)
    float leftFOV = 1.0f;
    float topFOV = 0.75f;
    //}@
    //@{ 2D UI region settings (0..1 range)
    float uiTopLeftX = 0.0f, uiTopLeftY = 0.0f;
    float uiBottomRightX = 1.0f, uiBottomRightY = 1.0f;
    //@}
    //@{ 3D world render rect as fractions of the full window.  Default
    // (0,0,1,1) = full window.  A centered sub-rect crops the world
    // (pillarbox / manual noodle); the FOV matches its aspect so objects
    // keep their size, and the periphery is left black.
    float worldLeft = 0.0f;
    float worldTop = 0.0f;
    float worldRight = 1.0f;
    float worldBottom = 1.0f;
    //@}
};

//@{
/*!\name 2D coordinate system
Various systems of 2D coordinates.
*/

//! position of point on screen in pixels (absolute)
/*!
Onscreen range: x = <0,GEngine-Width()), y = <0,GEngine->Height())
*/
struct Point2DAbs
{
    float x, y;
    Point2DAbs() {}
    Point2DAbs(float xx, float yy) : x(xx), y(yy) {}
};

//! 2d rectangle
struct Rect2DAbs
{
    float x, y, w, h; // rectangle
    Rect2DAbs() {}
    Rect2DAbs(float xx, float yy, float ww, float hh) { x = xx, y = yy, w = ww, h = hh; }
    Rect2DAbs(const Point2DAbs& pos, float ww, float hh) { x = pos.x, y = pos.y, w = ww, h = hh; }
};
struct Line2DAbs
{
    Point2DAbs beg, end;
    Line2DAbs() {}
    Line2DAbs(float x0, float y0, float x1, float y1) { beg.x = x0, beg.y = y0, end.x = x1, end.y = y1; }
};
//! uses same coordinate system as Point2DPixel and Rect2DPixel
struct Vertex2DAbs : Point2DAbs
{
    float z, w;        // screen coordinates
    float u, v;        // texture coordinates
    PackedColor color; // color

    Vertex2DAbs() { z = 0.5f, w = 1.0f; }
};

//! default clipping rectangle
extern Rect2DAbs Rect2DClipAbs;

//! position of point in viewport in pixels
/*!
Insideviewport range: x = <0,GEngine->Width2D()), y = <0,GEngine->Height2D())
*/
struct Point2DPixel
{
    float x, y;
    Point2DPixel() {}
    Point2DPixel(float xx, float yy) : x(xx), y(yy) {}
};
//! position of rectangle in viewport in pixels
struct Rect2DPixel
{
    float x, y, w, h; // rectangle
    Rect2DPixel() {}
    Rect2DPixel(float xx, float yy, float ww, float hh) { x = xx, y = yy, w = ww, h = hh; }
};

struct Line2DPixel
{
    Point2DPixel beg, end;
    Line2DPixel() {}
    Line2DPixel(float x0, float y0, float x1, float y1) { beg.x = x0, beg.y = y0, end.x = x1, end.y = y1; }
};
//! uses same coordinate system as Point2DPixel and Rect2DPixel
struct Vertex2DPixel : Point2DPixel
{
    float z, w;        // screen coordinates
    float u, v;        // texture coordinates
    PackedColor color; // color

    Vertex2DPixel() { z = 0.5f, w = 1.0f; }
};

extern Rect2DPixel Rect2DClipPixel;

//! position of point on screen in 2D viewport coordinates
/*!
Insideviewport range: x = <0,1), y = <0,1)
*/
struct Point2DFloat
{
    float x, y;
    Point2DFloat() {}
    Point2DFloat(float xx, float yy) : x(xx), y(yy) {}
};
//! position of rectangle on screen in 2D viewport coordinates
struct Rect2DFloat
{
    float x, y, w, h; // rectangle
    Rect2DFloat() {}
    Rect2DFloat(float xx, float yy, float ww, float hh) { x = xx, y = yy, w = ww, h = hh; }
};

struct Line2DFloat
{
    Point2DFloat beg, end;
    Line2DFloat() {}
    Line2DFloat(float x0, float y0, float x1, float y1) { beg.x = x0, beg.y = y0, end.x = x1, end.y = y1; }
};

//@}

namespace BlastHalo
{
struct Spot;
}

class Engine : public IGraphicsEngine
{
  protected:
    int _messageHandle;
    int _textHandle;

    Color _fogColor;
    Color _accomodateEye; // color filter
    float _usrBrightness; // user brightness control
    int _shadowFactor;    // alpha values used for full shadows - from 0 to 255

    float _avgBrightness; // average screen brightness
    bool _nightVision;
    Color _nightVisionTint = Color(0, 8, 0);
    // the tube's phosphor: night vision views drawn monochrome in this colour (the
    // round goggle and night sight views; elsewhere the tint above colours it)
    Color _nightVisionScreen = Color(0.35f, 1.0f, 0.25f);
    // FLIR (a thermal sight): 0 off, 1 white hot, 2 black hot; drawn in grey
    // on this screen colour (ApplyThermal), the light multiplied by the gain
    // meanwhile (day or night alike); the heat of what is being drawn (Shape::
    // Draw, its ThermalHeat): warm men and vehicles glow whatever lights them
    int _thermal = 0;
    Color _thermalScreen = Color(1, 1, 1);
    Color _thermalGain = Color(1, 1, 1);
    float _drawHeat = 0;
    bool _drawStatic = false;
    bool _heatOverridden = false; // (a sight's overlay: not warm, whatever it is drawn with)
    float _heatOverride = 0;
    bool _thermalApplied = false; // the frame's FLIR picture made: what follows is not seen through it
    bool _multitexturing;
    render::PassKindHint _passKindHint = render::PassKindHint::None; // explicit cockpit pass routing
    float _objectRange = 0; // (SetObjectRange)
    // 3D line width: pixels at 1 m depth (0 = fixed width), held between min and max pixels
    float _line3DWidthAtUnitDepth = 0;
    float _line3DMinPixels = 3;
    float _line3DMaxPixels = 3;
    float _line3DTailAlpha = 1; // alpha multiplier at a 3D line's first vertex
    int _showFps;
    AspectSettings _aspectSettings;

    Ref<Font> _showTextFont; // actual parameters for ShowText and ShowTextF
    PackedColor _showTextColor;
    float _showTextSize;

    AutoArray<TextInfo> _texts;
    FontCache _fonts;

    DWORD _frameTime, _frameTime0; // last frame stats
    DWORD _startTime;
    DWORD _lastFrameDuration;   // duration of last frame (in ms)
    DWORD _startGame;           // time the game started
    uint32_t _frameCounter = 0; // total frames rendered (incremented in FinishDraw)

    enum
    {
        NFrameDurations = 16
    };
    DWORD _frameDurations[NFrameDurations];

  public:
    void ToggleFps(int state) { _showFps = state; }

    // get stats to be able to scale

    DWORD GetLastFrameDuration() const { return _lastFrameDuration; }
    DWORD GetAvgFrameDuration(int nFrames = 8) const;
    DWORD GetTimeStartGame() const { return _startGame; }
    void SetTimeStartGame(DWORD time) { _startGame = time; }
    void ResetFrameDuration();
    uint32_t GetFrameCounter() const { return _frameCounter; }

    void SetNightVision(bool state) { _nightVision = state; }
    bool GetNightVision() const { return _nightVision; }
    // The colour night vision multiplies light by (the tube's gain and phosphor).
    void SetNightVisionTint(ColorVal tint) { _nightVisionTint = tint; }
    ColorVal GetNightVisionTint() const { return _nightVisionTint; }
    void SetNightVisionScreen(ColorVal screen) { _nightVisionScreen = screen; }
    ColorVal GetNightVisionScreen() const { return _nightVisionScreen; }
    void SetThermal(int mode) { _thermal = mode; }
    int GetThermal() const { return _thermal; }
    void SetThermalScreen(ColorVal screen) { _thermalScreen = screen; }
    ColorVal GetThermalScreen() const { return _thermalScreen; }
    void SetThermalGain(ColorVal gain) { _thermalGain = gain; }
    ColorVal GetThermalGain() const { return _thermalGain; }
    void SetDrawHeat(float heat) { _drawHeat = heat; }
    /// what is drawn stands still (buildings, walls, trees): the rain runs down it in streaks
    void SetDrawStatic(bool s) { _drawStatic = s; }
    float GetDrawHeat() const { return _drawHeat; }
    // what is drawn, its hot spots (IAnimator::ThermalHotspots; warmth 0: none)
    float _drawHot[24] = {};
    void SetDrawHotspots(const float hot[24]) { memcpy(_drawHot, hot, sizeof(_drawHot)); }
    // a section's warmth against the whole's (a track's links cooler than the hull)
    virtual void SetSectionHeat(float factor) {}
    // the warmth of what is drawn next without a vertex buffer (the marks rounds leave;
    // 0: as it is lit, back to that after)
    virtual void SetFlatHeat(float heat) {}
    // Vegetation swaying (the vertex shader bends it): what is drawn, its
    // model's foot (y), one over its height, how far its top sways (m; 0: not
    // vegetation), how fast (Hz)
    float _drawSway[4] = {0, 0, 0, 0};
    void SetDrawSway(float baseY, float invHeight, float amplitude, float frequency)
    {
        _drawSway[0] = baseY, _drawSway[1] = invHeight, _drawSway[2] = amplitude, _drawSway[3] = frequency;
    }
    // What is drawn follows the ground by folding on a cell's diagonal
    // (GroundFold.hpp), in the vertex shader. 0: not folded
    float _drawFoldRise = 0;
    double _drawFoldLine = 0;
    void SetDrawFold(float rise, double line) { _drawFoldRise = rise, _drawFoldLine = line; }
    virtual bool FoldsOnGround() const { return false; }
    // Tents, nets and truck covers (ClothMesh): how hard the air works what is
    // drawn, how much of it the quick flapping, the time (s, round a minute), its own phase
    float _drawCloth[4] = {0, 0, 0, 0};
    void SetDrawCloth(float strength, float quick, float time, float phase)
    {
        _drawCloth[0] = strength, _drawCloth[1] = quick, _drawCloth[2] = time, _drawCloth[3] = phase;
    }
    // Seasons (Season.hpp): what is drawn, its kind of tree (0 not one, 1 conifer,
    // 2 turning yellow, 3 brown, 4 orange-red, 5 mixed, 6 bush), a number of its
    // own 0..1 (trees turn and lose their leaves at their own pace), how much
    // snow it takes on (1 the ground and what stands still and vehicles, 0.35 men,
    // 0 a vehicle's insides), 1 when it stands still (0: men (kind -1) and
    // vehicles, their own number then the height of their bottom)
    float _drawSeason[4] = {0, 0, 1, 1};
    void SetDrawSeason(float kind, float own, float snow, float still = 1)
    {
        _drawSeason[0] = kind, _drawSeason[1] = own, _drawSeason[2] = snow, _drawSeason[3] = still;
    }
    // and its dirt (PS c5): a man's, from lying and kneeling in the snow or mud
    // (snow lying, kneeling; mud lying, kneeling: 0..1 each); a vehicle's (mud
    // on its running gear and low down, its wheels' snow turned slush, 0, 0)
    float _drawSeason2[4] = {0, 0, 0, 0};
    void SetDrawSeason2(float a, float b, float c, float d)
    {
        _drawSeason2[0] = a, _drawSeason2[1] = b, _drawSeason2[2] = c, _drawSeason2[3] = d;
    }
    // the scene's: the wind (x, z m/s) and the game time (s)
    float _swayScene[4] = {0, 0, 0, 0};
    void SetSwayScene(float windX, float windZ, float time) { _swayScene[0] = windX, _swayScene[1] = windZ, _swayScene[2] = time; }
    // the last blasts (bushes and trees thrown back and springing upright): where
    // (world), how far it reaches, how far it throws a top at the burst (m), when
    struct VegetationBlast
    {
        float x = 0, y = 0, z = 0, reach = 1, throwTop = 0, time = -100;
    };
    static constexpr int VegetationBlasts = 4;
    VegetationBlast _blasts[VegetationBlasts];
    int _nextBlast = 0;
    void AddVegetationBlast(float x, float y, float z, float reach, float throwTop, float time)
    {
        _blasts[_nextBlast] = {x, y, z, reach, throwTop, time};
        _nextBlast = (_nextBlast + 1) % (VegetationBlasts - 1); // (the last slot the downwash's)
    }
    // a rotor's downwash over the trees and bushes (the nearest the camera's,
    // in the blasts' last slot): the ground under it, how far it reaches, how
    // far it pushes a top out (m), when (noted each frame it blows)
    VegetationBlast _downwash;
    void SetDownwash(float x, float y, float z, float reach, float push, float time)
    {
        _downwash = {x, y, z, reach, push, time};
    }
    // Everything drawn meanwhile this warm.
    void OverrideHeat(bool on, float heat = 0) { _heatOverridden = on; _heatOverride = heat; }
    float HeatOf(float own) const { return _heatOverridden ? _heatOverride : own; }
    bool ThermalScene() const { return _thermal && !_thermalApplied; }
    void SetThermalApplied(bool applied) { _thermalApplied = applied; }
    // Recomputes the eye's colour filter (night vision, brightness); InitDraw does
    // it each frame, a pass drawn with night vision switched does it again.
    void UpdateEyeAccommodation();

    bool IsMultitexturing() const { return _multitexturing; }
    void SetMultitexturing(bool set);

    void SetAspectSettings(const AspectSettings& set) { _aspectSettings = set; }
    void GetAspectSettings(AspectSettings& get) const { get = _aspectSettings; }

    virtual bool IsWBuffer() const { return false; }
    virtual bool CanWBuffer() const { return false; }
    virtual void SetWBuffer(bool val) {}

    ColorVal GetAccomodateEye() const { return _accomodateEye; } // color filter

    virtual void EnableNightEye(float night) {}

    int ShowFps() const { return _showFps; }
    void CCALL ShowMessage(int timeMs, const char* fmt, ...);

    void SetFogColor(ColorVal fogColor);
    ColorVal FogColor() { return _fogColor; }

    void SetShadowFactor(int shadowFactor) { _shadowFactor = shadowFactor; }
    int GetShadowFactor() const { return _shadowFactor; }

    /// Day/night strength of the shadow-MAP shadows in [0,1]: 1 in full daylight,
    /// fading through dusk to 0 at night (sun below the horizon casts no sun shadow,
    /// matching the projected path + OFP/ArmA/FP). The Scene computes it each frame
    /// from the sun's NightEffect; the lit shaders fade the shadow darkness by it.
    virtual void SetShadowMapSunFactor(float /*factor01*/) {}

    /// The finished 3D picture graded (tone curve, soft glow) before the HUD.
    virtual void ApplySceneGrade() {}
    /// Rain on the glass the player looks through (a vehicle's windows, marked
    /// as the cockpit pass draws them) or in his own view (on foot: a few
    /// drops, more looking up), drawn over the finished 3D picture.
    struct ScreenRainFrame
    {
        float eye = 0;           // drops in the soldier's own view, 0..1
        float glass = 0;         // drops on the vehicle's glass, 0..1
        float flow[2] = {0, -1}; // which way they run on the screen (screen heights a second)
        float speed = 0;         // how fast the glass moves (m/s): drops streak
        float time = 0;          // (s)
        float coverHeight = 0.5; // above the camera, where the rain must reach for new drops (m)
        // the glass's drops sit on the vehicle, not the screen: the camera's
        // aside, up and forward in the vehicle's own frame, and the view's
        // half-width and half-height (tangents); flow is then in the vehicle's
        // frame too (the windscreen's), and how far the runs have gone so far
        // on the windscreen and on the other windows (screen heights)
        bool vehicleFrame = false;
        float camAside[3] = {1, 0, 0}, camUp[3] = {0, 1, 0}, camFwd[3] = {0, 0, 1};
        float tanX = 1, tanY = 0.75f;
        float travelFront = 0, travelSide = 0;
    };
    virtual void ApplyScreenRain(const ScreenRainFrame& /*frame*/) {}
    /// Heat haze: the view behind hot air bent, shimmering (HeatHaze.hpp), over
    /// the world drawn so far. Each: world position xyz, radius (m), strength
    /// 0..1, rise (radii above it), seed, blur.
    struct HeatHazeSpot
    {
        float pos[3];
        float radius, strength, rise, seed;
        float blur; // (0..1: the view through it softened too)
        float shock = -1; // (a blast's shockwave, how far through its run 0..1; -1 hot air)
    };
    virtual void DrawHeatHaze(const HeatHazeSpot* /*spots*/, int /*n*/, float /*time*/) {}
    /// The cockpit pass (Scene pass 3): its glass is marked for ApplyScreenRain.
    virtual void SetCockpitPass(bool /*on*/) {}
    // after the opaque world: darken corners and contact (GL33 only)
    virtual void ApplyAmbientOcclusion() {}
    // a copy of the opaque scene for next frame's screen-space reflections
    virtual void CaptureReflections() {}
    /// Draws the sky behind everything (and sets the fog's sky colours); false = the stock sky dome.
    /// behindDepth: only where nothing has left its depth yet (SetDepthOnly).
    virtual bool DrawSkyBackground(bool /*behindDepth*/ = false) { return false; }
    /// The sky's and the season's constants for this scene, which the world's shaders
    /// use too; DrawSkyBackground does it itself unless this was called before it.
    virtual void PrepareSky() {}
    // the landscape is about to draw the sea, with all the ground already drawn
    virtual void BeginWaterDraws() {}

  private:
    Engine(const Engine& src); // no copy
    void operator=(const Engine& src);

  public:
    Engine();
    ~Engine() override;

    virtual bool IsAbleToDraw() { return true; }
    void Clear(bool clearZ = true, bool clear = true, PackedColor color = PackedColor(0)) override = 0;
    void DrawFinishTexts();
    virtual void InitDraw(bool clear = false, PackedColor color = PackedColor(0)); // Begin scene
    virtual void FinishDraw();                                                     // End scene
    virtual void DrawTestPattern(const char* /*name*/) {} // Harness-only: draw named test pattern
    virtual void NextFrame();                             // swap frames - get ready for next frame
    virtual bool InitDrawDone() { return true; }
    void Pause() override = 0;   // stop and prepare everything for GDI
    void Restore() override = 0; // restore after minimized - before app goes to fullscreen
    virtual void StopAll() {}    // stop all background activity - used before termination
    // Drop all GPU resources tied to game content (textures, shaders, buffers)
    // and rebuild the GL infrastructure, keeping the window + device alive. Used
    // by the in-process mod re-mount; default no-op for headless backends.
    virtual void ResetForRemount() {}
    void FogColorChanged(ColorVal fogColor) override = 0;

    bool SwitchRes(int w, int h, int bpp) override = 0; // switch to resolution nearest to w,h
    bool SwitchRefreshRate(int refresh) override = 0;   // switch to resolution nearest to w,h
    RString GetDebugName() const override = 0;
    RString GetRendererName() const override = 0;

    void ListResolutions(FindArray<ResolutionInfo>& ret) override = 0;
    void ListRefreshRates(FindArray<int>& ret) override = 0;
    void SetGamma(float g) override = 0;
    float GetGamma() const override = 0;

    void SaveConfig();
    void LoadConfig();

    virtual void SetBrightness(float v) { _usrBrightness = v; }
    virtual float GetBrightness() const { return _usrBrightness; }

    // MSAA alpha-to-coverage on cutout (alpha-test) draws — grades
    // sub-pixel cutout features (fence wire, foliage) across the MSAA
    // samples instead of the hard per-fragment alpha test keeping or
    // killing whole pixels.  No-op on backends without MSAA.
    virtual void SetAlphaToCoverage(bool /*enable*/) {}
    virtual bool GetAlphaToCoverage() const { return false; }

    // Diagnostic: replace object shading with a flat solid colour (red), keeping
    // the alpha-test silhouette + cutout holes.  A highlight that vanishes under
    // flat colour is a shading/texture artifact; one that persists is a
    // geometry/vertex-position artifact.  No-op on backends that don't support it.
    virtual void SetDebugFlatColor(bool /*enable*/) {}
    virtual bool GetDebugFlatColor() const { return false; }

    // SSAA render scale: render the frame at scale x window size into an
    // offscreen target and downsample to the window.  The only general cure
    // for sub-pixel OPAQUE geometry sparkle (fence bars, wires), which
    // alpha-to-coverage cannot touch and MSAA only dampens.  1.0 = off.
    virtual void SetRenderScale(float /*scale*/) {}
    virtual float GetRenderScale() const { return 1.0f; }

    // MSAA sample count on the frame render target (0/1 = no multisampling).
    virtual void SetMsaaSamples(int /*samples*/) {}
    virtual int GetMsaaSamples() const { return 0; }

    // Instanced-run mode: the scene batches a sorted run of
    // identical static shapes; backends that support it draw every TL section
    // once with K instances. Defaults keep unsupporting backends scalar
    // (InstancedRunAdd refusing = the scene never arms a batch).
    virtual void InstancedRunReset() {}
    // (rise, line: its fold on the ground, as SetDrawFold; own: its own number
    // against the first one's, for the season)
    virtual bool InstancedRunAdd(const Matrix4& /*modelToWorld*/, float /*rise*/ = 0, double /*line*/ = 0,
                                 float /*own*/ = 0)
    {
        return false;
    }
    virtual void BeginInstancedRunUpload() {}
    virtual bool EndInstancedRun() { return true; }

    // Explicit pass-kind routing.  Producers (Man::DrawProxies for first-person,
    // vehicle cockpit draw, etc.) wrap a draw scope with `SetPassKindHint(Cockpit)`
    // / `ClearPassKindHint()` so the descriptor build picks the cockpit `PassKind`
    // family explicitly rather than inferring it from `NoDropdown` bit
    // propagation.  Defaults to `None`, where the descriptor falls back to
    // `NoDropdown` inference.
    render::PassKindHint GetPassKindHint() const { return _passKindHint; }
    void SetPassKindHint(render::PassKindHint hint) { _passKindHint = hint; }
    /// How far the object drawn next is drawn at all, metres (0: it has no such
    /// end, the ground): it dissolves towards it.
    void SetObjectRange(float range) { _objectRange = range; }

    /// Objects drawn from now on leave their depth only, no colour: what is
    /// drawn after them is then lit and shaded only where it is seen.
    virtual void SetDepthOnly(bool /*on*/) {}

    // Width of the 3D lines drawn by DrawLine(beg, end): widthAtUnitDepth pixels
    // at 1 m from the camera, shrinking with distance, held between minPixels and
    // maxPixels. The default is a fixed 3 pixels.
    void SetLine3DWidth(float widthAtUnitDepth, float minPixels, float maxPixels)
    {
        _line3DWidthAtUnitDepth = widthAtUnitDepth;
        _line3DMinPixels = minPixels;
        _line3DMaxPixels = maxPixels;
    }
    // The line's alpha runs from this share at its first vertex to full at its last.
    void SetLine3DTailAlpha(float alpha) { _line3DTailAlpha = alpha; }
    float Line3DTailAlpha() const { return _line3DTailAlpha; }
    void ResetLine3DWidth()
    {
        SetLine3DWidth(0, 3, 3);
        _line3DTailAlpha = 1;
    }
    float Line3DPixels(float rhw) const
    {
        float w = _line3DWidthAtUnitDepth * rhw;
        if (w < _line3DMinPixels)
        {
            w = _line3DMinPixels;
        }
        if (w > _line3DMaxPixels)
        {
            w = _line3DMaxPixels;
        }
        return w;
    }
    void ClearPassKindHint() { _passKindHint = render::PassKindHint::None; }

    // Typed form — callers split a legacy int via `render::SplitLegacy` at the
    // boundary; backends read whichever category they care about.
    virtual void PrepareTriangleTL(const MipInfo& mip, const render::LegacySpec& spec) {}
    void PrepareTriangle(const MipInfo& mip, int specFlags) override = 0;
    void DrawPolygon(const VertexIndex* i, int n) override = 0;
    void DrawSection(const FaceArray& face, Offset beg, Offset end) override = 0;

    virtual void EnableReorderQueues(bool enableReorded) {}
    virtual void FlushQueues() {}

    // Shadow pipeline.  Wraps the per-caster shadow draw loop in scene.cpp:
    //   BeginShadowPass()   — color writes off, stencil REPLACE 0xFF
    //                          ALWAYS.  Each shadow draw stamps the
    //                          stencil buffer (alpha-cutout discard
    //                          via PSShadow's discard).  Idempotent
    //                          across overlapping casters.
    //   ...per-caster shadow draws...
    //   EndShadowPass()     — color writes on, stencil EQUAL 0xFF +
    //                          KEEP, draw fullscreen quad
    //                          (1-shadowFactor) blend.  Single uniform
    //                          darken regardless of overlap, replaces
    //                          the per-poly INCR/EQUAL-0 dance.
    virtual void BeginShadowPass() {}
    virtual void EndShadowPass() {}

    // integrated transform&lighting
    virtual bool GetTL() const { return false; }
    virtual bool GetTLOnSurface() const { return false; } // can TL path handle OnSurface (roads)?
    virtual bool HasWBuffer() const { return false; }     // far plane important

    // Only the material category is read by `SetMaterial` (currently just
    // `DisableSun`); the rest of the triplet is accepted for symmetry with the
    // other Engine virtuals.
    virtual void SetMaterial(const TLMaterial& mat, const LightList& lights, const render::LegacySpec& spec) {}
    virtual void EnableSunLight(bool enable) {}

    virtual void UpdateFrameCamera() {
    } // re-upload frame UBO with current GScene camera (needed when camera changes mid-frame)
    virtual void UpdateProjection() {} // re-upload only viewProj matrix (for clip range changes without affecting fog)
    virtual void PrepareMeshTL(const LightList& lights, const Matrix4& modelToWorld, const render::LegacySpec& spec) {
    } // prepare internal variables
    virtual void BeginMeshTL(const Shape& sMesh, int spec, bool dynamic = false) {} // convert all mesh vertices
    virtual void EndMeshTL(const Shape& sMesh) {}                                   // forget mesh
    virtual void DrawSectionTL(const Shape& sMesh, int beg, int end) {}

    virtual int HowLongIdle() { return 0; }
    virtual size_t GetDrawItemCount() const { return 0; }
    // Lifetime-of-process count of HIGH-severity GL/driver errors
    // (KHR_debug `GL_DEBUG_SEVERITY_HIGH` etc.).  the frame layer's ValidateFrame
    // reads this each frame; non-zero is a runtime invariant violation
    // Default 0 for backends without
    // driver-level validation.
    virtual unsigned int GetDebugErrorCount() const { return 0; }
    // Most recent HIGH-severity debug message string captured by
    // the engine's debug-callback.  the frame validator includes this in the I-20
    // violation detail so the log line is actionable on its own;
    // empty string for engines without a debug callback.
    virtual std::string GetLastDebugMessage() const { return {}; }
    // Returns the per-frame DrawItem record at the current point in
    // the frame.  Cleared by the engine each frame.  the frame layer's
    // SceneExtractor reads this at end-of-frame to bucket draws into
    // SceneInputs.  Default empty pointer for backends that don't
    // record draws.
    virtual const std::vector<DrawItem>* GetRecordedDraws() const { return nullptr; }
    // Debug-group markers annotating pass boundaries in GPU captures
    // (RenderDoc, Nsight).  EngineGL33 forwards to glPushDebugGroup /
    // glPopDebugGroup when the function pointers are loaded and emits
    // them at the real pass transitions (BeginPass / BeginScreenPass);
    // headless / test engines no-op.  Strings must be null-terminated
    // and live until EndDebugGroup is called.
    virtual void BeginDebugGroup(const char* /*name*/) {}
    virtual void EndDebugGroup() {}

    // Emit a single indexed draw via the backend's GL path.  Called
    // inline at `DrawSectionTL` with a non-zero VAO / index count
    // (the TL path) once the per-draw state has landed.
    // Implementation issues `glBindVertexArray(d.mesh.vao)` +
    // world-matrix upload + TEXTURE0 + TEXTURE1 binds +
    // `glDrawElements`.  Default no-op so headless / test engines
    // link without graphics; the typed `Draw` parameter is taken by
    // reference and only dereferenced inside the override, so the
    // forward-decl above is sufficient at this seam.
    virtual void EmitDraw(const render::frame::Draw& /*d*/) {}

    // Live GL viewport rect (x, y, width, height).  The frame validator reads
    // this to confirm the engine's recorded viewport at extract time matches
    // what `glGetIntegerv(GL_VIEWPORT)` reports at the observation seam.
    // Returns false on backends without a real GL state to query (dummy /
    // headless).
    virtual bool GetGLViewport(int outRect[4]) const
    {
        (void)outRect;
        return false;
    }
    void DrawDecal(Vector3Par pos, float rhw, float sizeX, float sizeY, PackedColor col, const MipInfo& mip,
                   int specFlags) override = 0; // 3D rectangle
    // a puff of smoke: the decal turned `angle` (radians) about its middle, its
    // colour from `top` at the screen's top to `bottom` (lit from above)
    // (`uv` its frame on a sheet, `uvNext` the next one and how far it is into that, 0..1)
    virtual void DrawSprite(Vector3Par pos, float rhw, float sizeX, float sizeY, float angle, PackedColor top,
                            PackedColor bottom, const MipInfo& mip, int specFlags, const float* uv = nullptr,
                            const float* uvNext = nullptr, float next = 0)
    {
        (void)angle;
        (void)uv;
        (void)uvNext;
        (void)next;
        (void)bottom;
        DrawDecal(pos, rhw, sizeX, sizeY, top, mip, specFlags);
    }
    // a piece of a sheet of smoke standing in the world: convex, all of it in front of the
    // camera, each corner at its own depth
    struct SheetCorner
    {
        Vector3 pos; // on the screen, as DrawSprite's
        float rhw;
        PackedColor color;
        float uv[2], uvNext[2];
    };
    virtual void DrawSheetPiece(const SheetCorner* corners, int n, const MipInfo& mip, int specFlags, float next)
    {
        (void)corners;
        (void)n;
        (void)mip;
        (void)specFlags;
        (void)next;
    }
    void Draw2D(const Draw2DPars& pars, const Rect2DAbs& rect,
                const Rect2DAbs& clip = Rect2DClipAbs) override = 0; // 2D rectangle
    virtual void Draw2D(const Draw2DPars& pars, const Rect2DPixel& rect, const Rect2DPixel& clip = Rect2DClipPixel)
    {
        Rect2DAbs rectA, clipA;
        Convert(rectA, rect);
        Convert(clipA, clip);
        Draw2D(pars, rectA, clipA);
    }

    void DrawPoly(const MipInfo& mip, const Vertex2DAbs* vertices, int nVertices, const Rect2DAbs& clip = Rect2DClipAbs,
                  int specFlags = DefSpecFlags2D) override = 0;
    void DrawPoly(const MipInfo& mip, const Vertex2DPixel* vertices, int nVertices,
                  const Rect2DPixel& clip = Rect2DClipPixel, int specFlags = DefSpecFlags2D) override = 0;
    void DrawLine(const Line2DAbs& rect, PackedColor c0, PackedColor c1,
                  const Rect2DAbs& clip = Rect2DClipAbs) override = 0; // 2D line
    virtual void DrawLine(const Line2DPixel& rect, PackedColor c0, PackedColor c1,
                          const Rect2DPixel& clip = Rect2DClipPixel)
    {
        Line2DAbs rectA;
        Rect2DAbs clipA;
        Convert(rectA, rect);
        Convert(clipA, clip);
        DrawLine(rectA, c0, c1, clipA);
    }
    void DrawLine(int beg, int end) override = 0; // 3D line - width in m
    void Draw2D(const MipInfo& mip, PackedColor color, const Rect2DAbs& rect,
                const Rect2DAbs& clip = Rect2DClipAbs) // wrapper to keep old interface working
    {
        Draw2DPars pars;
        pars.mip = mip;
        pars.SetColor(color);
        pars.Init();
        // call wrapped function
        Draw2D(pars, rect, clip);
    }
    void Draw2D(const MipInfo& mip, PackedColor color, const Rect2DPixel& rect,
                const Rect2DPixel& clip = Rect2DClipPixel) // wrapper to keep old interface working
    {
        Rect2DAbs rectA, clipA;
        Convert(rectA, rect);
        Convert(clipA, clip);
        Draw2DPars pars;
        pars.mip = mip;
        pars.SetColor(color);
        pars.Init();
        // call wrapped function
        Draw2D(pars, rectA, clipA);
    }
    virtual void DrawPoints(int beg, int end) {} // 3D points

    void PrepareMesh(const render::LegacySpec& spec) override = 0;                    // prepare internal variables
    void BeginMesh(TLVertexTable& mesh, const render::LegacySpec& spec) override = 0; // convert all mesh vertices
    void EndMesh(TLVertexTable& mesh) override = 0;                                   // forget mesh

    AbstractTextBank* TextBank() override = 0; // texture management

    virtual VertexBuffer* CreateVertexBuffer(const Shape& src, VBType type) { return nullptr; }
    virtual int CompareBuffers(const Shape& s1, const Shape& s2) { return 0; }

    // shadow related functions
    float ZShadowEpsilon() const override = 0; // bias used for shadows
    float ZRoadEpsilon() const override = 0;   // bias used for roads
    float ObjMipmapCoef() const override = 0;  // pixel size multiplier
    void GetZCoefs(float& zAdd, float& zMult) override = 0;
    int GetBias() override = 0;
    void SetBias(int value) override = 0;

    virtual void SetGrassParams(float a1, float a2, float a3 = 0, float a4 = 0) {}
    virtual bool CanGrass() const { return false; }

    bool CanZBias() const override = 0;
    bool ZBiasExclusion() const override = 0;

    //@{ 2D viewport dimensions
    int Width2D() const;
    int Height2D() const;
    int Top2D() const;
    int Left2D() const;
    //@}

    //@{ 2D viewport conversions
    void Convert(Point2DAbs& to, const Point2DPixel& from);
    void Convert(Point2DAbs& to, const Point2DFloat& from);
    void Convert(Point2DPixel& to, const Point2DAbs& from);
    void Convert(Point2DFloat& to, const Point2DAbs& from);

    void Convert(Rect2DAbs& to, const Rect2DPixel& from);
    void Convert(Rect2DAbs& to, const Rect2DFloat& from);
    void Convert(Rect2DPixel& to, const Rect2DAbs& from);
    void Convert(Rect2DFloat& to, const Rect2DAbs& from);

    void Convert(Line2DAbs& to, const Line2DPixel& from);
    void Convert(Line2DAbs& to, const Line2DFloat& from);
    void Convert(Line2DPixel& to, const Line2DAbs& from);
    void Convert(Line2DFloat& to, const Line2DAbs& from);
    //@}

    void PixelAlignXY(Point2DAbs& pos);
    void PixelAlignX(Point2DAbs& pos);
    void PixelAlignY(Point2DAbs& pos);
    void PixelAlignXY(Point2DPixel& pos);
    void PixelAlignX(Point2DPixel& pos);
    void PixelAlignY(Point2DPixel& pos);

    float PixelAlignedX(float x);
    float PixelAlignedY(float x);

    // general
    int Width() const override = 0;
    int Height() const override = 0;
    int PixelSize() const override = 0; // 16 or 32 bit mode?
    int RefreshRate() const override = 0;
    bool CanBeWindowed() const override = 0;
    bool IsWindowed() const override = 0;
    bool IsResizable() const override = 0;

    virtual int MinGuardX() const { return 0; } // used for guard band clipping
    virtual int MaxGuardX() const { return Width(); }
    virtual int MinGuardY() const { return 0; }
    virtual int MaxGuardY() const { return Height(); }

    virtual int MinSatX() const { return 0; } // used for saturation
    virtual int MaxSatX() const { return Width(); }
    virtual int MinSatY() const { return 0; }
    virtual int MaxSatY() const { return Height(); }

    int AFrameTime() const override = 0;

    void FontDestroyed(Font* font);

#ifndef ACCESS_ONLY
    void TextureDestroyed(Texture* tex) override = 0;

    // 3D texture drawing
    void Draw3D(Vector3Par pos, Vector3Par up, Vector3Par dir, ClipFlags clip, PackedColor color, int spec,
                Texture* tex, float x1c = 0, float y1c = 0, float x2c = 1, float y2c = 1);
    // (`exactAlpha`: the colour's alpha as given; otherwise a tenth of it, as the
    // stock thickness factor had it)
    void DrawLine3D(Vector3Par start, Vector3Par end, PackedColor color, int spec, bool exactAlpha = false);

    // text drawing
    Font* LoadFont(FontID id);
    void RefreshAllFonts() { _fonts.RefreshAllFonts(); }
    // Release every Ref<Texture> the FontCache holds.  Called by derived
    // backends (EngineGL33::ShutdownGuard) *before* the texture bank is
    // destroyed so the FontCache's per-glyph texture refs don't dangle.
    void ClearFontCache() { _fonts.Clear(); }
    void DrawText3D(Vector3Par pos, Vector3Par up, Vector3Par dir, ClipFlags clip, Font* font, PackedColor color,
                    int spec, const char* text, float x1c = 0, float y1c = 0, float x2c = 1e6, float y2c = 1);
    void CCALL DrawText3DF(Vector3Par pos, Vector3Par up, Vector3Par dir, ClipFlags clip, Font* font, PackedColor color,
                           int spec, const char* text, ...);
    Vector3 GetText3DWidth(Vector3Par dir, Font* font, const char* text);
    Vector3 CCALL GetText3DWidthF(Vector3Par dir, Font* font, const char* text, ...);
    void DrawText(const Point2DFloat& pos, float size, Font* font, PackedColor color, const char* text);
    void DrawText(const Point2DAbs& pos, float size, Font* font, PackedColor color, const char* text);
    void DrawText(const Point2DFloat& pos, float size, const Rect2DFloat& clip, Font* font, PackedColor color,
                  const char* text);
    void DrawText(const Point2DAbs& pos, float size, const Rect2DAbs& clip, Font* font, PackedColor color,
                  const char* text);
    void DrawTextVertical(const Point2DFloat& pos, float size, Font* font, PackedColor color, const char* text);
    void DrawTextVertical(const Point2DFloat& pos, float size, const Rect2DFloat& clip, Font* font, PackedColor color,
                          const char* text);
    float GetTextWidth(float size, Font* font, const char* text);
    int GetTextPosition(float x, float size, Font* font, const char* text);

    void CCALL DrawTextF(const Point2DFloat& pos, float size, Font* font, PackedColor color, const char* text, ...);
    void CCALL DrawTextF(const Point2DAbs& pos, float size, Font* font, PackedColor color, const char* text, ...);
    void CCALL DrawTextF(const Point2DFloat& pos, float size, const Rect2DFloat& clip, Font* font, PackedColor color,
                         const char* text, ...);
    void CCALL DrawTextVerticalF(const Point2DFloat& pos, float size, Font* font, PackedColor color, const char* text,
                                 ...);
    void CCALL DrawTextVerticalF(const Point2DFloat& pos, float size, const Rect2DFloat& clip, Font* font,
                                 PackedColor color, const char* text, ...);
    float CCALL GetTextWidthF(float size, Font* font, const char* text, ...);
#endif

    void ShowFont(Font* font, PackedColor color = PackedColor(0xff000000), float size = 1.0);
    void RemoveText(int handle);
    int ShowText(DWORD timeToLive, int x, int y, const char* text);
    int CCALL ShowTextF(DWORD timeToLive, int x, int y, const char* text, ...);

    void ReinitCounters();

    // give opportunity to react to window changes
    virtual void Activate() {}
    virtual void Deactivate() {}
    virtual void Resize(int x, int y, int w, int h) {}

    virtual void Screenshot(RString filename) {}
    virtual void FlushPendingScreenshot() {}

    /// Read back a small sample of pixels from the back buffer.
    /// Returns the number of non-black pixels found in the sample.
    /// Default implementation returns -1 (not supported).
    virtual int SampleBackBufferNonBlack() { return -1; }

    /// Read back a single pixel from the back buffer at integer coords (top-left origin).
    /// Writes R, G, B into outRGB[0..2]. Returns true on success, false if not supported
    /// or out of range. Used by the trident harness for visual regression checks.
    virtual bool SamplePixel(int /*x*/, int /*y*/, uint8_t* /*outRGB*/) { return false; }

    /// Render `vertCount` triangle vertices (3 floats each, GL_TRIANGLES) from the
    /// light into an offscreen depth FBO at `res`x`res`, given a column-major light
    /// view-projection (16 floats), and read the depth back into `outDepth`
    /// (`res*res` floats, [0,1], row 0 = bottom). Returns false if unsupported.
    /// Validates the GL shadow-depth path against the CPU oracle (shadow-maps Phase C).
    virtual bool ShadowDepthProbe(const float* /*lightVP16*/, const float* /*triXYZ*/, int /*vertCount*/, int /*res*/,
                                  float* /*outDepth*/)
    {
        return false;
    }

    /// Self-test: run a one-cascade shadow-map depth pass and report whether it
    /// invalidated the pipeline pass-dedup cache, so a later lit draw re-applies
    /// its own cull instead of inheriting the depth pass's cull::Front. Returns
    /// true on backends without the cache (nothing to leak).
    virtual bool ShadowMapCacheSelfTest() { return true; }

    /// Runtime-tunable knobs for the cascaded-shadow path. The dev panel / tri
    /// verbs drive these so the look can be tuned by eye without a rebuild, and
    /// each maps 1:1 to a kernel input. `darkness` multiplies the lit colour
    /// where shadowed (lower = darker). `cascadeCount` is the number of view-
    /// frustum slices (1..4). `distanceCoef` sets the shadow far distance as a
    /// fraction of the view distance (shadowFar = near + coef·(far−near)).
    /// `splitCoef` is the PSSM log/uniform blend (0 = uniform, 1 = logarithmic).
    /// `biasBase` is the per-cascade depth bias base (applied base·(i+1)²).
    /// `fadeRange` is the far-edge fade width in metres (distant shadows dissolve
    /// instead of cutting off). `resolution` is the per-cascade depth-map size.
    struct ShadowMapTuning
    {
        bool enabled = false;
        // shadows reach no further than this (m; 0: the Shadows distance), so the
        // tiers' texels stay small with a long view distance
        float maxRange = 0.0f;
        float darkness = 0.35f;
        int cascadeCount = 4;
        float distanceCoef = 1.00f; // shadows reach the full view distance (frustum tiers)
        float splitCoef = 0.90f;
        float biasBase = 0.00002f; // small — front-face culling does the acne work
        float fadeRange = 40.0f;
        int resolution = 2048;
        // Leading tiers are camera-centred spheres (all-direction near coverage so
        // casters behind/beside the camera still cast into view); the rest are
        // frustum slices reaching distanceCoef·VD. omniCoef* are sphere radii as a
        // fraction of the shadow range.
        int omniCount = 2;
        float omniCoef0 = 0.08f;
        float omniCoef1 = 0.20f;
        // Casters re-select their LOD as if this many times farther than they
        // are: a depth-map texel covers decimetres, so the screen draw LOD is
        // wasted on shadows. 1.0 = cast the draw LOD.
        float casterLodBias = 3.0f;
    };

    /// Ground clutter (grass): a camera-centred grid of the ground under the
    /// grass, `size`x`size` texels of `cell` metres from world (originX,
    /// originZ), four floats each: surface height (m), cover (0..1), blade
    /// height (m), tint (0 green .. 1 straw). `version` changes whenever the
    /// texels do. The backend grows instanced blade clumps on it out to `range`
    /// metres, swaying with the vegetation's wind and blasts.
    struct GrassFrame
    {
        const float* texels = nullptr;
        int size = 0;
        float cell = 1;
        float originX = 0, originZ = 0;
        unsigned version = 0;
        float range = 0;
        float sunDiffuse[3] = {0, 0, 0};
        float ambient[3] = {0, 0, 0};
        const LightList* lights = nullptr; // the lamps, headlights and flashes near the camera
        // what stands or drives in the grass (soldiers, vehicles), nearest the
        // camera first: where (world), how far it parts the blades (m), how
        // flat it lays them (0 bent aside .. 1 flat, under tracks and wheels)
        static constexpr int MaxPushers = 40;
        float pushers[MaxPushers][5] = {};
        int pusherCount = 0;
    };
    virtual void DrawGrass(const GrassFrame& /*frame*/) {}
    /// Rain as falling drops round the camera, lit by the sun, the sky and the
    /// lamps, headlights and fires near it (they glint in it, brightest with
    /// the light beyond them). False: not drawn here (the old screen overlay then).
    struct RainFrame
    {
        float density = 0;                   // 0..1, the weather's
        float wind[3] = {0, 0, 0};           // m/s, world
        float cameraVelocity[3] = {0, 0, 0}; // m/s, world
        float sunDiffuse[3] = {0, 0, 0};
        float ambient[3] = {0, 0, 0};
        float time = 0; // s
        const LightList* lights = nullptr; // nearest the camera first
        bool snow = false; // winter (Season.hpp): flakes, drifting, not drops
    };
    virtual bool DrawRain(const RainFrame& /*frame*/) { return false; }
    /// How far grass is drawn (m; 0 none) — from the Terrain Detail tier.
    void SetGrassRange(float metres) { _grassRange = metres; }
    float GetGrassRange() const { return _grassRange; }
    float _grassRange = 45;

    /// Shadow-map (depth-buffer) shadows — durable replacement for the projected
    /// path. Default OFF; enabling it makes the
    /// scene render a depth pass from the sun and the lit shaders sample it.
    virtual void SetShadowMapsEnabled(bool /*enabled*/) {}
    virtual bool ShadowMapsEnabled() const { return false; }

    /// Read / replace the full shadow-map tuning set (see ShadowMapTuning).
    /// Default base returns an all-default set; only the GL33 backend stores it.
    virtual ShadowMapTuning GetShadowMapTuning() const { return {}; }
    virtual void SetShadowMapTuning(const ShadowMapTuning& /*tuning*/) {}

    /// One alpha-tested shadow-caster batch: a contiguous run of the alpha vertex
    /// buffer sharing one caster texture, whose alpha cuts the cast shadow (so
    /// cutout foliage casts a leaf silhouette). Vertices are xyz+uv (5 floats).
    struct ShadowCasterBatch
    {
        Texture* texture = nullptr;
        int firstVertex = 0;
        int vertexCount = 0;
    };

    /// A run of caster vertices and the cascades it reaches (bit c = cascade c).
    struct ShadowCasterRange
    {
        int firstVertex = 0;
        int vertexCount = 0;
        unsigned cascades = ~0u;
    };

    /// Casters for one shadow depth pass: opaque triangles rendered solid, plus
    /// alpha-cutout triangles grouped into per-texture batches rendered with a
    /// texture-alpha discard so foliage casts its real silhouette, not a blob.
    struct ShadowCasterSet
    {
        const float* solidXYZ = nullptr; // 3 floats/vertex
        int solidVertexCount = 0;
        const float* alphaXYZUV = nullptr; // 5 floats/vertex (xyz + uv)
        int alphaVertexCount = 0;
        const ShadowCasterBatch* alphaBatches = nullptr;
        int alphaBatchCount = 0;
        /// Optional: the same vertices split by the cascades they reach, in vertex
        /// order (an alpha range never crosses a batch's end). Null = draw all of
        /// them into every cascade.
        const ShadowCasterRange* solidRanges = nullptr;
        int solidRangeCount = 0;
        const ShadowCasterRange* alphaRanges = nullptr;
        int alphaRangeCount = 0;
    };

    /// Render the caster set from the light into the cascade depth array —
    /// `numCascades` column-major light view-projections back-to-back in
    /// `lightVPs`, the per-tier selection distance in `splitViewDist` (a camera
    /// 3D-distance radius for the first `omniCount` omni tiers, a far eye-depth for
    /// the frustum tiers), and the camera forward (`camFwd3`, eye-depth select) —
    /// and keep the array + splits + forward + omniCount for the lit pass.
    /// Rain: the same casters seen from the sky along the rain's fall, into a
    /// depth map round the camera, so what lies under a roof, a tree or a
    /// vehicle stays dry and no rain falls through roofs. WantRainCover: it is
    /// raining or the world is still wet (the caster pass runs for it even at
    /// night without shadows). `still`: what stands still (it also decides how
    /// wet the ground has got); `moving`: soldiers and vehicles (solid only),
    /// which keep the falling drops off (out of a cab, no splashes under a
    /// truck) but don't dry the ground they pass over.
    virtual bool WantRainCover() const { return false; }
    /// The `still` casters are wanted this frame (drawn now and then and kept;
    /// otherwise pass none and the kept ones are used).
    virtual bool WantRainCoverStatic() const { return true; }
    virtual void RenderRainCover(const ShadowCasterSet& /*still*/, const ShadowCasterSet& /*moving*/) {}
    virtual void RenderShadowDepthScene(const float* /*lightVPs*/, const float* /*splitViewDist*/,
                                        const float* /*camFwd3*/, int /*numCascades*/, int /*omniCount*/, int /*res*/,
                                        const ShadowCasterSet& /*casters*/)
    {
    }

    /// Scope picture-in-picture. `CaptureScopeBackground` takes the frame drawn
    /// so far (the wide, low-detail view rendered for the surroundings of a
    /// scope), keeps a small blurred copy of it, and clears the frame for the
    /// zoomed pass. `DrawScopeBackground` then draws that copy over the screen
    /// outside a circle (centre and radii in fractions of the screen height,
    /// fading in between the two radii), around the scope.
    /// With `depthNear` (the view's near plane, m), what is near is blurred more than
    /// what is far, by the frame's depth, and all of it more than without.
    virtual void CaptureScopeBackground(float /*depthNear*/ = 0) {}
    /// Tests (GPDBG_GPU_OBJ=1): what is drawn from here on is counted as this kind
    /// (the card's time, pixels shaded and kept, points), logged every 5 s.
    enum class GpuKind
    {
        None = -1,
        DepthFirst,
        NearForest,
        FarForest,
        Plants,
        Other,
        Count
    };
    virtual bool CountsGpu() const { return false; }
    virtual void CountGpu(GpuKind /*kind*/) {}
    /// From now until CaptureScopeBackground the frame is drawn at half its size
    /// per axis: that copy is a quarter of it, blurred.
    virtual void BeginSmallView() {}
    /// Night vision goggles: the naked-eye night round the tube made from the
    /// goggles' own frame (no second scene pass): the frame drawn so far, its
    /// light scaled by `scale` (1 / the tube's gain), desaturated and blurred
    /// into the copy DrawScopeBackground draws outside the circle. The frame
    /// itself is left as it is.
    virtual void CaptureNightBackgroundFromFrame(float /*scale*/) {}
    /// Big blasts' soft whitish halos over the world drawn so far (BlastHalo.hpp).
    virtual void DrawBlastHalos(const Poseidon::BlastHalo::Spot* /*spots*/, int /*n*/) {}
    /// The weapon round a scope's eyepiece: `PaintScopeBackground` puts the
    /// blurred copy back as the frame, for the weapon to be drawn over it;
    /// `CaptureScopeRifle` keeps that and clears the frame for the zoomed pass;
    /// `DrawScopeEyepiece` then draws it round the zoomed view, which is in a
    /// circle of radius `glass` about the centre (the middle of the screen still
    /// showing what it did), a dark rim out to `rim` (fractions of the screen
    /// height).
    virtual bool PaintScopeBackground() { return false; }
    virtual void CaptureScopeRifle() {}
    virtual bool HasScopeRifle() const { return false; }
    /// Before the zoomed pass: nothing is drawn further than this from the centre
    /// (fractions of the screen height), where the scope's surroundings go over it.
    virtual void MaskOutsideScope(float /*centreX*/, float /*centreY*/, float /*radius*/) {}
    /// Before it, and before the reticle is drawn:
    /// `BeginScopeEyepiece` puts the zoomed view in that circle, as its lens bends it.
    virtual bool BeginScopeEyepiece(float /*centreX*/, float /*centreY*/, float /*glass*/, float /*lensWarp*/ = -1,
                                    float /*edgeBlur*/ = 0)
    {
        return false;
    }
    /// `lit`: the disc of the
    /// picture the eye sees, centre and the radii it is dark from and by (the scope's
    /// shadow, over the reticle too); `field`: the edge of the scope's field, the same way.
    /// `apart`: two such circles, either side of the centre by that much (binoculars').
    virtual void DrawScopeEyepiece(float /*centreX*/, float /*centreY*/, float /*glass*/, float /*rim*/,
                                   const float /*lit*/[4], const float /*field*/[4], float /*apart*/ = 0)
    {
    }
    /// The same shadow in a pair of binoculars, over what is drawn: two discs `apart`
    /// to either side of the centre, of these radii, dark from `from` to `to` of them
    /// (fractions of the screen height, the last two of the radii).
    virtual void DrawEyeShadow(float /*centreX*/, float /*centreY*/, float /*apart*/, float /*radiusX*/,
                               float /*radiusY*/, float /*from*/, float /*to*/)
    {
    }
    /// Added to where the next meshes are drawn (metres; ScopeEyepiece::ViewCorrection).
    float _meshCorrection[3] = {0, 0, 0};
    void SetMeshCorrection(float x, float y, float z)
    {
        _meshCorrection[0] = x, _meshCorrection[1] = y, _meshCorrection[2] = z;
    }
    /// A cockpit screen's picture (the OH-58's gunner screen): the frame drawn
    /// so far (the gunner's sight) kept as a texture and the frame cleared; the
    /// faces textured `screen` draw it instead of their own texture this frame.
    virtual void CapturePip() {}
    // (the screen's picture dark: its power off)
    virtual void BlankPip() {}
    /// A second picture: the one just captured kept apart (the AH-64 pilot's
    /// PNVS, his helmet's box), the next capture the screen's (the TADS); with
    /// ShowKeptPip on, the screen's texture draws the kept one instead.
    virtual void KeepPip() {}
    virtual void ShowKeptPip(bool show) {}
    virtual void SetPipScreen(const Texture* screen) {}
    /// The programs of the cockpit screens, the scopes and the thermal sights
    /// made with the mission, not on the first look at one.
    virtual void PrepareScreenPrograms() {}
    // (the inside of the vehicle the camera is in, lit evenly at night: added to
    // every face's own light while it is drawn; 0 0 0 off)
    virtual void SetInteriorGlow(float r, float g, float b) {}
    /// A cockpit's map box (the Mi-24's moving map, config mapScreen): the
    /// map's picture (rows north first), kept until replaced.
    virtual void SetMapScreenImage(int w, int h, const unsigned char* rgba) {}
    /// The faces textured `screen` drawn with it and, in its part `rect`
    /// (u0 v0 u1 v1), the map, two strips crossing at (u, v) of the map over
    /// it; null: the faces as they are.
    /// (`heading`, radians from north: a heading-up moving map when `headingUp`,
    /// the aircraft fixed low in it; else the sheet north up with tapes across it)
    virtual void ComposeMapScreen(const Texture* screen, const float rect[4], float u, float v, float heading = 0,
                                  bool headingUp = false, bool blank = false)
    {
    }
    // the blue force tracker's symbols on the map box: (u, v of the map, kind 0
    // infantry 1 armour 2 aircraft 3 artillery, side 0 ours 1 enemy) each
    void SetMapMarks(const float* marks, int n)
    {
        _mapMarks.assign(marks, marks + std::max(n, 0) * 4);
    }
    std::vector<float> _mapMarks;
    // where on the screen's texture the picture goes (u0, v0, u1, v1; the rest dark)
    void SetPipScreenRect(float u0, float v0, float u1, float v1)
    {
        _pipRect[0] = u0, _pipRect[1] = v0, _pipRect[2] = u1, _pipRect[3] = v1;
    }
    float _pipRect[4] = {0, 0, 1, 1};
    // the picture's pixels on the screen itself (pipResolution[]: a TV's 640x480)
    void SetPipScreenResolution(float w, float h) { _pipRes[0] = w, _pipRes[1] = h; }
    float _pipRes[2] = {640, 480};
    // its scanlines: how many down the picture, and how dark between them
    // (pipScanlines[]={lines, depth}: lines few enough to show on the small
    // screen)
    void SetPipScanlines(float lines, float depth) { _pipScan[0] = lines, _pipScan[1] = depth; }
    float _pipScan[2] = {60, 0.4f};
    // (the cockpit screen in black and white: pipMono)
    bool _pipMono = false;
    void SetPipMono(bool mono) { _pipMono = mono; }
    // (the screen's own texture round the picture keeps its alpha: pipKeepAlpha, the
    // A-10's panel with its instruments' holes)
    bool _pipKeepAlpha = false;
    void SetPipKeepAlpha(bool keep) { _pipKeepAlpha = keep; }
    // (the picture turned left for right: a stock model's screen face mapped mirrored)
    bool _pipMirror = false;
    void SetPipMirror(bool mirror) { _pipMirror = mirror; }
    float _pipTint[3] = {1, 1, 1};
    void SetPipTint(float r, float g, float b) { _pipTint[0] = r, _pipTint[1] = g, _pipTint[2] = b; }
    /// The view inside the circle is bent at its rim like a lens's. `tubeNoise`
    /// >= 0: night vision goggles, whose tube darkens towards its edge and adds
    /// that much grain (no overlay is drawn for them).
    virtual void DrawScopeBackground(float /*centreX*/, float /*centreY*/, float /*innerRadius*/, float /*outerRadius*/,
                                     float /*tubeNoise*/ = -1, float /*lensWarp*/ = -1, float /*edgeBlur*/ = 0)
    {
    }
    /// A vehicle's optical sight (its night channel): the frame drawn so far seen
    /// through its lens, bent and softened towards the rim of the circle
    /// (centre and radius fractions of the screen height), the tube's grain
    /// `tubeNoise` (< 0 none), an image intensifier's green with night vision on.
    /// `shifted`: the circle's middle shows the screen's, wherever the circle is.
    virtual void ApplySightLens(float /*centreX*/, float /*centreY*/, float /*radius*/, float /*lensWarp*/,
                                float /*edgeBlur*/, float /*tubeNoise*/, float /*mono*/ = 0, bool /*shifted*/ = false)
    {
    }
    /// FLIR: the frame drawn so far turned to the thermal sight's picture (grey
    /// on its screen colour, white or black hot, a little grain).
    virtual void ApplyThermal() {}
    /// FLIR: what is drawn next not warm (a sight's overlay drawn with the scene,
    /// by a path that does not set the heat per object).
    virtual void ThermalNotWarm() {}

    /// Read the current shadow depth map back and write it as a grayscale PNG
    /// (top-down) for eyeballing. Returns false if unsupported / nothing rendered.
    virtual bool DumpShadowMap(const char* /*path*/) { return false; }

    /// Called by the window system when the window has been resized (e.g. after
    /// a fullscreen transition completes).  Backends that need to resize their
    /// swap chain should override this.
    virtual void OnWindowResized(int /*w*/, int /*h*/) {}

    /// Post-resize hook — fires after OnWindowResized has finished updating
    /// _w/_h.  Apps register a function pointer here at boot to re-run the
    /// aspect policy when the viewport changes (e.g. async fullscreen
    /// transition completes with a different native resolution than the
    /// initial windowed size).  Without this, aspect settings stay stuck
    /// at the boot-time viewport — UI ends up pillarboxed on a viewport
    /// it was never computed for.
    typedef void (*ResizePostHook)(int w, int h);
    void SetResizePostHook(ResizePostHook hook) { _resizePostHook = hook; }
    void FireResizePostHook(int w, int h)
    {
        if (_resizePostHook)
            _resizePostHook(w, h);
    }

    /// Called when SDL confirms the fullscreen state has actually changed.
    /// This is the single source of truth for _windowed — do NOT set it in
    /// SwitchWindowed (the request is async, confirmation comes via events).
    virtual void OnFullscreenChanged(bool /*windowed*/) {}

  protected:
    // Post-hook fires from OnWindowResized so apps can re-run the aspect policy
    // when the viewport changes.
    ResizePostHook _resizePostHook = nullptr;

    void DrawTextFreeType(const Point2DAbs& pos, float size, const Rect2DAbs& clip, Font* font, PackedColor color,
                          const char* text);
    void DrawTextFreeType3D(Vector3Par pos, Vector3Par up, Vector3Par dir, ClipFlags clip, Font* font,
                            PackedColor color, int spec, const char* text, float x1c, float y1c, float x2c, float y2c);
    float GetText3DWidthFreeType(Font* font, const char* text);
};

extern Engine* GEngine;

#define GLOB_ENGINE (GEngine)

} // namespace Poseidon
#endif
