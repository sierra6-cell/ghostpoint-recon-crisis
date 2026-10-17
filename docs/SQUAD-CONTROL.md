# Squad control

Ghost Recon style squad play, first steps: the player can take over any
soldier of his squad, and the squad is split into two fire teams, Alpha and
Bravo, that can be ordered separately.

## Playing

`gr mod` writes a squad mission, `gr_squad.Eden`: the player leads six Ghost
Recon soldiers (three riflemen, a gunner, a sniper and a demolitions man) in
one group.

| Key | Action |
| --- | --- |
| `]` / `[` | Take over the next / previous soldier of the squad |
| `;` | Select Alpha team for the command menu |
| `'` | Select Bravo team for the command menu |

Keys can be changed on the Controls screen (Common: "Next squad member",
"Previous squad member", "Select Alpha team", "Select Bravo team"; the names
come from the Ghost Recon mod's string table).

- **Switching** puts the player in the other soldier and makes him the group
  leader, so the squad stays under the player's command whichever soldier he
  is in. The soldier left behind goes back to the AI and waits for orders. A
  hint names the new soldier and his team.
- **Fire teams** use the engine's unit teams: Alpha is red, Bravo green (the
  colours of the slot numbers in the squad bar). A Ghost Recon squad with no
  teams assigned is split when the mission starts: the first half of the
  slots is Alpha, the rest Bravo. The command menu's Team items can reassign
  soldiers.
- **Team orders**: select a team with `;` or `'`, then give any command-menu
  order (move, stop, formation, combat mode, stance...); it goes to that team.
  Unit position now has a crouched setting (`setUnitPos "Middle"`) besides up
  and down.

Scripts can switch too: `selectPlayer unit` takes over `unit`, a living
soldier of the player's group.

## Code

- `AI/SquadControl.*`: `Squad::SwitchPlayerTo`, `SwitchToNext`,
  `AssignFireTeams`, `SelectTeam`, and `Update` (called every frame from
  `World::Simulate`, before the camera keys).
- Key actions `UASquadNext`, `UASquadPrev`, `UATeamAlpha`, `UATeamBravo`
  (`Input/UserAction.hpp`, defaults in `InputSubsystem::GetUserActionDesc`).
- `selectPlayer` script command (`Game/Commands/GameStateExtUi.cpp`).
- First-person view of the Ghost Recon soldier: like Ghost Recon, no weapon
  or arms (its weapon-ready poses hold the rifle shouldered under the eye);
  aiming down sights shows the sight picture.

## Next

- A Ghost Recon style command interface: team orders by key (hold, advance,
  regroup, rules of engagement) instead of the command menu.
- Map-screen commands: waypoints per team, facing, speed, stance and ROE (see
  the roadmap, Phase 2).
- Teams that move as their own units (one subgroup per fire team), so a team
  holds position while the other advances.
