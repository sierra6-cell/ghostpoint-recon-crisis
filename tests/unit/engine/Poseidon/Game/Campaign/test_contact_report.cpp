#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Game/Campaign/ContactReport.hpp>

using namespace Poseidon::ContactReport;

TEST_CASE("A contact report names both teams, what is there and the grid", "[ContactReport]")
{
    const std::vector<Item> items = {{"man", "man", "men", 4}, {"BMP", "BMP", "", 1}};
    const Line line = Compose("Alpha", "Bravo", false, true, items, "032047");
    CHECK(line.text == "Alpha, Bravo, contact, enemy, 4 men, BMP, 032047");
    CHECK(Joined(line.words) == "alpha bravo contact enemy four man BMP zero three two zero four seven");
}

TEST_CASE("A contact report can say 'this is' and 'unknown'", "[ContactReport]")
{
    const Line line = Compose("Alpha", "Charlie", true, false, {{"man", "man", "men", 1}}, "100990");
    CHECK(line.text == "Alpha, this is Charlie, contact, unknown, man, 100990");
    CHECK(Joined(line.words) == "alpha thisIs charlie contact unknown man one zero zero nine nine zero");
}

TEST_CASE("A contact report counts past twelve digit by digit", "[ContactReport]")
{
    const Line line = Compose("Alpha", "Delta", false, true, {{"truck", "truck", "", 15}}, "000000");
    CHECK(line.text == "Alpha, Delta, contact, enemy, 15 trucks, 000000");
    CHECK(Joined(line.words).find("one five truck") != std::string::npos);
}
