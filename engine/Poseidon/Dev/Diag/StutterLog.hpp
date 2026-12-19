#pragma once

#include <Poseidon/Dev/Diag/FrameProfiler.hpp>

#include <array>
#include <chrono>
#include <string>
#include <vector>

// The stutter log: the frames that took much longer than those round them,
// and what they spent the time on. Off by default; on with --stutter-log, with
// GHOSTPOINT_STUTTER_LOG=1, or in the dev panel's Perf tab. Writes
// logs/stutter_<time>.txt in the user's game folder.
namespace Poseidon::Dev::Stutter
{

enum class Work
{
    TextureOpen,   // a texture's file opened, its header read
    TextureUpload, // its pixels read and sent to the graphics card
    Model,         // a model loaded
    ModelBuffer,   // a model's vertex buffer made
    Ground,        // a piece of the ground built
    Ai,            // groups and units thinking
    Vehicles,      // everything that moves, moved
    Scripts,       // the mission's scripts
    Sensors,       // who sees whom
    Screen,        // a cockpit screen's picture
    Scope,         // the surroundings of a scope or goggles
    Count
};
constexpr int WorkCount = static_cast<int>(Work::Count);
const char* WorkName(int work);

struct Item
{
    Work work;
    float ms;
    std::string name;
};

// What one frame did: each kind's own time (a model's without the textures
// opened in it), how many, and the slowest single things.
struct Frame
{
    std::array<float, WorkCount> ms{};
    std::array<int, WorkCount> count{};
    std::vector<Item> slowest; // the longest first, at most MostItems
    static constexpr size_t MostItems = 6;

    void Add(Work work, float ms, const char* name);
    void Clear();
};

// Slow: at least `least` ms, and well over the usual frame
bool IsSlow(float gapMs, float usualMs, float leastMs);
// One slow frame's line
std::string Line(double atSeconds, float gapMs, float usualMs, const FrameProfiler::FrameRecord& phases,
                 const Frame& work);

bool On();
void SetOn(bool on);
// The file being written (empty when off)
const std::string& Path();
// After each frame (World::Simulate), with its phases
void EndFrame(const FrameProfiler::FrameRecord& phases);

// Times the work in its scope on the main thread, while the log is on
class Scope
{
  public:
    explicit Scope(Work work, const char* name = nullptr);
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

  private:
    using Clock = std::chrono::steady_clock;
    Work _work;
    bool _on;
    const char* _name;
    Scope* _outer = nullptr;
    float _inside = 0; // (the time of the scopes in this one)
    Clock::time_point _start;
};

} // namespace Poseidon::Dev::Stutter
