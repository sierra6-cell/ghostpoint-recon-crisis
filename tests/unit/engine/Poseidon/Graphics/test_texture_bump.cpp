#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Graphics/Textures/TextureBump.hpp>

using Poseidon::TextureBump::StrengthForTexture;

TEST_CASE("Plain surfaces get relief from their own brightness", "[Graphics][TextureBump]")
{
    // plain-painted vehicles, buildings, wood, concrete
    CHECK(StrengthForTexture("t72\\t72_body.paa", false) > 0);
    CHECK(StrengthForTexture("data\\beton.pac", false) > 0);
    CHECK(StrengthForTexture("data\\zed_cihla.pac", false) > 0);
    // ground: gentler
    CHECK(StrengthForTexture("eden\\tn.paa", false) > 0);
    CHECK(StrengthForTexture("eden\\tnsztnsz.paa", false) < StrengthForTexture("t72\\t72_body.paa", false));
}

TEST_CASE("Paint, faces, sky and see-through stay flat", "[Graphics][TextureBump]")
{
    CHECK(StrengthForTexture("m1\\m1_camo.paa", false) == 0);
    CHECK(StrengthForTexture("data\\nato_znak.paa", false) == 0);
    CHECK(StrengthForTexture("data\\hlava_01.pac", false) == 0);
    CHECK(StrengthForTexture("data\\obloha.pac", false) == 0);
    CHECK(StrengthForTexture("data\\voda.pac", false) == 0);
    CHECK(StrengthForTexture("data\\uh60_sklo.paa", false) == 0);
    CHECK(StrengthForTexture("sights\\sight_law.png", false) == 0);
    CHECK(StrengthForTexture("data\\budik_rychlost.paa", false) == 0);
    // alpha: leaves, decals, fences
    CHECK(StrengthForTexture("data\\list_dub.paa", true) == 0);
    // seen in game: sea, sky, GR soldiers, icons, scopes, printed things, bushes
    CHECK(StrengthForTexture("data\\more_anim.01.paa", false) == 0);
    CHECK(StrengthForTexture("data\\oblacno.pac", false) == 0);
    CHECK(StrengthForTexture("gr\\gs_9b.paa", false) == 0);
    CHECK(StrengthForTexture("data\\iv_tank_t72.paa", false) == 0);
    CHECK(StrengthForTexture("gr\\v\\iv_tank_t72.paa", false) > 0); // GR vehicle skin
    CHECK(StrengthForTexture("data\\cg84mm_scope_lod.paa", false) == 0);
    CHECK(StrengthForTexture("data\\dum_mesto_tapeta.pac", false) == 0);
    CHECK(StrengthForTexture("data\\krovi2.pac", false) == 0);
    CHECK(StrengthForTexture("data\\n_strom_jablon.pac", false) == 0);
    // generated pictures
    CHECK(StrengthForTexture("#pip", false) == 0);
    CHECK(StrengthForTexture("", false) == 0);
}

TEST_CASE("Ground textures are told apart for a stronger height map", "[Graphics][TextureBump]")
{
    using namespace Poseidon::TextureBump;
    CHECK(IsGroundTexture("data\\trava.paa"));
    CHECK(IsGroundTexture("eden\\tn.paa"));
    CHECK(IsGroundTexture("eden\\skala_piskovec2.paa"));
    CHECK_FALSE(IsGroundTexture("data\\t72_body.paa"));
    CHECK_FALSE(IsGroundTexture("data\\hospoda.paa"));
    CHECK_FALSE(IsGroundTexture(""));
    CHECK(kHeightMapStrength * kGroundHeightMapBoost > kHeightMapStrength);
}

TEST_CASE("Gun textures shine like metal, others do not", "[Graphics][TextureBump]")
{
    using namespace Poseidon::TextureBump;
    CHECK(MetalForTexture("gr\\w\\iw_rifle_ak47.paa", false) > 0);
    CHECK(MetalForTexture("o\\guns\\tokarev.paa", false) > 0);
    CHECK(MetalForTexture("data\\m16_body.paa", false) > 0);
    CHECK(MetalForTexture("data\\svd.paa", false) > 0);
    CHECK(MetalForTexture("data\\t72_body.paa", false) == 0);
    CHECK(MetalForTexture("gr\\it_m4a1_m16a3_body.paa", false) > 0);
    CHECK(MetalForTexture("data\\cg84mm_roura.paa", false) > 0);
    CHECK(MetalForTexture("data\\cg84mm_scope_lod.paa", false) == 0);
    CHECK(MetalForTexture("data\\dragunov_scopcol.paa", false) == 0);
    CHECK(MetalForTexture("data\\trava.paa", false) == 0);
    CHECK(MetalForTexture("data\\iv_m16.paa", false) == 0);
    CHECK(MetalForTexture("gr\\m4a1_m16a3_accesories.paa", true) > 0); // cut-outs too
    CHECK(MetalForTexture("data\\trava.paa", true) == 0);
    CHECK(MetalForTexture("data\\uh60_sklo.paa", true) == kGlass);
    CHECK(MetalForTexture("data\\okno_hospoda.paa", false) == kGlass);
    CHECK(MetalForTexture("data\\ah-1_kabina_predo.paa", true) == kGlass);
    CHECK(MetalForTexture("data\\more_anim.01.paa", false) == kWater);
    // the stock M60 tank is not the M60 machine gun
    CHECK(MetalForTexture("data\\m60_t_bok.paa", false) == 0);
    CHECK(MetalForTexture("data\\m60hull.paa", false) == 0);
    CHECK(MetalForTexture("gr\\m60_m60_mg_1_d.paa", false) == kMetalM60);
    CHECK(MetalForTexture("gr\\it_m4a1_m16a3_body.paa", false) == kMetalWest);
    CHECK(MetalForTexture("gr\\iw_lmg_m2492.paa", false) == kMetalWest);
    CHECK(MetalForTexture("gr\\ak47_akm.paa", false) == 1.0f);
    CHECK(MetalForTexture("gr\\pkm_body.paa", false) == 1.0f);
}
