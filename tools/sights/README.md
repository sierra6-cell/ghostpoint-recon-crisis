# Sight overlays

`make_sights.py` draws the aiming-down-sights overlays. Each one is drawn from the real optic's published dimensions, measured in mils. They are our own artwork, so they can live in this repository. No Bohemia, mod or Ghost Recon art is used.

```sh
python tools/sights/make_sights.py packages/sights   # needs Pillow
```

It writes one 32-bit TGA per sight (transparent where you see the world) and a `preview.png` contact sheet. Convert the TGAs to PAA with the texture tool, and point each weapon's optics at its sight.

| Sight | Weapons |
| --- | --- |
| `gr_sight_mildot` | M24 (Leupold Mark 4 10x mil-dot) |
| `gr_sight_pso1` | SVD (PSO-1, 4x) |
| `gr_sight_susat` | SA80 (SUSAT, 4x) |
| `gr_sight_pgo7` | RPG-29 (PGO-7 layout standing in for the PGO-29) |
| `gr_sight_m16a2` | M16A2, M4A1, M16/M203, M249 |
| `gr_sight_ak` | AK-47, AK-74, AKS-74U, AK-74/GP-25, RPK-74 |
| `gr_sight_mp5` | MP5A3, MP5SD |
| `gr_sight_pistol` | pistols |
| `gr_sight_at4` | AT4 |

The sources for each layout are in the script's docstring.
