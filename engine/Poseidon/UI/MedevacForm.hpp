#pragma once
// The MEDEVAC request (the medic system, docs/MEDIC-PLAN.md): the nine lines,
// most of them filled in already. What becomes of it is the campaign's.

#include <string>
#include <vector>

namespace Poseidon::MedevacForm
{
enum Vehicle
{
    BlackHawk,
    Ambulance, // the M113
    Humvee,
    VehicleCount
};
const char* VehicleName(int vehicle);

enum Security
{
    NoEnemy,
    PossibleEnemy,
    EnemyInArea
};
enum Marking
{
    Smoke,
    Strobe,
    NoMarking
};

struct Patient
{
    std::string name;    // "2, Miller"
    int precedence = 0;  // Casualty::Precedence
    bool stable = false;
    int away = 0;        // m from the grid
};

struct Form
{
    char grid[12] = {};           // eight figures
    std::string callsign = "Alpha One";
    std::vector<Patient> patients; // those round the grid
    int security = NoEnemy;
    int marking = Smoke;
    int vehicle = BlackHawk;
    std::string cannot[VehicleCount]; // why it can't come; empty: it can
    std::string error;
};

enum class Answer
{
    None,
    Send,
    Cancel,
    Moved // the grid typed: who and what is there has changed
};
Answer Draw(Form& form);
} // namespace Poseidon::MedevacForm
