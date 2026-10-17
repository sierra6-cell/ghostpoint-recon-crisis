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

## Tools

```
PoseidonTools gr scan  <Ghost Recon folder>             parse everything, list failures
PoseidonTools gr info  <file.rsb|qob|chr|bmf>           describe one file (bones, skin, bounds…)
PoseidonTools gr texture <in.rsb> <out.paa|png>
PoseidonTools gr model <in.qob|chr> <out.p3d> --textures <folder>   model + its textures
PoseidonTools gr anim  <in.bmf> <out.rtm> --skeleton <character.chr> [--in-place]
PoseidonTools gr pose  <in.chr> <in.bmf> <out.p3d> --time 0.5       debug: CPU-posed mesh
```

Converted files are packed as an addon PBO (prefix `gr\`) in a mod folder,
e.g. `packages/GhostRecon/AddOns/gr.pbo`, and loaded with
`--mod packages\GhostRecon`. Texture paths are limited to 31 characters by the
P3D format, so they stay short (`gr\<name>.paa`).

Code: readers in `engine/Poseidon/Asset/Formats/GhostRecon/`, the MLOD writer in
`Asset/Formats/P3D/MLODWriter.*`, the command in
`apps/tools/Tools/commands/GhostReconCommand.cpp`, tests in
`tests/unit/engine/Poseidon/Asset/Formats/GhostRecon/`.

## Conversion rules

- **Axes and units.** Ghost Recon is 3ds Max space: right-handed, Z up,
  characters face −Y. The engine is left-handed, Y up. Swapping Y and Z
  converts between them (and reverses triangle winding). Characters are scaled
  from centimetres to metres.
- **Origin.** Converted models carry `autocenter = 0`: animations and weapon
  grips are relative to Ghost Recon's origin (pelvis for characters, right-hand
  grip for weapons). The engine would otherwise move the origin to the
  bounding-box centre and tear the skin at the joints.
- **Skin.** Each bone becomes a named selection with the vertex weights. The
  engine supports up to 4 bones per vertex; Ghost Recon uses at most 3.
- **Animations.** For every key frame the converter rebuilds the skeleton's
  world pose and writes, per bone, the matrix that takes a bind-pose vertex to
  its animated position (what RTM stores). Quaternions are standard (x, y, z, w).
  `--in-place` strips the root's travel and stores it as the RTM step.

## Decisions that shape later features

1. **Keep Ghost Recon's skeleton and animations** for all infantry (Ghost
   Recon and Cold War Assault units alike), rather than retargeting Ghost Recon
   animations onto Cold War Assault's skeleton. The 21-bone skeleton and its
   animations then convert 1:1, with no retargeting errors. Cold War Assault
   characters would need re-skinning or replacing in the long run.
2. **Ghost Recon animates the upper and lower body separately.** Animation
   names encode it: `t`/`e` = team/enemy, then `u`/`c`/`p` = upright, crouched,
   prone, then `m` = movement (legs), `e` = equipment/upper body, `a` = action,
   `d` = death, `h` = hit, `w` = wounded. The engine currently plays whole-body
   moves only. **Layered animation** (legs from a movement animation, torso and
   arms from an equipment animation) is the engine work that unlocks reloading
   and switching weapons on the move and AT launchers fired standing, using
   Ghost Recon's own animation set. That is the roadmap's reload/AT item, and
   it should be built this way rather than on Cold War Assault's moves.
3. **Weapon data comes from `.gun` files**: real weights (kg), magazine sizes,
   rates of fire, muzzle velocity curves, ranges. The weight-driven handling
   classes can read `<Weight>` directly instead of guessing from the config.
4. **Moves config.** The engine drives soldiers from `CfgMovesMC`
   (animation files, speeds, transitions, action maps). Ghost Recon units need
   their own moves class built from Ghost Recon animations; the converter
   already provides the RTM files and per-cycle steps.

## Known issues

- **Viewer animation.** `PoseidonGame --viewer --model … --anim …` shows torn
  wrists on converted characters, and stock Cold War Assault soldier
  animations look equally broken there, so it is a viewer problem, not the
  conversion (the CPU-posed mesh from `gr pose` is clean). The viewer loads
  models through the newer MLOD pipeline (`MLODLoader` → `ShapeAdapter`); that
  pipeline was also dropping skin weights, which is now fixed. Next step: find
  the remaining difference from the game's loader, or prove the conversion
  in game with a Ghost Recon moves class.
- DXT-compressed RSB variants are detected but not decoded (none needed yet).
- `.pob`, `.anm` and maps are not converted yet.

## Next steps

1. Show a Ghost Recon soldier in game: a moves class for the Ghost Recon
   skeleton (stand, walk, run, crouch, prone, fire), a soldier class using a
   converted character, and Ghost Recon weapons on its hand point.
2. Engine: layered upper/lower body animation.
3. Batch conversion of the whole install into the mod (`gr convert-all`),
   then weapons and kits from `.gun`/`.kit` into config.
4. Maps and vegetation study (`.map`, `.sht`).
