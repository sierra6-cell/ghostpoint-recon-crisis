#include <catch2/catch_test_macros.hpp>

#include <Poseidon/AI/FieldRepairRules.hpp>

using namespace Poseidon::FieldRepair;

TEST_CASE("Field repair: a thrown track takes links, a loose one only tools", "[fieldrepair]")
{
    const Fault thrown = FaultOf(Part::TrackL, 1.0f), loose = FaultOf(Part::TrackL, 0.5f);
    CHECK(thrown.spare == Spare::TrackLinks);
    CHECK(loose.spare == Spare::None);
    CHECK(loose.seconds < thrown.seconds);
    int spares[SpareKinds] = {};
    CHECK_FALSE(InField(thrown, spares));
    CHECK(InField(loose, spares));
    spares[int(Spare::TrackLinks)] = 1;
    CHECK(InField(thrown, spares));
}

TEST_CASE("Field repair: what wants a repair vehicle", "[fieldrepair]")
{
    int spares[SpareKinds];
    for (int i = 0; i < SpareKinds; i++)
    {
        spares[i] = SparesCarried(static_cast<Spare>(i), true, true);
    }
    const std::vector<Fault> faults = {FaultOf(Part::TrackR, 1), FaultOf(Part::Engine, 1), FaultOf(Part::GunnerSight, 1)};
    CHECK(NeedsTruck(faults, spares) == "the engine");
    spares[int(Spare::Sight)] = 0;
    CHECK(NeedsTruck(faults, spares) == "the engine, the gunner's sight (no spare sights left)");
    CHECK(NeedsTruck({}, spares).empty());
    for (Part p : {Part::Engine, Part::Transmission, Part::TurretRing, Part::Gun, Part::Hull, Part::MainRotor})
    {
        CHECK_FALSE(InField(FaultOf(p, 1), spares));
    }
}

TEST_CASE("Field repair: spares and the overhaul's length", "[fieldrepair]")
{
    CHECK(SparesCarried(Spare::Wheel, false, false) == 1); // (a jeep's one)
    CHECK(SparesCarried(Spare::Wheel, true, true) == 0);
    CHECK(SparesCarried(Spare::TrackLinks, false, true) == 0);
    CHECK(OverhaulSeconds({FaultOf(Part::IrGunner, 1)}) == 30);
    CHECK(OverhaulSeconds(std::vector<Fault>(9, FaultOf(Part::Engine, 1))) == 180);
}
