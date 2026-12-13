# Notes for Claude (and other coding agents)

## What this is

A total conversion that plays with the feel of the original *Ghost Recon*
(infantry, weapons, animations, squad control, a dynamic campaign) on the engine
Bohemia Interactive released for *Arma: Cold War Assault* (codename *Poseidon*).
Features are written in the C++ engine, not as config or script mods. See
`README.md`.

**This repository is source code only.** It can't be played from a checkout: the
game data comes from the user's own copies of Cold War Assault and Ghost Recon.

## Branches

- `main`: the campaign and weapons build. The default place to start.
- `claude/project-thread-1r68lh`: the graphics build. It merges `main`'s work in
  and adds lighting, rain and wet ground, sea, grass and ragdoll work. Code goes
  one way, from campaign to graphics, so don't merge it back into `main` whole.

Both move on as work goes on. Check which one is checked out before you say what
the code does or doesn't have.

## Layout

- `engine/Poseidon/`: the engine. `World/Entities/Infantry` (soldiers, reload
  hands), `World/Entities/Weapons`, `AI`, `UI`, `Graphics`
- `engine/Poseidon/Game/Campaign/`: the dynamic campaign. `CampaignModel.*` and
  `Position*.*` are the rules, kept apart from the running game so that unit
  tests cover them; `Campaign.cpp` puts them into the game
- `engine/PoseidonGL33`, `engine/PoseidonOpenAL`: graphics and audio backends
- `apps/cwr/`: the game's executables
- `apps/tools/Tools/`: `PoseidonTools`. `commands/GhostReconCommand.cpp` (very
  large: search it, don't read it whole) imports Ghost Recon and writes the mod
- `tests/unit/` (Catch2, same folders as the engine), `tests/integration/`
- `docs/`: `ROADMAP.md` first; then `CAMPAIGN.md`, `POSITIONS-PLAN.md`,
  `GHOST-RECON-IMPORT.md`, `SQUAD-CONTROL.md`, `WEAPON-TUNING.md`. Files named
  `*-PLAN.md` may describe things not built yet: check the code

## Building and testing

Needs CMake, Ninja, Clang (`clang-cl` with the Visual Studio 2022 Build Tools on
Windows), vcpkg with `VCPKG_ROOT` set, and `ccache`, which the presets use.
On Windows, build from an "x64 Native Tools" prompt.

```sh
cmake --preset win-x64-clang-rwdi          # or linux-x64-clang-rwdi
cmake --build build/win-x64-clang-rwdi --target PoseidonGame PoseidonTools PoseidonTests
```

- The game and tools are copied to `dist/` (`dist/x64-win-rwdi` here). Close the game first: a
  running program can't be replaced.
- The unit tests are one program, `PoseidonTests`, in
  `build/<preset>/tests/unit/engine/Poseidon`. Run it there; it takes Catch2 tags,
  such as `PoseidonTests "[campaign]"`.
- About 10 tests already fail in the Windows checkout this was written in
  (localization, asset info, GL state audits). Run the tests before your change
  and compare, instead of expecting all green.
- Engine sources are found by glob (re-run CMake after adding a file); new unit
  test files are listed by hand in the tests' `CMakeLists.txt`.

## Making the mod

The converted mod is made on each user's machine from their own Ghost Recon:

```
PoseidonTools gr mod "<Ghost Recon folder>" packages/CWA packages/GhostRecon
PoseidonGame --mod packages/GhostRecon
```

- `packages/CWA` is the user's own Cold War Assault data. `packages/` is ignored
  by git.
- A full run can take close to an hour. Don't start one just to check a small
  change, and don't run the game or a second `gr mod` meanwhile.
- The edited weapon, vehicle and soldier models (`.blend`) are not in the
  repository, since they contain the games' own meshes. The tool reads them from
  `packages/GhostRecon/models`. Without them some weapons, attachments and
  vehicles will be missing or look different. That is not a bug.
- When you change something, say which it needs: a new game executable, a new
  `gr mod` run, or both.

## Rules

- **Never commit game assets**: nothing from Ghost Recon (Ubisoft) or Cold War
  Assault (Bohemia Interactive), converted or not, and no `.blend`, `.pbo` or
  texture made from them. Nothing from `packages/`. Small made-up test fixtures
  under `tests/` are fine.
- Don't help anyone share a built `packages/GhostRecon`: it contains Ubisoft's
  files.
- Never change files in the user's Steam install folders. Read from them only.
- The code is GPL-3.0-or-later with extra terms in `LICENSE`. Don't name or
  present a build as "Arma" or "Operation Flashpoint", or as an official product.
- `CONTRIBUTING.md` is the original release's text. Its issue tracker and rules
  are about that release, not this project.

## Things that are easy to get wrong

- **Axes.** The engine turns some models and animations half round (180 degrees)
  when it loads them, so a direction seen in a file can be reversed in the game.
  Work out "back", "up" and "left" from the weapon's own muzzle line, never from
  a fixed model axis. `World/Entities/Weapons/MagazineGrip.hpp` and its tests show how.
- **Weapon parts go by name** (upper or lower case doesn't matter). Used by the
  engine or the importer: `magazine…`, `…_doublemag_position1` / `_position2`
  (taped magazines), `emergencymag…`, `bolt`, `bolt_handle`, `bolt_catch`,
  `charginghandleforward` / `charginghandlerear`, `bipod…` (with `open` when
  folded out), `att_…` and `sight_…` (attachments and optics), and the empties
  `gripleft` / `gripright`. Renaming a part can silently stop its animation.
- **A part can be listed but hidden.** Variants of a weapon share one model and
  hide parts through `hiddenSelections`. Check that before using the first part
  that matches.
- **Sight pictures** are drawn by the tool. An edited one goes in
  `packages/GhostRecon/sights/`, not in `sights/default/`, which is overwritten
  on every `gr mod` run.
- **Passing unit tests don't show that something looks right.** Hands, models and
  placement need a look in the game. Say so when nobody has looked yet.
