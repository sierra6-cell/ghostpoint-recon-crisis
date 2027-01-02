"""gpisland: build bigger islands for Ghostpoint Recon Crisis.

    python -m gpisland inspect   eden.wrp
    python -m gpisland classify  eden.wrp [--rules rules.txt]
    python -m gpisland enlarge   eden.wrp --config config.cpp --world Eden --name EdenXL -o out\\
    python -m gpisland heightmap-export edenxl.wrp edenxl_height.png
    python -m gpisland heightmap-import edenxl.wrp edenxl_height.png -o edenxl.wrp
    python -m gpisland preview   edenxl.wrp edenxl.png
"""

from __future__ import annotations

import argparse
import sys
from collections import Counter
import subprocess
from pathlib import Path

from . import catalogue, config, edits, heightmap, install, preview, settle, world_config, wrp
from .classify import Classifier, load_rules
from .enlarge import Options, enlarge


def _classifier(args) -> Classifier:
    return Classifier(load_rules(args.rules) if getattr(args, "rules", None) else None)


def cmd_inspect(args) -> int:
    isl = wrp.read(args.input, args.grid)
    hs = isl.heights
    print(f"Format:   {isl.source_format}")
    print(f"Grid:     {isl.grid} x {isl.grid} cells, {isl.grid * args.grid / 1000:.1f} km across at {args.grid:g} m")
    print(f"Heights:  {min(hs):.1f} .. {max(hs):.1f} m")
    print(f"Textures: {sum(1 for t in isl.textures if t)}")
    print(f"Objects:  {len(isl.objects)} (max id {isl.max_object_id()})")
    return 0


def cmd_classify(args) -> int:
    isl = wrp.read(args.input, args.grid)
    cls = _classifier(args)
    counts = Counter(cls.base(o.name) for o in isl.objects)
    rows = sorted(counts.items(), key=lambda kv: (cls.kind(kv[0]), -kv[1]))
    for name, n in rows:
        print(f"{cls.kind(name):9} {n:7}  {name}")
    totals = Counter()
    for name, n in counts.items():
        totals[cls.kind(name)] += n
    print("\n" + ", ".join(f"{k} {v}" for k, v in sorted(totals.items())), file=sys.stderr)
    return 0


def cmd_enlarge(args) -> int:
    isl = wrp.read(args.input, args.grid)
    world_cls = None
    anchors = []
    if args.config:
        root = config.parse(Path(args.config).read_text(encoding="latin-1"))
        world_cls = world_config.find_world(root, args.world)
        anchors = world_config.anchors_from_names(world_cls)
        if args.airfield_radius > 0:
            a = world_config.airfield_anchor(world_cls, args.airfield_radius)
            if a:
                anchors.append(a)
    for path in args.anchors or []:
        anchors += world_config.load_anchor_file(path)
    if not anchors:
        print("warning: no towns given (--config or --anchors): everything is stretched", file=sys.stderr)
    opt = Options(
        land_grid=args.grid,
        height_scale=args.height_scale,
        detail=args.detail,
        seed=args.seed,
        blend=args.blend,
    )
    if args.catalogue:
        opt.catalogue = catalogue.load(args.catalogue)
        opt.swaps = settle.load_swaps(args.swaps) if args.swaps else {}
        town_growth = {}
        for item in args.town_growth or []:
            name, _, value = item.rpartition("=")
            town_growth[name.strip().lower()] = float(value)
        opt.settle = settle.SettleOptions(
            growth=args.growth, seed=args.seed, city=args.city, farms=args.farms, keep_capital=args.keep_capital,
            town_growth=town_growth,
        )
    stock_models: dict[int, list[str]] = {}  # each stock object's model before any swap (ids repeat)
    for o in isl.objects:
        stock_models.setdefault(o.id, []).append(o.name)
    big, blocks, report = enlarge(isl, anchors, opt, _classifier(args))
    touched, added = set(), set()
    if args.edits:
        place = edits.placer(big, opt.catalogue if args.catalogue else None, args.grid)
        applied = edits.apply(big, edits.load(args.edits), args.grid, place)
        touched, added = applied.touched, applied.added_ids
        print(applied.text())
    if args.catalogue:
        import random

        from . import finish

        print(finish.finish(big, _classifier(args), opt.catalogue, args.grid, random.Random(args.seed + 1),
                            touched, added).text())
        if not args.no_military:
            from . import military

            places = []  # the named places the campaign makes sites of, where they end up
            if world_cls is not None and world_cls.get("Names") is not None:
                from .enlarge import transform_point

                for c in world_cls.get("Names").entries.values():
                    pos = c.get("position") if isinstance(c, config.ConfigClass) else None
                    if pos and len(pos) >= 2:
                        places.append(transform_point(blocks, float(pos[0]), float(pos[1])))
            if report.settle:
                places += [(h.x, h.z) for h in report.settle.hamlets]
                if report.settle.city is not None:
                    places.append((report.settle.city.x, report.settle.city.z))
            print(military.militarise(big, _classifier(args), opt.catalogue, stock_models, touched | added,
                                      opt.settle, args.grid, places).text())
    keep = None
    if args.catalogue and not args.no_foundations:
        from . import foundation

        kept_before = {m.lower() for m, fix in catalogue.HEIGHT_FIX.items() if fix > 0}
        for line in foundation.level_ground(big, opt.catalogue, args.grid):
            print("Level ground:", line)
        hand = Path(args.hand_foundations) if args.hand_foundations else None
        if hand is not None and hand.is_dir() and any(hand.glob("*.blend")):
            _export_hand_foundations(hand, args)
        seated = foundation.seat(big, _classifier(args), opt.catalogue, args.grid, kept_before, Path(args.output),
                                 steps=not args.no_door_steps, hand_dir=hand)
        print(seated.text())
        for line in seated.high_doors[:20]:
            print("  door high above the ground:", line)
        # the whole list, for checking in game (the log keeps the first 20)
        (Path(args.output) / "high_doors.txt").write_text("".join(f"{line}\n" for line in seated.high_doors),
                                                         encoding="utf-8")
        keep = foundation.keep_list(big, _classifier(args), opt.catalogue)
    from . import ground as groundlib

    sea = groundlib.sea_floor(big)
    painted = set()
    if args.edits:
        for key in edits.load(args.edits).get("ground", {}):
            i, j = (int(v) for v in key.split(","))
            painted.add(j * big.grid + i)
    if args.catalogue and (args.paving_gravel or args.tidy_fields):
        from . import tidy

        # towns whose stock ground had paving of their own keep it
        n0 = isl.grid
        stock_paving = [((i % n0 + 0.5) * args.grid, (i // n0 + 0.5) * args.grid)
                        for i, t in enumerate(isl.tex) if groundlib.stem(isl.textures[t]) == tidy.PAVING]
        keep_near = [(b.new_x, b.new_z, b.radius or 0.0) for b in blocks
                     if any((x - b.x) ** 2 + (z - b.z) ** 2 <= (b.radius or 0.0) ** 2 for x, z in stock_paving)]
        print(tidy.tidy(big, _classifier(args), opt.catalogue, args.grid, painted, keep_near,
                        args.paving_gravel, args.tidy_fields).text())
    overridden = sorted(painted.intersection(sea))
    print(f"Sea floor: {len(sea)} cells more than {-groundlib.SEABED_BELOW} m under the sea given the sea floor texture"
          + (f"; {len(overridden)} of them hand-painted: " + ", ".join(f"{i % big.grid},{i // big.grid}" for i in overridden)
             if overridden else "; no hand-painted squares among them"))
    from . import forest

    bare = set()  # cells where a hand edit took a forest block out
    if args.edits:
        for e in edits.load(args.edits).get("objects", {}).values():
            if e.get("deleted") and e.get("model", "").lower() in forest.CENTRES and e.get("was"):
                bare.add((int(e["was"][0] // args.grid), int(e["was"][1] // args.grid)))
    print(forest.relay(big, _classifier(args), opt.catalogue if args.catalogue else {}, args.grid, bare).text())
    renumbered = big.unique_ids()
    if renumbered:
        print(f"Object ids used twice (as on stock Everon): {renumbered} given new ids")
    out = Path(args.output)
    out.mkdir(parents=True, exist_ok=True)
    wrp_path = out / f"{args.name.lower()}.wrp"
    wrp.write(big, wrp_path)
    print(f"Wrote {wrp_path}: {big.grid} x {big.grid} cells, {len(big.objects)} objects")
    if world_cls is not None:
        hamlets = report.settle.hamlets if report.settle else ()
        city = report.settle.city if report.settle else None
        text, changed = world_config.new_world_class(
            world_cls, args.name, blocks, args.description or f"{world_cls.get('description') or args.world} XL", hamlets,
            city, args.keep_capital if city else None, keep,
        )
        cfg_path = out / f"{args.name.lower()}_cfgworlds.cpp"
        cfg_path.write_text(text, encoding="latin-1")
        print(f"Wrote {cfg_path} (moved: {', '.join(changed) or 'nothing'})")
    rep_path = out / f"{args.name.lower()}_report.txt"
    rep_path.write_text(report.text() + "\n", encoding="utf-8")
    print(report.text())
    if args.preview:
        pv = out / f"{args.name.lower()}_preview.png"
        preview.render(big, pv, args.grid, args.preview_size, [(b.new_x, b.new_z, b.radius) for b in blocks])
        print(f"Wrote {pv}")
    return 0


def cmd_buildings(args) -> int:
    roots = dict(pair.split("=", 1) for pair in args.models)
    texts = [Path(c).read_text(encoding="latin-1") for c in args.config]
    items = catalogue.build(args.tools, roots, texts)
    catalogue.save(items, args.output)
    print(f"Wrote {args.output}: {len(items)} models, {sum(b.enterable for b in items)} enterable")
    return 0


def _export_hand_foundations(folder: Path, args) -> None:
    """Yev's foundation blends -> p3d next to them (only those newer than their p3d)."""
    script = Path(__file__).resolve().parent.parent / "blender" / "foundations.py"
    repo = args.repo or str(Path(__file__).resolve().parents[3])
    cmd = [args.blender, "-b", "--python", str(script), "--", "export", "--dir", str(folder), "--repo", repo]
    done = subprocess.run(cmd, capture_output=True, text=True)
    for line in (done.stdout or "").splitlines():
        if line.startswith("[foundations]"):
            print(line)
    text = (done.stdout or "") + (done.stderr or "")
    if done.returncode != 0 or "Traceback" in text:  # Blender exits 0 when its script fails
        print(f"Exporting the hand-made foundations failed ({done.returncode}): {text[text.find('Traceback'):][:800]}")


def cmd_offsets(args) -> int:
    items = catalogue.load(args.catalogue)
    n = catalogue.ground_offsets(items, [wrp.read(p, args.grid) for p in args.islands], args.grid)
    catalogue.save(sorted(items.values(), key=lambda b: (b.role, b.model)), args.catalogue)
    print(f"Wrote {args.catalogue}: ground offsets for {n} models")
    return 0


def cmd_centres(args) -> int:
    """Each catalogued model's bounding centre, read with the game's own model reader."""
    import ctypes
    import os
    import sys
    import tempfile

    sys.path.insert(0, str(Path(args.repo) / "apps" / "tools" / "BlenderAddon" / "io_import_p3d"))
    dll_path = Path(args.repo) / "dist" / "x64-win-rwdi" / "PoseidonFormats.dll"
    if dll_path.is_file():
        os.environ.setdefault("POSEIDON_FORMATS_DLL", str(dll_path))
    import p3d_lib

    p3d_lib.load()
    p3d_lib.vfs_mount(args.game)
    dll = p3d_lib.get()
    tmp = Path(tempfile.mkdtemp(prefix="gp_centres_")) / "model.p3d"

    def read(model: str):
        size = dll.pf_vfs_read(model.encode(), None, 0)
        if size <= 0:
            return None
        buf = (ctypes.c_uint8 * size)()
        dll.pf_vfs_read(model.encode(), buf, size)
        tmp.write_bytes(bytes(buf))
        m = p3d_lib.P3DModel(str(tmp))
        try:
            return m.bounding_center(), m.get_vertices(0)
        finally:
            m.close()

    items = catalogue.load(args.catalogue)
    n = catalogue.centres(items, read)
    catalogue.save(sorted(items.values(), key=lambda b: (b.role, b.model)), args.catalogue)
    print(f"Wrote {args.catalogue}: model centres for {n} of {len(items)} models")
    return 0


def cmd_swaps(args) -> int:
    isl = wrp.read(args.input, args.grid)
    cls = _classifier(args)
    placed = Counter(o.name.lower() for o in isl.objects if cls.kind(o.name) == "building")
    table, skipped = settle.auto_swaps(catalogue.load(args.catalogue), placed)
    settle.save_swaps(table, skipped, args.output)
    print(f"Wrote {args.output}: {len(table)} models swapped, {len(skipped)} left as they are")
    return 0


def cmd_install(args) -> int:
    for line in install.install(args.wrp, args.config, args.mod, args.tools, args.name, also=args.also):
        print(line)
    return 0


BLENDER = r"C:\Program Files (x86)\Steam\steamapps\common\Blender\blender.exe"
EDITOR = Path(__file__).resolve().parent.parent / "blender" / "gpisland_edit.py"
REPO = Path(__file__).resolve().parents[3]


def _blender(args, blend: str | None, script_args: list[str]) -> int:
    import subprocess

    cmd = [args.blender, "-b"] + ([blend] if blend else ["--factory-startup"]) + ["--python", str(EDITOR), "--"] + script_args
    return subprocess.run(cmd).returncode


def cmd_blender_export(args) -> int:
    return _blender(args, None, [
        "export", "--island", str(Path(args.island).resolve()), "--at", str(args.at[0]), str(args.at[1]),
        "--size", str(args.size), "--out", str(Path(args.out).resolve()), "--edits", str(Path(args.edits).resolve()),
        "--game", args.game, "--catalogue", str(Path(args.catalogue).resolve()) if args.catalogue else "", "--repo", str(REPO),
    ])


def cmd_blender_import(args) -> int:
    extra = ["--edits", str(Path(args.edits).resolve())] if args.edits else []
    if args.script:
        extra += ["--script", str(Path(args.script).resolve())]
    return _blender(args, str(Path(args.blend).resolve()), ["save"] + extra)


def cmd_mission_import(args) -> int:
    data = edits.load(args.edits)
    texts = [Path(c).read_text(encoding="latin-1") for c in args.config]
    n, skipped = edits.import_mission(data, args.mission, texts)
    edits.save(data, args.edits)
    print(f"Wrote {args.edits}: {n} objects from {args.mission}" + (f"; not static, left out: {', '.join(skipped)}" if skipped else ""))
    return 0


def cmd_hexport(args) -> int:
    isl = wrp.read(args.input, args.grid)
    lo, hi = heightmap.export_png(isl, args.png, args.min, args.max)
    print(f"Wrote {args.png}: {isl.grid} x {isl.grid}, {lo:.2f} .. {hi:.2f} m")
    return 0


def cmd_himport(args) -> int:
    isl = wrp.read(args.input, args.grid)
    heightmap.import_png(isl, args.png, args.grid, args.min, args.max)
    wrp.write(isl, args.output)
    print(f"Wrote {args.output}")
    return 0


def cmd_preview(args) -> int:
    isl = wrp.read(args.input, args.grid)
    preview.render(isl, args.png, args.grid, args.size, cls=_classifier(args))
    print(f"Wrote {args.png}")
    return 0


def cmd_vegcheck(args) -> int:
    from . import vegcheck

    isl = wrp.read(args.input, args.grid)
    places = []
    if args.config:
        root = config.parse(Path(args.config).read_text(encoding="latin-1"))
        world_cls = world_config.find_world(root, args.world)
        places = [(a.name, a.x, a.z) for a in world_config.anchors_from_names(world_cls)]
    c = vegcheck.check(isl, _classifier(args), args.grid, args.tilt)
    print(c.text(places, args.limit, args.tilt, args.top))
    return 0


def main(argv=None) -> int:
    p = argparse.ArgumentParser(prog="gpisland", description="Build bigger islands for Ghostpoint Recon Crisis")
    p.add_argument("--grid", type=float, default=50.0, help="cell size in metres (CfgWorlds LandGrid, default 50)")
    sub = p.add_subparsers(dest="cmd", required=True)

    s = sub.add_parser("inspect", help="summarise an island file")
    s.add_argument("input")
    s.set_defaults(func=cmd_inspect)

    s = sub.add_parser("classify", help="list every model and how enlarge treats it")
    s.add_argument("input")
    s.add_argument("--rules", help="classification rules file (see classify.py)")
    s.set_defaults(func=cmd_classify)

    s = sub.add_parser("enlarge", help="double the island's width (4x area)")
    s.add_argument("input")
    s.add_argument("--config", help="text config with the island's CfgWorlds class (Tools config debin)")
    s.add_argument("--world", default="Eden", help="CfgWorlds class of the input island")
    s.add_argument("--name", default="EdenXL", help="CfgWorlds class / file name of the new island")
    s.add_argument("--description", help="name shown in the game")
    s.add_argument("--anchors", action="append", help="extra places to move whole: lines 'name, x, z[, radius]'")
    s.add_argument("--airfield-radius", type=float, default=1200.0, help="keep this much around the ILS point whole (0: off)")
    s.add_argument("--height-scale", type=float, default=1.0, help="make land this many times taller")
    s.add_argument("--detail", type=float, default=1.5, help="metres of small-scale relief added to stretched land")
    s.add_argument("--blend", type=float, default=150.0, help="metres over which a town's ground texture gives way to the stretched land's")
    s.add_argument("--catalogue", help="building catalogue (gpisland buildings): swap buildings, grow towns, add hamlets")
    s.add_argument("--swaps", help="old model / enterable replacement table (gpisland swaps)")
    s.add_argument("--growth", type=float, default=0.75, help="new buildings per existing building in a town")
    s.add_argument("--city", action="store_true", help="build a city on the biggest flat empty land")
    s.add_argument("--farms", type=int, default=0, help="farms with fields to put on empty farmland")
    s.add_argument("--keep-capital", help="a town (its Names name) that stays the campaign's capital over the new city")
    s.add_argument("--town-growth", action="append", help="one town's own growth, e.g. \"Saint Phillippe=1.2\" (repeatable)")
    s.add_argument("--edits", help="hand edits to apply last (gpisland blender-import, mission-import)")
    s.add_argument("--hand-foundations", help="folder of hand-made foundation blends/p3d (<model>.blend, <model>.p3d)")
    s.add_argument("--blender", default=r"C:\Program Files (x86)\Steam\steamapps\common\Blender\blender.exe",
                   help="Blender, to export hand-made foundation blends")
    s.add_argument("--repo", default="", help="the repository (for the model reader); default: the one this tool is in")
    s.add_argument("--paving-gravel", action="store_true",
                   help="generated town paving becomes gravel, which blends into grass (stock towns keep theirs)")
    s.add_argument("--no-military", action="store_true",
                   help="leave military buildings and fences where the builders put them (no bases built out)")
    s.add_argument("--tidy-fields", action="store_true",
                   help="fields as fewer, larger blocks round each farm, none under a road")
    s.add_argument("--no-door-steps", action="store_true",
                   help="no concrete steps down from doors the foundations leave more than 0.6 m above the ground")
    s.add_argument("--no-foundations", action="store_true",
                   help="leave buildings where the game drops them, without levelling them on foundations")
    s.add_argument("--seed", type=int, default=1)
    s.add_argument("--rules", help="classification rules file")
    s.add_argument("--preview", action="store_true", help="also draw a preview PNG")
    s.add_argument("--preview-size", type=int, default=1024)
    s.add_argument("-o", "--output", default=".", help="output folder")
    s.set_defaults(func=cmd_enlarge)

    s = sub.add_parser("buildings", help="catalogue the game's building models")
    s.add_argument("--tools", required=True, help="path of PoseidonTools.exe")
    s.add_argument("--models", action="append", required=True, help="game prefix=folder of extracted .p3d, e.g. o\\hous=out\\hous")
    s.add_argument("--config", action="append", required=True, help="a config as text, with CfgVehicles (repeatable)")
    s.add_argument("-o", "--output", required=True)
    s.set_defaults(func=cmd_buildings)

    s = sub.add_parser("offsets", help="measure how high each catalogued model stands, from stock islands")
    s.add_argument("catalogue")
    s.add_argument("islands", nargs="+", help="stock island files that place the models (eden.wrp, noe.wrp)")
    s.set_defaults(func=cmd_offsets)

    s = sub.add_parser("centres", help="read each catalogued model's bounding centre (needs the game's model reader)")
    s.add_argument("catalogue")
    s.add_argument("--game", required=True, help="game folder with the model archives (packages/CWA)")
    s.add_argument("--repo", required=True, help="this repository (for the model reader and its DLL)")
    s.set_defaults(func=cmd_centres)

    s = sub.add_parser("swaps", help="write an editable table of building swaps for an island")
    s.add_argument("input")
    s.add_argument("--catalogue", required=True)
    s.add_argument("-o", "--output", required=True)
    s.set_defaults(func=cmd_swaps)

    s = sub.add_parser("install", help="add the island to a mod, for a test (the game folder is not touched)")
    s.add_argument("wrp")
    s.add_argument("--config", required=True, help="the island's CfgWorlds text (edenxl_cfgworlds.cpp)")
    s.add_argument("--mod", required=True, help="the mod folder")
    s.add_argument("--tools", required=True, help="path of PoseidonTools.exe")
    s.add_argument("--name", default="EdenXL")
    s.add_argument("--also", action="append", default=[], metavar="MOD",
                   help="another mod folder that loads the island from its own islands folder (the campaign "
                        "and graphics mods): the .wrp, <World>.cpp and zaklady are copied, its config is not "
                        "touched (its own gr mod merges the .cpp); repeat for each")
    s.set_defaults(func=cmd_install)

    s = sub.add_parser("blender-export", help="write a .blend of an area of the island to edit")
    s.add_argument("island")
    s.add_argument("--at", nargs=2, type=float, required=True, metavar=("X", "Z"), help="the area's centre, metres east and north")
    s.add_argument("--size", type=float, default=600.0, help="the area's side, metres")
    s.add_argument("-o", "--out", required=True, help="the .blend to write")
    s.add_argument("--edits", required=True, help="the edits file the .blend saves to")
    s.add_argument("--game", default="", help="the game folder, to show the real models (else boxes)")
    s.add_argument("--catalogue", default="", help="building catalogue, for box sizes")
    s.add_argument("--blender", default=BLENDER)
    s.set_defaults(func=cmd_blender_export)

    s = sub.add_parser("blender-import", help="save the edits made in a .blend from blender-export")
    s.add_argument("blend")
    s.add_argument("--edits", help="edits file (default: the one the .blend was made for)")
    s.add_argument("--script", help=argparse.SUPPRESS)
    s.add_argument("--blender", default=BLENDER)
    s.set_defaults(func=cmd_blender_import)

    s = sub.add_parser("mission-import", help="add the objects an editor mission placed to the edits file")
    s.add_argument("mission", help="mission folder or mission.sqm")
    s.add_argument("--edits", required=True)
    s.add_argument("--config", action="append", required=True, help="configs as text with CfgVehicles (repeatable)")
    s.set_defaults(func=cmd_mission_import)

    s = sub.add_parser("heightmap-export", help="write the heights as a 16-bit PNG")
    s.add_argument("input")
    s.add_argument("png")
    s.add_argument("--min", type=float)
    s.add_argument("--max", type=float)
    s.set_defaults(func=cmd_hexport)

    s = sub.add_parser("heightmap-import", help="replace the heights from an edited PNG")
    s.add_argument("input")
    s.add_argument("png")
    s.add_argument("-o", "--output", required=True)
    s.add_argument("--min", type=float)
    s.add_argument("--max", type=float)
    s.set_defaults(func=cmd_himport)

    s = sub.add_parser("preview", help="draw a top-down picture of an island")
    s.add_argument("input")
    s.add_argument("png")
    s.add_argument("--size", type=int, default=1024)
    s.add_argument("--rules")
    s.set_defaults(func=cmd_preview)

    s = sub.add_parser("vegcheck", help="find forest blocks floating or sunk and trees leaning")
    s.add_argument("input")
    s.add_argument("--config", help="a CfgWorlds config, to name the nearest town")
    s.add_argument("--world", default="EdenXL")
    s.add_argument("--limit", type=float, default=0.5, help="metres of float to count")
    s.add_argument("--tilt", type=float, default=3.0, help="degrees of lean to count")
    s.add_argument("--top", type=int, default=40)
    s.add_argument("--rules")
    s.set_defaults(func=cmd_vegcheck)

    args = p.parse_args(argv)
    return args.func(args)
