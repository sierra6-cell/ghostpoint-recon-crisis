# Ghost Recon asset import

Status of the Phase 0 import tool: what Ghost Recon ships, what converts today,
and the decisions that shape the features built on top of it.

Ghost Recon's data belongs to Ubisoft / Red Storm and is **never committed**.
Everything converted lands under the ignored `packages/` folder on the
player's own machine, read from their own Steam install.

## What Ghost Recon ships

Steam install (`steamapps/common/Ghost Recon`, about 1 GB): the base game in
`Mods/Origmiss`, Desert Siege in `Mods/Mp1`, Island Thunder in `Mods/Mp2`, and
shared animations in `Data/Motion`.

| Kind | Files | Format | Converts to | Status |
| --- | --- | --- | --- | --- |
| Textures | 2441 `.rsb` | Red Storm bitmap: 16/24/32-bit or paletted, some DXT | PAA | ✅ (DXT variants not needed so far) |
| Weapons, props | 95 `.qob` (+5 editor-only) | Red Storm model chunks; metres, Z up; attachment points (hands, muzzle, ejection, holster) | MLOD P3D + memory LOD | ✅ |
| Characters | 225 `.chr` (3 LODs each) | same, plus a 21-bone skeleton and per-vertex skin weights (up to 3 bones); centimetres | MLOD P3D, one weighted selection per bone | ✅ |
| Animations | 630 `.bmf` | per-bone rotation keys (+ root position), 3ds Max ticks | RTM (per-bone skin matrices) | ✅ converter; see open issue below |
| Vehicle/destruction models | 123 `.pob`, `.anm` | object hierarchies with damage states | — | ⬜ |
| Maps | 23 `.map` + `.sht`, `.env` | indoor/outdoor meshes, darkmaps, vegetation | — | ⬜ needs its own study |
| Sounds and voices | 1222 `.wav` | plain WAV | used as is (or OGG) | ⬜ wiring only |
| Weapons, kits, soldiers, vehicles | `.gun`, `.kit`, `.atr`, `.vcl` | XML-like text | config (CfgWeapons/CfgVehicles) | ✅ reader; weapons ✅ (see Weapons), kits and soldiers ⬜ |

Every texture, model, character, animation and text file in the install parses
(`PoseidonTools gr scan`); the only failures are five editor ("carving tool")
models the game never loads.

Format layouts follow AlexKimov's
[RSE-file-formats](https://github.com/AlexKimov/RSE-file-formats) templates
(MIT), checked against the Steam files. The readers are our own code.

## Playing a Ghost Recon soldier

One command builds the mod from a Ghost Recon install and the Cold War Assault
data:

```
PoseidonTools gr mod "<Ghost Recon folder>" packages\CWA packages\GhostRecon
```

It writes `packages/GhostRecon/AddOns/gr.pbo` and a test mission, and the game
loads it with `--mod packages\GhostRecon` (the Desktop shortcut does). The mod
only adds classes; nothing stock is changed.

- **Soldier.** `GR_US_Rifleman` (a `SoldierWB` with the Ghost Recon rifleman
  model and `moves = "CfgMovesGR"`). `gr soldier` builds the model: the
  character's three detail levels, a first-person LOD without the head and the
  left arm, weapon proxies (rifle, launcher, pistol) on the right hand, the
  memory points the engine looks up (`zamerny`, `pilot`, `osa mireni`,
  `osa otaceni`, `stopaL`/`stopaP`, `granat`…), collision and fire geometry
  made of boxes around the bones with the hit zones `hlava`/`telo`/`ruce`/`nohy`,
  hit points and land contact.
- **Bones the engine knows by name.** Head → `hlava`, Neck → `krk`, RHand →
  `pruka`, LHand → `lruka`; `zbran` and `roura` (weapon and launcher) are extra
  bones that follow the right hand.
- **Moves.** `CfgMovesGR` is generated from the installed game's `CfgMovesMC`
  (all 574 states keep their actions, transitions and timing logic). Each
  state's animation is picked from its name — stance (upright, crouched,
  prone), motion (idle, walk, run, sprint, back, sideways, turn, death) and what
  the hands do (rifle, pistol, binoculars, AT launcher, reload, grenade) — and
  points at one of 51 converted animations. Movement animations get Ghost
  Recon's legs with the weapon-holding upper body baked in (`gr anim --upper`);
  reloads and throws use Ghost Recon's whole-body actions; dead states hold the
  last frame of a death animation. Speeds come from the animations' own
  lengths, and walk/run steps from their root travel. The blend lists (aiming,
  legs, head) are renamed to Ghost Recon bones.
- **Test mission.** `gr_test.Eden` (also copied to
  `Documents\Cold War Assault\missions` so the mission editor can open it): the
  player (a stock soldier holding the Ghost Recon M16) and the four Ghost
  Recon kits: rifleman, sniper (meant to crouch), gunner (meant to lie prone)
  and demolitions walking past. Swap the player's class to `GR_US_Rifleman` to
  play one.

## Tools

```
PoseidonTools gr scan    <Ghost Recon folder>                 parse everything, list failures
PoseidonTools gr info    <file.rsb|qob|chr|bmf>               describe one file (bones, skin, bounds…)
PoseidonTools gr texture <in.rsb> <out.paa|png>
PoseidonTools gr model   <in.qob|chr> <out.p3d> --textures <folder>   model + its textures
PoseidonTools gr soldier <in.chr> <out.p3d> --textures <folder>       complete game soldier
PoseidonTools gr anim    <in.bmf> <out.rtm> --skeleton <character.chr> [--in-place] [--upper <equipment.bmf>]
PoseidonTools gr pose    <in.chr> <in.bmf> <out.p3d> --time 0.5       debug: CPU-posed mesh
PoseidonTools gr sight   <in.qob> <out.png|paa> [--fov 0.35] [--clearance 0.45]  sight picture rendered from the model
PoseidonTools gr sight-draw <sight> <out.png|paa> [--zoom z]  drawn sight picture (m16, ak, mp5, law, ...)
PoseidonTools gr mod     <Ghost Recon folder> <CWA data> <mod folder> the playable mod
```

Converted files are packed as an addon PBO (prefix `gr\`). Texture paths are
limited to 31 characters by the P3D format, so they stay short
(`gr\<name>.paa`). Textures without alpha become DXT1, with alpha ARGB4444 (the
game's texture loader does not read DXT5).

Code: readers in `engine/Poseidon/Asset/Formats/GhostRecon/`, the MLOD writer in
`Asset/Formats/P3D/MLODWriter.*`, the command in
`apps/tools/Tools/commands/GhostReconCommand.cpp`, tests in
`tests/unit/engine/Poseidon/Asset/Formats/GhostRecon/`.

## Weapons

`gr mod` converts 20 Ghost Recon weapons and gives each a `CfgWeapons` class
derived from the closest Cold War Assault weapon. The class keeps that
weapon's ammunition, recoil and AI behaviour, and takes from Ghost Recon:

- the model, magazine size (`<MagazineCapacity>`) and muzzle velocity
  (`<VelocityCoefficient0>`);
- the firing modes (`<Selective>`): single shot, burst and full auto, at
  Ghost Recon's rate of fire (`reloadTime` = 60 / `RateOfFire`), each with its
  own sound (copied from `Mods/*/Sound`) and its own HUD name ("M16A2",
  "M16A2 (burst)");
- accuracy: a fixed cone per weapon, whatever the stance, from published
  group sizes of the real weapon with service ammunition (`WeaponGroupMoa`:
  M16A2 3 MOA, M4A1 3.5, AK-74 3.5, AK-47 4.5, AKS-74U 6, MP5 3.5, M24 0.75,
  SVD 1.25, M249 and MG3 5, RPK-74 4, pistols 6-7). Stance and movement show
  in weapon sway and recoil instead. Ghost Recon's own accuracy figures are
  not used.

| Class | Ghost Recon | Based on |
| --- | --- | --- |
| `GR_M16`, `GR_M4`, `GR_SA80` | M16A2, M4A1, SA80 | `M16`, `M4`, `M16` |
| `GR_M16GL`, `GR_AK74GL` | M16A2/M203, AK-74/GP-25 | `M16GrenadeLauncher`, `AK74GrenadeLauncher` |
| `GR_AK47`, `GR_AK74`, `GR_AKS74U` | AK-47, AK-74, AKS-74U | `AK47`, `AK74`, `AK74SU` |
| `GR_MP5`, `GR_MP5SD` | MP5A3, MP5SD | `HK` |
| `GR_M24`, `GR_SVD` | M24, SVD | `M21`, `SVDDragunov` |
| `GR_M249`, `GR_RPK74` | M249, RPK-74 | `M60`, `PK` |
| `GR_M92FS`, `GR_M92FSSD`, `GR_Makarov` | Beretta 92FS, 92FS SD, Makarov | `GR_PistolBase` |
| `GR_AT4`, `GR_RPG29` | AT4, RPG-29 | `AT4Launcher`, `RPGLauncher` |

Rifles, machine guns and pistols are their own magazines (Cold War Assault
style: `magazines[]={"GR_M16"}`); grenade launchers and rocket launchers keep
the stock ammunition and firing.

**Pistols.** Cold War Assault's own soldiers carry no hand gun, though the
Resistance expansion (the `O` addon, CfgPatches `BIS_Resistance`) has five:
CZ 75, Tokarev TT-33, Beretta 92F, Glock 17 and the Skorpion. The West carries
Ghost Recon's M9; the East (Spetsnaz too) the Tokarev, the Soviet pistol in
the game (there is no Makarov); the Resistance riflemen, medics and officers
the CZ 75, as in the Resistance campaign. The mod preloads its own addon and
`BIS_Resistance` (CfgAddons >> PreloadAddons in binnfig.bin), as stock
missions list neither and a unit armed from an addon the mission has not
activated keeps it from starting. The mod adds `GR_PistolBase` (hand gun slot, hand gun magazines), the
`ProxyHandGun`/`ProxyBeretta` proxy classes that draw the pistol in the right
hand, and the moves: Cold War Assault ships only empty `HandGunStand`,
`HandGunCrouch` and `HandGunLying` stubs, so `gr mod` adds an action map per
stance and the idle, walk, run and turn states (each derived from its rifle
counterpart, with Ghost Recon pistol animations and `showHandGun=1`), their
interpolation groups and transitions to and from the rifle stances
(`AddHandGunMoves`). Pistols are laid out like the stock ones (whose models are
centred on the gun, the grip 6 cm behind and 4 cm below the middle,
`StockPistolGrip`), so the Resistance pistols sit in the hand as Ghost Recon's
do.

Switching is two one-shot states each way: the weapon in the hands put away
(`CombatToHandGunStand`: the rifle onto the back, or the pistol into its thigh
holster), then the other drawn (`CombatToHandGunStandDraw`), standing,
crouched and prone. The West (`CfgMovesGRW`, also the Spetsnaz saboteurs, who
get an M9) skips putting the rifle away: its first state holds the draw's
first pose for 0.05 s (`WestQuickSwitch`) and the rifle drops across the
chest. A rifle on the back lies on its side, its magazine along the back.

**Sights.** The engine draws a weapon's optics (`modelOptics`) as a flat
picture over the zoomed view. Ghost Recon has no iron-sight views (it draws a
2D reticle), and its weapon models are too coarse to show their sights from
the eye, so `gr mod` draws each sight picture from the real sight's
dimensions (`DrawSightPicture`, `GhostReconIronSights.cpp`; preview with
`gr sight-draw <sight> <out.png>`). Shapes are measured in true angles at the
eye (millimetres over the distance from the eye): the front sight sharp, a
rear sight near the eye out of focus, the way the eye sees them focused on the
front sight; a peep's clear hole is larger than the hole itself (the pupil
plus the blur). The point of aim is the middle of the picture.

| Sight | Weapons | Picture |
| --- | --- | --- |
| `m16` | M16A2, M4A1, M16A2/M203 (rifle), stock M16, M4 | A2 peep in the carry handle; square post between the base's triangular ears |
| `ak` | AK-47, AK-74, AKS-74U, RPK-74, AK-74/GP-25 (rifle), stock AK47, AK74, AK74SU, AK47CZ, PK | U-notch in the tangent leaf, level with the post between round, open-topped ears |
| `mp5` | MP5A3, MP5SD, stock HK | Rotary drum aperture; post inside the ring hood (ring in ring) |
| `m249` | M249 | Peep on the feed cover, post |
| `mg3` | MG3 | V-notch leaf, barleycorn |
| `m60` | stock M60 | Peep in the folding leaf, blade |
| `m9`, `m1911` | M9, M9 SD, M1911 | Three-dot notch and blade (M9); small plain notch and blade, gloved hands below |
| `law` | stock LAW | Peep; clear front sight in its frame, range ladder 50-300 m, 15 mph lead marks |
| `rpg75` | stock RPG (the RPG-75) | Peep; open frame, aiming wires for 100-300 m (the 200 m one in quarters), range-finding windows for a 6 m x 2 m tank at 100, 150 and 200 m |
| `carlgustav` | stock Carl Gustav | 3x telescope: cross, lead marks every 10 mrad, range ladder 200-700 m (unguided HEAT) |
| `fagot` | stock AT-4 Spigot (9K111 Fagot) | 10x guidance sight: cross with a 2.5 mrad scale |
| `at4` | AT4 | Peep, post between guards |
| `pgo` | RPG-29 | 2.7x PGO-7-pattern scope: aiming chevrons for 200-500 m, lead line, range finder for a 2.7 m target |

Iron sights are seen unmagnified (zoom 0.35, about life size; 0.3 for the
stock MP5's sight, 0.5 for pistols), so the LAW, RPG-75 and AT4 lose the
stock 2x; telescopes have their real magnification: Carl Gustav 3x, Fagot
10x, RPG-29 2.7x (`SightSpecs`). The stock weapons' sights and zooms are set
in the mod's `bin\config.bin` (CfgWeapons is read-only to addons, as
CfgVehicles is).

**Launcher ballistics.** The unguided anti-tank rounds fly with their real
muzzle velocities and no motor in flight (`UnguidedRound` in the gr tool;
CfgAmmo and the launchers' `initSpeed` in the mod's `bin\config.bin`): the
M72A2 LAW at 145 m/s, the RPG-75 at 189 m/s (both burn out in the tube), the
Carl Gustav M2 (FFV 551 HEAT, a recoilless gun, now unguided) at 255 m/s.
With `thrustTime=0` the engine flies them as free-falling missiles: a
ballistic arc slowed along it by its air friction (`sideAirFriction` 0.15,
0.12 and 0.08). The LAW falls 2.4 m at 100 m, 9.8 m at 200 m, 22.7 m at 300 m;
the RPG-75 1.4, 5.7 and 13.1 m; the Carl Gustav 0.8, 3.1 and 7.0 m.
`RoundFlight` simulates the engine's physics for the sights' range marks; a
LAW fired level in game measured 2.50 m at 101 m after 0.71 s (simulated:
2.41 m, 0.70 s). The AI aims them like shells (full gravity, the launch
speed). The AT-4 Spigot (9K111 Fagot) keeps the stock wire guidance, as the
real one has; the Ghost Recon AT4 still fires the Spigot's missile.

The sights carry range ladders for these flights: the LAW a line every 50 m
from 50 to 300 m (hundreds numbered) with 15 mph lead marks at 100 and 200 m;
the RPG-75 wires at 100-300 m marked 1, 1.5, 2, 2.5, 3 (the 200 m wire across
the frame, in quarters); the Carl Gustav 200-700 m; the RPG-29's chevrons
200-500 m (it fires the RPG's ammunition). Hold the line for the range on the
target.

Sights stretch over the whole screen (drawn for 16:9). Magnified scopes
(zoom 0.15 or less) are drawn 4:3 and round, filling the engine's
picture-in-picture aperture (0.47 of the screen height). The overlay quad is
mirrored by Draw2D, so its u runs right to left. The pictures are stored as
ARGB4444, so colours sit on its 4-bit levels (between them dark greys round
to tinted ones); the painter picks the levels itself with an ordered dither,
the same on every channel, so shading keeps its gradients. Pictures over the
whole screen are 2048 pixels, scopes 1024.

Iron sights are drawn 1.6 times their true size (`IronSightsCloser`), as if
the eye were nearer to them: at true size, even in the 2x aiming view (stock:
`initFov` 0.7, `opticsZoom` 0.35, as ours), a front post is a few pixels on a
screen. The world keeps its zoom and the point of aim is the picture's
centre. Reflex sights and launcher sights keep their true size (a launcher's
range and lead marks are angles in the world). The front and rear sights are
blued steel, bevelled: lit along the edges facing the light (from above, a
little from the left) and dark along those facing away (`Bevel`), the rear
sight out of focus. The AK shows its front post between its ears in the
leaf's notch, the leaf on its block and the dust cover running back to the
eye; the M249 its guard wings and drums; the LAW's clear front sight its
range ladder printed red-brown, numbered in metres, with lead crosses.

Scopes have their real magnification (not Ghost Recon's zoom levels): M24 10x
(Leupold Mark 4 M3A), SVD 4x (PSO-1), SA80 4x (the SUSAT, drawn: a tapered
pointer with a lit tip; a plain rifle's handling and no bipod), the ACOG M4
4x (the TA01's lit chevron and bullet-drop post drawn), measured against the iron-sight view, which is
about life size on a monitor (`WeaponScopes`, `UnmagnifiedZoom`). Every
magnified optic (zoom under 0.29, `WeaponHandling::ScopeZoomMax`) is
picture-in-picture: the scope is drawn round, with a blurred, unmagnified view
of the surroundings around it (see the roadmap, Phase 5).

**Stock addon weapons and soldiers.** The XMS soldiers (`SoldierWXMS`,
`SoldierWSaboteurXMS`) carry `GR_M4CCO`: Ghost Recon's M4 and M16 carry a
Trijicon reflex sight on the rail (drawn as such for `GR_M16` and `GR_M4`: the
lit dot, amber, over the front sight post, inside the tube); `GR_M4CCO` is
Island Thunder's SOPMOD M4 with its Aimpoint red dot (1x, the dot red), the
suppressor taken off (`StripSuppressor`; the M4's own data and sounds), on
the stock M4 magazines. Island Thunder (`Mods\Mp2`) ships its own versions of
base-game textures under the same names, so its weapons' textures are
converted with an `it_` prefix. `gr obj <model.qob> <out.obj>` exports a model
(with its .mtl and PNG textures) for any 3D viewer. Telescopes are
seen through their eyepiece: the field round (the G36's a rounded square, its
carry-handle housing), in a dark out-of-focus housing that fades into the
view around it; the SUSAT's housing shows its emergency sight blade and
adjusters. The Steyr soldier is Nigel Tunney, Ghost Recon's
British specialist, with the L85/SUSAT; the G36 soldier Klaus Henkel, the
German one, with the G36. The Steyr and the G36 stay in the game, their scopes
drawn (the AUG's 1.5x ring, the G36's 3x ring and range bars) and
picture-in-picture. The addons define these classes and load after
`binnfig.bin`, so the changes go in `binnfig-final.cpp`, which the
engine applies after every addon, protected classes included
(`ParseConfigFinal`, `ParamClass::UpdateIgnoringAccess`).

**Editing the sight pictures.** `gr mod` writes every drawn sight picture to
`<mod>\sights\default\drawn\<name>.png` and the picture in use (drawn or
edited) to `<mod>\sights\default\<name>.png` (for example `sight_m16.png`,
`m4cco_sight.png`). A picture saved as `<mod>\sights\<name>.png` (square,
2048 x 2048 or another power of two, transparent where the view is clear) is
used in its place on the next `gr mod`. `gr sight-import <image> <out.png> --aim x y` makes one from a
photograph or painting of the view on a white background, framed as the
whole screen (its height the screen's, its shape kept; the bottom edge runs
on): the white keyed out (blurred edges partly see-through, their colour
unmixed from the white), darkened by what the engine adds drawing the overlay
(black shows as 15/255, greys 1.1 times as light), the point of aim (the
front post's tip) moved to the centre, resampled to 2048. Every picture, edited ones included, is put on the
texture's 4-bit levels with an ordered dither, so photographs keep their
gradients. Iron sights are stretched over the
whole (16:9) screen, so draw them squeezed sideways; magnified scopes are
shown 4:3 inside the round picture-in-picture aperture.

Faces with see-through textures (the M24's ghillie cover) are written after
the solid ones (`ConvertOptions::textureHasAlpha`); drawn first, they hid the
weapon behind them.

**Model.** A QOB weapon has its grip at the origin, the barrel along +Y and
its top along +Z. The converter lays it out the way the engine's weapon
proxies expect a weapon: barrel along the file's -X, top +Y, grip at the
origin (file = (-y, z, x) of Ghost Recon). The memory LOD gets the points the
engine reads by name: `usti hlavne`/`konec hlavne` (muzzle and bore line,
from `MuzzleFlashPoint`), `nabojnicestart`/`nabojniceend` (case ejection,
from `BrassEjectionPoint`) and `pilot` (the eye: level with the front sight,
15 cm behind the grip, 50 cm for pistols). The same weapon model works on the
Ghost Recon soldier and on stock soldiers.

**Kits.** `GR_US_Rifleman` (M16), `GR_US_Gunner` (M249), `GR_US_Sniper` (M24)
and `GR_US_Demolitions` (MP5 and AT4), each with an M9 and on its own Ghost
Recon character (rifleman, support, sniper, demolition).

## Resistance

The Resistance infantry are Ghost Recon's Georgian rebels (`ice_rebel_georgian_2`
to `_6`) and the rebel leader, in Swiss Alpenflage (TAZ 83) jackets, two of
them (rebels 3 and 5) with German Flecktarn trousers. They keep their stock
classes, weapons and kits; only the model and moves change
(`GuerrillaSoldiers`: SoldierGB rebel 2, SoldierGMedic 6, SoldierGG 3,
SoldierGMG 4, SoldierGLAW and SoldierGAA 5, SoldierGAT 6, OfficerG and
OfficerGNight the leader), through the mod's `bin\config.bin` like the
Russians (see Enemies). Crews and pilots stay stock. Rebel 1 is left out (his
shirt is plain black, not a uniform to repaint), and so are Munz, Henkel,
Osadze and Tunney: their vests and gear are printed in camouflage too, so the
repaint cannot tell them from the uniform.

**Re-camouflage** (`GhostReconCamo.cpp`). The body texture is repainted where
it is uniform fabric, keeping the original's folds and shading (each texel's
brightness against its neighbourhood scales the new pattern's colour); web
gear, vests, boots, gloves, skin and headgear keep their colours. Which texels
are fabric comes from the character's parts: everything the arm meshes map
is the jacket's sleeves, everything the leg meshes map the trousers, and torso
texels are jacket where their surroundings' colours match the sleeves' (the
rest are vest and gear). The patterns are drawn procedurally, so no texture
is copied from elsewhere: Alpenflage as red-brown, greens and black blotches
on a pale ground, large enough to keep the pale ground and the red at a
distance; Flecktarn as drifts of round dots, light and dark green, red-brown
and black, on a light olive ground. Bare skin on the arms (rolled-up sleeves)
is kept, and a plain-coloured shirt is left as it is.
`gr camo <chr> <out.png> [--jacket alpenflage|flecktarn|none] [--trousers ...]`
writes a character's repainted body texture and its uniform mask for checking.

## Vegetation

Ghost Recon's trees and bushes are part of its levels: each `.map` holds one
geometry object per foliage type (TreePineFull, TreePineA, pinedrooping,
mossyconifB, TwistedBirch, Bigtree, DecTallNew, DecNewSmall, DecNewWide,
TreeFiller, Shrub, Tree_Shrub, ...) and its distant version (`++1_...`).
`gr info <level>.map` lists them (`GR::ReadMap` finds every geometry object
in the file).

Cold War Assault's maps place trees and bushes from `Data3D.pbo` by file
name. `gr mod` replaces 34 of them (`FoliagePlans` in the tool: spruces and
pines from m07 River and m09 Swamp, birches and broadleaf trees and bushes from
m03 Railroad Bridge) and ships the result as the mod's own `Dta\data3d.pbo`:
the engine takes a whole bank from the first mod that has it, so the mod
carries all of Data3D with those models replaced. Each converted model is
fitted to the stock one it replaces (its height, base and centre, so the
maps' placements still stand on the ground) and takes its geometry LOD's
properties (`map`, `dammage`). Foliage cards are two-sided. A tree gets a
trunk box as collision and fire geometry and a box round its crown as view
geometry (AI cannot see through it); a bush gets a low box as collision and
view geometry, and no fire geometry. Faces with see-through textures (leaves)
are written after the solid ones (trunks, branches), each card's back right
after its front, as on the ghillie-covered M24. Their see-through textures are cut-outs (each texel
solid or clear, `MakeCutout`): the engine draws a texture with partly clear
texels as glass, not hiding what is behind it, so overlapping leaf cards
erased each other. Soldier and weapon textures are made cut-outs the same
way (the Russian sniper's ghillie suit was see-through). Cut-outs are alpha-tested, not
blended (`ShapeSetup`: an alpha texture whose alpha is only clear or solid
gets `IsTransparent`): blended, their mipmaps' averaged edges were partly
see-through and still wrote depth. Their clear texels take the neighbouring
solid colour (no light fringe at the edges). Textures go to `\gr\f\`.

The forest blocks (`les` models, whole stands of trees in one model) are
Nogova's, copied from the game's `O.pbo` (`tree\les_nw_*`) into the same
`data3d.pbo`: its conifer blocks for Everon's, Malden's and Kolgujev's spruce
forests, its broadleaf blocks for their broadleaf ones (the broadleaf thicket
stays stock: Nogova's is empty). Some Nogova blocks are taller than the stock
ones, so the maps' placements would sink them; the engine now puts every
forest block's origin on the ground from below as well as from above
(`Landscape::ObjectCreate`), which leaves the stock forests where they were.
Nogova's forest foliage is a little more colourful than the stock forests'
(the same textures on Everon, Malden and Kolgujev): any Nogova block texture
more saturated than the stock foliage (mean HSL saturation 0.26) is toned
down to it, as a copy in `\gr\nfo\`, and the blocks are pointed at the copies
(`ToneDownNogovaForests`; four textures, the broadleaf canopies most, 0.40 to
0.26).

## Vehicle poses

Ghost Recon has no animations for sitting in vehicles, and the stock ones
cannot drive the Ghost Recon skeleton, so a Ghost Recon soldier used to sit in
a vehicle standing in his rifle idle: his head stood out of the roof and the
first-person views (driver, gunner, commander, passenger) put the eye there,
outside the vehicle's interior. `gr mod` now retargets every stock vehicle
pose onto the Ghost Recon skeleton (`GR::RetargetRtm`): the states under
`Driver` in `CfgMovesMC` (`Cargo` is one) and the crew and passenger deaths,
253 states from 249 stock animations (`Anim.pbo`), written to `\gr\a\v_*.rtm`
and set as those states' files in the Ghost Recon moves.

- The stock soldier (`mc vojake2.p3d`, turned back into an MLOD) gives the
  centre of each bone's vertices in his bind pose, the frame the stock
  animations work in. There he faces +X; the converted soldier faces -Z, so his
  bind pose is first turned a quarter round into it, his feet set at the stock
  feet and his hips over the stock hips.
- Each Ghost Recon bone takes its stock counterpart's rotation (bricho, zebra,
  hrudnik, krk, hlava, biceps, loket, ruka, stehno, holen, chodidlo, prsty)
  after a turn that lays the limb along the stock limb in the bind pose
  (Ghost Recon binds its arms straight out, the stock soldier along his sides).
- Positions are chained down the Ghost Recon skeleton from the hips, which go
  where the stock hips go, so the soldier keeps his proportions; the whole
  pose is then moved so his head is where the stock head is, the eye the
  vehicle's view is built around.

## Vehicles

The T-72 has Ghost Recon's T-72 turret and gun (`iv_tank_t72.pob`, Origmiss)
on the stock hull, in the mod's `Dta\data3d.pbo` like the vegetation
(`BuildT72` in the tool). The stock `t72.p3d` is binarized (ODOL), so it is
first turned back into an editable MLOD by `MLOD::OdolToMlod`
(`Asset/Formats/P3D/OdolToMlod.*`; `PoseidonTools model mlod <in> <out>` does
the same for any binarized model):

- points move back from the bounding-centre origin, faces back into file order
  (named selections index them so) and back to the MLOD winding (the engine
  reverses MLOD faces as it loads them, and ODOL faces were reversed when
  binarized: without this the model is drawn inside out);
- the per-vertex clip hints and per-face special flags the engine made of the
  MLOD's flags go back to `POINT_*` and `FACE_*` flags (lighting materials,
  land contact, fog, shadow, z-bias, hidden);
- each proxy gets its triangle back from its stored frame (the engine reads
  the frame from the triangle: shortest edge forward, the next one up), in the
  selections its points were in (a turret's crew turn with the turret);
- selection weights, properties and the geometry LOD's mass carry over.

The round trip renders the same as the stock model, crew and lighting
included. Then, in the six outside LODs, the stock turret's and gun's faces
(`otocvez`, `otochlaven`, but for the crew proxies, the muzzle flash and the
turret's interior and roof fittings) make way for Ghost Recon's turret and
gun, in those selections. The turret's origin goes on the stock turret axis
point (`osaveze`), scaled 0.98 (the stock tank against the real one: 3.51 m across the tracks against 3.59 m; Ghost Recon's is near life size) and set 0.2 m down so it sits on the stock
deck. The gun axis (`osahlavne`) moves to Ghost Recon's trunnions and the
muzzle points (`usti hlavne`, `konec hlavne`) to its muzzle.

The turret is Ghost Recon's shape with the stock roof, whose hatches fit the
stock interior and crew. Ghost Recon's turret comes apart into its pieces
(meshes sharing no vertex): the shell, its roof fittings (cupola, hatches,
sights, searchlight) and the cupola machine gun. The shell's upper vertices
are raised to the stock roof where that is higher (Ghost Recon's roof is about
15 cm lower; at most 20 cm, so the shell keeps its shape). Ghost Recon's roof
fittings are left out and the stock ones kept: the commander's cupola, which
turns (`otocvelitele`), with its searchlight and hatch, the gunner's hatch
(`poklop_gunner`, `poklop_commander` still open and close), and the sight
head and periscopes on the roof. Ghost Recon's machine gun (a DShK/NSVT) goes
onto the stock cupola where it stood on Ghost Recon's, facing back as a T-72's
does while the commander is inside (his sight cannot look where the gun
points); it turns with the cupola. It does not fire: the engine arms one
turret.

The interior (the commander's station and periscopes `t72_com_*`, the breech
and the gunner's sight `t72_gun_*`, the turret ceiling and ring
`t72_vez_strop`, `t72_vez_okolo`) stays wherever Ghost Recon's turret or the
stock cupola and hatches cover it, or below the deck (a point counts as inside
the turret when most of five rays from it cross the shell an odd number of
times).

The texture (`\gr\v\iv_tank_t72.paa`) is Ghost Recon's repainted in the stock
T-72's green: each texel keeps its brightness against the texture's mean
(panel lines, rivets, wear), times the brightness of the stock turret side's
paint (its light and dark patches), on the stock colour for the height it is
drawn at (the turret's and gun's faces drawn into the texture give each texel
its height): darker and bluer near the deck as the hull's skirts are, a
lighter band below the roof's edge, the roof's green on top (`T72::Shade`,
from the stock textures' rows). The inside (view) LODs and the collision and
fire geometries stay stock.

### Its own vehicles and ships

`GhostReconVehicles.cpp` converts these from Ghost Recon and its Island Thunder
files; `gr mod` runs it, and `gr vehicles <ghostrecon> <cwa> <output>` makes
only them, in under a minute, to look at.

| Class | From | Notes |
| --- | --- | --- |
| `GR_CRRC` | the rubber boat | a driver and six men, no gun; the campaign's landings |
| `GR_T62` | the T-62 | the stock T-55's tracks, crew places and interior; 115 mm gun |
| `GR_MH60K` | the MH-60K | the UH-60's rotors, instruments and seats, a gunner at each door's minigun |
| `GR_MH60K_Grey` | the same | dark grey as the UH-60s (its outside: `textures/vehicles/g_mh-60k_exterior.png` replaces it); flies the campaign's team in |
| `GR_MissileShip`, `GR_Jetty` | the missile ship of a map | an object: deck to walk on, does not sail |
| `GR_Submarine` | the submarine of a map | an object, outside only |

The MH-60K's miniguns are laid out anew on a texture of their own, black until
the user paints it: `textures/vehicles/mh-60k_minigun.png` (its clear parts are
cut out). A `M134_Minigun.blend` among the edited models takes their place: its
`Minigun` in both doors, its `Minigun_mount` under the left one; the right one's
mount keeps Ghost Recon's shape, with the texture as on the left. The cockpit's
own instrument panel gives way to the UH-60's, below, with the same screens. The UH-60s from the
user's blends get a dark grey outside (`GreyUh60`: grey copies of the stock
textures) and a panel after the UH-60M's with four live screens
(`FitUh60Screens`, `MfdPages.hpp`; its picture can be replaced with
`textures/vehicles/uh60m_panel.png`). `gr vehicles --models <folder>` makes them too.

Cockpit controls (sticks, collectives, pedals, throttles) move with the inputs
on every aircraft, by the engine alone: `CockpitControls.hpp` lists where they
are in each model, by the model's name. A new cockpit needs its boxes there.
The pilot's hands go with them, and his feet (`HandsOnControls.hpp`,
`Man::HoldControls`): the same table says where each model's stick and
collective, throttle or yoke are held. Feet go on the pedals where the model has
any; in the MH-60K, AH-1, AH-64, A-10, Su-25, OH-58 and Cessna they stay where
the pilot's animation has them and move with the pedals' input.

The MH-60K has a gunner at each door gun: the left one its gunner, the right one
its commander's seat (`commanderIsGunner=1` with `commanderWeapon` and a
`ComTurret` class; the pilot keeps the command). Barrels that are a selection of
their own (`hlavne`, `hlavne2`, about the lines `osa hlavni`, `osa hlavni2`) turn
as the gun fires and slow to a stop within a second (`BarrelSpin.hpp`). The clock
on the Black Hawks' panel shows the mission's time (`PanelClock.hpp`, selections
`gp clock hour`, `gp clock minute`, `gp clock second`).

A map's models are read with `ReadMapRooms` (a map's geometry with its rooms)
and `ReadPobPlacements` (where each part of a `.pob` stands).

## Radio voices

`gr mod` copies the squad voices' radio lines (`Mods/Origmiss/Sound/M_Voice_1`,
`M_Voice_2`, `M_Voice_3` and `Russian_Voice`: acknowledgements, path, contact,
under fire, kills, casualties, wounded, grenade, rules of engagement, curses)
to `\gr\v\` and lists them per category in `CfgGhostReconVoices`. Soldier
classes name their voices (`grVoices[]`: the US kits the three men, the
Russians the Russian voice); a soldier takes one by squad slot.

Some recordings say something else than their file's name does to the radio, so
`BuildVoices` files them by what they say (`VoiceLineFilings`): `path_off` is
"Right behind you", not "can't get there"; `roe_hold` is "Holding position", not
"hold your fire" (that is `roe_recon2`, "Weapons hold").

On the radio a soldier with Ghost Recon voices says the Ghost Recon line for
a sentence when there is one (`AI/GhostReconVoiceLines.hpp` maps sentences to
line categories): "Roger" style acknowledgements, "in position" when an order is
done, contact, under fire, enemy down, man down, wounded. The radio text stays
the stock sentence. The player's own man says his reports the same way, and his
orders with the nearest line there is.

### Recorded voices

The British and German special forces and the Russians can have voices recorded
for the mod, two men a side, kept with the user's data and never in the repository:

    <mod>/voices_uk/ukg, ukl      <mod>/voices_ru/ru1, ru2      <mod>/voices_de/de1, de2
        lines/<voice>_<category><n>.wav    the lines above, in the same categories
        words/<path>.wss                   the stock radio's words

With both of a side's voices there, its soldiers take them, shuffled by squad, and
speak every radio sentence without a line in the voice's own words
(`CfgGhostReconVoices >> <voice> >> speaker`). Without them the British and the
Germans have the US squad's voices and the Russians Ghost Recon's Russian.

`lines/<voice>_start<N>-1.wav` and `-2.wav` are the mission openings (the pairs are
listed at `GrStartPair` in `Campaign.cpp`).

The dynamic campaign's radio calls are the stock campaigns' recordings (classes
`GP_*`). `lines/<voice>_gp_<call><n>.wav` is a voice's own recording of one, played
instead when that man calls; calls that mean the same share a name
(`CampaignCalls` in `GhostReconVoiceLines.hpp`). Calls the stock campaigns have
nothing for exist only as recordings, and the game leaves them out until there is
one (`HqSays` and `Says` in `Campaign.cpp`). Two more folders hold lines for these
calls alone, no words:

    <mod>/voices_us/us1, us2      the US squads'
    <mod>/voices_hq/hq            Papa Bear and the Steel Rain battery

The subtitles come from `<voice> script.txt` beside each voice's folder: lines of
`recorded  <file name without the voice>  <words>`, UTF-8. The Russian headquarters
and squad calls (`gp_ru...`) are not used yet, but for `gp_rualarm`, which a
patrol's leader says aloud as he raises the alarm.

## Enemies

The mod replaces Cold War Assault's Soviet infantry with Ghost Recon's
Russians (the woodland set, `Character/RS_north`, which suits the islands).
It overrides the stock classes themselves, so every mission and the campaign
get them without being edited: each keeps its role, name and AI, and takes a
Ghost Recon model, Ghost Recon's moves and Ghost Recon weapons.

An addon cannot change stock soldier classes: `CfgVehicles` is read-only to
addons (its `All` class has `access=3`, inherited by every vehicle class,
as in the original game), and the engine silently refuses the change. So the
changed stock classes are not in `gr.pbo` but in the mod's own
`bin\config.bin`, which the game reads in place of its own config: `gr mod`
writes it as the game's `BIN\CONFIG.BIN` with these classes merged in
(`config merge --force-overwrite`). `gr.pbo` keeps everything new (kits,
weapons, moves, voices).

| Class | Model | Weapons |
| --- | --- | --- |
| `SoldierEB` (rifleman) | `rs_north_ak74` | AK-74, M9 |
| `SoldierEG` (grenadier) | `rs_north_gp25` | AK-74 / GP-25 |
| `SoldierEMG` (machine gunner) | `rs_north_pkm` | RPK-74 |
| `SoldierELAW`, `SoldierEAT`, `SoldierEAA` | `rs_north_ak74` | AK-74 with RPG-29, stock AT4, stock Strela |
| `SoldierESniper` | `rs_north_svd` | SVD |
| `SoldierEMedic`, `SoldierEMiner` | `rs_north_enl` | AK-74 |
| `OfficerE`, `OfficerENight` | `rs_north_offa`, `rs_north_offn` | AKS-74U, M9 / AK-74 GP-25 |
| `SoldierESaboteur` (spetsnaz) | `rs_north_aks` | AKS-74U |

Crew, pilots, the general and Angelina keep their stock models and moves:
Ghost Recon has no seated or special poses for them yet.

The US infantry is replaced the same way, by the Ghost Recon US soldiers
(`WestSoldiers`):

| Class | Model | Weapons |
| --- | --- | --- |
| `SoldierWB`, `SoldierWMedic`, `SoldierWMortar` | rifleman | M16A2 (with M9 for `SoldierWB`) |
| `SoldierWG`, `OfficerWNight` | rifleman | M16A2 / M203 |
| `OfficerW` | rifleman | M16A2, M9, binoculars |
| `SoldierWMG` | support | M249 |
| `SoldierWLAW`, `SoldierWAT`, `SoldierWAA` | demolitions | M16A2 with stock LAW, Carl Gustav, Stinger |
| `SoldierWMiner` | demolitions | M16A2, mines |
| `SoldierWSniper`, `SoldierWLAWSniper` | sniper | M24 (with M9, or a LAW) |
| `SoldierWSaboteur`, `…Pipe`, `…Day` (Black Ops) | specialists Jack Stone, Scott Ibrahim, Henry Ramirez | MP5SD, M9SD, their bombs |

Crew and pilots keep their stock models; the captive
takes the rifleman. Classes derived from the replaced ones elsewhere (addons
such as the WeaponPack's resistance sniper, or other mods) that keep a stock
model inherit Ghost Recon's moves; the engine gives a soldier whose model is
not a Ghost Recon one (outside `gr\`) the stock moves instead.

**Slung weapons.** The rifle bone (`zbran`) follows the right hand except in
launcher, pistol and binocular states; the launcher bone (`roura`) follows
it only in launcher states. Otherwise each is slung diagonally across the
back, carried by the upper spine (`WeaponPlacement` in `ToRtm`).

## Conversion rules

- **Axes and units.** Ghost Recon is 3ds Max space: right-handed, Z up,
  character meshes face −Y. The engine is left-handed and Y up. Engine
  (x, y, z) = Ghost Recon (x, z, y): Y and Z swapped. Ghost Recon's triangle
  winding is kept: after the swap it is the right way round for the engine.
  Soldier models then face −Z in their files like the
  stock ones: soldier classes are `reversed`, and the engine turns the model
  and its animations round to face +Z. (Before, characters were converted
  facing +Z, and characters and weapons inside out: in game soldiers faced
  backwards, looked hollow and walked backwards.) Characters are scaled from centimetres to metres.
- **Animation heading.** Ghost Recon animates characters facing +X, a quarter
  turn from their meshes; the converter turns every animated root to the
  mesh's facing.
- **Animation timing.** BMF keys are timed in frames at 30 fps (the file's
  time field says 2 seconds for every animation and is not the length).
- **Origin.** Converted models carry `autocenter = 0`: animations and weapon
  grips are relative to Ghost Recon's origin (pelvis for characters, right-hand
  grip for weapons). The engine would otherwise move the origin to the
  bounding-box centre and tear the skin at the joints.
- **Skin.** Each bone becomes a named selection with the vertex weights. The
  engine supports up to 4 bones per vertex; Ghost Recon uses at most 3.
- **Animations.** For every key frame the converter rebuilds the skeleton's
  world pose and writes, per bone, the matrix that takes a bind-pose vertex to
  its animated position (what RTM stores). Quaternions are standard (x, y, z, w).
  With `--in-place` (and for every walk, run and crawl cycle `gr mod` makes)
  the root's travel is taken out of the animation and written as the RTM
  step (mirrored the way the engine mirrors bones on load); the game moves the
  soldier by the step. The engine never takes a step back out of a soldier's
  animation (the stock ones are in place), so a cycle that kept its travel
  slid the body ahead and jumped it back each loop.
- **Ground.** Ghost Recon characters have their origin at the hips, and
  Ghost Recon animates with the ground at 0. Converted soldiers are raised so
  their boot soles are at the origin, as the stock soldiers' are
  (`SoldierLift`), and their animations are made in that frame. (Before,
  the animations put the feet about a metre above the land contact point:
  soldiers floated, and scripts saw them a metre above the ground.)
- **Layering.** `--upper` takes the spine (from the middle up), neck, head and
  arms from an equipment animation and the rest from a movement animation.
- **Weapons in hand.** Weapon proxies sit on the right hand's frame (the fore
  grip lies along the hand's +Y, up along +Z, measured from Ghost Recon's aim
  poses), with model -X on the barrel as the engine's weapon models are laid
  out. (Until the weapons came in, the proxy was turned half round; stock
  rifles looked right from the front but pointed backwards.)

## Stance changes, idles, safe stance, sprint, crawl, weapon switching

Cold War Assault's moves have states for these; `gr mod` gives them Ghost
Recon's own animations (`SpecialStates`):

| States | Ghost Recon animation |
| --- | --- |
| `CombatToCrouch`, `CrouchToLying` and the other stance changes | the `tts_*` transitions; their root travel (prone lies ahead of the feet) is the step, so the soldier moves as in Ghost Recon |
| `CombatToWeapon` / `WeaponToCombat` (launcher), `…ToBinoc…` | draw and holster of the AT4 and binoculars |
| `CombatToHandGunStand` / `HandGunStandToCombat` and crouched, prone | pistol drawn from the thigh (rifle slung), rifle brought round; states `AddHandGunMoves` adds, in place of direct transitions |
| `CombatToStand` / `StandToCombat` | the rifle slung on the back / drawn off it |
| `CombatStillPlayer`, `CombatStillV1`, `LyingStillV1` (idle variants the engine picks now and then) | Ghost Recon's looking-around idles |
| `CombatRelaxed…` | the lowered-weapon stance (`tsm`) |
| `Stand…` (safe, careless) | rifle slung, arms free: relaxed stand, Ghost Recon's walk (`npc_wlk3`, about 1.4 m/s; the run is that walk faster) |
| `CombatSprint…`, `CrouchSprint…` | Ghost Recon's run played 2.3× faster (about 21 km/h) with the relaxed run's upper body: the weapon lowered across the body |
| `Combat/CrouchRun…` (the jog) | the run with the aim pose, a third of the way to the lowered stance |
| `LyingCrawl…` | the crawl with alternate arm pulls (`tpm_m*_grn`, made for a grenade in hand), the rifle in the right hand; the ordinary crawl keeps the rifle aimed ahead |

## Layered (gesture) animation

The engine plays an upper-body **gesture** over whatever move the legs are in.
A moves class lists them by action name:

```
class Gestures
{
    class ReloadMagazine
    {
        file="\gr\a\g_reloadmagazine_u.rtm";   // upright
        fileCrouch="\gr\a\g_reloadmagazine_c.rtm";
        fileProne="\gr\a\g_reloadmagazine_p.rtm";
        speed=-5;           // seconds (negative) or cycles per second
        mask="upperBody";   // a BlendAnims list: the bones the gesture drives, with weights
        attach="SpineLow";  // bone the gesture's upper body is re-based on
        blendIn=0.15;       // seconds
        blendOut=0.25;
    };
};
```

When an action with a gesture is played (reloading, throwing a grenade), the
soldier keeps his current move (standing, walking, running, crouched or prone)
and the gesture runs on the masked bones. Each masked bone becomes
`legs(attach) · gesture(attach)⁻¹ · gesture(bone)`: the gesture's upper body,
carried by the legs' hips. The action's end effect (the magazine going in, the
grenade leaving the hand) happens when the gesture finishes, and weapon use is
blocked meanwhile, as with the full-body reload. Code: `GestureInfo`,
`Man::PlayGesture`, `Man::SimulateGesture`, `Man::PrepareMoveMatrices` in
`World/Entities/Infantry/`. Stock moves have no gestures and behave as before.

`gr mod` gives the Ghost Recon soldier gestures for reloading a magazine and
throwing a grenade, in all three stances, from Ghost Recon's own animations.

## Decisions that shape later features

1. **Keep Ghost Recon's skeleton and animations** for all infantry (agreed).
   The 21-bone skeleton and its animations convert 1:1. Cold War Assault
   characters will need re-skinning or replacing in the long run.
2. **Ghost Recon animates the upper and lower body separately.** Animation
   names encode it: `t`/`e` = team/enemy, then `u`/`c`/`p` = upright, crouched,
   prone, then `m` = movement (legs), `e` = equipment/upper body, `a` = action,
   `d` = death, `h` = hit, `w` = wounded. Steady poses (aiming while moving)
   are baked into whole-body moves by the converter; one-off actions (reload,
   throw) are gestures layered at run time.
3. **Weapon data comes from `.gun` files**: real weights (kg), magazine sizes,
   rates of fire, muzzle velocity curves, ranges. The weight-driven handling
   classes can read `<Weight>` directly instead of guessing from the config.

## Known issues

- Vehicle crew, ladder, salute and other special states have no Ghost Recon
  equivalent yet; they play an upright rifle pose. Russians riding in a
  truck's cargo, for example, stand in it with their rifles.
- **Sight pictures** are drawn for 16:9 screens; on other shapes iron sights
  stretch a little. With picture-in-picture off, scopes stretch to ovals (as
  the stock ones do). Aiming is unaffected: shots go along the gun, whatever
  the picture shows.
- Full-auto modes play Ghost Recon's start sound as a loop; the end sound
  (`EndSound`) is not used.
- Ghost Recon's `<Weight>` is not used yet; handling classes still come from
  the base weapon. Pistols use the 5.56 mm ammunition of the stock rifles.
- **AI stances.** A soldier left to himself moves about, and that overrides an
  ordered stance; the test mission uses `stop` to hold them. `setUnitPos
  "Middle"` (crouched) is an engine addition for Ghost Recon's stance orders.
  Lying down takes a few seconds (the AI's stance delay).
- Ghost Recon's fastest walk cycle runs at about 2.5 m/s; sprint plays it 1.6×
  faster (about 4 m/s). Speeds may want tuning.
- Wounds, the face texture swap and hidden selections are not set up yet.
- **Viewer animation.** `PoseidonGame --viewer --model … --anim …` shows torn
  wrists on converted characters, and stock soldier animations look equally
  broken there; in the game both play correctly. The viewer loads models
  through the newer MLOD pipeline (`MLODLoader` → `ShapeAdapter`), which was
  also dropping skin weights (fixed).
- DXT-compressed RSB variants are detected but not decoded (none needed yet).
- `.pob`, `.anm` and maps are not converted yet.

## Next steps

1. More gestures: weapon switching on the move, MG reload forcing a kneel,
   AT launchers fired standing (needs states for raising a launcher while
   standing, built on the gesture layer).
2. Weapon part animation (magazines, MG feed tray, Carl Gustav venturi);
   kits from `.kit` files; more soldier types (each `.atr` actor),
   enemies.
3. Batch conversion of the whole install.
4. Maps and vegetation study (`.map`, `.sht`).

## Soldier model variants

A soldier class can list model variants: `variants[]` in its CfgVehicles
class names subclasses that differ only in `model` (with `variantOf` naming
the class), and `NewVehicle` creates one of them at random in its place, so a
squad of riflemen does not all wear the same kit. `typeOf` still returns the
class (`variantOf`), and `countType` and other kind-of tests see a subclass.
A class that only inherits a list (its variants are not its own subclasses,
e.g. an addon soldier deriving from `SoldierWB`) is created as itself.
`gr mod` writes the pools from `SoldierModelPools`:

- US riflemen (rifleman, grenadier, mortar; the medic the same with the medic bag on
  his back, `models/medicbag.blend`): Ghost Recon's Ghost,
  Island Thunder's Ghost, or the plain US soldier; gunners, demolition and
  snipers: Ghost Recon's or Island Thunder's Ghost of the role.
- Russian riflemen (and medics and miners): woodland AK-74, woodland AKS with
  helmet, woodland guard, southern (summer) AK-74 or southern AKS with helmet;
  grenadiers, gunners and snipers: woodland or southern; officers: the
  woodland or southern radio operator.
- Fixed: US officers Buzz Gordon (Island Thunder), tank crews the US tanker
  and the woodland Russian tank crew. Pilots stay stock.
