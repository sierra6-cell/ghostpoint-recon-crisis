#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Terrain/GroundClutterModel.hpp>

using namespace Poseidon::GroundClutter;
using Catch::Approx;

TEST_CASE("Ground textures grow the clutter their names say", "[world][clutter]")
{
    CHECK(ClassifySurface("data\\tr_trava1.pac", "").kind == Kind::Grass);
    CHECK(ClassifySurface("data\\pole_obili.pac", "dirt").kind == Kind::Field);
    CHECK(ClassifySurface("data\\les_jehlici.pac", "").kind == Kind::Forest);
    CHECK(ClassifySurface("data\\pisek.pac", "grass").kind == Kind::None); // the name wins
    CHECK(ClassifySurface("data\\asfalt.pac", "").kind == Kind::None);
    CHECK(ClassifySurface("DATA\\SKALA2.PAC", "").kind == Kind::None);
    // unclear names: the surface's sound environment decides
    CHECK(ClassifySurface("data\\x12.pac", "grass").kind == Kind::Grass);
    CHECK(ClassifySurface("data\\x12.pac", "forest").kind == Kind::Forest);
    CHECK(ClassifySurface("data\\x12.pac", "rock").kind == Kind::None);
    CHECK(ClassifySurface("data\\x12.pac", "").kind == Kind::Dirt);

    const Clutter grass = ClassifySurface("trava.pac", "");
    const Clutter field = ClassifySurface("pole.pac", "");
    const Clutter forest = ClassifySurface("les.pac", "");
    CHECK(field.height > grass.height);
    CHECK(forest.density < grass.density);
    CHECK(field.tint > grass.tint);
}

TEST_CASE("Clutter patches are world-anchored and smooth", "[world][clutter]")
{
    for (float x = -100; x < 100; x += 7.3f)
    {
        const float n = ClutterNoise(x, 2 * x + 5);
        CHECK(n >= 0);
        CHECK(n <= 1);
        CHECK(ClutterNoise(x, 2 * x + 5) == n); // deterministic
        // no jumps between neighbouring points
        CHECK(std::abs(ClutterNoise(x + 0.1f, 2 * x + 5) - n) < 0.1f);
    }
    // lattice corners are the hash itself; somewhere it differs
    bool varies = false;
    for (int i = 0; i < 20; i++)
    {
        varies |= std::abs(ClutterNoise(i * 6.0f, 0) - ClutterNoise(0, 0)) > 0.2f;
    }
    CHECK(varies);

    const Clutter grass = ClassifySurface("trava.pac", "");
    const Clutter here = ClutterWithPatch(grass, 12, 34);
    CHECK(here.density >= 0);
    CHECK(here.density <= 1);
    CHECK(here.height > 0);
    CHECK(ClutterWithPatch(Clutter{}, 12, 34).density == 0);
}

TEST_CASE("Grass hides a lying man, not a standing one", "[world][clutter]")
{
    const float prone = BodyHeightForStance(0.3f);
    const float crouch = BodyHeightForStance(0.65f);
    const float stand = BodyHeightForStance(1.0f);
    CHECK(prone == Approx(0.35f));
    CHECK(stand == Approx(1.75f));
    CHECK(crouch > prone);
    CHECK(crouch < stand);

    // knee-high meadow, seen from a man standing 100 m away
    const float lying = GrassConcealment(0.9f, 0.42f, prone, 100, 1.5f);
    const float kneeling = GrassConcealment(0.9f, 0.42f, crouch, 100, 1.5f);
    const float standing = GrassConcealment(0.9f, 0.42f, stand, 100, 1.5f);
    CHECK(lying > 0.75f);
    CHECK(kneeling < lying * 0.6f);
    CHECK(standing < 0.1f);

    // close in, or from above, the grass hides little
    CHECK(GrassConcealment(0.9f, 0.42f, prone, 3, 1.5f) == 0);
    CHECK(GrassConcealment(0.9f, 0.42f, prone, 100, 80) < 0.05f);
    // bare ground hides nothing
    CHECK(GrassConcealment(0, 0.42f, prone, 100, 1.5f) == 0);
}

TEST_CASE("Terrain detail sets how far grass is drawn", "[world][clutter]")
{
    CHECK(DrawRangeForTerrainTier(1) == 0);
    CHECK(DrawRangeForTerrainTier(2) < DrawRangeForTerrainTier(3));
    CHECK(DrawRangeForTerrainTier(3) < DrawRangeForTerrainTier(4));
    CHECK(DrawRangeForTerrainTier(4) < DrawRangeForTerrainTier(5));
}

TEST_CASE("Everon's corner-coded grounds grow by their corners", "[world][clutter]")
{
    const Clutter tn = ClassifySurface("eden\\tn.paa", "normalExt");
    CHECK(tn.kind == Kind::Grass);
    CHECK(tn.density == Approx(0.95f));
    CHECK(ClassifySurface("eden\\sz.paa", "rock").kind == Kind::None);
    CHECK(ClassifySurface("landtext\\pi.paa", "sand").kind == Kind::None);
    // blends: as thick as their share of grass corners
    const Clutter half = ClassifySurface("eden\\sztnsztn.paa", "rock");
    CHECK(half.kind == Kind::Grass);
    CHECK(half.density == Approx(0.475f));
    CHECK(ClassifySurface("eden\\tntntnsz.paa", "normalExt").density == Approx(0.7125f));
    CHECK(ClassifySurface("eden\\tnszszsz.paa", "normalExt").density == Approx(0.2375f));
    CHECK(half.height == Approx(tn.height));
    // the compounds' gravel floor is bare though it sounds like grass
    CHECK(ClassifySurface("eden\\bpl.paa", "normalExt").kind == Kind::None);
    // Everon XL: pine-wood floor, rock/scree and sand codes, mixes by share
    CHECK(ClassifySurface("eden\\pl.paa", "forest").kind == Kind::Forest);
    CHECK(ClassifySurface("eden\\plplpltn.paa", "forest").kind == Kind::Forest);
    CHECK(ClassifySurface("eden\\sttntntn.paa", "rock").kind == Kind::Grass);
    CHECK(ClassifySurface("eden\\sttntntn.paa", "rock").density == Approx(0.7125f));
    CHECK(ClassifySurface("eden\\tnssssss.paa", "normalExt").density == Approx(0.2375f));
    CHECK(ClassifySurface("eden\\pstntntn.paa", "sand").kind == Kind::Grass);
    CHECK(ClassifySurface("eden\\sp.paa", "rock").kind == Kind::None);
    CHECK(ClassifySurface("eden\\tv.paa", "grass").kind == Kind::Grass);
    CHECK(ClassifySurface("eden\\hlp.paa", "normalExt").kind == Kind::Dirt);
    // an unknown code: the sound decides
    CHECK(ClassifySurface("eden\\qq.paa", "normalExt").kind == Kind::Grass);
}
