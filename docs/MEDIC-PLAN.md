# Medic system: plan (for later, 12 Dec 2026)

From the owner's description of 12 Dec 2026. Nothing here is built yet. Medical
numbers below are game values to tune; they follow the real order of urgency, not
exact physiology.

## What happens to a man who is hit

1. A hit that would kill him today is first looked at: where, by what, how hard.
2. **Dead at once:** the head, close to an explosion, inside a vehicle that
   explodes, a large-calibre round (12.7 mm and up) in the body.
3. **Otherwise incapacitated:** he falls with the death animation (no ragdoll
   until he really dies), cannot act, and has injuries and a condition from 100
   to 0. At 0 he is dead.
4. Enemies leave him alone, his own side can reach him.

The engine already knows the hit place, the round and its energy (`HitDecals`
keeps the place on the body), so the injury follows from that.

## Injuries

An injury is a place, a cause and a kind. Each kind has how fast condition falls,
what it turns into, and what stops it.

| Injury | Untreated, time to death | Becomes | Stopped by |
| --- | --- | --- | --- |
| Limb artery | 3 to 5 min | hypovolemic shock | tourniquet, then pressure dressing |
| Limb, no artery | 30 min or more | blood loss | bandage; splint or sling for bone |
| Groin, armpit, neck | 2 to 4 min | shock | packing and pressure; a tourniquet does not work |
| Chest, lung | 8 to 15 min | open, then tension pneumothorax, asphyxia | occlusive dressing; needle, then chest tube |
| Abdomen | 20 to 40 min | internal bleeding, shock | dressing, fluids, evacuation: the field cannot fix it |
| Face, jaw | 4 to 8 min | blocked airway | airway tube, recovery position |
| Fragments, small | by where they went | the same as above | the same as above |
| Blast, burns | 15 min or more | swelling, shock | dressings, fluids, morphine |

Bleeding comes first because it is the leading cause of battlefield deaths that
could have been prevented.

## The treatment screen

- First use of "Treat": he is turned on his back, then the screen opens in the
  weapon-select colours: the body lying on its side (the picture turned 90
  degrees counterclockwise), his condition bar, and the tools on hand.
- A click near a wound marks it: cause / place, organ / effects, for example
  "Gunshot wound, 5.45 mm / left elbow, artery / blood loss, pain, joint damage".
  The text changes as the bar falls.
- Pick a tool, then the place. The wrong tool costs time; some make it worse
  (morphine in shock). Time goes on, and he can be shot at meanwhile.

**Every soldier:** tourniquet, field dressings, a makeshift sling. I would
leave the bayonet thoracotomy out: opening a chest without a surgeon kills.
A rifleman with no medic could instead vent a sealed chest wound by lifting the
dressing's edge, which is real and useful.

**Medic's bag** (late 1990s to early 2000s): occlusive dressings, chest needle
and tube, oral and nasal airways, bag and mask, IV fluids (Ringer's lactate,
Hespan), morphine, adrenaline, cravats and splints. Haemostatic
dressings only came in around 2003, so they would be left out or made a late
item. An AED and oxygen belong in the ambulance, not the bag.

## Evacuation

- A stabilised man puts "Request MEDEVAC" on the radio menu: an eight-figure
  grid, Alpha (critical), Bravo (urgent), Charlie (delayed) or Delta (expectant),
  the number of casualties, security, marking; callsign and frequency filled in.
- The M113 ambulance, a Humvee or the M2 Black Hawk comes; two men load him (a
  fade to black if the player is near) and it leaves. Several casualties near
  each other go together. If it cannot get close, the two walk to him and come
  back with him in the same fade.
- What he arrives with decides whether he lives and when he is back: days for a
  limb, weeks for a chest, some never. Quicker with a hospital held.

## Who treats

- The player, by walking up.
- Or "Call for aid" on the casualty: the squad's medic, else the nearest
  rifleman, so the machine gun and launcher stay in the fight.
- The other teams do it without the screen: the nearest fit man or the medic
  goes, kneels, and the result comes from his skill, kit and time taken.

## Order of work

1. Incapacitated state, injuries and the condition bar; dying or living from it.
2. The screen and the soldiers' own kit.
3. AI aid: the player's squad, then the other teams.
4. Evacuation and the radio form.
5. The campaign: hospital time, men returning, hospitals held.
6. The medic class and bag (once the owner's backpack model is there).

Each step can be played on its own. Steps 1 and 2 are the biggest; 3 is the
riskiest, since AI leaving its position to help can lose a fight.

## Decided (the owner, 12 Dec 2026)

- Enemies: not incapacitated for now; they die as today.
- The player: when he goes down he switches to another man, as he does now, and
  can treat his old body as a casualty.
- The radio says a man is injured, not down, while he is only incapacitated:
  "Damn, 2, injured". Every stock voice already has the word recorded
  (`injured.wss`, the word `Injured`), next to `isdown.wss`, and a sentence
  "2, injured" (`SentHealthCritical`). So: a new sentence `SentUnitInjured` with
  the three versions of `SentUnitKilled` (plain, "Damn", "Oh no"), `IsDown`
  replaced by `Injured`, sent by `RadioMessageUnitKilled` when the man is alive.
  "Is injured" needs the "is" cut from `isdown.wss`; to be tried by ear.
  Ghost Recon's own `wounded_team` lines (three a voice) are there as well.
  If he dies later, the usual "is down" follows.

Still open: how long a typical casualty lasts (the times above, or shorter).

## Reference

*Combat Medic: Special Ops* (Legacy Interactive, 2002) goes from a top-down
view to a close treatment view for each casualty, with triage, evacuation and, as
advertised, over 45 injuries. Worth taking: the tool on the wound. Worth avoiding:
reviewers found it too much of a puzzle.

- [Combat Medic: Special Ops, GameSpot review](https://www.gamespot.com/reviews/combat-medic-special-ops-review/1900-2865409/)
- [The same, MobyGames](https://www.mobygames.com/game/19994)
- [Death on the battlefield (2001-2011)](https://pubmed.ncbi.nlm.nih.gov/23192066/)
- [9-line MEDEVAC, US Army safety note](https://www.army.mil/article/189003/7atcs_safety_focus_9_line_medevac)

Still to check against period sources: the exact contents of a medic's bag of
1998 to 2002, and the injury times.
