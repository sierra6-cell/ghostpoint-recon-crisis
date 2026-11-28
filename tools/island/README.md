# gpisland: bigger islands

Python 3.10+ only, no packages to install. Run from this folder (`tools\island`):

```
python -m gpisland <command> ...
python -m unittest discover -s tests      # the tests (synthetic islands, no game data)
```

| Command | What it does |
|---|---|
| `inspect eden.wrp` | Format, grid, height range, texture and object counts. |
| `classify eden.wrp [--rules r.txt]` | Every model on the island, how many, and what `enlarge` will do with it (forest, tree, bush, road, bridge, building, fence, other). |
| `enlarge eden.wrp --config config.cpp --world Eden --name EdenXL -o out --preview` | Builds the island at twice the width (see below). Writes `edenxl.wrp`, `edenxl_cfgworlds.cpp`, `edenxl_report.txt` and, with `--preview`, `edenxl_preview.png`. |
| `buildings --tools T --models prefix=folder --config c.cpp -o buildings.tsv` | Catalogues the game's building models from extracted files: size, role, door, and whether soldiers can enter. See `docs/ISLAND-XL.md`. |
| `swaps eden.wrp --catalogue buildings.tsv -o swaps.txt` | Writes an editable table of enterable replacements for an island's buildings. |
| `heightmap-export edenxl.wrp h.png` | Heights as a 16-bit grayscale PNG, one pixel per grid point, north up. The height range is stored in the PNG. |
| `heightmap-import edenxl.wrp h.png -o edenxl.wrp` | Reads an edited PNG back. Every object keeps its height above the ground. Pass `--min/--max` if the editor dropped the range. |
| `preview edenxl.wrp out.png` | Top-down picture: relief, sea, buildings (red), roads (dark), woods (green). |

`--grid` (before the command) is the cell size in metres, CfgWorlds `LandGrid`, 50 on the stock islands.

## What `enlarge` does

The engine needs square, power-of-two grids, so 256 cells become 512 at the same 50 m: 12.8 km becomes 25.6 km, 4x the area.

- **Towns are moved whole.** The town list comes from CfgWorlds `Names` (from `--config`), plus `--anchors` files (`name, x, z[, radius]` per line) and the airfield (kept whole within `--airfield-radius` of `ilsPosition`, because the runway is ground texture and would otherwise come out twice as wide). A town's radius comes from its buildings. Names with fewer than 4 buildings nearby (hills, woods) are only moved. Towns stand on the stretched land, and the ground is evened out under any building that landed on a slope. Only the runway's ground is kept at its old size, blending into the land over 600 m.
- **Land between towns is stretched.** Heights are spline-upsampled. `--height-scale` makes hills taller, since stretched hills are otherwise half as steep. `--detail` adds a little relief so the slopes aren't glassy. Each ground texture cell becomes 2x2.
- **Ground textures are rebuilt from their corners** (`gpisland/ground.py`): stock border tiles are named for their four corner types, so each border is drawn once at the new size. Runway pieces exist only in the kept airfield.
- **Woods are copied onto the 2x2 cells**, so they stay as dense as before, and each forest block is sheared to the slope of its new ground. Single trees and bushes get some jitter and a random turn.
- **Roads outside towns are re-laid (`gpisland/roads.py`).** Town streets move with their towns and crossings move like other objects. Each run of road between them gets a new chain of stock pieces along its doubled centreline, in the original road type. The pieces join where the engine joins them (connection points from the models' memory points, within 1 m), and a leftover gap at the far end is spread over all the joints. Trees and bushes are kept 5 m off the new roads. A chain that can't be laid is listed in the report and falls back to doubled straights and moved curves.
- **Everything else outside towns is moved to twice its position.**
- **With `--catalogue`:** non-enterable buildings are swapped per the `--swaps` table (same footprint, door to the road). Each town grows by `--growth` (0.75) with new streets joined to its roads by real junction pieces, and lots with fences and fruit trees. Farm hamlets of 3 to 8 buildings go along the country roads, on flat open ground, every 1.5 to 3 km, each with a `Names` entry.
- Objects keep their ids. Copies and re-laid road pieces get new ids above the old maximum.

## Model names

The rules in `gpisland/classify.py` guess from the stock Czech model names (`les*` woods, `asfaltka*`/`cesta*` roads, `dum*` houses...). Check `classify` on the real island first. A rules file takes lines `kind regex` (first match wins) to correct it.

Formats read: RVW v2/v3/v4 and OPRW v2/v3, which covers everything the engine reads. Format written: RVW v4, the one the engine's own `Landscape::SaveData` writes.

## Editing objects by hand (Blender)

Move, turn, delete or add objects on the built island in Blender. The changes go into an
edits file, which every rebuild applies last, so they survive rebuilds.

The edits file lives outside git, e.g. `packages\islands\edenxl_edits.json` in the repository.
Add `--edits packages\islands\edenxl_edits.json` to the `enlarge` command and the edits are
applied after everything else. An edit names its object by id, model and position; if a
rebuild moved that object a little or changed its id, it is still found (nearest of the
same model within 4 m). Edits that match nothing any more are listed in the report.

**1. Open an area in Blender** (from `tools\island`, with Blender's Python as before):

```
python -m gpisland blender-export ..\..\packages\GhostRecon\islands\edenxl.wrp --at 8583 10647 --size 600 -o area.blend --edits ..\..\packages\islands\edenxl_edits.json --game ..\..\packages\CWA --catalogue <out>\buildings.tsv
```

`--at` is the area's centre (metres east, metres north: the town coordinates in the
report), `--size` its side. This takes a minute or two, then open `area.blend` in Blender.

- `Island ground` is the terrain, one face per 50 m square (it is locked in place).
- `Island area` holds the island's objects, each one the game's real model (a wire box if
  a model can't be read). Bushes are left out.
- `Island library`, just north of the area, has one of every model in the area and every
  house in the catalogue. Shift+D one of them to add a new object, then move it into place.
- The area is at its real position, kilometres from Blender's origin: press Home in the 3D
  view to see it all.

Move (G), rotate about the vertical (R Z), delete (X) or duplicate (Shift+D) objects. Only
turn about the vertical; tilting is kept but looks odd. Height doesn't matter much: on
load the game drops anything above the ground onto it.

**Ground types and heights** (add-on only): each 50 m square of `Island ground` shows its
ground type (Solid shading shows colours; Material Preview, Z, shows the game's textures).
Select the ground, press Tab, switch to face select (3), and click or box-select squares.
Then pick a **Ground type** in the Island tab and press **Paint selected squares**. The
list has the island's base types (grass, forest floor, sand, rock and so on), plus a field,
Morton's paving and the concrete slabs. In vertex select (1) you can also move grid points
up or down (G Z) to shape the land; objects there keep their height above it. **Save
edits** stores both: `ground` for squares, `heights` for grid points. On the rebuild,
painted base types get proper border tiles to their neighbours. A field, paving or slabs
square has no borders: it is a texture of its own.

**2. Save the edits**: `python -m gpisland blender-import area.blend` (it writes to the
edits file the area was made for), or, with the add-on below, press **Save edits**.
Saving again from the same session replaces that session's additions, so it is safe to
save as often as you like.

**3. Rebuild** the island with `--edits` and install it (`gpisland install`, below).

### Installing Everon XL

`gpisland install` puts the island in a mod (never the game folder): `islands\edenxl.wrp`,
`islands\EdenXL.cpp` and `islands\zaklady\` (the foundation models), merges the config
into the mod's `bin\config.bin` and writes the campaign mission. The campaign and graphics
mods load the island from their own `packages\GhostRecon\islands` too: name each with
`--also` and it gets the same three files, its config untouched (its own `gr mod` merges
`islands\*.cpp`). The install refuses to run while any `PoseidonTools gr mod` rebuild is
running.

```
python -m gpisland install <out>\edenxl.wrp --config <out>\edenxl_cfgworlds.cpp ^
  --mod <weapons checkout>\packages\GhostRecon --tools <weapons checkout>\dist\x64-win-rwdi\PoseidonTools.exe ^
  --also <campaign worktree>\packages\GhostRecon --also <graphics worktree>\packages\GhostRecon
```

**The add-on** (buttons instead of commands): in Blender, Edit > Preferences > Add-ons >
Install from Disk, pick `tools\island\blender\gpisland_edit.py` and tick it. The sidebar
(N) of the 3D view then has an **Island** tab: set the island file, the edits file, the
game folder (`packages\CWA`), the repository folder, the area's centre and size, and press
**Load island area**, edit, then **Save edits**. The repository folder is needed for the
model importer (`apps\tools\BlenderAddon`) and its `dist\x64-win-rwdi\PoseidonFormats.dll`.

## Objects placed in an editor mission

Objects you place as empty objects in a mission on the big island (houses, walls, props:
anything whose class is a building or a thing, not vehicles or units) can be added to the
island the same way:

```
python -m gpisland mission-import <mission folder> --edits ..\..\packages\islands\edenxl_edits.json --config <out>\config.cpp --config <addon config.txt>...
```

The configs are the game's and the addons' as text (`buildings` uses the same ones) and
tell which model each class is. Units, waypoints and triggers are left alone. Importing
the same mission again replaces what it added before. Then rebuild with `--edits`.
