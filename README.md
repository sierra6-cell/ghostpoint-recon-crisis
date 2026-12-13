# Ghostpoint Recon Crisis

A total conversion that plays the *Cold War Crisis* campaign with the feel of
the original *Ghost Recon*: Ghost Recon infantry, weapons, animations and
voices, Ghost Recon squad control and map-screen commands, and a set of new
infantry systems (suppression and morale, weight-driven aiming, bipods, sight
adjustment), while keeping Cold War Assault's first-person full-body awareness
and ballistics.

It is built on the engine source Bohemia Interactive released for *Arma: Cold
War Assault* ([bohemiainteractive/cwr](https://github.com/bohemiainteractive/cwr),
codename *Poseidon*), so the changes are made in the engine itself rather than
through config and script mods.

- [Roadmap](docs/ROADMAP.md): every requested feature, the engine code it
  touches, and the order we are building in.
- [Later](docs/LATER.md): systems parked for after the first playable version.

## Branches

- [`main`](https://github.com/sierra6-cell/ghostpoint-recon-crisis): the
  campaign and weapons.
- [`claude/project-thread-1r68lh`](https://github.com/sierra6-cell/ghostpoint-recon-crisis/tree/claude/project-thread-1r68lh):
  the graphics build. It includes the campaign and weapons, and adds new
  lighting, rain and wet ground, sea, grass and ragdolls. It can be a little
  behind `main`.

To get the graphics build:

```sh
git clone -b claude/project-thread-1r68lh https://github.com/sierra6-cell/ghostpoint-recon-crisis.git
```

## What you need to play

This is source code, not a finished download. You need to build it, and you need
your own copies of *Arma: Cold War Assault* and *Ghost Recon* (2001, with Desert
Siege and Island Thunder), both on Steam. No game files are in this repository.
Our edited models aren't either, because they contain the games' own meshes, so
some weapons and vehicles will be missing or look different in your build.
[How the mod is made from your Ghost Recon install](docs/GHOST-RECON-IMPORT.md).

Using Claude Code or another coding agent? [`CLAUDE.md`](CLAUDE.md) tells it how
the project is laid out, built and tested, and what not to commit.

## Building

This repository contains the full engine, imported once from upstream commit
`ffc61838b7e756bec56aafafbf390396e639ac8f` (upstream is locked, so there is
nothing to merge later). Build it the upstream way:

```sh
cmake --preset linux-x64-clang-rwdi        # or win-x64-clang-rwdi
cmake --build build/linux-x64-clang-rwdi
ctest --test-dir build/linux-x64-clang-rwdi --output-on-failure
```

The binaries need Cold War Assault game data to run. The original upstream
README, with more detail on layout, tests and game data, is kept at
[`docs/UPSTREAM-README.md`](docs/UPSTREAM-README.md).

## Licensing and assets

- Engine code here, including our changes, is GPL-3.0-or-later with the
  upstream Section 7 terms (see [`LICENSE`](LICENSE)).
- "ARMA" and "Operation Flashpoint" are trademarks of their owners. This
  project must not present itself as Arma or as a Bohemia Interactive product.
- Cold War Assault game data is not in this repository; it comes from your own
  copy of the game (APL-SA).
- *Ghost Recon* assets (models, textures, animations, sounds, voices) belong to
  Ubisoft and are **never committed here**. They are read from your own Steam
  install by the import tooling and written to the ignored `packages/` folder
  on your machine.
