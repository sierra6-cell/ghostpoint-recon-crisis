# Weapon tuning

Every number behind weapon handling (aiming inertia, sway, recoil, spread) can
be changed while a mission runs, from the **Weapons** tab of the dev panel.

## Using it

1. Start the game with `--dev` (the Desktop shortcut does).
2. In a mission, press **Ctrl+`** (the key above Tab) to open the dev panel and
   pick the **Weapons** tab.
3. Drag a slider: the change applies on the next frame. The panel frees the
   mouse, so close it with Ctrl+` again to aim and shoot; your values stay.
4. **Save** writes everything to `Documents\Cold War Assault\weapon_tuning.cfg`,
   which the game loads every time it starts. **Reload file** throws away unsaved
   changes.

The file is plain text and can also be edited in any text editor while the
game runs: the game notices the change within half a second and reloads it.

## What can be tuned

Values are kept per handling class (pistol/SMG, rifle, rifle with GL or scope,
LAW/RPG, machine gun, heavy launcher), so every rifle shares the Rifle row. The
**Own values for … only** checkbox gives the player's current weapon a row of
its own, starting from its class's values.

| Group | Slider | Meaning |
| --- | --- | --- |
| Aiming | Floating zone | Degrees the gun moves either side before the body turns |
| | Gun acceleration | Aiming inertia (rad/s²): lower = heavier. 0 = no inertia |
| | Max turn speed | Aiming speed (rad/s): fastest the gun and body swing |
| Sway | Breathing sway at rest / after sprint | Breathing figure of eight, in units of the global breathing amplitude |
| | Random sway | Multiplier on the random wander |
| | Resting jitter | Random jitter standing still |
| Recoil | Standing / kneeling / prone | Recoil multiplier per stance |
| | On bipod | Extra multiplier with a bipod resting prone or on cover |
| Spread | Spread multiplier | Multiplier on the config's dispersion |
| | Minimum group | The weapon never shoots tighter than this many MOA (machine guns: 5) |

**All weapons** holds the shared values: random sway and breathing per stance,
the breathing amplitude, its side-to-side part, the length of a calm breath,
and how fast being winded wears off after sprinting (lower = out of breath
longer).

## File format

```
# comments start with #
global.windedRecovery = 0.15
rifle.accel = 4
machineGun.recoilProne = 1
weapon.M60.accel = 1.2
```

Groups are `global`, the class names (`light`, `rifle`, `rifleAttached`,
`lightLauncher`, `machineGun`, `launcher`) and `weapon.<CfgWeapons class>`.
Missing keys keep their built-in values; unknown keys are ignored.

Code: `World/Entities/Weapons/WeaponHandling.*` (the table, `SaveTuning`,
`LoadTuning`) and `DrawWeaponsTab` in `Dev/Debug/DebugOverlay.cpp`.
