#include <Poseidon/Graphics/Rendering/Effects/HeatHaze.hpp>

#include <cstdlib>
#include <mutex>

namespace Poseidon::HeatHaze
{
namespace
{
struct Blast
{
    Source s;
    float start = 0, seconds = 1;
    bool shock = false;
};

std::mutex s_lock; // (cloudlets may be drawn from more than one thread)
std::vector<Source> s_draw, s_frame;
std::vector<Blast> s_blasts;
constexpr size_t kMaxQueued = 512; // (a huge fire: enough to cover it, merged later)

float SeedOf(const float pos[3])
{
    const float v = std::sin(pos[0] * 12.9898f + pos[1] * 4.1414f + pos[2] * 78.233f) * 43758.5453f;
    return v - std::floor(v);
}
} // namespace

bool Enabled()
{
    static const bool off = std::getenv("GHOSTPOINT_NO_HEAT_HAZE") != nullptr;
    return !off;
}

void AddFlame(const float pos[3], float radius, float strength)
{
    if (!Enabled())
        return;
    std::lock_guard<std::mutex> g(s_lock);
    if (s_draw.size() >= kMaxQueued)
        return;
    Source s;
    s.pos[0] = pos[0], s.pos[1] = pos[1], s.pos[2] = pos[2];
    s.radius = radius;
    s.strength = strength;
    s.rise = 2.0f;
    s.blur = 0.45f; // (a fire's: the view through it softened, most at its foot, the owner 12-20)
    s.seed = SeedOf(pos);
    s_draw.push_back(s);
}

void AddFrame(const float pos[3], float radius, float strength, float rise, float blur)
{
    if (!Enabled())
        return;
    std::lock_guard<std::mutex> g(s_lock);
    if (s_frame.size() >= kMaxQueued)
        return;
    Source s;
    s.pos[0] = pos[0], s.pos[1] = pos[1], s.pos[2] = pos[2];
    s.radius = radius;
    s.strength = strength;
    s.rise = rise;
    s.blur = blur;
    s.seed = SeedOf(pos);
    s_frame.push_back(s);
}

void AddBlast(const float pos[3], float radius, float strength, float seconds, float now, float blur, float rise)
{
    if (!Enabled())
        return;
    std::lock_guard<std::mutex> g(s_lock);
    if (s_blasts.size() >= 384)
        s_blasts.erase(s_blasts.begin());
    Blast b;
    b.s.pos[0] = pos[0], b.s.pos[1] = pos[1], b.s.pos[2] = pos[2];
    b.s.radius = radius;
    b.s.strength = strength;
    b.s.rise = rise;
    b.s.blur = blur;
    b.s.seed = SeedOf(pos);
    b.start = now;
    b.seconds = std::max(seconds, 0.1f);
    s_blasts.push_back(b);
}

void AddShock(const float pos[3], float maxRadius, float seconds, float now, float strength)
{
    if (!Enabled())
        return;
    std::lock_guard<std::mutex> g(s_lock);
    // (a barrage: no more than a dozen at once, the oldest dropped)
    int shocks = 0;
    for (const Blast& b : s_blasts)
        shocks += b.shock ? 1 : 0;
    if (shocks >= 12 || s_blasts.size() >= 384)
    {
        for (auto it = s_blasts.begin(); it != s_blasts.end(); ++it)
        {
            if (it->shock || s_blasts.size() >= 384)
            {
                s_blasts.erase(it);
                break;
            }
        }
    }
    Blast b;
    b.s.pos[0] = pos[0], b.s.pos[1] = pos[1], b.s.pos[2] = pos[2];
    b.s.radius = maxRadius;
    b.s.strength = strength;
    b.s.seed = SeedOf(pos);
    b.s.shock = 0;
    b.start = now;
    b.seconds = std::max(seconds, 0.1f);
    b.shock = true;
    s_blasts.push_back(b);
}

void BeginFrame(float now)
{
    std::lock_guard<std::mutex> g(s_lock);
    s_frame.clear();
    s_blasts.erase(std::remove_if(s_blasts.begin(), s_blasts.end(),
                                  [&](const Blast& b) { return now < b.start - 1.0f || now > b.start + b.seconds; }),
                   s_blasts.end());
}

std::vector<Source> Take(const float cam[3], float now, int max)
{
    std::vector<Source> all;
    {
        std::lock_guard<std::mutex> g(s_lock);
        all.reserve(s_draw.size() + s_frame.size() + s_blasts.size());
        // (blasts first: merged into, not merging away, the flames round them)
        for (const Blast& b : s_blasts)
        {
            const float age = std::clamp((now - b.start) / b.seconds, 0.0f, 1.0f);
            Source s = b.s;
            if (b.shock)
            {
                s.shock = age;
                s.radius = ShockRadius(b.s.radius, age);
                if (s.radius > 0.3f && age < 1.0f)
                    all.push_back(s);
                continue;
            }
            // (the hot air swelling and rising as it fades)
            s.strength *= (1.0f - age) * (1.0f - age);
            s.radius *= 1.0f + 0.6f * age;
            s.pos[1] += s.radius * 0.5f * age;
            all.push_back(s);
        }
        all.insert(all.end(), s_frame.begin(), s_frame.end());
        all.insert(all.end(), s_draw.begin(), s_draw.end());
        s_draw.clear();
    }
    if (!Enabled())
        return {};
    return Select(std::move(all), cam, max);
}
} // namespace Poseidon::HeatHaze
