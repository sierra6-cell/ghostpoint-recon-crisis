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
- **Team orders by key**: `;` or `'` picks the team the order keys command
  (pressing the same key again goes back to the whole squad; the hint says
  which). Then:

  | Key | Order |
  | --- | --- |
  | `J` | Hold position |
  | `K` | Advance to the point you are looking at (up to 300 m) |
  | `U` | Regroup on me (back into formation) |
  | `O` | Next rules of engagement: Recon (sneak, fire only when fired upon), Assault (move with purpose, engage what they see), Suppress (careful, fire at will, spread out) |
  | `\` | Bound to the point you are looking at (see below) |

- **Teams are units**: a team ordered on its own moves and holds as one
  unit (an engine subgroup) led by its team leader, the team's soldier in the
  lowest slot other than the player; the others keep formation on him. A
  team on hold stays together round its leader instead of each soldier
  stopping on his own. While the player is with his own team's soldiers
  (regroup), they follow him.
- **Bounding overwatch** (`\`): the teams leapfrog to the point you look at.
  One team moves a bound (40 m, or to the point when that is closer) while
  the other kneels in a line facing the point; the moving team goes in a
  wedge. When the moving team's leader is there and the team has settled (or
  the team has stopped), it kneels and covers and the other team bounds
  40 m past it. Alpha keeps 8 m to the left of the line, Bravo 8 m to the
  right. When both teams are within 20 m of the point they stand and hold.
  The selected team moves first (Alpha when the whole squad is selected).
  Hold, advance or regroup ends the bounding where the teams are. Each bound
  is a normal radio order ("Team red, move to…", "Team green, halt").

  The squad leader's radio voices them as Cold War Assault orders ("Team
  red, halt"). The command menu still works too: the selected team is also
  selected there. Unit position has a crouched setting (`setUnitPos
  "Middle"`) besides up and down.

Scripts can switch too: `selectPlayer unit` takes over `unit`, a living
soldier of the player's group; `teamOrder [team, order, position]` gives a
team order (team `"Alpha"`, `"Bravo"` or `"Squad"`; order `"hold"`,
`"advance"` with a position, `"bound"` with a position (the team named moves
first), `"regroup"`, `"recon"`, `"assault"` or `"suppress"`), returning true
when someone was ordered.

## Code

- `AI/SquadControl.*`: `Squad::SwitchPlayerTo`, `SwitchToNext`,
  `AssignFireTeams`, `SelectTeam`, the team orders (`OrderHold`,
  `OrderAdvance`, `OrderRegroup`, `OrderRules`), bounding (`OrderBound`,
  stepped by `Update`), and `Update` (called every frame from
  `World::Simulate`, before the camera keys).
- Key actions `UASquadNext`, `UASquadPrev`, `UATeamAlpha`, `UATeamBravo`,
  `UATeamHold`, `UATeamAdvance`, `UATeamRegroup`, `UATeamRules`, `UATeamBound`
  (`Input/UserAction.hpp`, defaults in `InputSubsystem::GetUserActionDesc`).
- `selectPlayer` and `teamOrder` script commands
  (`Game/Commands/GameStateExtUi.cpp`).

## Next

- Ghost Recon's radio voices for the orders.
- Map-screen commands: waypoints per team, facing, speed, stance and ROE (see
  the roadmap, Phase 2).
