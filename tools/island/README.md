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
