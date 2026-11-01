# Dynamic campaign

A campaign that keeps track of both sides on the island and builds each
mission from that state. Design and phases: the "Dynamic campaign design"
doc in the project. This is the first milestone: the campaign loop on Everon.

## Playing

`gr mod` writes the template mission `gp_campaign.Eden` beside
`gr_squad.Eden`: the player's 4-man team (two riflemen, a gunner,
demolitions) and an `init.sqs` that runs `gpCampaign`. Start it from Single
Missions.

1. **The campaign screen** opens (the mission waits): Everon with its towns
   and hilltops, NATO symbols for our team and for what intel says about the
   enemy (red diamonds; dashed when the report is vague; the number is the
   estimated strength), and the missions on offer. Pick one to see its
   insertion point, objective and mission area, then **Start mission**.
   **New campaign** starts over (asks first).
2. **The first mission is the landing**: up to three landing zones far from
   the capital, each with a small outpost. Clear one and it becomes the task
   force's base.
3. **Later turns** offer assaults on known garrisons small enough for the
   team and one AI rifle squad (which attacks with you when intel says more
   than 5), and recons of sites within 3 km of a base we know little about
   (the two nearest are always offered).
4. **In the mission** the team starts at the insertion point. Only the enemy
   at the objective and inside the mission area is on the map (at most 48);
   everything else stays numbers in the save.
   - Assault: done when no defender is left within 250 m of the objective and
     you are within 200 m of it.
   - Recon: see the garrison (or find the site empty), then get back to the
     insertion point.
   - Leaving the mission area gives a warning; 200 m further fails the
     mission. Losing the whole team fails it too.
5. **Debriefing**: what happened, then **End mission**. The campaign is saved
   at once; start `gp_campaign.Eden` again for the next turn.

## What carries over

- Enemy losses, and survivors of a taken site fall back to the nearest
  enemy-held site.
- Intel: every enemy group the team (or the support squad) saw becomes a
  report with an estimated range (what was seen is a floor; a garrison is
  always partly out of sight). Reports grow less certain every turn they are
  not refreshed.
- Requisition points: 100 for a taken site or 60 for a recon, 10 per enemy
  killed, up to 50 for bringing the team back. Spending them comes in the
  next phase.
- For now lost team members are replaced at once; the roster comes next.

Save file: `<user content>/campaign/Eden.gpc` (Documents\Cold War Assault),
plain text.

## Code

- `Game/Campaign/CampaignModel.*`: the rules, no engine code: generation,
  offers, results, save format. Tests: `tests/unit/engine/Poseidon/Game/Campaign/test_campaign_model.cpp`.
- `Game/Campaign/Campaign.*`: the game side: reads the island's sites
  (`CfgWorlds >> Eden >> Names`, the landscape's hilltops), the screen
  (ImGui, drawn after the weapon select), building and watching the mission.
- `gpCampaign` script command (`Game/Commands/GameStateExtUi.cpp`).
