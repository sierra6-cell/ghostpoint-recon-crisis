#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/ConfigDuplicates.hpp>

#include <string>
#include <vector>

using Poseidon::Asset::Formats::GhostRecon::DuplicateMembers;

TEST_CASE("A config with each member once has no duplicates", "[ghostrecon][config]")
{
    const char* text = "// Generated\n#define X 1\nclass CfgWeapons\n{\n\tclass Default;\n\tclass GR_SA80: Default\n\t{\n"
                       "\t\tclass Single\n\t\t{\n\t\t\tdispersion=0.001;\n\t\t\tsound[]={\"\\gr\\s\\a.wav\",1,1};\n\t\t};\n"
                       "\t\tmodes[]={\"Single\"};\n\t\tdisplayName=\"SA80; \"\"L85\"\"\";\n\t};\n"
                       "\tclass GR_SA80_c: GR_SA80\n\t{\n\t\tclass Single\n\t\t{\n\t\t\tdispersion=0.002;\n\t\t};\n\t};\n};\n";
    CHECK(DuplicateMembers(text).empty());
}

TEST_CASE("A class with its firing modes written twice is found", "[ghostrecon][config]")
{
    // (the SA80 compact and suppressed, 12-29: the suppressor's modes, then the barrel's wider spread)
    const char* text = "class CfgWeapons\n{\n\tclass GR_SA80_ucs: GR_SA80\n\t{\n"
                       "\t\tclass Single\n\t\t{\n\t\t\tdispersion=0.00075;\n\t\t};\n\t\tmodes[]={\"Single\"};\n"
                       "\t\tforegrip=1;\n"
                       "\t\tclass SINGLE\n\t\t{\n\t\t\tdispersion=0.0008625;\n\t\t};\n\t\tMODES[]={\"Single\"};\n\t};\n};\n";
    const std::vector<std::string> found = DuplicateMembers(text);
    REQUIRE(found.size() == 2);
    CHECK(found[0] == "CfgWeapons/GR_SA80_ucs.SINGLE");
    CHECK(found[1] == "CfgWeapons/GR_SA80_ucs.MODES");
}

TEST_CASE("The same name in different classes is no duplicate", "[ghostrecon][config]")
{
    const char* text = "class A\n{\n\tx=1;\n\tclass B\n\t{\n\t\tx=2;\n\t};\n};\nclass C\n{\n\tx=3;\n};\n"
                       "/* class A { x=1; }; */\n";
    CHECK(DuplicateMembers(text).empty());
    CHECK(DuplicateMembers("class A\n{\n};\nclass A\n{\n};\n") == std::vector<std::string>{"A"});
}
