#include <Poseidon/Game/Campaign/PatrolPlan.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
constexpr float Turn = 6.2831853f;

float Roll(uint32_t& seed)
{
    seed = seed ? seed : 0x9e3779b9u;
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return float(seed >> 8) / float(1 << 24);
}

Pos Out(Pos p, float angle, float metres)
{
    return {p.x + std::sin(angle) * metres, p.z + std::cos(angle) * metres};
}

// Somewhere a man can walk: dry, on the map, not a cliff.
bool Walkable(const Ground& ground, Pos p)
{
    const float size = ground.Size();
    if (p.x < 100 || p.z < 100 || p.x > size - 100 || p.z > size - 100 || !ground.Dry(p))
    {
        return false;
    }
    const float h = ground.Height(p);
    return std::fabs(ground.Height({p.x + 10, p.z}) - h) < 8 && std::fabs(ground.Height({p.x, p.z + 10}) - h) < 8;
}

float Bearing(Pos from, Pos to)
{
    return std::atan2(to.x - from.x, to.z - from.z);
}

bool Apart(const std::vector<Pos>& taken, Pos p, float metres)
{
    return std::all_of(taken.begin(), taken.end(), [&](Pos q) { return Distance(p, q) >= metres; });
}
} // namespace

Pos SquareMiddle(Pos p)
{
    return {std::floor(p.x / 100) * 100 + 50, std::floor(p.z / 100) * 100 + 50};
}

GarrisonSplit SplitGarrison(int men, bool quiet)
{
    GarrisonSplit split;
    int left = std::max(0, men);
    const int core = std::min(left, std::max(4, (men * 2 + 4) / 5));
    left -= core;
    split.core = core;
    // in turn, what there are men for
    const std::pair<PatrolRole, int> order[] = {
        {PatrolRole::Square, 3}, {PatrolRole::Post, 2},   {PatrolRole::OffDuty, 3}, {PatrolRole::Roving, 3},
        {PatrolRole::Square, 2}, {PatrolRole::Post, 2},   {PatrolRole::Square, 3},  {PatrolRole::Roving, 3},
        {PatrolRole::Square, 2}, {PatrolRole::OffDuty, 3}};
    int roving = 0;
    for (const auto& [role, want] : order)
    {
        const bool rove = role == PatrolRole::Roving;
        if ((quiet && role != PatrolRole::Square) || (rove && men < (roving ? SecondRovingFrom : RovingFrom)))
        {
            continue;
        }
        // (a patrol of two where there are not three)
        const int n = role == PatrolRole::Square ? std::min(want, left) : want;
        if (n < 2 || n > left)
        {
            continue;
        }
        split.groups.push_back({role, n});
        left -= n;
        roving += rove ? 1 : 0;
    }
    split.core += left;
    return split;
}

std::vector<Pos> RovingLoop(const Ground& ground, Pos home, Pos insertion, uint32_t& seed)
{
    std::vector<Pos> loop;
    const size_t points = 4 + size_t(Roll(seed) * 2.99f);
    for (int tries = 0; tries < 80 && loop.size() < points; tries++)
    {
        const Pos p = Out(home, Roll(seed) * Turn, RovingReach * std::sqrt(0.08f + 0.9f * Roll(seed)));
        if (Walkable(ground, p) && Distance(p, insertion) >= PatrolClearOfLanding && Apart(loop, p, 150))
        {
            loop.push_back(p);
        }
    }
    // (round about it, not back and forth)
    std::sort(loop.begin(), loop.end(), [&](Pos a, Pos b) { return Bearing(home, a) < Bearing(home, b); });
    return loop;
}

std::vector<PatrolGroup> PlanPatrols(const Ground& ground, const GarrisonSplit& split, Pos objective, Pos insertion,
                                     const std::vector<Pos>& ways, const std::vector<Pos>& taken, uint32_t seed)
{
    std::vector<PatrolGroup> plan;
    std::vector<Pos> used = taken;
    size_t way = 0;
    const float first = Roll(seed) * Turn;
    int square = 0;
    for (const auto& [role, men] : split.groups)
    {
        PatrolGroup g;
        g.role = role;
        g.men = men;
        bool found = false;
        if (role == PatrolRole::Square)
        {
            // spread round it, near ones and far ones
            for (int tries = 0; tries < 40 && !found; tries++)
            {
                const float a = first + 2.4f * square + (Roll(seed) - 0.5f) * (0.6f + 0.15f * tries);
                const float far = square % 2 ? 0.5f + 0.5f * Roll(seed) : 0.5f * Roll(seed);
                const Pos p = SquareMiddle(Out(objective, a, SquareNear + (SquareFar - SquareNear) * far));
                if (!Walkable(ground, p) || Distance(p, insertion) < PatrolClearOfLanding || !Apart(used, p, 180))
                {
                    continue;
                }
                std::vector<Pos> loop;
                const float start = Roll(seed) * Turn;
                for (int k = 0; k < 6; k++)
                {
                    const Pos q = Out(p, start + k * Turn / 6, SquareRound * (0.3f + 0.6f * Roll(seed)));
                    if (Walkable(ground, q))
                    {
                        loop.push_back(q);
                    }
                }
                if (loop.size() >= 3)
                {
                    g.home = p;
                    g.loop = loop;
                    found = true;
                }
            }
            square++;
        }
        else if (role == PatrolRole::Post)
        {
            // the best view down the next way in, from a little off it
            const Pos to = ways.empty() ? Out(objective, Roll(seed) * Turn, 1000) : ways[way % ways.size()];
            way++;
            const float along = Bearing(objective, to);
            float best = -1e9f;
            for (int k = 0; k < 40; k++)
            {
                const float out = 150 + 300 * Roll(seed), off = (Roll(seed) - 0.5f) * 1.2f;
                const Pos p = Out(objective, along + off, out);
                if (!Walkable(ground, p) || ground.Woods(p) || ground.Road(p) || !ground.Clear(p, 3) ||
                    Distance(p, insertion) < 250 || !Apart(used, p, 120))
                {
                    continue;
                }
                float score = 20 * Roll(seed);
                for (float d = out + 100; d <= out + 400; d += 100)
                {
                    score += Sees(ground, p, Out(objective, along, d)) ? 50.f : 0.f;
                }
                // (by the woods: hidden)
                for (int w = 0; w < 4; w++)
                {
                    score += ground.Woods(Out(p, along + Turn / 2 + (w - 1.5f) * 0.6f, 60)) ? 10.f : 0.f;
                }
                if (score > best)
                {
                    best = score;
                    g.home = p;
                    g.facing = Bearing(p, Out(objective, along, out + 300)) * 57.29578f;
                    found = true;
                }
            }
        }
        else if (role == PatrolRole::Roving)
        {
            g.home = objective;
            g.loop = RovingLoop(ground, objective, insertion, seed);
            found = g.loop.size() >= 3;
        }
        else if (role == PatrolRole::OffDuty)
        {
            // to the rear of it, as they see it
            const float back = Bearing(insertion, objective);
            for (int tries = 0; tries < 30 && !found; tries++)
            {
                const Pos p = Out(objective, back + (Roll(seed) - 0.5f) * (2.f + 0.12f * tries),
                                  OffDutyNear + (OffDutyFar - OffDutyNear) * Roll(seed));
                if (Walkable(ground, p) && !ground.Woods(p) && !ground.Road(p) && ground.Clear(p, 4) && Apart(used, p, 60))
                {
                    g.home = p;
                    found = true;
                }
            }
        }
        if (!found)
        {
            continue;
        }
        if (role != PatrolRole::Post)
        {
            g.facing = Bearing(objective, g.home) * 57.29578f; // (outwards)
        }
        if (role != PatrolRole::Roving)
        {
            used.push_back(g.home);
        }
        plan.push_back(g);
    }
    return plan;
}

} // namespace Poseidon::Campaign
