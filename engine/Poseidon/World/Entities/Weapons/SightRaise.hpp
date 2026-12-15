#pragma once

#include <algorithm>

namespace Poseidon
{
// Going to the sights on foot: first the eye moves part of the way to the
// weapon, then the view along the sights takes over, and the zoom waits a moment
// more, whatever the button does meanwhile. Off the sights, the eye comes back
// the same way (World::Simulate, Man::InsideCamera).
class SightRaise
{
  public:
    static constexpr float Time = 0.16f;     // seconds to the sights
    static constexpr float ZoomAfter = 0.30f; // from then on until the zoom may start

    // `wanted`: his own view is to be along the sights. `eased`: from his own
    // eyes, on foot (else at once). True: the sights' view now.
    bool Update(bool wanted, bool eased, float dt)
    {
        const bool before = _on;
        if (!eased)
        {
            _share = wanted ? 1.0f : 0.0f;
        }
        else
        {
            _share = std::clamp(_share + (wanted ? dt : -dt) / Time, 0.0f, 1.0f);
        }
        _on = wanted && _share >= 1;
        _entered = _on && !before;
        _since = _on ? (before ? _since + dt : 0.0f) : 0.0f;
        return _on;
    }

    bool Entered() const { return _entered; } // (the first frame along the sights)
    bool MayZoom() const { return _on && _since >= ZoomAfter; }
    // How far the eye has moved (0..1), smooth at both ends
    float Share() const { return _share * _share * (3 - 2 * _share); }

  private:
    float _share = 0, _since = 0;
    bool _on = false, _entered = false;
};
} // namespace Poseidon
