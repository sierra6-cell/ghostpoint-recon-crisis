# Dynamic campaign

A campaign that keeps track of both sides on the island and builds each
mission from that state. Design and phases: the "Dynamic campaign design"
doc in the project. This is the first milestone: the campaign loop on Everon.

## Playing

`gr mod` writes the template mission `gp_campaign.Eden` beside
`gr_squad.Eden`: the player's 4-man team (two riflemen, a gunner,
demolitions) and an `init.sqs` that runs `gpCampaign`. Start it from Single
Missions.

1. **The campaign screen** opens (the mission waits): the map of the island
   (drawn from the landscape when the screen first opens: sea, land shaded
   by height with 20 m contours, forests, roads, buildings), its towns and
   hilltops, NATO symbols (APP-6, as printed: colour-filled frame, black
   frame and icon) for our team and for what intel says about the enemy
   (red diamonds; dashed frame when the report is vague; the number is the
   estimated strength), and the missions on offer. Pick one to see its
   insertion point, objective and mission area, then **Plan mission** (or
   double-click it): the mission's area up close, with the plan drawn on it (our
   teams, the way in, the enemy and what he may do, in NATO symbols), its
   options, **Squad and gear**, and **Back to the island map**. From the gear
   screen he comes back to the plan, and starts the mission there: **Start
   mission**.
   Beside the plan's map are its tabs. **Plan** has the brief, the numbered
   objectives and the **insertion**: as suggested, on foot, by vehicle, by
   helicopter, or by parachute from a helicopter or a plane, with what speaks for and against each, and greyed out with the
   reason when it can't be had (air defences near, reconned or not, no helicopters, no
   road in). A click on the map moves the insertion point: on foot within 60
   degrees of our side and at least 300 m out (400 m on a recon), vehicles at
   least 500 m from any side, a jump at least 300 m, none more than 2.5 km, nor
   within 250 m of an enemy position we know of. A helicopter lands anywhere with
   room for it, on the objective too (a recon keeps 600 m off). Vehicles sent
   round his flank drive without lights. **Roster** and **Armory** are the
   island screen's own, **Teams** is which fire teams go, their kit, Delta and
   the squad's vehicle (and each team's own plan, below), **Support** the artillery and aircraft. The plan is
   saved with the campaign, so a mission started again has it still. The
   landing, a defence and a mission by boat keep the insertion they come with.
   **Each team's plan** (any rank; Teams tab): pick Bravo, Charlie or Delta, and
   a click on the map sets its position, its next waypoint or (Delta) its start;
   a drag from Bravo's or Charlie's position sets the way it watches, a right
   click takes a waypoint away. Each waypoint has its pace, stance and rules
   (Recon, Assault, Aggressive, Return Fire) for the way to it. The panel says how
   much of the objective is seen from there. A fire team has a task (Attack,
   Suppress from its position, or Cut off: hold and stop whoever leaves the
   objective or comes to it), for an attack a role (Assault; Support by fire:
   closes up to 150 to 300 m and fires on the objective till ours are there;
   Anti-tank: his vehicles first), and what sends it in: the assault opening (your
   fire, a defender down), at once when in position, on contact (also once it is
   fired at), or the radio call only. The radio call always sends them all.
   Delta's M2 fires aimed, at the area, or both; the M2 and the TOW may be let
   move when they see neither the objective nor an enemy for 45 s (packed up and
   set up again within 250 m, three times at most). On an offensive the places are
   for its first objective, the tasks for all.
   **By helicopter**: down within 300 m of the objective, the defenders within 300 m
   are shaken for 30 s (they aim as badly as under heavy fire) and the fire teams
   without a place of their own go straight in. A Cobra bought on the Support tab
   then goes in with the helicopter: first the guns, AA and armour the team or intel
   knows of, then 5 minutes of fire support. Red smoke or an IR strobe of ours
   brings it onto whatever of his is within 80 m. Where people live (the capital,
   cities, villages) our Cobras carry their gun only, no rockets or missiles, until the
   campaign has civilians; CAS called by radio is as it was.
   **By parachute**: from a helicopter at 180 m, one man every 0.6 s, or from a plane
   at about 320 m, scattered wider, only with an airfield held but over any air
   defences. The wind carries them. The men make for you once down; Bravo and Charlie gather on
   their leader first (75 s at most). Vehicles and Delta still come in from our side.
   **A team can be a vehicle** instead of men (Teams tab, "Goes"): an armed jeep,
   M113, M60A3, M2A2, M6 Linebacker, M1A1 or M1A2, for its requisition. What is
   to be had comes with the campaign, not with rank: a jeep with the first site
   held, an M113 with 2, an M60A3 with 3, an M2A2 or a Linebacker with 4, an M1A1
   with 5, an M1A2 with 7; all but the first two also need a fuel station, the M1s
   a port (where the island has one). It needs a road in or 4 sites held, drives
   up from behind the insertion point, keeps out of the woods, and sent in stops
   about 130 m short of the objective. Destroyed or immobilised it costs
   twice as much again, and manpower.
   **The enemy's reinforcements** on an attack: a thick red arrow for each patrol we
   know of that will come, with its size and the minutes from the first shots, a thin
   dashed one ("possible, strength unknown") for a road from one of his sites nobody
   has looked at. The two nearest patrols within 3 km come, as the mission does it.
   **His escape route**: orange chevrons to his nearest other garrison. With a quarter
   or less of a garrison of 6 or more left, the rest run that way (not from the
   capital, nor on an offensive); those who get away are among its survivors.
   **New campaign** starts over (asks first).
2. **The first mission is the landing**, and where it goes in is the
   player's choice: up to five landing zones round the main island's coast
   (within 2 km of the sea, at least 2.5 km from the capital and 2 km from
   each other; never on an islet). Each says what speaks for and against
   it, from what intel knows: the way to the capital (shortest, farthest),
   the enemy within 3 km (a hard fight to hold the base and a counterattack
   when it is strong; counterattacks themselves come with the enemy's
   moves), and the small objectives within 3 km to build up requisition
   on. Each has an outpost of 5 to 8 (tents, sandbagged
   positions, an ammo crate and a car; two sentries walk round it). Two
   Black Hawks fly in from 2.5 km out, one with your team and one with a
   rifle squad, land at their LZs and put you out, then leave; the mission
   area counts once you are on the ground. Clear the outpost and it becomes
   the task force's base. Before the landing the West knows the landing
   zones (overflights), the capital and towns fairly well, and the village
   garrisons of a squad or more roughly.
3. **Later turns** offer assaults on known garrisons small enough for the
   team and one AI rifle squad (which attacks with you when intel says more
   than 5), and recons of sites within 3 km of a base we know little about.
   There is a front: every mission goes out from the nearest base, and a
   site past another enemy-held site intel knows of (within 700 m of the
   way) is not offered until that one is taken, so the team never leaves
   the enemy at its back. Only when that leaves nothing to do are the two
   nearest recons offered, wherever they are.
4. **In the mission** the team starts at the insertion point (later
   missions) or is flown there (the landing). Insertion points are always
   on open, dry, gently sloped ground: one in the sea, a forest or among
   buildings is moved round the objective to the nearest that is. Only the
   enemy at the objective and inside the mission area is on the map (at
   most 48); everything else stays numbers in the save. Garrisons on open
   ground (hills, villages, localities) hold an outpost like the landing's:
   three sandbagged positions in an arc facing the way the team comes from
   (manned), two tents behind them, the command tent, ammo and barrels at
   the back, a car parked behind; a piece whose spot is not clear is left
   out rather than moved.
   The briefing (map: notes and plan) is written for each mission as a
   five-paragraph order: situation (enemy from intel, friendly), mission,
   commander's intent, concept of operations, service support, command and
   signal; the plan lists the objectives, ticked off as they are done. Each
   leader carries binoculars; on night missions (20:00 to 06:00) every
   friendly soldier has NVGs. The map opens on the mission area.
   The in-game map shows the insertion point (or LZ), the objective, the
   mission area's edge (yellow dots), our nearest base, the rifle squad, the
   intel reports round the mission, and every enemy group the team has seen
   (moved to where it was last seen).
   - Assault: done when no defender is left within 250 m of the objective and
     you are within 200 m of it.
   - Recon: see the garrison (or find the site empty), then get back to the
     insertion point. A man counts as seen once the team (or the rifle
     squad) has had him in sight, identified or not (at a distance he shows
     as "unknown").
   - The recon report: radio Bravo (on the map's radio, or "Recon report"
     in the action menu) opens a form over the game, which waits while it
     is open. One line per thing seen: what (infantry, armour, trucks and
     cars, supply trucks and ammo, aircraft), how many, and the 6-figure
     grid of its square ("here" fills in your own). Sending it again
     replaces it. Each line is checked against where everything was at any
     moment of the last 20 minutes (noted every 15 s), so a patrol counts in
     the square it was in when you saw it, not only where it has walked on
     to. Roughly right: within a square of it, the count within about a
     third (at least one either way); +15 requisition for each such line,
     for up to 6. The infantry lines set the intel on the enemy unit nearest
     each (within 300 m; a road patrol from anywhere along its road),
     whatever the team's eyes made of it, so a wrong count gives the wrong
     support for the assault. The garrison's men, the roving patrols and
     their camps have lines of their own ("Infantry Garrison", "Infantry
     Roving Patrol", "Patrol camp"), checked against the groups themselves.
     With no report
     sent, intel goes on what the team saw, as before.
   - Friendly support comes in fire teams of 4 (leader, gunner, grenadier,
     and AT or a rifleman), sized by what intel expects: none against 5 or
     fewer, one up to 9, two above that. Once out of its helicopter each
     team moves on foot (in legs under 150 m, every man ordered), holding its
     fire, to its own position: 300 to 700 m from the objective, 250 m or more
     from every one of his men and out of their sight where the ground
     allows it, in woods rather than in the open, round on the flank (45 to
     160 degrees off your line of approach; the second team on the other
     flank), goes prone there and reports in. Radio Alpha (on the
     map's radio too, and in the action menu) sends them in. They go in by
     themselves when you open fire or a defender goes down. Seen, or fired
     at, they do not: they return fire, only at those firing at them (and the
     men with them), and hold again 30 s after the last round. So do Delta,
     the vehicles going with a team, our sniper pair and our town patrols.
   - An outpost's command post (a map table and radio by the tents): walk
     up to it to take its documents, which pin down every garrison within
     3 km (and pay 25 requisition).
   - After two minutes round the objective with only one or two defenders
     left that the team has not found, they are marked on the map.
   - Only the main island is in the war: the islets' sites are left out.
   - Between the towns: a patrol of 3 to 5 on the road from each town to its
     two nearest neighbours within 3.5 km (at most 10), and checkpoints of 3
     or 4 behind sandbags at crossroads out of town (read from the road net,
     at most 10); none known to intel at the start. The garrison itself
     (`PatrolPlan.*`) puts out patrols of 2 or 3, each slowly round its own
     100 m square, which may be well away from the objective, stopping now
     and then; men lying up at a makeshift observation post over a way in;
     with men enough (14), one or two roving patrols within 500 m of the
     objective, or of a patrol camp that keeps a guard (its tent may hold
     papers); and men off duty 100 to 200 m off. Alerted, patrols go prone
     where they are and watch their arcs; the team made out, the nearest go
     to where it was last seen and the men off duty fall back on the
     objective. Two men sit on the ground watching an outpost's TV
     (its chairs by the command tent). A town garrison of 6 or more has, half
     the time, an observation post of 3 on the nearest hill 300 m to 1.5 km
     from it and 25 m or more above it, prone behind sandbags with
     binoculars, watching the way in. If a patrol, checkpoint or observation
     post makes the team out before the assault, the garrison goes on
     alert, the nearest other group within 1.2 km comes to reinforce it, and
     the mission pays 25 less requisition. On a recon the garrison making
     the team out counts the same. On the landing there is no observation
     post or treeline line, and one other post of his near by at most, of 4
     men, in the open.
   - Commotion: after an assault (won or lost) the patrols whose road comes
     within 3 km of the objective are 2 stronger, after a mission where the
     team was seen 1 stronger, up to 8; with fewer than 2 there, a new one
     comes out on the road between the two enemy-held towns nearest it.
     On an assault the (at most two) patrols whose road comes within 1.5 km
     of the objective are with its garrison from the start; the rest are on
     their roads out to 2 km past the mission area, and once the assault
     begins (a defender down) up to two within 3 km come in to reinforce
     it, counting as defenders.
   - Insertion points stay on the base's side of the objective (at most 60
     degrees off the way in); a recon's is 100 m or more from roads and
     tracks, as near woods as can be.
   - Leaving the mission area gives a warning; 200 m further fails the
     mission. Losing the whole team fails it too.
   - Secondary objective: a checkpoint intel knows of (seen on a recon,
     say) within 500 m of an assault's way in, and 250 m or more short of
     the objective, is the assault's secondary objective: on the map and in
     the plan, the mission area taken out to it, +40 requisition when no one
     of it is left within 150 m.
5. **Debriefing**: once the objective is done, 7 seconds of the camera
   circling it first. Then what happened; the campaign is saved at once. **Next
   mission** starts the campaign mission again (as the pause menu's Retry)
   and opens on planning the next one; **Exit campaign** goes to the main
   menu. The campaign screen has an **Exit** button too (it asks first:
   progress is saved); starting `gp_campaign.Eden` again picks the
   campaign up where it was.

## The sample mission

`gp_sample_assault.Eden` (and `.EdenXL` where the mod has Everon XL): one
assault on a town to try features in, without playing a campaign up to them.
Its `init.sqs` runs `gpCampaignSample`, and everything after that is the
campaign's own: the plan, the roster, the armory, squad and gear, the mission,
the debriefing. The rules are in `Sample.*`.

- A campaign of its own in `<world>_sample.gpc`, made afresh at each start from
  the same seed; the player's campaign (`<world>.gpc`) is not read or written.
- Our base 0.9 to 2.8 km from the town, the places round the base ours, the
  highest rank, the whole armory, eight men out and two back, 5,000
  requisition and 300 manpower. Only the assault on the town is on offer.
  **Another town** on the island screen moves it.
- The plan's **Test** tab: the garrison (6, 12 or 24 men); how many of the squad
  are wounded 20 s after it is on the ground (up to three); who has the medic's
  bag besides the roster's medics; no hit killing our men at once; and a damaged M113 near
  the squad, with a repair truck or without. Options for new features go there.
- **Play it again** on the debriefing goes back to the plan as it was.

## Strategic points

Key terrain, found on the island by its buildings when a campaign starts (or
added to one begun before): the airfield (its paired watchtowers, north of
the island), the military base (its repair shop, south of Levie), the port
(its concrete pier, on the east coast), the castle by Saint Pierre, the two
hospitals and the fuel stations. Each goes to the town within 300 m of it,
or is a site of its own; and a town 35 m or more above the land 1.2 km
round it (Montignac) is high ground. A gold ring marks them on the campaign
map; the STRATEGIC POINTS section lists who holds each and what it gives.

- Always held, and more strongly: the airfield +20, the base +18, the port
  +12, high ground +8, a hospital +6, a fuel station +4 on its garrison.
- Worth more when taken: 100 requisition, +150 the airfield, +100 the base,
  +75 the port, +50 high ground, +25 a hospital or fuel station; 60 manpower
  instead of 30 for the airfield, base or port.
- Held, every turn: the port +15 requisition and +5 manpower; the base +10
  manpower; from high ground every enemy unit within 3 km observed (its
  strength to a man or two). A hospital held makes every man lost cost 3
  manpower, not 5.
- To come: the airfield's precision strikes and parachute insertions, fuel
  and the base's heavier armour, artillery's range from high ground.

## His missile ship and submarine

Needs a mod made with them (`GR_MissileShip`, `GR_Jetty`, `GR_Submarine`); a
campaign begun before gets them when it is next opened. Neither sails.

- Where: `FindShipBerth` and `FindSubBerth` look along the shore within 900 m
  of each of his sites for water deep enough under the whole hull, the port
  first, and not both by one site if another will do. No such water: none.
- **The missile ship** ties up from turn 4 and is reported at once. While it is
  in, no helicopter of ours comes within 4 km of it: no Black Hawk insertion, no
  Cobra, no UH-60, AH-1 or AH-64 close air support. The A-10 still comes.
  The special forces' raid goes aboard by its jetty and gangway: one satchel charge aboard
  cripples it (its missiles out for 8 turns), a second sinks it, or its papers
  are taken (they pin down his garrisons near by, and leave it afloat). Two of
  the battery's shells on it sink it as well.
- Its two missile launchers, one along each side, have hit boxes of their own
  (`NoteBurst`): an anti-tank round on one, or a satchel charge by it, knocks it
  out for 5 turns. One out, its reach is 2 km; both, our helicopters go where
  they like. What was knocked out in any mission counts, not only in the raid.
- **The submarine** is in from turn 7 and has to be found by a recon of its
  site. The team then calls the battery's fire on it (three fire missions,
  given, not bought), or an A-10 bought for the mission. Three heavy rounds on
  or by the hull sink it: a precision grid (8 figures) puts all four of its
  rounds there, area fire about a third of its eight.
- If we take the site, both put to sea; if he takes it back, they return.
- Raids on either come in by rubber boat when there is a beach 0.7 to 2.1 km off.

The ship and the jetty are placed at the sea's height as the mission starts;
they do not follow the tide during it.

## The battery's shells

The M198's 155 mm high explosive (`GR_M795HE`, and the enemy D-30's shell) is a
"heavy shell" (`IsHeavyShell`, `EffectTuning::HeavyShell...`). On a tank or
against its hull it goes through the roof and wrecks it; within about 12 m its
fragments go through light armour, and take a tank's tracks and what is outside.

## The enemy digs in

At first the East's garrisons sit in the town squares, not expecting attack.
As the war goes against it, it digs in (counting the most sites taken since the
landing that we have held at once: a site won back does not make it relax):

- 2 or more: its towns are on guard: sandbagged strongpoints at a town's
  edge facing the way in, 100 m out (2, or 3 for a city, the capital or a
  strategic point), two of the garrison in each, the first with an emplaced
  machine gun.
- 4 or more: also defence lines in the treelines round every town held by 8
  or more (two round a city, the capital or a strategic point), 320 m out
  towards our nearest site, each 3 or 4 of the garrison: sandbags just
  inside the edge of the woods, the men prone behind them (the leader with
  binoculars), an A-tent and a fire 25 to 30 m deeper in, and a pair
  walking the edge. The fire is lit unless the line is on alert (a fight
  within 3 km in the last day: then out, and the men awake). Commotion
  makes the lines near the fight stronger (up to 6); a town taken, its
  lines fall back to the nearest garrison.
- A defence line is a unit of its own: seen on a recon or reported by grid
  (as infantry), it is in intel. One known on the way in is the assault's
  secondary objective (like a checkpoint); the lines known round the
  objective count towards the support intel calls for; and the fire teams
  never take their waiting position within 300 m of an enemy intel knows of
  (the objective's own garrison aside). Like a patrol, a line that makes the
  team out warns the garrison.

## Between turns

Extra moves before the enemy's turn (`BetweenTurns.*`). The turn's missions stay
on offer, and he moves only once your own mission is over too.

- **Operations points**: a pool apart from requisition. 2 a turn, 4 for each site
  taken (2 more for a strategic one), 2 for a recon (1 more for a right report),
  2 for a command post's papers, 1 for prisoners. The special teams and the
  upgrades are paid from it; artillery stays on requisition.
- **Special Forces** (from Sergeant, 6 points) and the **sniper pair** (from
  Corporal, 3 points): played by you, with men and gear of their own, each out
  once a turn. Special Forces: 4 men with rifles, submachine guns, LAW and AT4, no
  machine guns; raids on HQ assets and the missile ship (no longer a regular
  squad's), deep recon, marking targets with fire missions given, hunting
  saboteurs. The pair: recon, the officer of a garrison, spotting for the battery.
  Seen, the garrisons near there are on alert for your own mission that turn. Men
  lost are made up after 2 turns and one more for each.
- **Artillery on an area**: any point in the battery's range, 100 requisition.
  The better the intel, the more men it costs him. It never takes a site; the
  garrison is shaken (sends no one against us, breaks at half) and on alert. His
  outlying positions move away, or are gone and never put back at that spot.
  The missile ship can be sunk or hurt. A town shelled from the campaign map costs
  25 rank points and 75 requisition, asked about first; military sites and fire
  called in a mission cost nothing.
- **Charlie after saboteurs**: decided by strength at once; Charlie is not there
  for your own mission that turn.
- **Defences of our sites**, a level a turn: sandbags and 4 more men (4 points);
  two machine guns (6); two anti-tank men and a mortar (8). They raise the odds of a
  mission skipped there, and stand there when you defend it. A site lost loses
  them; a defence with 6 or more of ours dead costs a level.
- **Mortars when defending**: a level 3 site's own, or a mortar pit of ours within
  2.5 km, at any rank and free: 4 fire missions (radio Echo), till the crew is
  killed.

## The engineer

"Engineer" is a class on the roster and the gear screen (one starts in reserve, 80
to recruit): a Specialist's rifles, and mines and C4 (4 together, two of each at
first) in place of a launcher. C4 is the stock satchel charge, class `PipeBomb`,
under another name in every text (`SatchelsAsC4`, Stringtable.cpp). A soldier
whose class ends in "Miner" is an engineer too, on any side.

He repairs vehicles of ours from the action menu (`AI/FieldRepair.*`; the rules in
`FieldRepairRules.hpp`):

- **Alone**: a loosened or thrown track (40, 90 s), a wheel (60 s), the gunner's or
  commander's sight (45 s), an infrared light (30 s), a leaking fuel tank (40 s). A
  thrown track takes links, a wheel, a sight and a lamp a spare: a tracked vehicle has links
  for 2, a wheeled one 1 wheel (2 over 5 t), those over 5 t also a sight and a lamp.
- **With a repair vehicle within 50 m**: everything at once, 30 to 180 s by how much
  is broken; the spares are made up again. The engine, transmission, turret and
  its ring, gun, hull, an aircraft's parts and what there is no spare for need it.
- Never: a wreck, a vehicle on fire, a helicopter that has lost parts in the air.
- He stops if he moves off or the vehicle does, and is slower under fire.
- The squad's engineer is sent by the action "Have the engineer repair it" beside
  the vehicle, or "Repair" in the command menu while looking at it. He repairs what he can
  and says what is left. The AI does not repair unasked.

## The wounded

A man of ours badly hit goes down instead of dying at once (`MEDIC-PLAN.md`). A
"Medic" is a class on the roster and the gear screen (one starts in reserve, 80 to
recruit); a rifle team's fourth man is one too. Those
brought out alive are wounded, not lost (`Wounded.cpp`):

- A wounded man costs the same manpower as a man lost, and gives it back when he
  returns. He costs no rank points.
- His wounds decide the days: 5 for a flesh wound, 2 weeks for an artery, 5 to 6
  weeks for the chest or the abdomen; some go home for good. Shorter with a hospital
  held. The days are the campaign clock's.
- A man of the roster stays on it, marked "wounded, back in 5 days", and can't be
  put in a team until then. If it is the leader, another leads from then on.
- A special team's wounded count as its losses for the turns it sits out.

## The enemy's turn

After each mission (its result written first) the East moves. What could
not wait and you did not go to is settled first, by strength
(`Unattended.*`): a counterattack, a rescue, a hunt, an intercept, saboteurs.
The chance without you is shown in the mission list and the briefing, each
team, gun and aircraft can be in one place a turn, and the debriefing says
what came of it and what it cost. Recons, assaults and raids are never
settled without you. Then it makes one move,
two once it is on guard (2 or more sites taken), the best of these by force
ratio and what the ground is worth:

- **Counterattack** a site of ours (never the main base, and at most one
  every 3 turns): the garrisons within 3.5 km send what they can spare (each
  keeps half its starting strength, at least 4), 8 at least, 12 + 2 for each
  site taken at most (up to 24), and it forms up 1.3 km from the site on the
  side they come from. Papa Bear reports it at once, with a rough count.
- **Reinforce** a garrison within 3 km of a site of ours, from the nearest
  garrison with men to spare at least 4 km from any site of ours: up to 6
  men, up to 10 (or the strength it started with).
- **Give up** a town it cannot hold (no strategic point, 6 men or fewer, ours
  within 2.5 km, and either two of ours that close or the garrison half
  gone): a rearguard of 2 stays, the rest and its treeline lines go to the
  nearest other garrison.

His scouts, his Spetsnaz and his saboteurs come one team at a time: after
any of them, two turns with no new one. Saboteurs come from turn 12 on, 5
turns apart at least. The Scud fires at where he last knew our headquarters
to be, the closer the better he knew it (and the more lately), and he is never told whether
it hit: he goes on firing there till his scouts find it elsewhere, or find
the place empty. Night vision is only for his Spetsnaz, vehicle crews,
pilots and group leaders.

Intel only hears of a reinforcement or a withdrawal if a site of ours is
within 1.5 km of it (3 km from high ground); otherwise the old report stands
until a recon or the fight shows otherwise.

**Defend**: with a counterattack forming up, the first offer is to defend
the site (at once, day or night; the fire teams intel calls for, as manpower
allows). The team starts 150 m behind the site; its own squad is behind
sandbags 90 m out on the way the enemy will come, the fire teams on its
flanks, already in position, fire free. The enemy comes in groups of up to
8, on its axis and off to each side, winning the firefight before closing
in, and goes through the site. The attack is broken when two-thirds of them
are down (or none has been within 400 m for three minutes, after the first
eight): the site stays ours, 100 requisition, the survivors go back to the
nearest garrison. The site is lost if three or more of them are on it (within
120 m) with none of ours within 150 m for 30 s, or the team is lost: then the
attackers are its garrison and it can be retaken. Pick another mission and
the site's own men and what can be sent to them fight it out (above).

## Our side

What the task force holds is there in the missions that come near it (in
the mission area or within 300 m of it; not on the landing):

- The main base (the landing's site) is a camp in the treeline nearest it,
  looking out towards the nearest enemy-held site: two sandbagged positions
  at the edge of the woods with four men prone behind them, two tents and an
  A-tent deeper in, a fire (out at night), and a pair walking round it.
- A sniper pair (two SoldierWSniper, one with binoculars) on the hill
  nearest the base within 2 km, prone, holding fire, watching towards the
  enemy.
- A patrol of 4 walking a 120 m loop round each town of ours (at most 3).

Their losses cost manpower like the fire teams' (5 a man, 3 with a hospital).

## Weather

Not random from mission to mission but on the campaign clock: a front over
the island every two to three days (the sky clouding over ahead of it, rain
under the thick of it, clearing behind) and smaller changes on top, with
mist at dawn after a clear night. Each mission starts in the weather of its
hour and turns towards the next hour's. The campaign screen gives each
offer's weather with its start time. (The same campaign, the same hour,
the same sky.)

## Music

The game's tracks, sorted by feel, at the moments that fit (one of each set,
varying from mission to mission):

- the landing goes in to the Main Theme;
- a night recon starts to Slow Blades, Heroes or Secret, a day recon to
  Secret or Hunt; an assault to Decisions or Walk;
- when the assault opens: the Main Theme, March Hell or Suppression for a
  big one (the landing, two fire teams), Suppression or Hunt otherwise;
- at the end: Heroes or Slow Blades after a recon, Heroes or Amen after a
  won assault, The Fallen or Casualties Of War after a failed mission.

## The campaign clock

The campaign starts on 17 Jul 1999; the landing goes in at 04:30. Each
mission is planned 2 hours after the last one ended, then:

- assaults wait for first light rather than go in between 22:00 and 04:30;
- recons wait for dark (20:30) rather than go in between 06:00 and 19:00.

The mission starts at that date and hour (`setDate`), and the clock moves on
by the time it actually took, plus 4 hours consolidating after an assault or
2 hours after a recon. The campaign screen shows the date and each mission's
start time. Intel fades by the hour: about a sixth less certain every 12
hours it is not refreshed.

## What carries over

- Enemy losses, and survivors of a taken site fall back to the nearest
  enemy-held site.
- Intel: every enemy group the team (or the support squad) saw becomes a
  report with an estimated range (what was seen is a floor; a garrison is
  always partly out of sight). Reports grow less certain by the hour.
- Requisition points: 100 for a taken site or 60 for a recon, 10 per enemy
  killed, up to 50 for bringing the team back, 25 for a command post's
  documents, 40 for a secondary objective; 25 off when a patrol warned the
  garrison; 15 a recon report line roughly right. Requisition is spent in
  the **armory** on the campaign screen, each
  item once the task force holds enough sites: double magazines (100, no
  site), reflex sights (100, 1 site), the CCO (and the M4 with it; 150, 1),
  the ACOG and the machine guns' ELCAN (200, 2), rifle suppressors (300, 1; a
  pistol's are free from the start), the M240 and MG3 for the gunners
  (150, 1), the sniper class (300, 1), then the SR-25 (250 more, 1) and the
  M82 (300 more, 2), night vision scopes on every weapon that takes them
  (200, 2), the Carl Gustaf (200, 2), the Stinger (200, 3). Until bought,
  those weapons, attachment options and the class are not on the gear
  screen (a soldier keeps what he has); everything else is there from the
  start: iron sights and single magazines, the M249 and M60 for the
  gunners. The OICW, M98, L96, PSG-1, SA80 and MM1 are out of the campaign for now
  (the snipers have the M24 and M21, then the SR-25 and M82).
- The gear screen has a class choice for each soldier (Rifleman, Support,
  Specialist, and Sniper once bought): his weapons are then picked from that
  class's pool (the pool's first weapon is picked for him at once; his own
  stays a choice).
- Callsigns (the stock campaign's, which its radio lines name): your team is Alpha
  (you Alpha One), HQ Papa Bear; the fire teams sent with it Bravo and
  Charlie (in the briefing, the hints, the radio call "Fire teams: assault").
  Each callsign's record is kept over the campaign: missions gone out on and
  men killed (each replaced). The debriefing gives each team's losses and
  its total; the campaign screen's CASUALTIES section the roll.
- The M2 team (Delta): once 2 sites are held, an assault's offer can send
  it, for that mission only (12 manpower, a tick on the campaign screen).
  Three men with the gun in its parts (receiver, tripod, barrel bag and
  ammunition) go on foot, leg by leg, to a support-by-fire position with a
  view of the objective (its middle and six points 40 m round it checked
  from the gun's height over the ground, the trees and the buildings, as the
  AI's own sight is: 3 of the 7 at least, the most first), from an angle of
  its own: 45 to 135 degrees off your line of approach (square to it best)
  and 40 degrees or more off each fire team's, so its fire crosses the
  objective rather than going over the heads of the men going in (any
  angle only when the fire teams leave none): 300 to
  600 m from the objective, out
  of the woods but by them,
  higher ground first, never within 300 m of an enemy intel knows
  of nor on a fire team's position (on your map). On the way it keeps 300 m
  from the objective and every enemy intel knows of (its route bent round
  them), and an enemy it sees within 300 m stops it: down, still, holding
  its fire, until it has been clear for 20 s, then on by a new way round
  where it saw them. There they set the M2 up
  (as its own "Set up M2" does: the gunner on it, the assistant at his
  left, the ammunition bearer behind), report in, and hold their fire until
  the assault opens; then they fire on the objective. Its losses cost
  manpower; Delta has its own record.
- Manpower, a pool of its own (60 at the start, on the campaign screen
  beside requisition), pays for the forces: 15 a fire team sent with an
  assault (the landing's are free), 5 every man lost, the fire teams' and
  the team's own (replaced from it); every site taken brings in 30. An
  assault gets the fire teams manpower allows, up to what intel calls for
  (the offer says when it falls short), so an inflated recon report costs
  manpower, and the debriefing gives the reckoning.
- The roster: each man's class and weapons (attachments and magazines too)
  are kept from mission to mission: the gear screen starts him on what he
  ended with last time (a weapon no longer on offer: his class's usual
  one instead). Lost team members are replaced at once, the replacement taking
  the same class and kit.

Save file: `<user content>/campaign/Eden.gpc` (Documents\Cold War Assault),
plain text.

## Code

- `Game/Campaign/CampaignModel.*`: the rules, no engine code: generation,
  offers, results, save format. Tests: `tests/unit/engine/Poseidon/Game/Campaign/test_campaign_model.cpp`.
- `Game/Campaign/BetweenTurns.*`: what can be done before the enemy's turn
- `Game/Campaign/Unattended.*`, `PatrolPlan.*`: what happens without you, and
  the garrison's patrols; no engine code either, tests beside the others.
- `Game/Campaign/MissionPlan.*`: the planning screen's rules (where and how
  the team may go in, keeping the plan); no engine code either.
- `Game/Campaign/Campaign.*`: the game side: reads the island's sites
  (`CfgWorlds >> Eden >> Names`; Cold War Assault's Everon names have no
  type, so each town is sized by its buildings within 300 m: the biggest
  the capital, then cities, villages, localities), the landscape's
  hilltops, which land mass each site is on and how far from the sea, the island map
  texture, the screen (ImGui, drawn after the weapon select), building and
  watching the mission (helicopters, outposts, map markers).
- `gpCampaign` script command (`Game/Commands/GameStateExtUi.cpp`).
