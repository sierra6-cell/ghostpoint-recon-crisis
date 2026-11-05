# Doctrine notes for the dynamic campaign

How the campaign's commanders could think, taken from real planning doctrine,
and what the campaign does against it. A guide for later work, not a spec.

## Sources

- Canadian Army, *Intelligence Preparation of the Battlefield* (DND): the
  ground analysis mnemonic FLOCARK.
- US Army ATP 2-01.3, *Intelligence Preparation of the Battlefield* (2019,
  Change 1 2021): terrain analysis (OAKOC), key and decisive terrain, the
  modified combined obstacle overlay.
- The US Military Decision Making Process (FM 5-0) and its mission
  variables, METT-TC.

## Ground analysis

**FLOCARK** (Canadian), run over the ground between us and the objective:

- **F**eatures: the ground that matters: woods, high ground, towns, water.
- **L**anes: the corridors a force can move along.
- **O**bjectives: the places each side must hold or take.
- **C**analizing ground: where movement is forced into narrow places.
- **A**pproaches: the ways to each objective.
- **R**ating of approaches: which approach is best, and for whom.
- **K**ey terrain / vital ground: ground giving a marked advantage to whoever
  holds it; vital ground is ground the operation cannot do without.

**OAKOC** (US) asks much the same: **O**bservation and fields of fire,
**A**venues of approach, **K**ey terrain, **O**bstacles, **C**over and
concealment. Key terrain: any locality or area whose seizure or retention
gives a marked advantage to either side. Decisive terrain: key terrain the
mission depends on.

**On Everon**, the campaign's strategic points are the key terrain:

| Point | Why it is key | What holding it gives (in the campaign) |
| --- | --- | --- |
| Airfield (north) | air operations: resupply, air assault, close air support | precision strikes, paradrops (to come); the most valuable site |
| Military base (south of Levie) | barracks, repair, fuel: sustainment | manpower every turn; heavier armour (to come) |
| Port (east coast) | sea line of communication | requisition and manpower every turn |
| Montignac, the Saint Pierre castle | observation over several km | intel within 3 km every turn; artillery range (to come) |
| Hospitals | medical support (Role 2) | men lost cost less manpower |
| Fuel stations | Class III supply | heavier armour (to come) |

The airfield and the port are arguably **vital ground**: the operation
cannot be sustained deep inland without one of them.

## The enemy's defence

Soviet and Russian defensive doctrine, roughly as the campaign models it:

- A force not expecting attack sits in its garrisons (our posture 0).
- A **hasty defence**, once attacks begin: strongpoints in the towns covering
  the approaches, weapons emplaced (posture 1).
- A **deliberate defence**, in depth: a security zone forward (patrols,
  observation posts), defensive positions on the edges of woods covering
  open ground (fields of fire, cover and concealment), and the main
  positions in the towns behind them (posture 2).
- Counterattacks by reserves once a position falls; withdrawal to the next
  line when it cannot be held.

## What the campaign does against doctrine

What fits:

- Recon before the assault, intel that ages, a report that sets intel.
- Support sized by the threat; the enemy reinforcing after a fight
  (commotion); defence in depth growing as the war goes on.
- A five-paragraph order for every mission.

What does not, and how it could be fixed:

1. **Force ratios.** Doctrine wants about 3:1 attackers to defenders for an
   attack on a prepared position. We send at most two fire teams of 4 (with
   the player's team, 12 against what can be 20 or more). Fix: size support
   for 3:1 against intel's estimate, capped by manpower, with more teams and
   a promotion to command them.
2. **No phases.** Each mission is an isolated objective. Doctrine phases a
   campaign: **shape** (recon, cutting supply, taking the enemy's eyes),
   **decisive** (taking key terrain), **exploit** (deep strikes from the
   airfield, paradrops behind the lines), with **sustain** throughout (the
   port, the base). Fix: the campaign screen gives a phase and its aim, and
   offers missions that serve it, paying more for them.
3. **Recon is not tasked.** Real recon answers the commander's critical
   information requirements (PIR): "where is the main defence line?", "is
   there armour?". Fix: each recon gets one or two questions (named areas of
   interest on the map); the report pays for answering them.
4. **The enemy commander does not decide.** He reacts locally (patrols,
   fallback). Doctrine has the planner weigh the enemy's most likely and
   most dangerous courses of action. Fix: an enemy turn after each mission:
   reinforce the most threatened key terrain, counterattack a weakly held
   site of ours, or give up a town that cannot be held, chosen by force
   ratios and the value of the ground.
5. **No lines of communication.** Supply is abstract. Fix: the roads from
   the port and the base to the front carry the enemy's supply (convoys to
   ambush) and ours (convoys to escort); a site cut off weakens.
6. **Key terrain has no special approach.** Fix: the airfield and the base
   come with their own defence (wire, emplaced weapons, a counterattack
   force), and the campaign recommends taking the high ground first.

## Ideas to build on

- Observation posts on hills reporting the team (they exist): with intel
  knowing them, a recon could be tasked to find or remove them first.
- The airfield: once held, an **air assault** mission type (insert by
  helicopter or parachute behind a defence line) and **precision strikes**
  called by grid or laser on a known position, limited per turn and grounded
  by weather.
- High ground: **artillery** called from it within range, by grid reference
  (the report form, reused).
- The port: **resupply runs** (more manpower if the road from it is
  secure).
- Black Ops: sabotage of fuel depots, HVT raids, deep recon calling strikes,
  the missions of the exploit phase.
- Morale: units that lose their lines or their supply surrender or withdraw
  sooner (the Unit's morale field is there for it).
