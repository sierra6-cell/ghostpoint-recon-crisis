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
