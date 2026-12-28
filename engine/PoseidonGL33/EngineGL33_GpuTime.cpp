#include <PoseidonGL33/EngineGL33.hpp>

#include <Poseidon/Dev/Diag/FrameProfiler.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>

#include <glad/gl.h>

#include <array>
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
} // namespace

void EngineGL33::InitGpuTiming()
{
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
