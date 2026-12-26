# The magazine in the left hand during a reload (12 Dec 2026)

the owner's idea: the magazine stays on the gun until the left hand reaches it, then
it moves with the hand; a new one comes back in the hand, and goes onto the gun.
Built 12 Dec 2026, checked in rendered pictures, not yet seen in the game. It
needs the exe only.

## How it works

Three reload animations serve every rifle: standing, kneeling, prone. Their times
(`MagReload::Of` in `SoldierOld.hpp`, share of the animation):

| | Has hold of the old one | Old one away | New one out | In the well |
| --- | --- | --- | --- | --- |
| Standing | 0.24 | 0.40 | 0.45 | 0.61 |
| Kneeling | 0.24 | 0.37 | 0.42 | 0.60 |
| Prone | 0.105 | 0.25 | 0.29 | 0.485 |

In the animations the hand only comes near the magazine. So
(`Man::LeftArmReload`, `SoldierOldGesture.cpp`) the left arm is bent to bring the
hand onto the magazine where this weapon has it, taking it straight down out of
the well, and again putting the new one in. In between, the hand goes as animated
and the magazine goes with it, fixed to the hand. No weapon has numbers of its own.

Every weapon whose model has its own magazine part does this, for the player and
the AI. A double magazine does it on the reload that changes the pair: the old
pair comes out the way it was, the new one goes in the first way round.

## Not covered

- The pistols and the Uzi: their models have no separate magazine. With a part
  named `magazine` in the .blend, the Uzi works as the rifles do; the pistols
  then need their own three animations timed the same way.
- Belts, the M24, the shotgun, the launchers: as before.
