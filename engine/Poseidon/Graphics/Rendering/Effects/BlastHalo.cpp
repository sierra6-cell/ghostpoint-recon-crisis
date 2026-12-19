#include <Poseidon/Graphics/Rendering/Effects/BlastHalo.hpp>

#include <cstdlib>

namespace Poseidon::BlastHalo
{
namespace
{
std::vector<Halo> s_halos;
}

std::vector<Spot> Draw(std::vector<Halo>& halos, const float eye[3], float now, float night)
{
    halos.erase(std::remove_if(halos.begin(), halos.end(), [now](const Halo& h)
                               { return now < h.start || now >= h.start + h.seconds; }),
                halos.end());
    std::vector<Spot> spots;
    const float lit = DayAlpha + (NightAlpha - DayAlpha) * std::clamp(night, 0.0f, 1.0f);
    for (const Halo& h : halos)
    {
        const float age = (now - h.start) / h.seconds;
        const float dx = h.pos[0] - eye[0], dy = h.pos[1] - eye[1], dz = h.pos[2] - eye[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        Spot s;
        std::copy(h.pos, h.pos + 3, s.pos);
        s.radius = Radius(h.radius, age);
        s.width = 0.06f + 0.12f * age;
        s.alpha = lit * Fade(age) * Outside(distance, s.radius);
        if (s.radius > 0.1f && s.alpha > 0.002f && distance < FarthestSeen)
        {
            spots.push_back(s);
        }
    }
    return spots;
}

void Add(const float pos[3], float radius, float seconds, float now)
{
    if (!Enabled() || radius <= 0 || seconds <= 0)
    {
        return;
    }
    if (s_halos.size() >= Most)
    {
        s_halos.erase(s_halos.begin());
    }
    Halo h;
    std::copy(pos, pos + 3, h.pos);
    h.radius = radius;
    h.seconds = seconds;
    h.start = now;
    s_halos.push_back(h);
}

std::vector<Spot> Take(const float eye[3], float now, float night)
{
    return s_halos.empty() ? std::vector<Spot>() : Draw(s_halos, eye, now, night);
}

bool Enabled()
{
    static const bool on = std::getenv("GHOSTPOINT_NO_BLAST_HALO") == nullptr;
    return on;
}
} // namespace Poseidon::BlastHalo
