#include <Poseidon/Dev/Diag/StutterLog.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Foundation/Platform/AppConfig.hpp>
#include <Poseidon/Foundation/Common/GamePaths.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

namespace Poseidon::Dev::Stutter
{

namespace
{
using Clock = std::chrono::steady_clock;

constexpr float LeastMs = 25;        // (a frame under this is never slow)
constexpr float SummaryEvery = 10;   // seconds
constexpr float NotAFrameMs = 5000;  // (longer: a mission loading, or the game in the background)

struct State
{
    bool asked = false; // (the switches looked at)
    bool on = false;
    FILE* file = nullptr;
    std::string path;
    std::thread::id mainThread;
    Scope* open = nullptr;
    Frame frame;
    Clock::time_point began, last, summaryFrom;
    bool haveLast = false;
    float usual = 0;
    std::vector<float> gaps; // (since the last summary)
    int slow = 0;
};

State& Get()
{
    static State state;
    return state;
}

float Ms(Clock::time_point a, Clock::time_point b)
{
    return std::chrono::duration<float, std::milli>(b - a).count();
}

void Summary(State& s, Clock::time_point now)
{
    if (!s.file || s.gaps.empty())
    {
        return;
    }
    std::sort(s.gaps.begin(), s.gaps.end());
    float sum = 0;
    for (const float g : s.gaps)
    {
        sum += g;
    }
    const size_t n = s.gaps.size();
    std::fprintf(s.file, "[frames] t=%.1f n=%d avg=%.1f p95=%.1f p99=%.1f max=%.1f slow=%d\n", Ms(s.began, now) / 1000,
                 static_cast<int>(n), sum / n, s.gaps[std::min(n - 1, n * 95 / 100)],
                 s.gaps[std::min(n - 1, n * 99 / 100)], s.gaps.back(), s.slow);
    std::fflush(s.file);
    s.gaps.clear();
    s.slow = 0;
    s.summaryFrom = now;
}
} // namespace

const char* WorkName(int work)
{
    static const char* const names[WorkCount] = {"texture open", "texture upload", "model",   "model buffer",
                                                 "ground",       "ai",             "vehicles", "scripts",
                                                 "sensors",      "screen",         "scope"};
    return work >= 0 && work < WorkCount ? names[work] : "?";
}

void Frame::Add(Work work, float time, const char* name)
{
    ms[static_cast<int>(work)] += time;
    count[static_cast<int>(work)]++;
    if (!name || !*name || time < 0.5f)
    {
        return;
    }
    const auto at = std::find_if(slowest.begin(), slowest.end(), [time](const Item& i) { return i.ms < time; });
    if (at == slowest.end() && slowest.size() >= MostItems)
    {
        return;
    }
    slowest.insert(at, Item{work, time, name});
    if (slowest.size() > MostItems)
    {
        slowest.pop_back();
    }
}

void Frame::Clear()
{
    ms.fill(0);
    count.fill(0);
    slowest.clear();
}

bool IsSlow(float gapMs, float usualMs, float leastMs)
{
    return gapMs >= leastMs && gapMs >= 1.7f * usualMs;
}

std::string Line(double atSeconds, float gapMs, float usualMs, const FrameProfiler::FrameRecord& phases,
                 const Frame& work)
{
    char text[160];
    std::snprintf(text, sizeof(text), "[slow] t=%.1f frame=%.1f usual=%.1f |", atSeconds, gapMs, usualMs);
    std::string line = text;
    for (int p = 0; p < FrameProfiler::PhaseCount; p++)
    {
        if (phases.ms[p] >= 1)
        {
            std::snprintf(text, sizeof(text), " %s %.1f", FrameProfiler::PhaseName(p), phases.ms[p]);
            line += text;
        }
    }
    // (between the frames: the windows' messages, the sensors, the frame cap's wait)
    if (gapMs - phases.totalMs >= 1)
    {
        std::snprintf(text, sizeof(text), " between %.1f", gapMs - phases.totalMs);
        line += text;
    }
    line += " |";
    for (int w = 0; w < WorkCount; w++)
    {
        if (work.ms[w] >= 0.3f)
        {
            std::snprintf(text, sizeof(text), " %s %.1f (%d)", WorkName(w), work.ms[w], work.count[w]);
            line += text;
        }
    }
    line += " |";
    for (const Item& i : work.slowest)
    {
        std::snprintf(text, sizeof(text), " %s=%.1f", i.name.c_str(), i.ms);
        line += text;
    }
    return line;
}

bool On()
{
    State& s = Get();
    if (!s.asked)
    {
        s.asked = true;
        const char* env = std::getenv("GHOSTPOINT_STUTTER_LOG");
        if (AppConfig::Instance().StutterLog() || (env && *env && std::strcmp(env, "0") != 0))
        {
            SetOn(true);
        }
    }
    return s.on;
}

void SetOn(bool on)
{
    State& s = Get();
    s.asked = true;
    if (on == s.on)
    {
        return;
    }
    const auto now = Clock::now();
    if (!on)
    {
        Summary(s, now);
        std::fclose(s.file);
        s.file = nullptr;
        s.path.clear();
        s.on = false;
        return;
    }
    const std::filesystem::path dir = std::filesystem::path(GamePaths::Instance().UserContentDir()) / "logs";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    Foundation::WipeOldFiles(dir.string(), "stutter_", ".txt", 10);
    std::string name = Foundation::MakeTimestampedLogName("stutter");
    if (const size_t dot = name.rfind('.'); dot != std::string::npos)
    {
        name.resize(dot);
    }
    s.path = (dir / (name + ".txt")).string();
    s.file = std::fopen(s.path.c_str(), "w");
    if (!s.file)
    {
        LOG_WARN(Core, "Stutter log: cannot write {}", s.path);
        s.path.clear();
        return;
    }
    std::fprintf(s.file, "# Times in ms. [slow]: a frame well over the usual | the frame's parts | the work in it, how many "
                         "| its slowest single things. [frames]: all frames of the last seconds.\n");
    LOG_INFO(Core, "Stutter log: writing {}", s.path);
    s.mainThread = std::this_thread::get_id();
    s.frame.Clear();
    s.gaps.clear();
    s.slow = 0;
    s.usual = 0;
    s.haveLast = false;
    s.began = s.summaryFrom = now;
    s.on = true;
}

const std::string& Path()
{
    return Get().path;
}

void EndFrame(const FrameProfiler::FrameRecord& phases)
{
    if (!On())
    {
        return;
    }
    State& s = Get();
    const auto now = Clock::now();
    const float gap = s.haveLast ? Ms(s.last, now) : 0;
    s.last = now;
    if (s.haveLast && gap < NotAFrameMs)
    {
        s.gaps.push_back(gap);
        if (s.usual > 0 && IsSlow(gap, s.usual, LeastMs))
        {
            s.slow++;
            std::fprintf(s.file, "%s\n", Line(Ms(s.began, now) / 1000, gap, s.usual, phases, s.frame).c_str());
        }
        // (the usual frame follows slowly, one slow frame hardly moving it)
        s.usual = s.usual > 0 ? s.usual + 0.05f * (std::min(gap, 2 * s.usual) - s.usual) : gap;
    }
    else if (s.haveLast)
    {
        std::fprintf(s.file, "[pause] t=%.1f %.0f\n", Ms(s.began, now) / 1000, gap);
    }
    s.haveLast = true;
    s.frame.Clear();
    if (Ms(s.summaryFrom, now) >= SummaryEvery * 1000)
    {
        Summary(s, now);
    }
}

Scope::Scope(Work work, const char* name) : _work(work), _on(On()), _name(name)
{
    if (_on && std::this_thread::get_id() != Get().mainThread)
    {
        _on = false;
    }
    if (_on)
    {
        _outer = Get().open;
        Get().open = this;
        _start = Clock::now();
    }
}

Scope::~Scope()
{
    if (!_on)
    {
        return;
    }
    State& s = Get();
    const float ms = Ms(_start, Clock::now());
    s.open = _outer;
    if (_outer)
    {
        _outer->_inside += ms;
    }
    s.frame.Add(_work, std::max(ms - _inside, 0.0f), _name);
}

} // namespace Poseidon::Dev::Stutter
