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
  leader (even if he was not leading before), so the whole squad is under the
  player's command whichever soldier he is in: as in Ghost Recon, nobody else
  leads. The soldier left behind goes back to the AI and waits for orders. A
  hint names the new soldier and his team.
- **When the player's soldier dies** (single player), the mission goes on as
  in Ghost Recon: one of Ghost Recon's six death stings plays (`GR_Death1`..`6`
  in the mod's CfgMusic), the death is seen for 2.5 s, then the player is in
  the next living soldier of his own fire team (by slot, wrapping round), or of
  the squad once the team is gone, and commands the squad from there. The stock death camera (`onPlayerKilled.sqs`) does not run
  while the squad fights on. The mission is lost only when the whole squad is
  down. (`Squad::ContinueAfterDeath`, called from the mission-end check.)
- **Fire teams** use the engine's unit teams: Alpha is red, Bravo green (the
  colours of the slot numbers in the squad bar), Charlie blue. Any squad
  (Ghost Recon's or stock, the campaign's included) with no teams assigned is
  split when the player joins it, in slot order: up to six men into Alpha and
  Bravo (the first half Alpha), more into thirds, Alpha, Bravo and Charlie. The command menu's Team items can reassign
  soldiers.
- **Team orders by key**: `;` or `'` picks the team the order keys command
  (pressing the same key again goes back to the whole squad; the hint says
  which). Then:

  | Key | Order |
  | --- | --- |
  | `J` | Hold position |
  | `K` | Advance to the point you are looking at (up to 300 m) |
  | `U` | Regroup on me (back into formation) |
  | `O` | Next rules of engagement: Recon (sneak, hold fire), Return Fire (hold fire till fired at, then fire only at those who did, and hold again 30 s after they stop), Assault (move with purpose, engage what they see), Aggressive (careful, fire at will, spread out) |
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
  is a normal radio order ("Team red, move to…", "Team green, halt"). When
  two bounds in a row gain less than 5 m (held up by the enemy at the
  objective), both teams halt where they are.
- **Covering fire**: the covering team while bounding, and a team on Suppress
  that is holding, keep firing at enemies for 30 s after losing sight of them,
  at their last known position (up to 15 m off), instead of only at what they
  can see at that moment. Rules of engagement still apply: a team on Recon
  holds fire. Soldiers holding position turn on the spot to engage.

  The squad leader's radio voices them as Cold War Assault orders ("Team
  red, halt"). The command menu still works too: the selected team is also
  selected there. Unit position has a crouched setting (`setUnitPos
  "Middle"`) besides up and down.

## Order menu (Tab)

`Tab` (the next target key) opens a wheel of orders round the middle of the
view for the squad's leader. In a vehicle, or with a weapon that locks on, hold it;
tapped, it is still the next target.

- The marker in the middle, a ring with a bracket on each side, shows where the
  orders go, with the distance. It turns red, with the enemy's name, when a
  known enemy is within 4 degrees of it.
- The mouse picks an order; a left click gives it, as does letting go of the
  key after holding it. Hold the right button to look round meanwhile
  (it raises no sight and does not zoom while the menu is open). A click
  with nothing picked, or `Tab` again, closes it.
- The mouse wheel, or the teams' own keys, change the team it orders.
- Orders: move, assault (at the double, engaging what they see), suppress,
  regroup, hold, fall back, and pages for the rules of engagement and for the
  stance and speed. On an enemy, assault becomes engage, and suppress is on
  him; on a vehicle with room, fall back becomes get in; with the team aboard
  one, get out.

Code: `AI/QuickCommand.*`; the wheel's sums in `QuickCommandWheel.hpp`.

## Squad panel (map)

The map (M) has a squad panel at the bottom right, for the squad leader:

| Row | Buttons |
| --- | --- |
| Team | Alpha, Bravo, Charlie, Squad: the team orders and map clicks go to (as `;`, `'` and the Charlie key do) |
| ROE | Recon, Return Fire, Assault, Aggressive, Suppress |
| Stance | Auto (the soldiers choose), Stand, Crouch, Prone |
| Pace | Walk, Normal, Fast |
| Order | Hold, Regroup, Clear route (the team holds where it is) |

The panel's title says what it edits. With a waypoint selected (a click on
one, any team's, or the one just placed; it gets a white diamond) the ROE,
stance and pace buttons set **that waypoint's** orders: the team takes them
up on the leg to it (at once if it is on that leg now). Otherwise they order
the team now, and its new waypoints are given them. A waypoint's orders show
after its name on the map where they differ from Assault, Auto, Normal
("A2 Recon, Prone, Walk").

**Charlie** is a third fire team (the engine's blue team, "Team Blue" in the
command menu): empty until soldiers are put in it there. Its select key has
no default (Controls screen: "Select Charlie team"); the panel's button
selects it.

## Map orders

With a fire team selected (`;`, `'` or the panel), clicks on the map plan
that team's route instead of a single move order:

| Mouse | Action |
| --- | --- |
| Click | A new route: the team moves to that point |
| Shift+click | Add the next waypoint to the end of the route |
| Drag from a new waypoint | Face the team that way when it gets there |
| Alt+click | Face the team at the end of its route towards the click |

The route is drawn in the team's colour (Alpha red, Bravo green): a line from
the team leader through the waypoints still to go, labelled A1, A2... or B1,
B2..., with an arrow where a facing is set. The team walks the route as one
unit; at a waypoint with a facing it looks that way as it passes, and at the
last one it holds, facing as ordered (hint "Alpha: in position"). Each leg is a
radio move order. The order keys (hold, advance, regroup, bound) replace the
route; with the whole squad selected a click is the usual move order. With
nobody selected a click orders nobody.

## Scripts

Scripts can switch too: `selectPlayer unit` takes over `unit`, a living
soldier of the player's group; `teamOrder [team, order, position]` gives a
team order (team `"Alpha"`, `"Bravo"` or `"Squad"`; order `"hold"`,
`"advance"` with a position, `"bound"` with a position (the team named moves
first), `"waypoint"` with a position and optionally a position to face there
(adds to the team's route), `"regroup"`, `"recon"`, `"return fire"`, `"assault"`, `"suppress"`, stance `"auto"`, `"stand"`, `"crouch"`, `"prone"`, or pace `"walk"`, `"normal"`, `"fast"`), returning true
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
- Assigning soldiers to teams from the map (for now: the command menu's Team items).
