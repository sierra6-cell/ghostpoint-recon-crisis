# Campaign positions: plan (13 Dec 2026)

From the owner's "Positions Examples" mission (Everon) and the notes of 13 Dec 2026.
Steps 1 to 6 are coded (see "Order of work"). Distances and numbers marked * are proposals to tune.

## What the owner's examples hold

Eleven markers. Offsets from the marker, all turned together when placed.

| Example | Objects |
| --- | --- |
| Main camp | 4 MG positions about 45 m out on all sides, sandbags between them, M577, 5 t command truck, field hospital with an ambulance under a net, 3 tents, the net with map table, TV, radio and ammo, `Fortress1` |
| Vehicle pool (200 m east of the camp) | 4 MG positions 40 to 53 m out, 3 cargo trucks in a row, ammo, repair and fuel trucks, HMMWV, helipad, M6 and Vulcan outside |
| Artillery position | 4 M198 facing the same way, 20 to 35 m from the centre, M6 and Vulcan, 3 trucks, the command net |
| Forward command post | 4 MG positions 30 to 37 m out, 4 sandbags, M577, hospital tent, 2 tents, the command net |
| Strategic hilltop outpost | 4 MG positions 27 to 38 m out, 6 sandbags, `Fortress1` in the middle |
| Town overlook, forest edge (3) | 1 MG position at the edge, a sandbag wall 14 to 30 m to each side |
| Town overlook, hill (2) | 1 MG position, a sandbag wall about 8 to 15 m to each side, turned outwards |
| Patrol base | 2 MG positions 16 m apart on the same side, 1 tent, the command net |

Groups that stay rigid, whatever the rest of the position does:

- **MG position:** `GR_CamoMGPosition` and its gun (2.0 m right of the gun,
  turned 180 degrees from it). The gunner goes with it.
- **Command net:** `Shed` with `Tablemap`, `VideoTable`, `Vysilacka` and the
  ammo box.
- **Aid station:** `MASH`, and the ambulance under its own net.
- **Truck row**, **service trucks**, and **gun line** (the howitzers).

## Placing a position

1. Take the template and one turn for all of it. Nothing inside it is turned
   or moved on its own.
2. Each rigid group is set on the ground at its own height. It must be dry,
   level enough for its kind, and clear of trees, houses and roads.
3. A group with no room on its spot may stand up to 8 m beside it, for a tree or
   a wall. If it still does not fit, try the next turn (every 15 degrees*), then the next
   place. A position whose main group (command net, gun or tent) has no room is not
   used there. Only a lone sandbag wall may be left out.
4. Same campaign, same place: the spot is chosen once, saved, and stays until
   the position moves.

| Position | Where |
| --- | --- |
| Main camp | Level ground at a forest edge, 50 to 300 m* from a road, farthest from the enemy. The command vehicles need slope under 5 degrees* |
| Vehicle pool | Beside the road nearest the camp, within 300 m* of it, level, room for the helipad |
| Artillery | Open, level, behind the front (2 to 5 km*), near a road, guns turned to the enemy |
| Forward command post | Near the front, 600 m* or more from any town, in a concave forest edge |
| Overlook, forest | Forest edge that faces the town, 200 to 600 m* from it, one for each road in or out that can be seen from there |
| Overlook, hill | On the slope facing the town, just before it gets too steep (the last point with slope under 12 degrees*), with the widest view |
| Strategic hilltop outpost | A hilltop that sees the roads and ground between towns |
| Patrol camp | On the line between the two sides, even slightly forward of it, never in the rear. Concave forest edge that faces away from every town, 200 m* or more from any main road, 600 m* from towns, clear of the supply routes |

**Concave edge:** count woods in the squares round an edge point. More woods
than open ground (about 5 of 8) means the edge bends inwards there. The
campaign already finds forest edges, level ground and hilltops this way
(`TreelineNear`, `BaseCampAt`); this adds the score.

**Field of view:** rays from eye height to the town and its roads over the
terrain; the spot that sees most wins.

## Which ones are there, and when they move (the owner, 13 Dec)

- **Every campaign differs.** The campaign's seed decides which positions exist
  and which of the good places each one takes.
- **The war decides what makes sense.** Looked at again every turn:
  - overlooks at towns near the front, sometimes one watching a town of the other side;
  - outposts on hills that are strategic *now*: those that look over the sites
    where the two sides meet, on the holder's side of the line, at most about
    2.2 km* behind it and best at 0.6 to 1.2 km*;
  - the command post 1.2 to 4 km* behind the front, artillery 2 to 5.5 km*;
  - patrol camps on the front line, in the gaps between sites;
  - the Russian main camp at their rear.
- **Resources set how many:** sites and manpower (ours also requisition). Ours at most
  8*, theirs 16*.
- **The more threatened the enemy feels, the denser his positions.** A threat
  level from 0 to 1 is worked out every turn from his posture (the three stages
  of `EnemyPosture`), the men his garrisons have lost, how near our sites are to
  his strategic ones, our recent attacks and any attack we are massing for, and
  our patrols he has seen. A higher level means, within what his men allow:
  - more positions, and new ones sooner;
  - two overlooks at a town by the front (from 0.5*);
  - garrisons up to half as big again*;
  - later, with step 5: static AT and mortars earlier.
- **Given up** when the front has left it behind. New ones appear a few at a time.
- **Moves** after an attack it held, or an artillery or Scud strike, both sides
  alike. What the other side knew of it is then worth nothing.
- **A hill outpost stays** when attacked, unless another strategic hill is within 2.5 km*.
  It follows the front: left in the rear, or with a clearly better hill near, it goes
  there the next turn.
- **Destroyed:** gone, and no new one there for 3 turns*. **An outpost that is
  taken** belongs to the taker.
- Patrol camps also move on by themselves after about 4 turns*.

## What each position does for its side (the owner, 13 Dec)

Both sides alike. A side that never had one of a kind fights as the campaign did
before, with neither the gain nor the loss.

| Position | What it gives | When it is lost |
| --- | --- | --- |
| Town overlook | An attack on its town is no surprise: the defenders are on alert. Sees patrols and massing within 1.5 km*. 2 men's worth* to the town's defence | The town can be surprised again |
| Hilltop outpost | Sees enemy units within 3 km, like held high ground. 3 men's worth* to each site within 2 km*. Shuts the gap it stands in to patrols | The gap opens. Taken, it works for the taker |
| Patrol camp | Theirs: one more patrol out, from further, starting at the camp. Both: patrols through gaps 40% narrower*. Ours: recon targets 30% further* | Fewer, shorter patrols |
| Forward command post | Attacks on two fronts more often, and from 25% further*. Ours: fire missions within 5 km* hit more often and come a turn sooner | An attack being massed for breaks up, and no new one until it is replaced |
| Artillery | Our fire missions come from it. Weighs 25%* in the fights within 8 km* that the player is not in. Theirs shells our positions he knows of | No fire missions until it is replaced. A campaign that never had one keeps firing from the base |
| Vehicle pool (ours: part of the HQ camp) | Theirs: damaged armour is repaired there and new armour comes in | What was being repaired is lost; no repairs and no new armour until it is replaced, then less until it is fully set up |
| Main camp (ours: the HQ camp) | Reserves: their counterattacks up to 4 men* bigger | Their reinforcements halved, no new attack on two fronts. Lost or moved, an attack being massed for waits a turn |

**Setting up.** Everything above is scaled by how far the position is set up:

| | Starts at | Full after |
| --- | --- | --- |
| There at the start of the campaign | 100% | |
| New, or moved | 50% | 1 turn |
| Replacing one destroyed | 25% | 3 turns*; command post, artillery, main camp and vehicle pool 5* (after the 3 turns with none) |
| Our HQ camp with its vehicle pool, hit by a Scud | 25% | 5 turns*, with fewer replacements (from 62% up) and no attack on two fronts until then |

**Cost.** A new one takes a quarter of its men* from the side's manpower (theirs: from
the nearest garrisons), and ours 10 requisition*, or 25* for a command post or artillery.

**Found by the enemy.** Their patrols that pass within 600 m* may find ours, and
their guns then shell it. Our battery can fire on theirs that we know of, from the map
screen (60 requisition*). What is hit and holds moves.

**Shown:** our positions on the map with how far they are set up, a list with what each
does, and lines in the debrief.

## Bushes near the front (the owner, 13 Dec)

Positions within 3 km* of the enemy's nearest site, and every patrol camp, hide
their machine guns and sandbags among the game's own bushes. They stand to the
sides and a little ahead, are turned with the position, and leave 35 degrees*
either side of where a gun or a man looks free.

## More kinds of position

- **Forested strategic hill:** a small wood on a strategic hill: an MG
  position on each side at the edge, tents and resting men inside. (the owner's idea.)
The road block, ambush, mortar pit, supply point and air defence site are coded (13 Dec).

- **Road block:** today's checkpoint, one of its men on a machine gun by the road.
- **Crossroads ambush:** a forest edge 50 to 150 m* from a road bend, 1 MG
  position and an AT team. No tents, never known until found.
- **Mortar pit:** in a clearing or behind a crest, 1 to 2 mortars, 1 to 3 km* from a
  town it supports.
- **Supply point:** trucks and ammo at a forest edge by a road, few guards; a
  good raid objective.
- **Radar or air defence site:** on open high ground behind the front: Vulcan
  and M6, or their Russian match.

**Patrol camp tent:** the tent, net, map table, radio and chair of the deployed
M577, as an object of its own without the vehicle. It is cut out of the M577's model, so
it needs the gr mod. Coded (13 Dec) as `GR_CommandTent`; until the gr mod has it, our
patrol camps keep the net.

## Russian versions

Same templates, other classes. One table maps each object:

| US | Russian |
| --- | --- |
| `GR_M2Medium` | `GR_NSV`, or `GR_AGS17` at one position of a large camp |
| `GR_M577`, `GR_Truck5tCommand` | `GR_UralCommand` (and the BRM-1K) |
| 5 t trucks (cargo, ammo, fuel, repair) | Ural trucks of the same kinds |
| HMMWV | UAZ |
| M6, Vulcan | BRDM-2 with Strela, ZSU (Shilka) |
| `GR_M198` | `GR_D30` |
| `ReammoBoxWest` | `ReammoBoxEast` |
| US tents | Russian tents (`CampEast`, `ACamp`) |
| TOW, M252 | `GR_Fagot`, `GR_Podnos` |

(In three of the US examples the ammo box is `ReammoBoxEast`. I will use the
West's for ours.)

## Heavy weapons by threat and resources

| | When |
| --- | --- |
| Static AT (TOW / Fagot) | Enemy armour is expected, or the position looks along a road. One at an overlook or outpost, two at a main camp or command post |
| Mortar (M252 / Podnos) | Command posts, hilltop outposts and main camps within range of the front |
| Both cost resources | The side pays for them from what it has (ours: requisition; theirs: strength and supply). A poor side gets the MG positions only |

A launcher stands beside a machine gun, the one looking the position's way first; the
mortar 10 to 24 m* behind the middle. The templates keep their shape. Ours cost 30
requisition* each, and only above 150*. The enemy has at most one for every 30 men*, and one more.

The mortar fires at what its side sees 150 m to 2.5 km* from it: first rounds after 40 s*,
5 rounds a time*, each lot closer, 4 times* at most, never within 120 m* of its own men.
It stops when its gunner is down.

## Garrisons

| Position | Men* | At posts | Patrols and sentries |
| --- | --- | --- | --- |
| Town overlook | 4 to 6 | gunner, 2 at the walls | 2 sentries out to 100 m |
| Patrol camp | 6 to 10 | 2 gunners | 2 sentries, and a patrol of 4 that is often out |
| Strategic outpost | 8 to 12 | 4 gunners, 2 at the walls | a pair walking round |
| Forward command post | 14 to 20 | 4 gunners, 4 at the walls | 2 pairs, an officer at the map |
| Artillery | 12 to 16 | the gun crews | 2 pairs |
| Main camp with its pool | 24 to 36 | 8 gunners | 3 pairs, crews at the vehicles |

**The mix:** never riflemen alone. Each 8 men: leader, 1 light MG (M249 / RPK),
1 medium MG (M240 / PKM) from squad size up, 1 to 2 UGL grenadiers, 1 AT man, the rest riflemen.
A medic from squad size up.

**AT teams** (2 men), one more where armour is expected:

- US: LAW, AT4, Carl Gustaf.
- Russian: RPG-75 and RPG-29 (the owner, 13 Dec).

**Sentries:** at small positions they move out up to 150 m* to the spot with
the best view of the ways in, and stay in sight of the position.

**Limits:** the game has at most 12 men in a group, and the campaign a cap on
men in a mission. Positions far from the player stay numbers in the save, and
only those in the mission area are put on the map.

## What the men do

Four states, from the distance to the front and the turns since the last attack near it:

| State | US | Russian |
| --- | --- | --- |
| **Rest** (far back) | Only main camps not attacked for 3 turns*. Half the men off duty by day, more at night | Any position far from the front or a recent attack. Campfires |
| **Guard** (behind the front) | Most at their posts, weapons down, walking slowly; a few resting at night | Same, more resting |
| **Near the front** | Everybody at his post; resting only at night, inside the position | Same |
| **Stealth** (closest, and patrol camps) | In and out crouched and slowly, no fires, no talk | Same |

- **Resting:** in twos and threes, sitting on the ground facing each other or a fire, or standing and talking.
- **Alarm:** a shot, a body or an enemy seen: sitting men get up, take
  their posts, fires stay but nobody stays by them.
- **Shifts:** every 10 to 15 minutes* up to two resting men* swap with men at the walls.
- **IR strobes:** US positions mark the safe way in with a strobe at night.
  It is seen only through night vision, which fewer Russians have. Those who do see it can find the position.

## Positions as objectives

- Each position is a unit of the campaign with a strength, a side, a spot and
  its kind. An enemy one starts **unknown** and is not on the map.
- **Found by:** recon reports, seeing it in a mission, documents, prisoners,
  high ground we hold, or where a patrol came from. A patrol from a camp
  tells only the nearest town ("a camp somewhere near Morton").
- **Recon:** one not found may be suspected (45% a turn*): a recon to somewhere within
  250 m* of it. Seeing its men finds it.
- **Raid:** one we know of, up to 3 km* from a site of ours, two on offer at most*, those that hurt him
  most first. Broken up with a quarter of its men left; then back to the insertion point. A hill outpost
  is ours at once. If it holds, it moves and has to be found again.
- **Defend:** he may come for one of ours he knows of (30% a turn*, more on guard), 6 to 16 men* on foot,
  between his counterattacks on the towns. If we go elsewhere, its men hold alone.
- **Defended with success:** it moves, as above.
- **Lost:** its tents, guns and supplies are gone, and what it gave with them
  (overlook: view of the town's roads; outpost: view of the ground round it;
  patrol camp: patrols; command post: shorter reach for support;
  artillery: fire missions).

## What has to be built

| Already there | New, exe only | New, needs the gr mod |
| --- | --- | --- |
| Objects set exactly in place, forest edges, level ground, hilltops | Templates, turning them, concave edges, field of view | The M577's tent as an object of its own |
| Walking pairs, men at sandbags, posts | Four states, shifts, alarm for resting men | |
| Campfires (defence lines have them) | Fires by state | |
| Sitting and talking animations (`EffectStandSitDown`, `EffectStandTalk`) | Sitting men in pairs who get up on alarm | |
| IR strobe grenade | A strobe that lasts the whole night | |
| All the guns: M2, NSV, AGS-17, TOW, Fagot, M252, Podnos, M198, D-30 | Choosing them by threat and cost | |
| Units, intel, objectives, saves | The new unit kinds, finding and moving them | |

## Order of work

1. **Templates and placing.** All kinds in code, both sides, with a test that sets every
   kind on Everon and draws the result on a map picture for the owner to judge. Exe only.
2. **On the map in missions.** Which positions there are and how they move, the
   enemy's threat level and density. Overlooks, outposts, patrol camps and the forward
   command post of both sides, with mixed garrisons, AT teams, patrols, and
   bushes near the front.
   Our HQ in the field is the main camp with the vehicle pool by it (the simple camp only
   where that has no room); our artillery is a position of its own.
3. **What each position does for its side**, setting up over turns, fire missions on
   them, and hill outposts that follow the front.
4. **What the men do.** The four states, sitting and talking, fires,
   shifts, alarm, strobes.
5. **Heavy weapons** by threat and resources.
6. **Objectives.** Unknown until found, recon, attack, raid, defend, and moving after a defence.
7. **The extra kinds**, and the M577's tent (with the next gr mod rebuild).

Old campaign saves: positions are added to them at the next turn, as the strategic points were.
