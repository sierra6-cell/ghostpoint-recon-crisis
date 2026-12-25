// A helicopter's cockpit screens drawn (config mfdPages): MfdPages.hpp's pages
// with this helicopter's figures, into the frame before the cockpit's view, as
// a sight's picture is (World::DrawMfdScreen).

#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/MfdPages.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/World.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon
{
namespace
{
PackedColor InkColor(MfdPages::Ink ink)
{
    using MfdPages::Ink;
    switch (ink)
    {
        case Ink::Sky: return PackedColor(Color(0.08f, 0.30f, 0.68f, 1));
        case Ink::Ground: return PackedColor(Color(0.42f, 0.25f, 0.08f, 1));
        case Ink::White: return PackedColor(Color(0.88f, 0.90f, 0.88f, 1));
        case Ink::Green: return PackedColor(Color(0.20f, 0.95f, 0.35f, 1));
        case Ink::Dim: return PackedColor(Color(0.42f, 0.55f, 0.48f, 1));
        case Ink::Yellow: return PackedColor(Color(1.0f, 0.85f, 0.15f, 1));
        case Ink::Red: return PackedColor(Color(1.0f, 0.22f, 0.15f, 1));
        case Ink::Cyan: return PackedColor(Color(0.25f, 0.85f, 0.95f, 1));
        default: return PackedColor(Color(0.01f, 0.015f, 0.015f, 1));
    }
}
} // namespace

void Helicopter::DrawMfdPages()
{
    constexpr float Degrees = 57.29578f, Feet = 3.2808f, Knots = 1.94384f;
    MfdPages::Flight f;
    const Vector3 dir = Direction(), aside = DirectionAside(), up = DirectionUp();
    f.pitch = std::asin(std::clamp(dir.Y(), -1.0f, 1.0f)) * Degrees;
    f.roll = std::atan2(-aside.Y(), up.Y()) * Degrees;
    f.heading = std::atan2(dir.X(), dir.Z()) * Degrees;
    f.knots = std::fabs(ModelSpeed()[2]) * Knots;
    // (from its wheels)
    const float height = Position().Y() + (GetShape() ? GetShape()->Min().Y() : 0);
    f.baroFeet = height * Feet;
    f.radarFeet = GLandscape ? (height - GLandscape->SurfaceYAboveWater(Position().X(), Position().Z())) * Feet : 0;
    f.climb = Speed().Y() * Feet * 60;
    f.torque = std::max(DisplayTorque(), 0.0f) * 0.01f;
    f.rotor = RotorTurning();
    f.fuel = Type()->GetFuelCapacity() > 0 ? GetFuel() / Type()->GetFuelCapacity() : 0;
    f.engineHit = GetHitCont(Type()->_engineHit);
    f.engineOut = EngineLost();
    f.mainRotorHit = MainRotorLoss();
    f.tailRotorHit = TailRotorLoss();
    f.hullHit = GetHitCont(Type()->_hullHit);
    f.avionicsHit = AvionicsLoss();
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        if (const Magazine* magazine = GetMagazineSlot(i)._magazine)
        {
            f.rounds = std::max(f.rounds, 0) + magazine->_ammo;
            const WeaponModeType* mode = GetWeaponMode(i);
            const bool bullets = !mode || !mode->_ammo || mode->_ammo->_simulation == AmmoShotBullet;
            f.gun = !bullets ? "ROCKETS" : "GUN";
            break;
        }
    }
    f.aboard = GetManCargoSize();
    f.seats = GetMaxManCargo();

    // the middle of the frame at 4:3, the part the screens' picture is taken from
    const float w = static_cast<float>(GEngine->Width()), h = static_cast<float>(GEngine->Height());
    const float cw = std::min(w, h * 4 / 3), x0 = (w - cw) * 0.5f;
    const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
    GEngine->Draw2D(mip, InkColor(MfdPages::Ink::Black), Rect2DAbs(0, 0, w, h));
    int below = 0;
    for (const MfdPages::Page& page : {MfdPages::FlightPage(f), MfdPages::SystemsPage(f)})
    {
        const float sx = cw * MfdPages::PageU / MfdPages::Width, sy = h * MfdPages::PageV / MfdPages::Height;
        const float top = h * MfdPages::PageV * static_cast<float>(below++);
        for (const MfdPages::Patch& shape : page)
        {
            Vertex2DAbs corners[16];
            const int n = std::min(static_cast<int>(shape.points.size()), 16);
            const PackedColor color = InkColor(shape.ink);
            // (clockwise on the screen, as a rectangle is drawn: the other way is culled)
            const bool turn = !MfdPages::Clockwise(shape);
            for (int i = 0; i < n; i++)
            {
                const MfdPages::Pt& p = shape.points[turn ? n - 1 - i : i];
                corners[i].x = x0 + p.x * sx;
                corners[i].y = top + p.y * sy;
                corners[i].u = corners[i].v = 0;
                corners[i].color = color;
            }
            GEngine->DrawPoly(mip, corners, n);
        }
    }
}
} // namespace Poseidon
