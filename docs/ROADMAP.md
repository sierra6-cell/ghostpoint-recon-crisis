# Roadmap

Every feature from the project brief, grouped into phases, with the upstream
engine code each one starts from. Paths are relative to `engine/Poseidon/`. Phases are ordered so that work which
needs no Ghost Recon assets comes first and can be played and tuned on the
stock Cold War Crisis campaign.

Status: ✅ done · 🔨 in progress · ⬜ not started

## Phase 0: Foundation

| | Item | Notes |
| --- | --- | --- |
| ✅ | Import the upstream engine at `ffc6183` | See README, "Building". |
| ⬜ | Linux and Windows builds in CI | Upstream presets: `linux-x64-clang-rwdi`, `win-x64-clang-rwdi`. |
| 🔨 | Ghost Recon asset import tool | `PoseidonTools gr`: textures, weapons/props, characters (skeleton + skin) and animations convert; `gr mod` builds a playable Ghost Recon soldier with Ghost Recon animations for every move state, 20 Ghost Recon weapons including pistols (models, magazine sizes, muzzle velocities, firing modes and rates, sounds, accuracy tables, sight pictures rendered from the models) and four kits. More soldiers, maps and vehicles still to do. See [GHOST-RECON-IMPORT.md](GHOST-RECON-IMPORT.md). |

## Phase 1: Infantry systems (no Ghost Recon assets needed)

| | Feature | Starting points |
| --- | --- | --- |
| ✅ | 6-figure grid references, 100 m squares, origin at the south-west corner; map labels switch between 100 m and 1 km lines with zoom | `UI/Map/UIMap.cpp` (`PositionToAA11`, `CStaticMap::DrawGrid`), callers in `AI/AIRadio*.cpp`. Replaces the config-driven `CfgWorlds >> Grid` format. |
| ✅ | Weight-driven aiming: floating-zone size and gun inertia scale with weapon weight (pistol/SMG none and instant; then rifle < rifle with GL or scope < LAW/RPG < MG < Carl Gustav/AT4/AA). The aim moves freely; the gun (and the body, when turning past the floating zone) accelerates towards it and brakes to settle on it. Same in and out of ADS | `World/Entities/Weapons/WeaponHandling.*` (`Follow`, `StepFollow`). Floating zone in `Soldier::KeyboardPilot`, inertia in `Man::MoveWeapons`. Class inferred per weapon, or set with `handling = "light"/"rifle"/"rifleAttached"/"lightLauncher"/"machineGun"/"launcher"` in `CfgWeapons`. |
| 🔨 | Weapon sway proportional to weight and stance (standing > kneeling > prone or on cover, never zero without a bipod); increased by low morale and breathing | Breathing sway (slow figure of eight at rest, speeding up to the breathing sound's tempo and growing when winded; pistols/SMGs (incl. muzzle velocity under 500 m/s) only sway when winded; winded wears off about 6.7x slower than stamina) and weight/stance done in `WeaponHandling.*` (`BreathingSway`, `UpdateWinded`), driven from `Man::SimulateBreathing`. Morale comes with suppression (`Man::RifleInaccuracy`). |
| ✅ | Bipods (always deployed for now): no sway and a sixth of the recoil prone or resting on cover (walls, fences, rocks, sandbags, vehicles); cover without a bipod steadies like prone | MGs and scoped rifles, or `bipod = 1` in config. Cover probe in `Man::CheckNearCover` (line just below the weapon, 1 m ahead, every 0.3 s). |
| ✅ | Infantry machine guns fire a wider cone (about 5 MOA groups instead of the config's rifle-like 2.5 MOA) | `WeaponHandling::Dispersion`, applied in `EntityAI::FireMGun`; vehicle-mounted guns keep their config dispersion. |
| ✅ | Live weapon tuning: aiming inertia and speed, sway, recoil per stance and spread, per class or per weapon, adjustable in a running mission and saved to a file | Dev panel (`--dev`, Ctrl+`) Weapons tab. See [WEAPON-TUNING.md](WEAPON-TUNING.md). |
| ✅ | Sight adjustment for distance (zeroing) | Mouse wheel down the sights; drop charts for the ACOG, PSO-1 and AN/PVS-4 (`PoseidonTools gr drop-chart`); iron sights fire at a battle zero (rifles and MGs 300 m, SMGs 100 m, pistols 25 m). |
| ⬜ | RMB toggles ADS (replaces V); per weapon/optic sight texture | `Input/UserAction.hpp` (optics action), `Input/InfantryController.cpp`, `World/World.cpp`. |
| ⬜ | Scroll wheel selects weapons; single "use" key runs the context-sensitive action; weapon icons instead of text | `UI/InGame/InGameUIActions.cpp`, `InGameUIMenu*.cpp`, `Input/UserAction.hpp` (`UAPrevAction`/`UANextAction`). |
| 🔨 | Reload and switch weapons on the move (not prone); MG reload forces kneel if standing; AT launchers fire standing or kneeling and allow normal movement including sprint | Upper-body gesture layer done (`Gestures` in a moves class, `Man::PlayGesture`/`PrepareMoveMatrices`); Ghost Recon soldiers reload and throw grenades while moving. Weapon switching, MG kneel and standing AT still to do. See [GHOST-RECON-IMPORT.md](GHOST-RECON-IMPORT.md). |
| 🔨 | Suppression and morale: near misses lower a morale counter; accuracy scales with morale; panic and flee chance rise as it falls | Per-soldier suppression from supersonic near misses done for AI groups (`AI/UnderFireModel.*`, fed from `ShotBullet::SupersonicCrack`). Accuracy from morale still to do (`Man::RifleInaccuracy`). |
| 🔨 | AI reaction to suppression: pop smoke before fleeing or repositioning; skilled units first raise their rate of fire, then bound back under cover fire, then re-engage or flank the last known firing position | `AI/UnderFire.*`: under fire an AI soldier runs to cover within 25 m (the far side of solid objects, folds in the ground), then ducks and pops up to return fire at his guess of the shooter's position (back along the round's flight, error by skill). A losing or pinned group falls back in two halves, one covering while the other throws smoke and runs 25 m past it, four bounds, then holds. Half the moving men (a man alone: he) throw smoke each bound; every soldier carries 2 smoke grenades. The player's fire teams get the same as an order: Retreat on the map squad panel's ROE row (`Squad::OrderRetreat`, 100 m back in two elements). Flanking still to do. Log lines "UnderFire:" and "Team retreat:". |
| ⬜ | Player suppression: supersonic snap sound per close pass, brief edge vignette, morale drop (more sway and breathing) | `Shots.cpp` (fly-by), audio via `Audio/`, post effect in `Graphics/`. |
| ⬜ | Blood at the bullet's actual impact point instead of the general body area | Hit handling in `World/Entities/Infantry/Person.cpp`; blood effect is `CraterBlood` in `Graphics/Rendering/Effects/Smokes.cpp`. |
| 🔨 | Thicker, more realistic tracers | A 20 cm streak, 1.3% to 4.5% of the screen height wide, instead of a fixed 3-pixel line (`ShotBullet::DoDraw`, `Engine::SetLine3DWidth`). Tracer rounds: none from pistols, SMGs or sniper rifles, the last 5 of a rifle magazine, every 5th from machine guns (`EffectTuning::IsTracer`, set in `EntityAI::FireMGun`). Values in `Graphics/Rendering/Effects/EffectTuning.hpp`. |
| 🔨 | Particle effects: vehicle dust that grows and thins over about 45 s; impact dust like it, paler and fainter; blood as a faint cloud with a spray of opaque drops; wide light-blue gun smoke; a small muzzle flash for weapons without one (the imported Ghost Recon guns) | All in `Graphics/Rendering/Effects/EffectTuning.hpp`. |

## Phase 2: Ghost Recon squad command

| | Feature | Starting points |
| --- | --- | --- |
| ✅ | Switch control between squad members | `[` / `]` or `selectPlayer unit`; the player stays group leader. `AI/SquadControl.*`, see [SQUAD-CONTROL.md](SQUAD-CONTROL.md). |
| 🔨 | Replace the Cold War Assault command menu with Ghost Recon commands and fire teams | Fire teams Alpha/Bravo, team order keys (hold, advance to where you look, regroup, rules of engagement Recon/Assault/Suppress), bounding overwatch (teams leapfrog to a point, one moving while the other kneels and covers) and a crouched unit position. Each team moves and holds as one unit under its team leader; covering fire (the covering team keeps firing at enemies it saw lately). Map-screen orders: see below. `AI/AIGroupCmd.cpp`, `AI/AISubgroup*.cpp`, `UI/InGame/InGameUIMenu*.cpp`. |
| ✅ | Map-screen commands: select fire teams, place waypoints, drag with LMB to set facing, set speed, stance and ROE with map icons. Keep notepad, compass and GPS | Team routes (click a waypoint, Shift+click more, drag for facing, Alt+click for the final facing), drawn in team colours, run by each team as a unit; the squad panel on the map (Alpha, Bravo, Charlie, Squad; ROE, stance, pace; hold, regroup, clear route) sets a team's orders or a selected waypoint's, which the team takes up on the leg to it (`Squad::Orders`, `CStaticMapMain::DrawSquadPanel`/`SquadPanelClick`). See [SQUAD-CONTROL.md](SQUAD-CONTROL.md). |
| ⬜ | Difficulty option to hide squad, friendly and enemy icons on the map stays | `Core/Profile/DifficultyTypes.hpp`, map draw code in `UIMapMain.cpp`. |

## Phase 3: Squad select screen

| | Feature | Starting points |
| --- | --- | --- |
| ✅ | Squad select before each mission, with kit and weapon customisation and weapon attachments | Loadout screen from the briefing (`UI/WeaponSelect.*`): class, primary, sidearm, launcher, magazine and grenade counts per soldier, per-faction pools, and an attachment menu (optic, muzzle, underbarrel, left rail, magazine). |

## Phase 4: Ghost Recon content

Needs the Phase 0 import tool.

| | Feature | Notes |
| --- | --- | --- |
| 🔨 | Infantry, weapons, animations and vegetation from Ghost Recon | US kits, Ghost Recon US soldiers for the stock US infantry and the Russians that replace the Soviet infantry everywhere, Georgian rebels in Alpenflage (some with Flecktarn trousers) for the Resistance (stock classes overridden in the mod's own bin\config.bin, as addons cannot change them), 20 weapons, and Ghost Recon trees and bushes in place of the stock ones on every map (the mod's own Dta\data3d.pbo). Forest blocks are Nogova's. Vehicle crews (and the Resistance's) still to do. |
| ✅ | Per weapon/optic sight textures | Drawn from the real sights (`GhostReconIronSights.cpp`): M16/M4 peep and post, AK notch and post, MP5 ring in ring, M249, MG3, M60, M9 three-dot, M1911; LAW and RPG-75 front sights with an aiming mark where the game's rocket falls at 200 m, Carl Gustav 3x and Fagot 10x telescopes, AT4, RPG-29 PGO-7-pattern scope. Stock weapons too (binnfig.bin). See [GHOST-RECON-IMPORT.md](GHOST-RECON-IMPORT.md). |
| 🔨 | Disposable LAW and RPG-75; reloadable Carl Gustav and Soviet AT launcher | Done: the LAW and RPG-75 are dropped once fired; the Carl Gustav is kept and reloaded (about 6 s with its loader beside the gunner, about 8 s alone, see Crew-served weapons below); launchers fire standing. Still to do: either an RPG-7 for the Soviet AT soldier or the Spigot kept as a wire-guided missile (it is command-guided already). |
| 🔨 | Weapon customization and remodels | Swappable optics and muzzle devices on mount points: Aimpoint (M68 CCO), Trijicon reflex, ACOG TA01 (Ghost Recon's accessories texture has unused ACOG artwork), suppressor (the SOPMOD M4's, taken off for now), each with its sight picture. Done: the attachment menu and per-combination classes for the M4/M16, AK-74, sniper rifles and M240, from the user's .blend files; bipods shown open or closed. Still to do: more weapons and remodels. |
| 🔨 | Squad radio voice lines from Ghost Recon, preferred over a Cold War Assault line when both fit | Done: squad members answer in three Ghost Recon voices (by slot): acknowledgements, "in position", unreachable, contact, under fire, enemy down, man down, wounded; the British special forces and the Russians get two recorded voices each when the mod folder has them (`voices_uk`, `voices_ru`), else the US and Ghost Recon's Russian voices. The player's man speaks his reports and orders too. The sentence-to-line table is in `AI/GhostReconVoiceLines.hpp`; lines come from `CfgGhostReconVoices` (the mod). To do: rules-of-engagement acknowledgements (`roe_*` lines are in the mod), mission start ("lock and load"). |
| ⬜ | Ghost Recon non-radio voice lines for friendlies and enemies (random and situational) | Same, plus triggers from combat state. |
| ✅ | T-72 with Ghost Recon's T-72 turret and gun | The stock model turned back into an editable MLOD (`MLOD::OdolToMlod`, `PoseidonTools model mlod`) with Ghost Recon's turret and gun in its outside LODs, turning about the stock turret and gun axes. Ghost Recon's shape with the stock roof (raised to it), the stock cupola, hatches, sight head and interior, Ghost Recon's cupola machine gun facing back on the stock cupola, the texture repainted in the stock green with its gradient and mottling. See [GHOST-RECON-IMPORT.md](GHOST-RECON-IMPORT.md), Vehicles. |
| ⬜ | Vehicle textures recoloured to the correct unit colours | Texture work plus `CfgVehicles` hiddenSelections. |

## Phase 5: Picture-in-picture scopes

| | Feature | Notes |
| --- | --- | --- |
| ✅ | Picture-in-picture scopes for scoped weapons (inverted approach) | Through a magnified scope (sniper zoom) the zoomed world is drawn at full resolution inside the scope circle; the unmagnified view around it is rendered first in a cheap pass (draw distance at most 500 m, no player model) which is shrunk to a quarter size, blurred and composited around the round scope ring, darker near the tube. The surroundings are the unmagnified (iron-sight, about life-size) view, so the scope image is exactly its magnification larger. Real period magnifications, not Ghost Recon's zooms: M24 10x (Leupold Mark 4 M3A), SVD 4x (PSO-1), SA80 4x (SUSAT); an ACOG would be 4x (`WeaponScopes` in the gr tool). `World::DrawScopeSurroundings`, `PoseidonGL33/EngineGL33_Scope.cpp`, `Man::Draw`. |
| ⬜ | PIP-light for unmagnified optics (Aimpoint, reflex) | Lens warp inside the sight's tube and a lighter blur outside it; the same field of view inside and out (a new composite mode for zoom 0.29 and up). |
| ✅ | Picture-in-picture night vision goggles; lens warp | With goggles on (first person or down the sights), the view is drawn twice like a scope's: first the same field of view with the goggles off (the naked eye at night), captured small and blurred, then the goggles' view inside a round tube, its edge darkening to black, the night around it. The West wears the AN/PVS-7B (third generation: more gain, a whiter green, light grain), East and Resistance older second-generation tubes (the stock tint, heavy grain); Ghost Recon has no goggle models, so they differ only in the picture. The tube's edge and grain are drawn by the engine (`DrawScopeBackground` with `tubeNoise`), not the stock overlay, whose clear area is oval. Scopes and goggles bend the image at the rim like a lens (barrel distortion, 6% at the edge, with a slight colour fringe). `World::DrawScopeSurroundings`, `Man::DrawNVOptics`, `PoseidonGL33/EngineGL33_Scope.cpp`. |
| ⬜ | Classic PIP | A second scene render into a texture, shown on a 3D scope model at the eye. Only if the inverted approach falls short. |

## Crew-served weapons

| | Feature | Notes |
| --- | --- | --- |
| ✅ | Carl Gustav with a loader | The assistant carries the rounds, stays at the gunner's right shoulder in his stance, loads while the gunner keeps it shouldered, and halves his sway. `AI/CrewServed*`. |
| ✅ | M2 team | Receiver, tripod, and barrel bag with ammunition carried by three men; "Set up M2" from the action menu or the map squad panel; the medium-mount GR_M2Medium with a seated gunner, barrel recoil, 100-round boxes and the assistant's faster belt change; "Pack up M2". The campaign's Delta team sets one up on a support-by-fire position. |
| ✅ | East static guns | NSV (12.7 mm) and AGS-17 (30 mm grenades, arming at 10-60 m) in the editor and the campaign's strongpoints. |
| ⬜ | TOW, AT-4 Spigot; the NSV and AGS carried in parts | New rows in `CrewServedModel.cpp`'s tables. |

## Dynamic campaign

| | Feature | Notes |
| --- | --- | --- |
| 🔨 | Campaign loop on Everon: generated war state, landing, strategic map with NATO symbols, generated assault and recon missions, results and intel saved back | First milestone. See [CAMPAIGN.md](CAMPAIGN.md). In: roster, requisition spending, the enemy's turn (counterattack, reinforce, give up) and the Defend mission. Next: morale. |
