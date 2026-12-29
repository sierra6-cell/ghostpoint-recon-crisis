#include <PoseidonGL33/EngineGL33.hpp>

#include <Poseidon/Dev/Diag/FrameProfiler.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>

#include <glad/gl.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>

// The graphics card's side of the frame profiler (tests: GPDBG_GPU_TIME=1).
//
// At each phase boundary the card is asked to note the time it gets there. A
// phase's own time is the gap between two notes; how far the card was behind
// the processor at the boundary tells which of the two the frame waits for:
// far behind, it is the card, and time the processor seems to spend in a phase
// may be no more than waiting for it. Read a few frames later, never waited for.
namespace
{
using Poseidon::Dev::FrameProfiler;

constexpr int kFrames = 8;
constexpr int kMarks = 32; // (a phase may be marked more than once a frame)

struct Frame
{
    std::array<GLuint, kMarks> query{};
    std::array<GLint64, kMarks> asked{};
    std::array<int, kMarks> phase{};
    int count = 0;
};

std::array<Frame, kFrames> s_frames;
int s_at = 0;
bool s_open = false;

void Read(Frame& f)
{
    if (f.count < 2)
    {
        return;
    }
    GLint ready = 0;
    glGetQueryObjectiv(f.query[f.count - 1], GL_QUERY_RESULT_AVAILABLE, &ready);
    if (!ready)
    {
        return; // (lost rather than waited for)
    }
    FrameProfiler::GpuRecord rec{};
    GLuint64 before = 0;
    for (int i = 0; i < f.count; i++)
    {
        GLuint64 t = 0;
        glGetQueryObjectui64v(f.query[i], GL_QUERY_RESULT, &t);
        if (i > 0)
        {
            const int p = f.phase[i];
            rec.ms[p] += static_cast<float>(static_cast<double>(t - before) * 1e-6);
            rec.behindMs[p] = static_cast<float>(static_cast<double>(static_cast<GLint64>(t) - f.asked[i]) * 1e-6);
        }
        before = t;
    }
    Poseidon::Dev::GFrameProfiler().AddGpu(rec);
}

void Note(int phase)
{
    Frame& f = s_frames[s_at];
    if (f.count >= kMarks)
    {
        return;
    }
    if (!f.query[f.count])
    {
        glGenQueries(1, &f.query[f.count]);
    }
    glGetInteger64v(GL_TIMESTAMP, &f.asked[f.count]);
    glQueryCounter(f.query[f.count], GL_TIMESTAMP);
    f.phase[f.count++] = phase;
}

// NVIDIA's memory counters (GL_NVX_gpu_memory_info), in KB
constexpr GLenum kMemoryFree = 0x9049, kEvictions = 0x904A, kEvicted = 0x904B;
bool s_memoryInfo = false;

void ReadMemory()
{
    GLint free = 0, times = 0, kb = 0;
    glGetIntegerv(kMemoryFree, &free);
    glGetIntegerv(kEvictions, &times);
    glGetIntegerv(kEvicted, &kb);
    Poseidon::Dev::GFrameProfiler().SetGpuMemory({free / 1024, times, kb / 1024});
}

void OnMark(int phase)
{
    if (phase == FrameProfiler::kFrameBegin)
    {
        if (s_memoryInfo)
        {
            ReadMemory();
        }
        s_at = (s_at + 1) % kFrames;
        Read(s_frames[s_at]);
        s_frames[s_at].count = 0;
        s_open = true;
    }
    if (s_open)
    {
        Note(phase);
    }
}

// What the objects cost the card, by kind (tests: GPDBG_GPU_OBJ=1). Each stretch
// of one kind has a query of each sort round it; read a few frames later.
constexpr int kStretches = 160;
constexpr int kSorts = 4; // time, pixels shaded, samples kept, points
constexpr GLenum kSortQuery[kSorts] = {GL_TIME_ELAPSED, 0x82F4 /*FRAGMENT_SHADER_INVOCATIONS*/, GL_SAMPLES_PASSED,
                                       0x82F0 /*VERTEX_SHADER_INVOCATIONS*/};
constexpr int kKinds = static_cast<int>(Engine::GpuKind::Count);

struct CountFrame
{
    std::array<std::array<GLuint, kSorts>, kStretches> query{};
    std::array<int, kStretches> kind{};
    int count = 0;
};
std::array<CountFrame, kFrames> s_counts;
int s_countAt = 0;
uint32_t s_countFrame = 0;
bool s_counting = false; // (a stretch is open)
bool s_shaderCounts = false;
double s_sum[kKinds][kSorts] = {};
int s_stretches[kKinds] = {};
int s_countedFrames = 0, s_lostFrames = 0, s_fullFrames = 0;
std::chrono::steady_clock::time_point s_countLogged;

bool HasSort(int sort)
{
    return s_shaderCounts || (sort != 1 && sort != 3);
}

void EndStretch()
{
    if (!s_counting)
    {
        return;
    }
    for (int q = 0; q < kSorts; q++)
    {
        if (HasSort(q))
        {
            glEndQuery(kSortQuery[q]);
        }
    }
    s_counting = false;
}

void ReadCounts(CountFrame& f)
{
    if (f.count == 0)
    {
        return;
    }
    GLint ready = 0;
    glGetQueryObjectiv(f.query[f.count - 1][0], GL_QUERY_RESULT_AVAILABLE, &ready);
    if (!ready)
    {
        s_lostFrames++;
        return;
    }
    s_countedFrames++;
    s_fullFrames += f.count == kStretches;
    for (int i = 0; i < f.count; i++)
    {
        s_stretches[f.kind[i]]++;
        for (int q = 0; q < kSorts; q++)
        {
            if (HasSort(q))
            {
                GLuint64 v = 0;
                glGetQueryObjectui64v(f.query[i][q], GL_QUERY_RESULT, &v);
                s_sum[f.kind[i]][q] += static_cast<double>(v);
            }
        }
    }
}

void LogCounts()
{
    const auto now = std::chrono::steady_clock::now();
    if (s_countedFrames == 0 || now - s_countLogged < std::chrono::seconds(5))
    {
        return;
    }
    s_countLogged = now;
    static const char* names[kKinds] = {"depth first", "near forest", "far forest", "plants", "other"};
    const double n = s_countedFrames;
    for (int k = 0; k < kKinds; k++)
    {
        LOG_INFO(Graphics,
                 "GPU objects: {}: {:.2f} ms, {:.2f} M pixels shaded, {:.2f} M samples kept, {:.3f} M points, {:.1f} stretches",
                 names[k], s_sum[k][0] / n * 1e-6, s_sum[k][1] / n * 1e-6, s_sum[k][2] / n * 1e-6,
                 s_sum[k][3] / n * 1e-6, s_stretches[k] / n);
    }
    LOG_INFO(Graphics, "GPU objects: over {} frames, {} not ready in time, {} with more stretches than counted",
             s_countedFrames, s_lostFrames, s_fullFrames);
    std::memset(s_sum, 0, sizeof s_sum);
    std::memset(s_stretches, 0, sizeof s_stretches);
    s_countedFrames = s_lostFrames = s_fullFrames = 0;
}
} // namespace

bool EngineGL33::CountsGpu() const
{
    static const bool on = std::getenv("GPDBG_GPU_OBJ") != nullptr;
    return on && _glContext;
}

void EngineGL33::CountGpu(GpuKind kind)
{
    if (!CountsGpu())
    {
        return;
    }
    FlushQueues();
    EndStretch();
    if (kind == GpuKind::None)
    {
        return;
    }
    if (GetFrameCounter() != s_countFrame)
    {
        s_countFrame = GetFrameCounter();
        s_countAt = (s_countAt + 1) % kFrames;
        ReadCounts(s_counts[s_countAt]);
        s_counts[s_countAt].count = 0;
        LogCounts();
    }
    CountFrame& f = s_counts[s_countAt];
    if (f.count >= kStretches)
    {
        return;
    }
    auto& query = f.query[f.count];
    if (!query[0])
    {
        glGenQueries(kSorts, query.data());
    }
    for (int q = 0; q < kSorts; q++)
    {
        if (HasSort(q))
        {
            glBeginQuery(kSortQuery[q], query[q]);
        }
    }
    f.kind[f.count++] = static_cast<int>(kind);
    s_counting = true;
}

void EngineGL33::InitGpuTiming()
{
    s_counts = {};
    s_counting = false;
    s_shaderCounts = false;
    if (CountsGpu())
    {
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n && !s_shaderCounts; i++)
        {
            const auto* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            s_shaderCounts = name && std::strcmp(name, "GL_ARB_pipeline_statistics_query") == 0;
        }
        LOG_INFO(Graphics, "GPU objects: counting, shader counts {}", s_shaderCounts ? "too" : "not to be had here");
    }
    s_frames = {}; // (a new context: the old one's queries went with it)
    s_open = false;
    static const bool on = std::getenv("GPDBG_GPU_TIME") != nullptr;
    s_memoryInfo = false;
    if (on && _glContext)
    {
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n && !s_memoryInfo; i++)
        {
            const auto* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            s_memoryInfo = name && std::strcmp(name, "GL_NVX_gpu_memory_info") == 0;
        }
    }
    Poseidon::Dev::GFrameProfiler().SetOnMark(on && _glContext ? OnMark : nullptr);
}

void EngineGL33::DeinitGpuTiming()
{
    Poseidon::Dev::GFrameProfiler().SetOnMark(nullptr);
    s_open = false;
}
