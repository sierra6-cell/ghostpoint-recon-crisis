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
| | Gun acceleration | Aiming inertia (rad/s²): lower = heavier. 0 = no inertia. The gun brakes at three times this and starts braking in time to stop on the cursor: it never swings past it |
| | Max turn speed | Aiming speed (rad/s): fastest the gun and body swing |
| Sway | Breathing sway at rest / after sprint | Breathing figure of eight, in units of the global breathing amplitude |
| | Random sway | Multiplier on the random wander |
| | Resting jitter | Random jitter standing still |
| Recoil | Standing / kneeling / prone | Recoil multiplier per stance (rifles and machine guns 1 / 0.8 / 0.6, pistols and launchers 1 / 0.9 / 0.8) |
| | On bipod | Recoil with a bipod resting prone or on cover, in place of the stance's |
| Spread | Spread multiplier | Multiplier on the config's dispersion |
| | Minimum group | The weapon never shoots tighter than this many MOA (machine guns: 5) |

**All weapons** holds the shared values: random sway and breathing per stance,
the breathing amplitude, its side-to-side part, the length of a calm breath,
how fast being winded wears off after sprinting (lower = out of breath
longer), and recoil:

- **Recoil when running**: recoil at a run relative to standing still (1.5);
  walking is in between.
- **Recoil shift up / sideways**: each shot leaves the aim a little off once the
  kick has worn off: 0.25° higher per unit of recoil (scaled by stance, bipod
  and movement) and up to 0.12° to the left or right. Firing a burst walks the
  aim up and to the side, to be pulled back down by hand.

The cone of fire is fixed per weapon (see the Ghost Recon import notes);
**Spread** and **Minimum group** above adjust it.

**First-person camera** moves the camera from where the soldier model puts it
(right, up, forward, in cm), on top of the soldier class's `cameraOffset[]`.
Ghost Recon soldiers hold the rifle shouldered right under the eye, so their
classes carry `cameraOffset[]={-0.06,0.05,-0.05}`: 6 cm left, 5 cm up, 5 cm
back, with the rifle low on the right.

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

## Sprint, wind and the weapon on the move

- **Sprint meter** (`Man::_sprintWinded`, `SoldierOldSim.cpp`): moving faster than 4.5 m/s fills it in 30 s, anything else empties it in 90 s. Full, the soldier cannot sprint (`_canMoveFast`) until it is down to 90%; he can sprint again before it is empty. It also winds him: `_winded` is at least the meter, so breathing sway grows with it.
- **Stride bob**: on the move the aim bobs with the gait (`_stridePhase`): up and down with each step, side to side each cycle, from nothing at a standstill to 0.012 rad at a jog (2.5 m/s) and 0.045 rad at a sprint (5.8 m/s).
- **Tactical pace**: aiming down the sights the player walks, weapon up (no run or sprint).

## Torso twist (standing still)

A soldier standing still (under 0.3 m/s) can twist the torso with the aim up
to `Man::TorsoTwistLimit` (50°, 20° lying down) instead of the weapon's
floating zone; the torso follows the gun through the moves' aiming blend.
Past the limit (or near the cursor's own cap of 1.5 times the AI's 30°) the
legs step round: the body turns to face the aim and the twist comes off
(`_torsoRealign`, `KeyboardPilot` / `SimulateAnimations`). The aim, a world
direction, stays where it was. On the move the floating zone applies, so
torso and legs keep together.

The first-person camera follows the aim through the twist (`_camTwist`): it
turns just enough to keep the aim within the weapon's floating zone of the
screen's middle, held still in the world while the legs step round under it,
and stays there when the soldier moves off: the body turns to face it, so he
walks where he is looking (the legs come round to the view, not the view to
the legs).

## Battle zero

When the player aims a hand-held weapon down its sights, the round goes where
the sights point: the front post's tip is the centre of the view, and each
round is fired from the muzzle, under the sights, a little up so that it meets
the line of sight again at the weapon's battle zero, under the engine's own
bullet gravity and drag (`WeaponHandling::ZeroRange`, `ZeroedDirection`,
applied in `EntityAI::FireMGun`; dispersion is added on top). Zero by muzzle
velocity: 600 m/s and over (rifles, machine guns) 300 m, 330 m/s and over
(submachine guns) 100 m, pistols 25 m. So, like a real rifle, the round is
a few centimetres low up close, a few centimetres high between, on at the
zero and dropping beyond: AK-74 about +4 cm at 100-200 m, -40 cm at 400 m.
Measured in game (shots flown, dispersion taken out): on the line within 3 cm
at the zero. Before, rounds followed the weapon model's own axis, 2-4 mrad
off the sights differently on every weapon. AI and the hip view are unchanged.

## Fouling, heat and cook-off

Each weapon keeps its own wear for the mission. The rules are in
`engine/Poseidon/AI/StoppageChance.hpp` and
`engine/Poseidon/World/Entities/Weapons/CookOff.hpp`, both unit-tested; the
figures per weapon are written into the config by `gr mod` (`StoppageRounds`,
`HeatRates`, `ClosedBolts` and `OpenBolts` in `GhostReconCommand.cpp`).

- **Fouling** (`foulRate`): every round leaves some, up to half as much again in
  a hot gun, so sustained fire fouls it sooner than bursts. More stoppages.
- **M249 and Minimi** (`gasEnergy`): heat slows them, to about half their rate,
  and fouling a little more from the second box. The adverse gas setting carries a fouled gun nearly twice as far;
  on a clean one it causes more stoppages and heats it faster.
- **Heat** (`heatRate`): up to four times the stoppages. Half of it is gone in
  about 40 seconds.
- **Suppressors** (`suppressed`): on full-power rounds, 2.5 times the fouling and
  1.75 times the heat. On subsonic rounds, no more fouling and 1.2 times the heat.
- **Cook-off** (`cookOffHeat`, `openBolt`): past its threshold a closed-bolt gun
  fires by itself, a round every 1 to 4 seconds (each has to heat through in the
  chamber), slower as it cools, until it is safe, empty, reloaded, or its handle held back
  (hold R) a few seconds. An open-bolt gun only fails to stop firing, at its
  full rate, and far hotter.
  The player's weapon only. The barrel smokes and the ammunition count turns
  amber before it happens.

## Recoil by calibre and weight

Each shot's kick comes from its round's recoil impulse `I` (N·s, the bullet's
and powder gases' momentum) and the gun's loaded weight `kg`. `gr mod` writes
`recoilImpulse`, `recoilDesignUp` and `recoilDesignSide` into each weapon
(`RoundImpulses`, `RecoilDesigns` and `RecoilLines` in `GhostReconCommand.cpp`);
the engine's `WeaponType::RecoilUp` and `RecoilSide` and
`WeaponHandling::KickOf` turn them into the kick.

- **Up**: `clamp((I / 5)^0.6, 0.55, 2.5) × designUp`, times the weight's share
  `clamp(4 / kg, 0.4, 1.5)` (a 4 kg rifle of 5.56 mm is 1). It multiplies the
  weapon's own `handheldRecoilCoef` and `recoilAutoCoef`, which stay as they
  were tuned, so a gun's own feel is kept and scaled by the rule.
- **Side**: a random throw to one side each shot, at most
  `0.0765 × I^0.6 × designSide` degrees (the Barrett's 0.8), or the weapon's own
  `recoilShiftSide` where that is more. Half on an open bipod, or the
  bipod's own `recoilShiftSideBipod`.

| Calibre | I (N·s) | Up factor | Side (degrees) |
|---|---|---|---|
| 9×18 mm | 2.6 | 0.68 | 0.135 |
| 9 mm | 3.3 | 0.78 | 0.157 |
| 7.62×25 mm | 3.4 | 0.79 | 0.160 |
| 5.45×39 mm | 4.4 | 0.93 | 0.186 |
| .45 ACP | 4.5 | 0.94 | 0.188 |
| 5.56×45 mm | 5.0 | 1.00 | 0.201 |
| 9×39 mm | 5.5 | 1.06 | 0.212 |
| 7.62×39 mm | 7.0 | 1.22 | 0.246 |
| 7.62×51 mm | 11 | 1.60 | 0.322 |
| 7.62×54 mmR | 12 | 1.69 | 0.340 |
| 12 gauge | 14 | 1.85 | 0.372 |
| .50 BMG | 50 | 2.50 | 0.800 |

Design factors (up, side), for what the gun's build does to the kick:

| Weapons | Up | Side | Why |
|---|---|---|---|
| AKM, AK-74, AKS-74U, RPK-74 | 1 | 1.5 | the high gas block throws them aside |
| vz. 58 | 1 | 1.2 | its short-stroke piston |
| AEK-971 | 0.5 | 0.4 | its balanced action cancels both |
| M16, M4, C7, C8 (all) | 0.85 | 1 | the buffer in line with the shoulder |

With the weight's share, the light guns of big rounds kick up hardest: the
HK51 (7.62 mm, about 4.4 kg loaded) and HK53 keep their own high coefficients on
top of it.
