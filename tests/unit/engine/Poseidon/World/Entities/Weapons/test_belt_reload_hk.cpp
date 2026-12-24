#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/BeltReloadHk.hpp>

using namespace Poseidon;
using namespace Poseidon::BeltHk;
using Catch::Approx;

namespace
{
// The HK21 in its model's frame (`turned` 1 as the files have it, -1 half round): its
// cover hinged at its front, the box under it, the belt coming in from the left.
struct Setup
{
    Place at;
    Extra x;
    Matrix4 rest, vest, right;
    Vector3 wrist;
};

Setup Gun(float turned)
{
    Setup s;
    s.at.back = Vector3(turned, 0, 0);
    const auto v = [&](float along, float y, float r) { return s.at.To(along, y, r); };
    s.at.hinge = v(-0.299f, 0.042f, -0.009f);
    s.at.cover = v(-0.229f, 0.035f, -0.024f);
    s.at.box = v(-0.249f, -0.029f, -0.004f);
    s.at.boxHalf = 0.076f;
    for (int n = 1; n <= s.at.rounds; n++)
    {
        s.at.round[n] = v(-0.255f, 0.046f - (n > 4 ? 0.006f * (n - 4) : 0), -0.014f - 0.007f * n);
    }
    s.x.coverRear = v(-0.213f, 0.014f, -0.011f);
    s.x.tab = v(-0.245f, 0.046f, 0.002f);
    s.x.handleFront = v(-0.456f, 0.090f, -0.058f);
    s.x.handleRear = v(-0.315f, 0.132f, -0.036f);
    s.wrist = Vector3(0.638f * turned, 1.42f, -0.071f * turned);
    const Matrix4 any = MIdentity;
    s.rest = Pose(any, s.wrist, v(-0.45f, -0.02f, -0.03f), v(-0.8f, 0.3f, 0.5f), v(0, 0.8f, 0.5f), 0.1f, 0.03f);
    s.vest = Pose(any, s.wrist, v(0.15f, -0.35f, -0.15f), v(0.3f, -0.8f, 0.5f), v(0.8f, 0.2f, 0.5f), 0.1f, 0.03f);
    s.right = Pose(any, s.wrist * -1, v(0.128f, -0.02f, 0), v(-0.8f, -0.3f, -0.3f), v(0, 0, -1), 0.1f, 0.03f);
    return s;
}
} // namespace

TEST_CASE("the HK21's reload steps come one after the other", "[beltreload][weapon][hk21]")
{
    const Times& s = SwapTimes;
    const float swap[] = {0, s.cover, s.opened, s.drawn, s.box, s.off, s.gone, s.out, s.under, s.in,
                          s.belt, s.laid, s.top, s.shut, s.handle, s.back, s.slap, s.rest};
    for (size_t i = 1; i < std::size(swap); i++)
    {
        CHECK(swap[i] > swap[i - 1]);
    }
    const Times& t = ThreadTimes;
    const float thread[] = {0, t.box, t.off, t.gone, t.out, t.under, t.in, t.tab, t.pushed, t.grab, t.pull,
                            t.handle, t.back, t.slap, t.rest};
    for (size_t i = 1; i < std::size(thread); i++)
    {
        CHECK(thread[i] > thread[i - 1]);
    }
    CHECK(t.grip > t.pull);
    CHECK(KindOf(0) == Thread);
    CHECK(KindOf(30) == Swap);
}

TEST_CASE("the HK21's cover swings down at its rear with the box, only with rounds left", "[beltreload][weapon][hk21]")
{
    CHECK(Cover(Swap, 0) == 0);
    CHECK(Cover(Swap, SwapTimes.opened) == Approx(-CoverDown));
    CHECK(Cover(Swap, SwapTimes.laid) == Approx(-CoverDown));
    CHECK(Cover(Swap, SwapTimes.shut) == Approx(0).margin(1e-5));
    CHECK(Cover(Thread, 3) == 0);
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Gun(turned);
        const Matrix4 down = BeltReload::Turned(s.at, -CoverDown);
        CHECK(down.FastTransform(s.at.hinge).Distance(s.at.hinge) < 1e-5f);
        CHECK(down.FastTransform(s.x.coverRear).Y() < s.x.coverRear.Y() - 0.03f);
        // (the box goes down with it)
        CHECK(BoxMoved(s.at, Swap, MIdentity, SwapTimes.opened).FastTransform(s.at.box).Y() < s.at.box.Y() - 0.01f);
    }
}

TEST_CASE("the HK21's new belt comes in from the left, the right hand pulling its last part", "[beltreload][weapon][hk21]")
{
    const Times& t = ThreadTimes;
    CHECK(BeltOff(Thread, t.out + 0.1f) == Approx(Threaded));
    CHECK(BeltOff(Thread, t.pushed) == Approx(Pulled));
    CHECK(BeltOff(Thread, t.pull) == Approx(0).margin(1e-5));
    CHECK(BeltOff(Swap, 3) == 0);
    CHECK(TabShown(Thread, t.tab));
    CHECK_FALSE(TabShown(Thread, t.box));
    CHECK_FALSE(TabShown(Swap, 4));
    const Handle pulling = HandleAt(Thread, (t.handle + t.back) / 2);
    CHECK(pulling.open);
    CHECK_FALSE(pulling.locked);
    const Handle locked = HandleAt(Thread, (t.back + t.slap) / 2);
    CHECK(locked.locked);
    CHECK(locked.back == Approx(1));
    CHECK(HandleAt(Thread, t.slap + 0.01f).back == 0);
}

TEST_CASE("the HK21's hands move without jumps", "[beltreload][weapon][hk21]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Gun(turned);
        for (const Kind kind : {Thread, Swap})
        {
            Vector3 was = LeftHand(s.at, s.x, kind, s.rest, s.vest, s.wrist, 0).FastTransform(s.wrist);
            Vector3 wasRight = RightHand(s.at, s.x, kind, s.right, s.wrist * -1, 0).FastTransform(s.wrist * -1);
            CHECK(was.Distance(s.rest.FastTransform(s.wrist)) < 1e-4f);
            float most = 0, mostRight = 0, at = 0;
            for (float time = 0.01f; time <= Length(kind) + 1e-3f; time += 0.01f)
            {
                const Vector3 now = LeftHand(s.at, s.x, kind, s.rest, s.vest, s.wrist, time).FastTransform(s.wrist);
                const Vector3 nowRight =
                    RightHand(s.at, s.x, kind, s.right, s.wrist * -1, time).FastTransform(s.wrist * -1);
                // (but the slap itself, quick)
                const bool slap = time > Of(kind).slap - 0.13f && time < Of(kind).slap + 0.01f;
                if (!slap && now.Distance(was) > most)
                {
                    most = now.Distance(was), at = time;
                }
                mostRight = std::max(mostRight, nowRight.Distance(wasRight));
                was = now, wasRight = nowRight;
            }
            INFO("kind " << kind << " turned " << turned << " worst at " << at);
            CHECK(most < 0.03f);
            CHECK(mostRight < 0.03f);
            CHECK(was.Distance(s.rest.FastTransform(s.wrist)) < 1e-3f);
        }
    }
}
