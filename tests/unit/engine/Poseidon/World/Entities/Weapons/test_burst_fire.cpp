#include <Poseidon/World/Entities/Weapons/BurstFire.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace Poseidon::BurstFire;

TEST_CASE("A light machine gun's bursts are three to six rounds, with pauses longer at range", "[weapons]")
{
    for (const float range : {15.0f, 100.0f, 250.0f, 400.0f})
    {
        State state;
        std::vector<int> bursts;
        std::vector<float> pauses;
        float now = 100, last = 0;
        int n = 0;
        for (; now < 220; now += 0.02f)
        {
            if (now - last < 0.0909f || !Ready(state, now - last))
            {
                continue; // (the gun's own rate)
            }
            if (now - last > 0.3f)
            {
                if (n)
                {
                    bursts.push_back(n);
                    pauses.push_back(now - last);
                }
                n = 0;
            }
            const float random = static_cast<float>((bursts.size() * 37) % 100) / 100;
            Fired(state, now - last, range, random, 1 - random);
            last = now;
            n++;
        }
        REQUIRE(bursts.size() > 20);
        for (size_t i = 0; i < bursts.size(); i++)
        {
            CHECK(bursts[i] >= Least);
            CHECK(bursts[i] <= Most);
            CHECK(pauses[i] >= Pause(range, 0) - 0.01f);
            CHECK(pauses[i] <= Pause(range, 1) + 0.03f);
        }
    }
    CHECK(Rounds(0, 1) == Most);
    CHECK(Rounds(Far, 1) <= Least + 1);
    CHECK(Pause(300, 0.5f) > 2 * Pause(50, 0.5f));
}

TEST_CASE("A burst broken off is begun anew", "[weapons]")
{
    State state{2, 0.7f};
    CHECK(Ready(state, 5));
    Fired(state, 5, 100, 0, 0.5f);
    CHECK(state.left == Least - 1);
}
