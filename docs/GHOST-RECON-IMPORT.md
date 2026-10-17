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
| Weapons, kits, soldiers, vehicles | `.gun`, `.kit`, `.atr`, `.vcl` | XML-like text | config (CfgWeapons/CfgVehicles) | ✅ reader; mapping ⬜ |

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
  player and four Ghost Recon soldiers — standing, crouched, prone and one
  walking past. Swap the player's class to `GR_US_Rifleman` to play one.

## Tools

```
PoseidonTools gr scan    <Ghost Recon folder>                 parse everything, list failures
PoseidonTools gr info    <file.rsb|qob|chr|bmf>               describe one file (bones, skin, bounds…)
PoseidonTools gr texture <in.rsb> <out.paa|png>
PoseidonTools gr model   <in.qob|chr> <out.p3d> --textures <folder>   model + its textures
PoseidonTools gr soldier <in.chr> <out.p3d> --textures <folder>       complete game soldier
PoseidonTools gr anim    <in.bmf> <out.rtm> --skeleton <character.chr> [--in-place] [--upper <equipment.bmf>]
PoseidonTools gr pose    <in.chr> <in.bmf> <out.p3d> --time 0.5       debug: CPU-posed mesh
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

## Conversion rules

- **Axes and units.** Ghost Recon is 3ds Max space: right-handed, Z up,
  character meshes face −Y. The engine is left-handed, Y up, and soldiers face
  +Z in their model files. Engine (x, y, z) = Ghost Recon (−x, z, −y): Y and Z
  swapped (which reverses triangle winding) and a half turn. Characters are
  scaled from centimetres to metres.
- **Animation heading.** Ghost Recon animates characters facing +X, a quarter
  turn from their meshes; the converter turns every animated root to the
  mesh's facing, so soldiers walk, aim and hold weapons the way they face.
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
  With `--in-place` the root's travel stays in the animation and is also
  written as the RTM step (mirrored the way the engine mirrors bones on load);
  the game takes it back out and moves the soldier by it.
- **Layering.** `--upper` takes the spine (from the middle up), neck, head and
  arms from an equipment animation and the rest from a movement animation.
- **Weapons in hand.** Weapon proxies sit on the right hand's frame (the fore
  grip lies along the hand's +Y, up along +Z, measured from Ghost Recon's aim
  poses). Cold War Assault weapon models lie along their X axis, so the proxy
  puts model X on the barrel.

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
  equivalent yet; they play an upright rifle pose.
- The weapons in their hands are still Cold War Assault's. Ghost Recon weapons
  need their own proxy classes and configs.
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
2. Ghost Recon weapons (models, proxies, `.gun` data) and kits; more soldier
   types (each `.atr` actor), enemies.
3. Batch conversion of the whole install.
4. Maps and vegetation study (`.map`, `.sht`).
