#pragma once

// Drawn sight pictures: iron sights and launcher sights as the shooter sees
// them, from the real sights' dimensions. Ghost Recon's weapon models are too
// coarse to show their sights from the eye (and Cold War Assault's launcher
// optics are one generic scope), so each picture is drawn from shapes measured
// in true angles (milliradians) at the eye: the front sight sharp, a rear sight
// close to the eye out of focus, the way the eye sees them when it focuses on the
// front sight. The point of aim is the middle of the picture.

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconSight.hpp>

#include <cstdint>
#include <vector>

namespace Poseidon::Asset::Formats::GhostRecon
{
enum class SightKind
{
    M16,    // M16A2 / M4: peep in the carry handle, square post between triangular ears
    AK,     // AK family, RPK, PK: U-notch on a tangent leaf, post between round ears
    MP5,    // MP5: drum aperture, post inside a ring hood ("ring in ring")
    M249,   // M249: peep on the feed cover, post on a tall base
    MG3,    // MG3: V-notch leaf, barleycorn front sight
    M60,    // M60: peep in the folding leaf, blade front sight
    M9,     // M9: three-dot notch and blade
    M1911,  // M1911A1: small plain notch and blade
    LAW,    // M72 LAW: peep, clear front reticle with an aiming cross and lead marks
    RPG75,  // RPG-75: peep, front frame with an aiming wire and range-finding windows
    CarlGustav, // Carl Gustav 3x telescope: range ladder and lead marks
    Fagot,  // 9K111 Fagot (the game's AT-4) 9Sh119 10x sight: guidance cross
    AT4,    // US AT4: peep, front sight post with range bars
    PGO,    // RPG-29 optical sight: PGO-7-style chevrons, lead line, range finder
    ACOG,   // ACOG TA01 4x: lit chevron, bullet-drop post
    SUSAT,  // SUSAT L9A1 4x: tapered pointer with a lit tip
    SUIT,   // SUIT L2A1 4x (the L1A1's): tapered pointer down from the top, its tip lit
    Elcan,  // ELCAN M145 3.4x: tapered post, lit triangular tip, ranging lines, bullet-drop marks
    C79,    // ELCAN C79 3.4x (the C7A1's, C8A1's): post with a lit pointed tip on a broken line, a ranging step
    AUG,    // Steyr AUG 1.5x: ring
    G36,    // G36 3x: ring and range bars
    Reflex,   // Trijicon reflex (Ghost Recon's M4, M16): amber dot over the front sight post
    Aimpoint, // Aimpoint red dot (M68 CCO): the same, the dot red
    PVS4,     // AN/PVS-4 night sight 3.6x: crosshair with stadia and range bars for 7.62 mm
    OKP7,     // OKP-7 reflex (AK-74): red dot in a wide, square-cornered window
    Kashtan,  // 1P78 Kashtan 2.8x (AK-74): chevron, bullet-drop marks for 400-700 m, range finder
    PN58,     // 1PN58 night sight 2.7x (AK-74): chevron and range finder in the green image
    SizeChart, // a telescope's field with a soldier to scale at 100 to 1000 m, 10 cm and 1 m at 100 m (IronSightOptions::moaScale: a ruler in minutes of angle)
    PSO1,      // PSO-1 4x (SVD): chevron, 1 mil marks to 10 either side, chevrons for beyond 1000 m, range finder for 1.7 m
    MilDot,    // US 10x sniper scopes (Leupold Mark 4 M3A): crosshair with a dot every mil
    ART2,      // the M21's ART II at 9x: crosshair with stadia 30 inches apart up and down, 60 across, at 900 m
    Blank,    // a telescope's field with no reticle (for drawing one over)
    CWS,      // Common Weapon Sight (Kite family) 4x night sight: chevron, its tip the aim, a bar out each side
    ZF4,      // Hensoldt ZF 4x24 (the G3's, HK21's): pointed post from below, heavy bars from the sides
    ZF6,      // Hensoldt ZF 6x42 (the PSG-1's): fine crosshair, heavy posts outside, a lit ring round the aim
    Z51,      // Fero Z51 night sight: lit dot, range dashes below it, rows of T marks for the launchers
    NSA80,    // NSA 80 clip-on night sight in front of the G36's 3x: the G36's own etched reticle, dark
    SOFLAM,   // AN/PAQ-1 laser target designator 10x: crosshair round an open aiming box, mil marks, a red readout
    MELIOS,   // AN/PVS-6 MELIOS laser rangefinder 7x: crosshair and centre ring, a mil scale, a red range readout
};

// Where an unguided round is at a range: how far below the line of sight
// (milliradians) and the lead for a target crossing at 15 mph (milliradians).
struct RangeMark
{
    float range;
    float drop;
    float lead;
};

struct IronSightOptions : SightPictureOptions
{
    // Unguided launchers: the round's flight, for the range marks (LAW, RPG-75,
    // Carl Gustav, RPG-29 scope); the ACOG's bullet-drop lines; in increasing range.
    std::vector<RangeMark> marks;
    // The marks as they were before they came from the game's own flight of the
    // rounds (to know an edited picture that still has them).
    bool oldMarks = false;
    // Where rounds strike, drawn over the picture: a dot at each range's drop
    // (`drop` mrad below the aim, `lead` mrad right) and its range in metres.
    std::vector<RangeMark> impacts;
    // SizeChart: a ruler in minutes of angle across the field too
    bool moaScale = false;
};

// RGBA8 picture, top row first, transparent where the view is clear.
std::vector<uint8_t> DrawSightPicture(SightKind kind, const IronSightOptions& options);
} // namespace Poseidon::Asset::Formats::GhostRecon
