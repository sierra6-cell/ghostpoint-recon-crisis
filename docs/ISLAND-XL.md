# Everon XL: a twice-as-wide island for the campaign

Goal: room for vehicles, logistics and aircraft. Bigger towns, more roads, hamlets between towns and more strategic points. The stock Everon stays as it is for the stock campaign and missions, which refer to its object ids. The big island is a separate world, `EdenXL`.

## Engine limits (checked in the code)

- `Landscape::Dim`: islands are square, and the grid is a power of two. The heightmap grid equals the object/texture grid (asserted). Cell size is CfgWorlds `LandGrid`. Stock islands are 256 cells of 50 m (12.8 km). The next size is 512 (25.6 km, 4x the area). Three times the width is impossible at 50 m. 1024 is 51 km.
- AI path planning is built at run time from the grid (`PathPlanner`, `FieldsRange = LandRange / 8`). There is no baked navigation data.
- At most 512 ground textures. Heights are stored in 4.5 cm steps (±1474 m). The view distance setting caps at 5 km (`GameSettingsConfig::kMaxViewDistance`).
- RVW4 object positions are absolute, so changing `LandGrid` alone would stretch the hills but leave every object where it was.
- The campaign reads town positions from `Names` and finds strategic points by building model. Its map uses `LandSize`. Nothing in it assumes 12.8 km. (`coefAa11` in the AI radio is a 128 m report square, not the map size.)

## Plan

1. **Scale test (built, not yet tried in game).** `tools/island` (`gpisland enlarge`) makes `edenxl.wrp` and its CfgWorlds class: towns and the airfield moved whole, land, fields and woods stretched, country roads re-laid.
2. **Island build tools.** Heightmap PNG round trip: built. Still to come: ground texture map round trip, object placement export/import for Blender, and a `gr mod` step that installs the island and the campaign template mission.
3. **Roads and woods.** Roads: built (`gpisland/roads.py`), stock pieces laid in continuous chains between towns and crossings. Still to come: filling woods from the texture map.
4. **Towns, hamlets, strategic points.** Built (`gpisland/settle.py`): non-enterable buildings swapped for enterable ones, towns grown with new streets and lots, and farm hamlets with their own `Names` entries, which the campaign picks up as small sites. Still to come: new sites (bridges, depots, radar, quarries).
5. **Campaign retune** for the distances: the 700 m front gate, 3 km high-ground reveal, 2 km sniper hill, helicopter insertion ranges, and transport between objectives.

## Steps on the PC (step 1)

Checked on the real Everon with the tool only. The island has not been loaded in the game yet.

1. Everon is the loose file `Worlds\eden.wrp` in the CWA folder (OPRW v2). Run `python -m gpisland inspect eden.wrp`.
2. Get the config as text: `Tools config debin <CWA>\bin\config.bin -o config.cpp`.
3. `python -m gpisland classify eden.wrp > classes.txt`, and check that houses, roads and woods were recognised. Fix anything misread with a rules file.
4. `python -m gpisland enlarge eden.wrp --config config.cpp --world Eden --name EdenXL -o out --preview`. Look at `out\edenxl_preview.png` and `out\edenxl_report.txt` (towns found, radii, what happened to each kind of object).
5. Install: `python -m gpisland install out\edenxl.wrp --config out\edenxl_cfgworlds.cpp --mod <mod> --tools PoseidonTools.exe`. Everything goes in the mod, so the game folder is not touched. It copies the island to `<mod>\islands\`, merges its config into the mod's `bin\config.bin` (keeping the old one as `config.bin.before-edenxl`), and writes the mission `gp_campaign.EdenXL`. `gr mod` merges every `.cpp` in `<mod>\islands\` into the `bin\config.bin` it writes, so the island survives a rebuild. The campaign keeps a separate save per island (`campaign\EdenXL.gpc`).

## Empty land

`--city` builds a city (`gpisland/country.py`) on the flattest empty 2 km of land, away from towns: a main road joined to the network at both ends where it can, side streets off it on junction pieces, up to 300 enterable buildings filled from the middle out, a town hall and a church. Its `Names` entry (`City01`) makes it a campaign site. The campaign makes the biggest town the capital, so the city becomes it; `--keep-capital "Saint Phillippe"` keeps that town the capital instead (it gets `type="NameCityCapital"` and the city `NameCity`).

Bellerive is laid out round a main square beside its main road: the ground there is levelled and paved in the Resistance concrete slabs (`o\beton.pac`; the game has no cobblestone ground texture), with a fountain, benches and street lamps; arcaded houses (`dum_podloubi`, made to stand in a row) wall to wall along its back, the town hall at one end, the church and the pub (benches behind it) at the other, stone walls behind them. Town houses are near the square, farms on the edge, two streets of flats, streets off the main road at both ends of the square, a hospital with a fuel station on its own street, and a factory with sheds, a repair yard and the fire station on another. Bigger towns get a radio mast on high ground nearby.

New streets get power poles, street lamps (`lampazel`, which the engine lights at night: there are no window lights), trees and a give-way sign at the junction. Two dead ends within 45 m of each other are joined into one road. Buildings are set with their base on the lowest ground under them, using how high each model's origin stands above flat ground where the stock islands place it (`gpisland offsets buildings.tsv eden.wrp noe.wrp`). Corner forest blocks keep one straight diagonal edge when copied.

`--town-growth "Saint Phillippe=1.2"` gives one town its own growth (and more new streets) in place of `--growth`.

`--farms N` puts up to N farmsteads on flat empty land, each on a dirt lane from the nearest road, with blocks of the stock field texture round it.

## Buildings

A placed building is a real AI building only if its model has the `house` or `church` class property, a `CfgVehicles` class names exactly that model, and its Paths LOD has `In` and `Pos` points. Otherwise soldiers can't enter it.

To rebuild with buildings, extract the road and building models (`Tools pbo extract`, from `DTA\Data3D.pbo` and `AddOns\O.pbo`) and the addon configs (as text, with `Tools config debin`) to a folder outside the repository, then:

1. `python -m gpisland buildings --tools PoseidonTools.exe --models "o\hous=<folder>" --models "data3d=<folder>" --config config.cpp --config <addon config.txt>... -o buildings.tsv`
2. `python -m gpisland swaps eden.wrp --catalogue buildings.tsv -o swaps.txt`. Edit the table as you like.
3. Add `--catalogue buildings.tsv --swaps swaps.txt` to `enlarge`. `--growth` sets how many new buildings each town gets per existing one.

Models the campaign finds by name (hospital, fuel stations, castle, repair centre, watchtower, pier) and ruins and churches are never swapped.

## Known rough edges of the scale test

- A road leaving a town can run straight across the empty band around it, where the stretched land has no objects.
- New buildings are checked on the map only: footprints, ground slope and door direction. How they look and how the AI uses them needs the game.
- Road pieces are not fitted to the ground. Stock pieces are flat and sit up to 6 m off it, because the models are drawn on the terrain surface, so the heightmap is not flattened under them.
- Towns stand on the stretched land, so a town's hill is half as steep as before. Only the runway keeps its old ground, in a circle round the strip.
- Some swapped or hamlet buildings look out of place, such as a military vehicle shed on a farm. Low priority: edit `swaps.txt` and the role lists.
- The Saint Pierre castle is close to the town. Later: move it further out with denser forest between.
- Sea patches with a straight edge: the engine drew no sea bed under a 400 m terrain segment that was all deeper than 5.25 m (`LandscapeRender.cpp`, `_onlyWater`), so the water looked different there than over a segment with any shallower ground. The weapons branch now draws the sea bed under every segment on the map.
- Lone buildings, fences and bridges outside towns are moved but not rotated or re-fitted. Bridges will probably miss their rivers' new banks.
- The airfield's objects are kept whole within 1.2 km of the ILS point.
