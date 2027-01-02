#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Graphics/Rendering/Effects/FlipSwing.hpp>

using namespace Poseidon;

TEST_CASE("A lingering puff's flipbook swings without a jump", "[particles]")
{
    float last = FlipSwing(0, 7, 0.3f), low = 1, high = 0;
    for (float t = 0.05f; t < 45; t += 0.05f)
    {
        const float p = FlipSwing(t, 7, 0.3f);
        CHECK(std::fabs(p - last) < 0.03f);
        low = std::min(low, p);
        high = std::max(high, p);
        last = p;
    }
    CHECK(low >= SwingFrom - 0.001f);
    CHECK(low < SwingFrom + 0.02f);
    CHECK(high <= SwingTo + 0.001f);
    CHECK(high > SwingTo - 0.02f);
}
