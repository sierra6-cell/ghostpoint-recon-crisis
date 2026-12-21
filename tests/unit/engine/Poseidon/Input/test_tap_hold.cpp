#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Input/TapHold.hpp>

using Poseidon::TapHold;

namespace
{
constexpr float Frame = 0.02f;

// Held `seconds`; whether a tap came before the release, and whether it was held.
bool Press(TapHold& key, float seconds, bool& early)
{
    early = key.Update(true, true, true, Frame);
    for (float t = 0; t < seconds; t += Frame)
    {
        early |= key.Update(true, false, true, Frame);
    }
    return key.Held();
}
} // namespace

TEST_CASE("TapHold: a short press is a tap, on release, and never held", "[Input][TapHold]")
{
    TapHold key;
    bool early = false;
    CHECK_FALSE(Press(key, 0.1f, early));
    CHECK_FALSE(early);
    CHECK(key.Update(false, false, true, Frame));
    CHECK_FALSE(key.Update(false, false, true, Frame));
}

TEST_CASE("TapHold: spent, it is held no more until it is let go", "[Input][TapHold]")
{
    TapHold key(0.3f);
    bool early = false;
    CHECK_FALSE(Press(key, 0.2f, early)); // (its own length of a tap)
    CHECK(key.Update(false, false, true, Frame));
    CHECK(Press(key, 0.4f, early));
    key.Spend();
    CHECK_FALSE(key.Held());
    CHECK_FALSE(key.Update(true, false, true, Frame));
    CHECK_FALSE(key.Held());
    CHECK_FALSE(key.Update(false, false, true, Frame));
    CHECK_FALSE(Press(key, 0.1f, early));
    CHECK(key.Update(false, false, true, Frame));
}

TEST_CASE("TapHold: a long press is held, and its release no tap", "[Input][TapHold]")
{
    TapHold key;
    bool early = false;
    CHECK(Press(key, 0.5f, early));
    CHECK_FALSE(early);
    CHECK_FALSE(key.Update(false, false, true, Frame));
    CHECK_FALSE(key.Held());
}

TEST_CASE("TapHold: down and up within one frame is a tap", "[Input][TapHold]")
{
    TapHold key;
    CHECK_FALSE(key.Update(false, true, true, Frame));
    CHECK(key.Update(false, false, true, Frame));
    CHECK_FALSE(key.Update(false, false, true, Frame));
}

TEST_CASE("TapHold: a key not yet held in the frame it goes down in can still be held", "[Input][TapHold]")
{
    TapHold key(0.3f);
    CHECK_FALSE(key.Update(false, true, true, Frame));
    for (float t = 0; t < 0.4f; t += Frame)
    {
        CHECK_FALSE(key.Update(true, false, true, Frame));
    }
    CHECK(key.Held());
    key.Spend();
    CHECK_FALSE(key.Update(false, false, true, Frame));
    // (begun where it isn't allowed: nothing, as any other)
    CHECK_FALSE(key.Update(false, true, false, Frame));
    CHECK_FALSE(key.Update(true, false, true, 1.0f));
    CHECK_FALSE(key.Held());
}

TEST_CASE("TapHold: a press begun where it isn't allowed counts for nothing", "[Input][TapHold]")
{
    TapHold key;
    CHECK_FALSE(key.Update(true, true, false, Frame));
    CHECK_FALSE(key.Update(true, false, true, 1.0f));
    CHECK_FALSE(key.Held());
    CHECK_FALSE(key.Update(false, false, true, Frame));
    // (and one cut short by it)
    key.Update(true, true, true, Frame);
    key.Update(true, false, false, Frame);
    CHECK_FALSE(key.Update(false, false, true, Frame));
}
