#pragma once

// One button, two uses: a short press does one thing (on release), held it does
// another. On foot the zoom button: tapped, the sights up or down; held, the
// zoom, whichever view he is in (the owner 12-14).
namespace Poseidon
{
class TapHold
{
  public:
    static constexpr float Tap = 0.2f; // seconds: released within, a tap

    explicit TapHold(float tap = Tap) : _tap(tap) {}

    // `down`: held this frame; `pressed`: went down in it; `allowed`: else
    // nothing, and a press begun then counts for nothing until it is let go.
    // True as a tap ends. (A key pressed at the end of a frame reads as not held
    // yet in it: whether it was let go again only the next one tells.)
    bool Update(bool down, bool pressed, bool allowed, float deltaT)
    {
        if (!allowed)
        {
            _time = 0;
            _state = down || pressed ? State::Ignored : State::Up;
            return false;
        }
        if (_state == State::Up && (down || pressed))
        {
            _state = State::Down;
            _time = 0;
            return false;
        }
        if (_state == State::Up)
        {
            return false;
        }
        if (!down)
        {
            return Release();
        }
        _time += deltaT;
        return false;
    }

    bool Held() const { return _state == State::Down && _time >= _tap; }

    // What it is held for is done: nothing more until it is let go.
    void Spend() { _state = _state == State::Down ? State::Ignored : _state; }

  private:
    enum class State
    {
        Up,
        Down,
        Ignored
    };

    bool Release()
    {
        const bool tap = _state == State::Down && _time < _tap;
        _state = State::Up;
        _time = 0;
        return tap;
    }

    float _tap;
    State _state = State::Up;
    float _time = 0;
};
} // namespace Poseidon
