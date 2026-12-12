# The magazine in the left hand during a reload: plan (12 Dec 2026)

Yev's idea: the magazine stays on the gun until the left hand reaches it, then
it moves with the hand; a new one comes back in the hand, and goes onto the gun.

## What there is to build on

Batch A's double-magazine flip already does the hard part: the weapon's magazine
part is moved on its own (`WeaponType::ShiftMagazine`), and the left hand is
placed on it from the magazine's real position in each weapon's model
(`MagazineFoot`). No model work is needed for weapons whose magazine is already
a part of its own.

There are only three rifle reload animations in use, one each for standing,
kneeling and prone, whatever the weapon. So the timings are set per stance, not
per weapon. Read off the animation files (the left hand's place relative to the
gun, share of the animation):

| | Hand on the old magazine | At the pouch | New one in the well |
| --- | --- | --- | --- |
| Standing (5 s) | 0.25 | 0.35 to 0.50 | 0.61 |
| Kneeling | about 0.25 | 0.36 to 0.47 | about 0.60 |
| Prone | about 0.11 | 0.25 to 0.30 | about 0.46 |

The standing row is close; kneeling and prone want a look at the pictures.
The pistol's three reloads need the same reading, in the same way.

## How it would work

1. Until the hand is on the old magazine: it stays on the gun.
2. From there to the pouch: the gun's magazine is off, and the same part is drawn
   in the left hand, fixed to the hand as it was when the hand took it.
3. At the pouch: nothing in the hand.
4. From the pouch to the well: the new magazine is drawn in the hand, placed so
   that it arrives exactly in the well.
5. From then on: on the gun again.

Because the magazine's place in the hand is taken from the animation at the
moment of contact, it cannot jump when it leaves the gun or goes in.

## Work

- Engine: draw the magazine part alone at the hand, the five stages, the timings
  in the config: about a day.
- Timings for six animations, checked in rendered pictures: half a day.
- Hand-tuning per weapon: a small offset for those whose magazine is far from the
  M4's place (9A-91, Uzi, AS Val / VSS, M14): a couple of hours.
- Left as they are: belts (M249, M240, M60, PKM), the M24, shotgun and grenade
  launchers. Each needs its own idea.
- It needs the exe, and one gr mod rebuild for the timings.
