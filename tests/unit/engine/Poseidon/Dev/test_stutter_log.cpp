#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Dev/Diag/StutterLog.hpp>

using namespace Poseidon::Dev;

TEST_CASE("Stutter log: slow is well over the usual frame, and long enough to see", "[dev][stutter]")
{
    CHECK(Stutter::IsSlow(40, 12, 25));
    CHECK_FALSE(Stutter::IsSlow(20, 5, 25));  // (too short to see)
    CHECK_FALSE(Stutter::IsSlow(40, 35, 25)); // (as slow as the rest)
}

TEST_CASE("Stutter log: a frame keeps its slowest few things, the longest first", "[dev][stutter]")
{
    Stutter::Frame frame;
    for (int i = 1; i <= 10; i++)
    {
        frame.Add(Stutter::Work::Model, static_cast<float>(i), ("m" + std::to_string(i)).c_str());
    }
    frame.Add(Stutter::Work::Ai, 50, nullptr);
    REQUIRE(frame.slowest.size() == Stutter::Frame::MostItems);
    CHECK(frame.slowest.front().name == "m10");
    CHECK(frame.slowest.back().name == "m5");
    CHECK(frame.count[static_cast<int>(Stutter::Work::Model)] == 10);
    CHECK(frame.ms[static_cast<int>(Stutter::Work::Model)] == 55);
    frame.Clear();
    CHECK(frame.slowest.empty());
    CHECK(frame.count[static_cast<int>(Stutter::Work::Model)] == 0);
}

TEST_CASE("Stutter log: a slow frame's line says where its time went", "[dev][stutter]")
{
    FrameProfiler::FrameRecord phases;
    phases.ms[FrameProfiler::PhaseAiVehicles] = 30;
    phases.totalMs = 45;
    Stutter::Frame frame;
    frame.Add(Stutter::Work::TextureUpload, 12, "gr\\w\\m16.paa");
    const std::string line = Stutter::Line(3.5, 60, 14, phases, frame);
    CHECK(line.find("frame=60.0 usual=14.0") != std::string::npos);
    CHECK(line.find("ai+veh 30.0") != std::string::npos);
    CHECK(line.find("between 15.0") != std::string::npos);
    CHECK(line.find("texture upload 12.0 (1)") != std::string::npos);
    CHECK(line.find("gr\\w\\m16.paa=12.0") != std::string::npos);
}
