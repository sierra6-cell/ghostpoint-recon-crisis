import math
import struct
import sys
import tempfile
import unittest
from array import array
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from gpisland import catalogue, config, edits, finish, ground, heightmap, install, lzss, preview, roads, settle, world_config, wrp  # noqa: E402
from gpisland.classify import Classifier, road_length  # noqa: E402
from gpisland.enlarge import Anchor, Options, enlarge, transform_point  # noqa: E402

FIXTURE = HERE.parents[2] / "tests" / "fixtures" / "wrp" / "test_world.wrp"
G = 50.0

CONFIG = r"""
class CfgPatches { class Base { units[]={}; }; };
class 6g30 { };
class 5TDriverV1: 6g30 { };
class CfgWorlds
{
	class DefaultWorld { description="x"; };
	class Eden: DefaultWorld
	{
		description="Everon";
		landGrid=50;
		centerPosition[]={6400,6400,300};
		ilsPosition[]={9000,3000};
		ilsDirection[]={1,0.08,0};
		ilsTaxiIn[]={"9000+100",3000,9100,"3000+100"};
		seagullPos[]={4000,5000};
		class Names
		{
			class Westown { name="Westown"; position[]={3000,6400}; type=""; };
			class Eastown { name="Eastown"; position[]={9000,6400}; type=""; };
			class Hill { name="Big Hill"; position[]={6400,9000}; type=""; };
			class Bay { name="A Bay"; position[]={1000,1000}; type="NameMarine"; };
		};
	};
};
"""


def ident(x, y, z):
    return [1, 0, 0, 0, 1, 0, 0, 0, 1, x, y, z]


def synthetic_island() -> wrp.Island:
    """256 x 256: an island with hills, sea round the edge, two towns, a forest,
    a straight road and a lone shed."""
    n = 256
    isl = wrp.Island.flat(n)
    isl.textures = [r"landtext\mo.pac", r"landtext\pi.pac", r"landtext\les.pac"]
    for z in range(n):
        for x in range(n):
            r = math.hypot(x - 128, z - 128) / 110.0
            h = 120 * (1 - r * r) + 25 * math.sin(x / 9.0) * math.cos(z / 13.0)
            isl.heights[z * n + x] = max(h, -40.0)
            isl.tex[z * n + x] = 1 if h > 0 else 0
    objs = []
    oid = 0
    for cx in (3000.0, 9000.0):  # towns: a 5x5 block of houses 30 m apart
        for i in range(5):
            for j in range(5):
                x, z = cx - 60 + 30 * i, 6400 - 60 + 30 * j
                objs.append(wrp.WorldObject(oid, r"data3d\dum01.p3d", ident(x, isl.height_at(x, z, G), z)))
                oid += 1
    for i in range(4):  # forest blocks on cell centres
        for j in range(4):
            x, z = 6000 + 25 + 50 * i, 4000 + 25 + 50 * j
            isl.tex[int(z // G) * n + int(x // G)] = 2
            objs.append(wrp.WorldObject(oid, r"data3d\les ctverec.p3d", ident(x, isl.height_at(x, z, G), z)))
            oid += 1
    for k in range(10):  # road running east, 25 m pieces
        x, z = 5000 + 25 * k, 8000.0
        m = [0, 0, -1, 0, 1, 0, 1, 0, 0, x, isl.height_at(x, z, G), z]  # dir = +x
        objs.append(wrp.WorldObject(oid, r"data3d\asfaltka25.p3d", m))
        oid += 1
    objs.append(wrp.WorldObject(oid, r"data3d\kolna.p3d", ident(7000, isl.height_at(7000, 7000, G) + 0.5, 7000)))
    oid += 1
    for k in range(40):  # trees beside the road, whose copies would land on the doubled road
        x, z = 5000 + 6 * k, 8010.0 + (k % 3) * 8
        objs.append(wrp.WorldObject(oid, r"data3d\str smrk.p3d", ident(x, isl.height_at(x, z, G), z)))
        oid += 1
    isl.objects = objs
    return isl


class FormatTests(unittest.TestCase):
    def test_rvw4_fixture_round_trip(self):
        data = FIXTURE.read_bytes()
        isl = wrp.parse(data)
        self.assertEqual(isl.grid, 4)
        self.assertEqual([o.id for o in isl.objects], [17, 2, 9])
        self.assertEqual(isl.objects[1].x, 150.0)
        # the fixture stops at the end of file; the writer adds the engine's empty-name terminator
        self.assertEqual(wrp.serialize(isl), data + bytes(128))

    def test_rejects_bad_grids(self):
        with self.assertRaises(wrp.WrpError):
            wrp.parse(b"4WVR" + struct.pack("<ii", 6, 6))
        with self.assertRaises(wrp.WrpError):
            wrp.parse(b"XXXX")

    def test_lzss_back_reference(self):
        # 3 literals then a match 3 back, 6 long: "abcabcabc"
        body = bytes([0x07]) + b"abc" + bytes([0x03, 0x03])
        stream = body + struct.pack("<I", sum(b"abcabcabc"))
        out, pos = lzss.decode(stream, 0, 9)
        self.assertEqual(out, b"abcabcabc")
        self.assertEqual(pos, len(stream))
        with self.assertRaises(lzss.LzssError):
            lzss.decode(body + struct.pack("<I", 1), 0, 9)

    def test_oprw_v3(self):
        n = 32
        heights = array("f", [float(i % 7) for i in range(n * n)])
        tex = array("h", [i % 3 for i in range(n * n)])

        def block(raw):
            return lzss.encode(raw) if len(raw) >= 1024 else raw

        out = bytearray(b"OPRW") + struct.pack("<i4i", 3, n, n, n, n)
        out += block(bytes(n * n * 4)) + block(bytes(n * n))
        out += struct.pack("<i", 1) + struct.pack("<3f", 1, 2, 3)
        out += block(tex.tobytes()) + block(bytes(n * n * 4)) + block(heights.tobytes())
        out += struct.pack("<i", 2) + b"landtext\\mo.pac\0\0" + b"landtext\\pi.pac\0\1"
        out += struct.pack("<i", 1) + b"data3d\\dum01.p3d\0"
        out += struct.pack("<ii", 5, 0) + struct.pack("<12f", *ident(10, 2, 20))
        out += struct.pack("<i", -1)
        isl = wrp.parse(bytes(out))
        self.assertEqual(isl.source_format, "OPRW v3")
        self.assertEqual(list(isl.heights), list(heights))
        self.assertEqual(list(isl.tex), list(tex))
        self.assertEqual(isl.textures, ["landtext\\mo.pac", "landtext\\pi.pac"])
        self.assertEqual((isl.objects[0].id, isl.objects[0].name, isl.objects[0].z), (5, "data3d\\dum01.p3d", 20.0))
        again = wrp.parse(wrp.serialize(isl))
        self.assertEqual(len(again.objects), 1)
        for a, b in zip(again.heights, isl.heights):
            self.assertAlmostEqual(a, b, delta=0.03)


class ClassifyTests(unittest.TestCase):
    def test_kinds(self):
        c = Classifier()
        self.assertEqual(c.kind(r"data3d\les ctverec pruchozi.p3d"), "forest")
        self.assertEqual(c.kind(r"data3d\asfaltka12.p3d"), "road")
        self.assertEqual(c.kind(r"data3d\dum01.p3d"), "building")
        self.assertEqual(c.kind(r"data3d\str_smrk_maly.p3d"), "tree")
        self.assertEqual(c.kind(r"data3d\most_stred.p3d"), "bridge")
        self.assertEqual(c.kind(r"data3d\kolna.p3d"), "other")
        self.assertEqual(road_length(r"data3d\asfaltka25.p3d"), 25.0)
        self.assertEqual(road_length(r"data3d\asfaltka12.p3d"), 12.5)
        self.assertEqual(road_length(r"data3d\silnice6.p3d"), 6.25)
        self.assertIsNone(road_length(r"data3d\asfaltka10 75.p3d"))
        self.assertIsNone(road_length(r"data3d\asfaltka6konec.p3d"))


class ConfigTests(unittest.TestCase):
    def test_parse_and_names(self):
        root = config.parse(CONFIG)
        eden = world_config.find_world(root, "eden")
        self.assertEqual(eden.base, "DefaultWorld")
        names = world_config.anchors_from_names(eden)
        self.assertEqual([a.name for a in names], ["Westown", "Eastown", "Big Hill"])
        self.assertEqual(world_config.airfield_anchor(eden, 900).x, 9000.0)

    def test_emit_parses_back(self):
        root = config.parse(CONFIG)
        again = config.parse(config.emit(root.get("CfgWorlds")))
        self.assertEqual(again.get("CfgWorlds", "Eden", "Names", "Westown", "position"), [3000, 6400])
        self.assertEqual(root.get("5TDriverV1").base, "6g30")  # class names may start with a digit


class EnlargeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.src = synthetic_island()
        eden = world_config.find_world(config.parse(CONFIG), "Eden")
        cls.eden = eden
        anchors = world_config.anchors_from_names(eden)
        cls.big, cls.blocks, cls.report = enlarge(cls.src, anchors, Options(detail=1.5, seed=3))

    def test_size(self):
        self.assertEqual(self.big.grid, 512)
        self.assertEqual(len(self.big.heights), 512 * 512)
        self.assertEqual(self.big.textures, self.src.textures)

    def test_towns_moved_whole(self):
        names = sorted(b.name for b in self.blocks)
        self.assertEqual(names, ["Eastown", "Westown"])  # the hill has no buildings
        self.assertIn("Big Hill", self.report.skipped_names)
        for b in self.blocks:
            self.assertEqual(b.shift[0] % G, 0)
            self.assertEqual(b.shift[1] % G, 0)
            self.assertAlmostEqual(b.new_x, 2 * b.x, delta=G / 2)
        houses_src = [o for o in self.src.objects if "dum" in o.name]
        houses = {o.id: o for o in self.big.objects if "dum" in o.name}
        self.assertEqual(len(houses), len(houses_src))
        for o in houses_src:
            n = houses[o.id]
            b = self.blocks[0] if abs(o.x - self.blocks[0].x) < 500 else self.blocks[1]
            self.assertAlmostEqual(n.x - o.x, b.shift[0], places=3)
            self.assertAlmostEqual(n.z - o.z, b.shift[1], places=3)
            # on the stretched land, the same height above it as before
            self.assertAlmostEqual(self.big.height_at(n.x, n.z, G), self.src.height_at(n.x / 2, n.z / 2, G), delta=1.0)
            above = o.y - self.src.height_at(o.x, o.z, G)
            self.assertAlmostEqual(n.y - self.big.height_at(n.x, n.z, G), above, places=3)

    def test_stretched_land(self):
        # far from towns, the new ground at 2p follows the old ground at p (plus noise)
        for x, z in ((6400, 3000), (4000, 9500), (8800, 9800)):
            old = self.src.height_at(x, z, G)
            new = self.big.height_at(2 * x, 2 * z, G)
            self.assertAlmostEqual(new, old, delta=2.5)
        # textures: 2x2 cells per old cell
        self.assertEqual(self.big.t(2 * 121, 2 * 80), self.src.t(121, 80))
        self.assertEqual(self.big.t(2 * 121 + 1, 2 * 80 + 1), self.src.t(121, 80))

    def test_no_step_at_town_edges(self):
        """The land keeps its stretched shape straight through a town."""
        for b in self.blocks:
            for k in range(36):
                a = k * math.pi / 18
                for r in (b.radius - 10, b.radius + 10, b.radius + 200):
                    x, z = b.new_x + r * math.cos(a), b.new_z + r * math.sin(a)
                    self.assertAlmostEqual(self.big.height_at(x, z, G), self.src.height_at(x / 2, z / 2, G), delta=2.0)

    def test_buildings_on_slopes_get_levelled(self):
        isl = wrp.Island.flat(256, 10.0)
        for z in range(256):
            for x in range(256):
                isl.heights[z * 256 + x] = 10.0 + x * 1.5  # a steady slope
        isl.objects = [wrp.WorldObject(1, r"data3d\dum01.p3d", ident(3000, isl.height_at(3000, 3000, G), 3000))]
        big, _, report = enlarge(isl, [], Options(detail=0.0))
        self.assertIn("Levelling", report.level)
        x, z = 6000.0, 6000.0
        hs = [big.height_at(x + i * 6, z + j * 6, G) for i in (-1, 1) for j in (-1, 1)]
        self.assertLess(max(hs) - min(hs), 1.0)
        self.assertEqual(big.objects[0].y, big.height_at(x, z, G))

    def test_runway_keeps_its_ground(self):
        eden = world_config.find_world(config.parse(CONFIG), "Eden")
        airfield = world_config.airfield_anchor(eden, 900)
        self.assertEqual(airfield.ground, (9000.0 - 575.0, 3000.0, 650.0))
        big, blocks, _ = enlarge(self.src, world_config.anchors_from_names(eden) + [airfield], Options(detail=0.0))
        strip = next(b for b in blocks if b.ground)
        x, z = strip.ground[0] + 100.0, strip.ground[1] + 50.0
        self.assertAlmostEqual(big.height_at(x + strip.shift[0], z + strip.shift[1], G), self.src.height_at(x, z, G), places=2)

    def test_forest_and_road(self):
        forest = [o for o in self.big.objects if "les" in o.name]
        self.assertEqual(len(forest), 4 * 16)
        xs = sorted({o.x for o in forest})
        self.assertEqual(xs, [12000 + 25 + 50 * i for i in range(8)])  # tiles the doubled area exactly
        road = sorted((o for o in self.big.objects if "asfaltka" in o.name), key=lambda o: o.x)
        self.assertEqual(len(road), 20)
        gaps = [b.x - a.x for a, b in zip(road, road[1:])]
        self.assertTrue(all(abs(g - 25) < 1e-3 for g in gaps), gaps)
        road_line = [(o.x + t, o.z) for o in road for t in (-12.5, 0.0, 12.5)]
        trees = [o for o in self.big.objects if "smrk" in o.name]
        self.assertGreater(len(trees), 40)
        for tree in trees:
            for x, z in road_line:
                self.assertGreater(math.hypot(tree.x - x, tree.z - z), 4.0)
        self.assertGreater(self.report.actions.get("vegetation dropped on road", 0), 0)
        ids = [o.id for o in self.big.objects]
        self.assertEqual(len(ids), len(set(ids)))

    def test_lone_object_keeps_height_above_ground(self):
        shed = next(o for o in self.big.objects if "kolna" in o.name)
        self.assertEqual((shed.x, shed.z), (14000, 14000))
        self.assertAlmostEqual(shed.y - self.big.height_at(shed.x, shed.z, G), 0.5, places=3)

    def test_world_config(self):
        text, changed = world_config.new_world_class(self.eden, "EdenXL", self.blocks, "Everon XL")
        root = config.parse(text)
        xl = root.get("CfgWorlds", "EdenXL")
        self.assertEqual(xl.base, "Eden")
        self.assertIn("Names", changed[0] if changed[0] == "Names" else " ".join(changed))
        west = next(b for b in self.blocks if b.name == "Westown")
        self.assertEqual(xl.get("Names", "Westown", "position"), [west.new_x, west.new_z])
        self.assertEqual(xl.get("Names", "Hill", "position"), [12800, 18000])
        self.assertEqual(xl.get("centerPosition"), [12800, 12800, 300])
        self.assertEqual(transform_point(self.blocks, 6400, 6400), (12800, 12800))
        self.assertEqual(xl.get("ilsTaxiIn"), [18200, 6000, 18200, 6200])  # no airfield block in this test
        self.assertEqual(xl.get("seagullPos"), [8000, 10000])
        self.assertEqual(xl.get("worldName"), "edenxl.wrp")
        self.assertEqual(xl.get("access"), 0)  # so a rebuilt island can be merged over it
        self.assertNotIn("class Eden;", text)  # the engine's parser stops at forward declarations
        self.assertEqual(root.get("CfgWorlds", "Eden").base, "DefaultWorld")
        self.assertFalse(root.get("CfgWorlds", "Eden").forward)
        self.assertIsNotNone(root.get("CfgWorldList", "EdenXL"))

    def test_file_round_trip_and_preview(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "edenxl.wrp"
            wrp.write(self.big, p)
            again = wrp.read(p)
            self.assertEqual(len(again.objects), len(self.big.objects))
            self.assertEqual(again.grid, 512)
            preview.render(again, Path(d) / "p.png", G, 128, [(b.new_x, b.new_z, b.radius) for b in self.blocks])
            self.assertTrue((Path(d) / "p.png").stat().st_size > 1000)


def road_object(oid, placed, island):
    """A placed piece as a world object on `island`."""
    ca, sa = math.cos(placed.angle), math.sin(placed.angle)
    matrix = [ca, 0, -sa, 0, 1, 0, sa, 0, ca, placed.x, island.height_at(placed.x, placed.z, G), placed.z]
    return wrp.WorldObject(oid, f"data3d\\{placed.base}.p3d", matrix)


def lay_stock_road(island, x, z, a, bases, oid=0):
    """Pieces end to end from a pose, as the stock island has them. `bases` entries are
    model names, with a leading '-' for a piece driven through backwards."""
    objs = []
    for base in bases:
        reverse = base.startswith("-")
        p = roads._piece(base.lstrip("-"), reverse)
        objs.append(road_object(oid, roads._place(p, x, z, a), island))
        oid += 1
        x, z, a = roads._exit(p, x, z, a)
    return objs, x, z, a


def joined(objects, tolerance=1.0):
    """Connection points with no partner on another piece within `tolerance`."""
    cls = Classifier()
    ends = [(x, z, id(o)) for o in objects for x, z, _, _ in roads._world_conns(o, cls.base(o.name))]
    loose = []
    for e in ends:
        if not any(f[2] != e[2] and math.hypot(e[0] - f[0], e[1] - f[1]) < tolerance for f in ends):
            loose.append(e[:2])
    return loose


class RoadTests(unittest.TestCase):
    CHAIN = (
        ["silnice25"] * 6 + ["silnice10 100"] * 4 + ["silnice12"] * 3 + ["-silnice10 50"] * 5
        + ["silnice25"] * 3 + ["cesta25"] * 4 + ["cesta10 25"] * 3 + ["cesta25"] * 2
    )

    def test_catalogue(self):
        self.assertEqual(roads.road_type("asfatlka10 100"), "asfaltka")
        self.assertEqual(roads.road_type("kr_asfaltka_cesta_t", 0), "asfaltka")
        self.assertEqual(roads.road_type("kr_asfaltka_cesta_t", 2), "cesta")
        begin, end = roads.connections("asfaltka25")
        self.assertEqual(begin, (0.0, -12.5, 0.0, -1.0))
        self.assertEqual(end, (0.0, 12.5, 0.0, 1.0))
        side = roads.connections("kr_silnicexsilnice")
        self.assertEqual([(c[2], c[3]) for c in side[2:]], [(-1.0, 0.0), (1.0, 0.0)])
        right = roads._piece("silnice10 100", False)
        left = roads._piece("silnice10 100", True)
        self.assertAlmostEqual(math.degrees(right.turn), 10.0, places=1)
        self.assertAlmostEqual(math.degrees(left.turn), -10.0, places=1)
        self.assertAlmostEqual(right.length, 2 * 100 * math.sin(math.radians(5)), delta=0.05)

    def test_pieces_chain_end_to_end(self):
        isl = wrp.Island.flat(256, 10.0)
        objs, *_ = lay_stock_road(isl, 2000.0, 2000.0, 0.3, self.CHAIN)
        self.assertEqual(joined(objs)[2:], [])  # only the two free ends

    def test_free_chain_is_continuous(self):
        isl = wrp.Island.flat(256, 10.0)
        isl.objects, x, z, _ = lay_stock_road(isl, 2000.0, 2000.0, 0.3, self.CHAIN)
        replaced, placed, stats = roads.relay(isl, lambda x, z: None, Classifier())
        self.assertEqual(len(replaced), len(self.CHAIN))
        self.assertEqual((stats.chains, stats.failed), (1, 0))
        out = [road_object(i, p, isl) for i, p in enumerate(placed)]
        self.assertEqual(len(joined(out, 0.1)), 2)  # the two free ends
        self.assertLess(stats.worst_off_line, 8.0)
        self.assertTrue(any(p.base.startswith("cesta") for p in placed))  # the road type changes on the way
        self.assertTrue(any(p.base.startswith("silnice") for p in placed))

    def test_chain_joins_town_street_to_crossing(self):
        """The far end is a crossing doubled with the land, the near end a street moved
        with its town: the new road must meet both within the engine's link distance."""
        isl = wrp.Island.flat(256, 10.0)
        town = Anchor("Town", 2000.0, 2000.0, 150.0, shift=(2000.0, 2000.0))
        street, x, z, a = lay_stock_road(isl, 2000.0, 2000.0, 0.3, ["silnice25"] * 8)
        road, x, z, a = lay_stock_road(isl, x, z, a, self.CHAIN[:14], oid=len(street))
        # a crossing whose first connection meets the end of the road, heading along it
        cross_conn = roads.connections("kr_silnice_silnice_t")[0]
        angle = a + math.pi - roads._heading(cross_conn[2], cross_conn[3])
        ox, oz = roads._rot(cross_conn[0], cross_conn[1], angle)
        cross = road_object(len(street) + len(road), roads.Placed("kr_silnice_silnice_t", x - ox, z - oz, angle), isl)
        isl.objects = street + road + [cross]

        def block_of(px, pz):
            return town if math.hypot(px - town.x, pz - town.z) <= town.radius else None

        replaced, placed, stats = roads.relay(isl, block_of, Classifier())
        self.assertEqual(stats.failed, 0)
        self.assertEqual(stats.joints_over_link, 0)
        moved = []
        for o in isl.objects:
            if id(o) in replaced:
                continue
            b = block_of(o.x, o.z)
            moved.append(o.moved(o.x + b.shift[0], o.y, o.z + b.shift[1]) if b else o.moved(2 * o.x, o.y, 2 * o.z))
        out = moved + [road_object(1000 + i, p, isl) for i, p in enumerate(placed)]
        loose = joined(out)
        # free: the street's start, and the crossing's two other arms
        self.assertEqual(len(loose), 3, loose)

    def test_end_cap_is_kept(self):
        isl = wrp.Island.flat(256, 10.0)
        isl.objects, *_ = lay_stock_road(isl, 2000.0, 2000.0, 0.0, ["asfaltka25"] * 6 + ["asfaltka6konec"])
        _, placed, _ = roads.relay(isl, lambda x, z: None, Classifier())
        self.assertEqual(placed[-1].base, "asfaltka6konec")
        self.assertEqual(sum("konec" in p.base for p in placed), 1)


HOUSES = {
    "o\\hous\\domek_sedy.p3d": catalogue.Building("o\\hous\\domek_sedy.p3d", "small house", 10.2, 5.9, 7.5, 1, 7, "house", "Dum05", 0.0, -3.0),
    "o\\hous\\domek_zluty.p3d": catalogue.Building("o\\hous\\domek_zluty.p3d", "small house", 12.8, 7.7, 7.8, 1, 10, "house", "Dum07", 0.0, 3.9),
    "o\\hous\\stodola2.p3d": catalogue.Building("o\\hous\\stodola2.p3d", "barn", 10.2, 6.6, 7.9, 3, 7, "house", "Bar", 5.1, 0.0),
    "data3d\\ryb_domek.p3d": catalogue.Building("data3d\\ryb_domek.p3d", "shed", 6.8, 6.3, 6.1, 1, 4, "house", "Ryb", 0.0, -3.1),
    "data3d\\statek_hl_bud.p3d": catalogue.Building("data3d\\statek_hl_bud.p3d", "small house", 8.35, 13.28, 10.3, 0, 0, "house", "Hl"),
    "data3d\\statek_kulna.p3d": catalogue.Building("data3d\\statek_kulna.p3d", "shed", 6.6, 6.3, 7.8, 0, 0, "house", "Ku"),
    "data3d\\hospital.p3d": catalogue.Building("data3d\\hospital.p3d", "landmark", 20.9, 29.8, 6.8, 0, 0, "house", "Ho"),
    "data3d\\bouda2.p3d": catalogue.Building("data3d\\bouda2.p3d", "shed", 5.9, 5.4, 3.9, 0, 0, "", "Bo"),
    "data3d\\ohrada_sama.p3d": catalogue.Building("data3d\\ohrada_sama.p3d", "fence", 4.0, 0.4, 1.2, 0, 0, "", ""),
}


class CatalogueTests(unittest.TestCase):
    def test_enterable_needs_everything(self):
        self.assertTrue(HOUSES["o\\hous\\domek_sedy.p3d"].enterable)
        self.assertFalse(HOUSES["data3d\\statek_kulna.p3d"].enterable)
        no_class = catalogue.Building("x.p3d", "small house", 5, 5, 5, 1, 2, "house", "")
        self.assertFalse(no_class.enterable)  # without a CfgVehicles class it is a plain object

    def test_parsing_tool_output(self):
        self.assertEqual(catalogue.shape_name("\\O\\Hous\\Domek_sedy"), "o\\hous\\domek_sedy.p3d")
        self.assertEqual(catalogue.shape_name("dum01"), "data3d\\dum01.p3d")
        text = "LOD 1 (Resolution: 4e+15)\n  [0] in1 (1 points)\n  [1] pos1 (1 points)\n  [2] pos2 (1 points)\nLOD 2 (Resolution: 1e+13)\n  [0] in2 (1 points)\n"
        self.assertEqual(catalogue.parse_inspect(text), (1, 2))
        self.assertEqual(catalogue.parse_profile("  x -1.00..-0.50: y 0.00..3.00  z -2.00..4.00\n  x 2.00..2.50: y 1.00..5.00  z 0.00..1.00\n"), (3.5, 6.0, 5.0))

    def test_vehicle_classes(self):
        got = catalogue.vehicle_classes(['class CfgVehicles { class Dum05 { model="\\O\\Hous\\Domek_sedy"; }; class Plain; };'])
        self.assertEqual(got, {"o\\hous\\domek_sedy.p3d": "Dum05"})


class SettleTests(unittest.TestCase):
    def test_auto_swaps(self):
        placed = {m: 1 for m in HOUSES if m.startswith("data3d") and "ohrada" not in m}
        table, skipped = settle.auto_swaps(HOUSES, placed)
        self.assertEqual(table["data3d\\statek_hl_bud.p3d"], "o\\hous\\domek_zluty.p3d")  # the biggest that fits, turned
        self.assertEqual(table["data3d\\statek_kulna.p3d"], "data3d\\ryb_domek.p3d")
        self.assertIn("landmark", skipped["data3d\\hospital.p3d"])
        self.assertIn("fits", skipped["data3d\\bouda2.p3d"])
        self.assertNotIn("data3d\\ryb_domek.p3d", table)

    def test_swap_table_file(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "s.txt"
            settle.save_swaps({"a.p3d": "b.p3d"}, {"c.p3d": "no"}, p)
            self.assertEqual(settle.load_swaps(p), {"a.p3d": "b.p3d"})

    def test_rects(self):
        a = settle.Rect(0, 0, 5, 2, 1, 0)
        turned = settle.Rect(0, 6, 5, 2, math.cos(math.pi / 2), math.sin(math.pi / 2))
        self.assertTrue(a.overlaps(turned))
        self.assertFalse(a.overlaps(settle.Rect(0, 6, 5, 2, 1, 0)))
        self.assertFalse(a.overlaps(settle.Rect(12, 0, 5, 2, 1, 0)))

    def _world(self):
        isl = wrp.Island.flat(256, 20.0)
        road, x, z, a = lay_stock_road(isl, 2000.0, 2000.0, math.pi / 2, ["silnice25"] * 16)
        far, *_ = lay_stock_road(isl, 3000.0, 6000.0, math.pi / 2, ["silnice25"] * 60, oid=500)
        oid = 900
        houses = []
        for i in range(10):  # a street of non-enterable farmhouses
            for side in (-1, 1):
                h = wrp.WorldObject(oid, r"data3d\statek_hl_bud.p3d", ident(2030 + 34 * i, 30, 2000 + side * 20))
                houses.append(h)
                oid += 1
        isl.objects = road + far + houses
        town = Anchor("Town", 2200.0, 2000.0, 300.0, shift=(0.0, 0.0))
        town.buildings = len(houses)
        return isl, town, road + far

    def test_settle(self):
        isl, town, relaid = self._world()
        table = {"data3d\\statek_hl_bud.p3d": "o\\hous\\domek_zluty.p3d"}
        before = {id(o): (o.x, o.z) for o in isl.objects if "statek" in o.name}
        rep = settle.settle(isl, [town], HOUSES, table, Classifier(), G, settle.SettleOptions(growth=0.75, hamlet_spacing=(300.0, 500.0)), relaid=relaid[16:])
        swapped = [o for o in isl.objects if "domek_zluty" in o.name and id(o) in before]
        self.assertEqual(len(swapped), 20)
        for o in swapped:  # same place, turned a quarter, and high enough for the engine to drop it
            self.assertEqual((o.x, o.z), before[id(o)])
            self.assertAlmostEqual(abs(o.matrix[6]), 1.0, places=6)
            self.assertGreater(o.y, 20.0)
        self.assertEqual((rep.buildings_before, rep.enterable_before), (20, 0))
        self.assertEqual(rep.towns[0][:2], ("Town", 20))
        self.assertGreaterEqual(rep.towns[0][2], 10)
        self.assertGreater(rep.streets, 0)
        self.assertGreater(len(rep.hamlets), 0)
        self.assertGreater(rep.enterable_after, 20)
        # every road joins up, apart from free road ends
        road = [o for o in isl.objects if Classifier().kind(o.name) == "road"]
        loose = joined(road)
        arms = sum(len(roads.ROAD_MODELS[Classifier().base(o.name)]) > 2 for o in road)
        ends = sum("konec" in o.name for o in road)
        self.assertLessEqual(len(loose), 2 * 2 + ends + arms)
        for h in rep.hamlets:
            near = [o for o in isl.objects if Classifier().kind(o.name) == "building" and math.hypot(o.x - h.x, o.z - h.z) < 45]
            self.assertEqual(len(near), h.buildings)
            self.assertGreaterEqual(h.buildings, 3)

    def test_one_town_grows_more(self):
        isl, town, relaid = self._world()
        opt = settle.SettleOptions(growth=0.5, town_growth={"town": 1.0}, hamlet_spacing=(1e9, 1e9))
        rep = settle.settle(isl, [town], HOUSES, {}, Classifier(), G, opt)
        self.assertGreater(rep.towns[0][2], 13)  # well over half of its 20 houses

    def test_doors_face_the_given_way(self):
        for b in HOUSES.values():
            if not b.entries:
                continue
            for fx, fz in ((1.0, 0.0), (0.0, -1.0), (-0.6, 0.8)):
                angle, _, _ = settle._facing(b, fx, fz)
                dx, dz = roads._rot(b.door_x, b.door_z, angle)
                self.assertGreater((dx * fx + dz * fz) / math.hypot(dx, dz), 0.99)

    def test_nothing_overlaps(self):
        isl, town, relaid = self._world()
        settle.settle(isl, [town], HOUSES, {}, Classifier(), G, settle.SettleOptions(growth=1.0), relaid=relaid[16:])
        cls = Classifier()
        rects = [settle.object_rect(o, HOUSES[o.name.lower()].width / 2, HOUSES[o.name.lower()].depth / 2)
                 for o in isl.objects if cls.kind(o.name) == "building"]
        for i, a in enumerate(rects):
            for b in rects[i + 1:]:
                self.assertFalse(a.overlaps(b))

    def test_hamlets_named_in_config(self):
        eden = world_config.find_world(config.parse(CONFIG), "Eden")
        big, blocks, _ = enlarge(synthetic_island(), world_config.anchors_from_names(eden), Options(detail=0.0))
        text, _ = world_config.new_world_class(eden, "EdenXL", blocks, "Everon XL", [settle.Hamlet("Beaumont", 100.0, 200.0, 4)])
        place = config.parse(text).get("CfgWorlds", "EdenXL", "Names", "Hamlet01")
        self.assertEqual(place.get("name"), "Beaumont")
        self.assertEqual(place.get("position"), [100, 200, 30])


class GroundTests(unittest.TestCase):
    NAMES = [r"eden\ps.paa", r"eden\sz.paa", r"eden\pssz" "pssz.paa", r"eden\szps" "szps.paa", r"eden\pspsszsz.paa",
             r"eden\szszpsps.paa", r"eden\rwr.paa", r"eden\pol.paa"]

    def test_corners(self):
        self.assertEqual(ground.corners_of(r"eden\pltnpltn.paa"), ("pl", "tn", "pl", "tn"))
        self.assertEqual(ground.corners_of(r"eden\ps.paa"), ("ps",) * 4)
        self.assertIsNone(ground.corners_of(r"eden\rwr.paa"))
        self.assertIsNone(ground.corners_of(r"data\more_anim.01.pac"))

    def _strip_island(self):
        """A north-south border: ps in the west, one column of transition, sz in the east."""
        isl = wrp.Island.flat(8, 10.0)
        isl.textures = list(self.NAMES)
        for z in range(8):
            for x in range(8):
                isl.tex[z * 8 + x] = 0 if x < 3 else 2 if x == 3 else 1
        return isl

    def _column_tiles(self, big, z, want):
        return [big.t(x, z) for x in range(big.grid)]

    def test_a_border_is_drawn_once(self):
        isl = self._strip_island()
        big, _, _ = enlarge(isl, [], Options(detail=0.0))
        for z in (0, 5, 15):
            row = [big.t(x, z) for x in range(16)]
            self.assertEqual(row.count(2), 1, row)  # one transition column, where stretching two cells made two
            first = row.index(2)
            self.assertEqual(row[:first], [0] * first)
            self.assertEqual(row[first + 1:], [1] * (15 - first))

    def test_stretched_runway_is_replaced_by_the_ground(self):
        isl = self._strip_island()
        isl.tex[4 * 8 + 1] = 6  # a runway piece on the plain ps
        isl.tex[2 * 8 + 1] = 7  # a field
        big, _, _ = enlarge(isl, [], Options(detail=0.0))
        cells = {big.t(x, z) for x in (2, 3) for z in (8, 9)}
        self.assertEqual(cells, {0})
        self.assertEqual({big.t(x, z) for x in (2, 3) for z in (4, 5)}, {7})  # other special ground stays

    def test_runway_kept_in_the_airfield(self):
        isl = wrp.Island.flat(16, 10.0)
        isl.textures = list(self.NAMES)
        for i in range(16 * 16):
            isl.tex[i] = 0
        isl.tex[8 * 16 + 8] = 6
        town = Anchor("Field", 425.0, 425.0, 100.0, "airfield")
        big, blocks, _ = enlarge(isl, [town], Options(detail=0.0))
        s = int(round(blocks[0].shift[0] / G))
        self.assertEqual(big.t(8 + s, 8 + s), 6)
        self.assertEqual(sum(t == 6 for t in big.tex), 1)

    def test_forest_blocks_fit_their_new_slope(self):
        isl = wrp.Island.flat(256, 10.0)
        for z in range(256):
            for x in range(256):
                isl.heights[z * 256 + x] = 10.0 + 8.0 * x  # 16% rise on the old map
        m = [1, 0.16, 0, 0, 1, 0, 0, 0, 1, 5025.0, isl.height_at(5025, 5025, G), 5025.0]
        isl.objects = [wrp.WorldObject(1, r"data3d\les ctverec pruchozi_t1.p3d", m)]
        big, _, _ = enlarge(isl, [], Options(detail=0.0))
        self.assertEqual(len(big.objects), 4)
        for o in big.objects:
            self.assertAlmostEqual(o.matrix[1], 0.08, places=3)  # stretched land rises half as fast
            self.assertAlmostEqual(o.matrix[7], 0.0, places=3)


class BorderTileTests(unittest.TestCase):
    NAMES = [r"eden\tn.paa", r"eden\sz.paa", r"eden\pl.paa"]
    for a, b in (("sz", "tn"), ("pl", "tn")):
        for corners in ((a, a, a, b), (a, a, b, a), (a, b, a, a), (b, a, a, a), (a, a, b, b), (b, b, a, a), (a, b, a, b), (b, a, b, a),
                        (a, b, b, b), (b, a, b, b), (b, b, a, b), (b, b, b, a), (a, b, b, a), (b, a, a, b)):
            NAMES.append("eden\\" + "".join(corners) + ".paa")

    def test_sand_meets_forest_through_grass(self):
        tiles = ground.Tiles(self.NAMES)
        m = 4
        side = m + 1
        vertices = ["sz" if x < 2 else "pl" for z in range(side) for x in range(side)]
        changed = ground.relax(vertices, m, tiles, set(), {"sz": 1, "pl": 1, "tn": 9})
        self.assertGreater(changed, 0)
        for z in range(m):
            for x in range(m):
                c = tuple(vertices[(z + dz) * side + x + dx] for dx, dz in ((0, 0), (1, 0), (0, 1), (1, 1)))
                self.assertIn(c, tiles.by_corners)
        self.assertIn("tn", vertices)
        self.assertEqual(ground.bridge_type(tiles), "tn")

    def test_no_border_without_a_tile_on_the_big_map(self):
        isl = wrp.Island.flat(8, 10.0)
        isl.textures = list(self.NAMES)
        name = {n: i for i, n in enumerate(self.NAMES)}
        for z in range(8):
            for x in range(8):
                isl.tex[z * 8 + x] = name[r"eden\sz.paa"] if x < 4 else name[r"eden\pl.paa"]
        big, _, _ = enlarge(isl, [], Options(detail=0.0))
        tiles = ground.Tiles(big.textures)
        for z in range(big.grid - 1):
            for x in range(big.grid - 1):
                a, e, n = tiles.corners(big.t(x, z)), tiles.corners(big.t(x + 1, z)), tiles.corners(big.t(x, z + 1))
                self.assertEqual((a[1], a[3]), (e[0], e[2]))
                self.assertEqual((a[2], a[3]), (n[0], n[1]))


class ForestFillTests(unittest.TestCase):
    def test_bare_forest_floor_gets_forest(self):
        isl = wrp.Island.flat(16, 10.0)
        isl.textures = [r"eden\tn.paa", r"eden\pl.paa"]
        for z in range(16):
            for x in range(16):
                isl.tex[z * 16 + x] = 1 if z < 2 else 0
        block = r"data3d\les ctverec pruchozi_t1.p3d"
        isl.objects = [wrp.WorldObject(i, block, ident(x * G + 25, 10, 25.0)) for i, x in enumerate(range(16))]  # a row of forest
        road, *_ = lay_stock_road(isl, 25.0, 75.0, math.pi / 2, ["silnice25"] * 3, oid=100)
        isl.objects += road
        rep = settle.settle(isl, [], HOUSES, {}, Classifier(), G)
        forests = [o for o in isl.objects if "les " in o.name]
        self.assertGreater(rep.forest_added, 10)
        self.assertEqual(len(forests), 16 + rep.forest_added)
        self.assertGreater(rep.forest_blocked, 0)
        ground_cells = {(int(o.x // G), int(o.z // G)) for o in forests}
        self.assertNotIn((1, 1), ground_cells)  # the road runs through this cell

    def test_no_forest_floor_means_nothing_is_added(self):
        isl = wrp.Island.flat(16, 10.0)
        isl.textures = [r"eden\tn.paa"]
        isl.objects = []
        rep = settle.settle(isl, [], HOUSES, {}, Classifier(), G)
        self.assertEqual(rep.forest_added, 0)


CITY_HOUSES = dict(HOUSES)
CITY_HOUSES["data3d\\dum_mesto_in.p3d"] = catalogue.Building("data3d\\dum_mesto_in.p3d", "big house", 14.0, 11.3, 9.1, 1, 36, "house", "Hm", 0.0, -5.5)
CITY_HOUSES["o\\hous\\kostelin.p3d"] = catalogue.Building("o\\hous\\kostelin.p3d", "church", 11.8, 16.3, 19.6, 1, 4, "church", "Ch", 0.0, -8.0)


class FenceTests(unittest.TestCase):
    def test_panels_meet(self):
        isl = wrp.Island.flat(64, 10.0)
        isl.objects = []
        world = settle.World(isl, HOUSES, Classifier(), G, settle.SettleOptions())
        panel = HOUSES["data3d\\ohrada_sama.p3d"]
        settle._fence(world, panel, 100.0, 100.0, 140.0, 100.0)
        xs = sorted(o.x for o in world.new)
        self.assertEqual(len(xs), int(40 / (panel.width - settle.FENCE_OVERLAP)))  # every panel, no gaps
        gaps = [b - a for a, b in zip(xs, xs[1:])]
        self.assertTrue(all(abs(g - (panel.width - settle.FENCE_OVERLAP)) < 1e-6 for g in gaps), gaps)


class CountryTests(unittest.TestCase):
    def _island(self):
        """Flat land with a road round the edge of a big empty middle."""
        isl = wrp.Island.flat(256, 20.0)
        road, *_ = lay_stock_road(isl, 1500.0, 1500.0, math.pi / 2, ["silnice25"] * 400)
        other, *_ = lay_stock_road(isl, 1500.0, 9000.0, math.pi / 2, ["silnice25"] * 400, oid=1000)
        isl.objects = road + other
        return isl

    def test_city_and_farms(self):
        isl = self._island()
        opt = settle.SettleOptions(city=True, city_buildings=120, farms=4, hamlet_spacing=(1e9, 1e9))
        rep = settle.settle(isl, [], CITY_HOUSES, {}, Classifier(), G, opt)
        self.assertIsNotNone(rep.city)
        self.assertGreaterEqual(rep.city.buildings, 60)
        self.assertGreater(rep.city_streets, 2)
        self.assertEqual(rep.city.kind, "")
        self.assertGreater(len(rep.farms), 0)
        self.assertGreater(rep.poles, 10)
        cls = Classifier()
        fountain = [o for o in isl.objects if "kasna" in o.name]
        self.assertEqual(len(fountain), 1)
        self.assertGreater(len(rep.square), 0)
        road = [o for o in isl.objects if cls.kind(o.name) == "road"]
        loose = joined(road)
        caps = sum("konec" in o.name for o in road)
        arms = sum(len(roads.ROAD_MODELS[cls.base(o.name)]) > 2 for o in road)
        self.assertLessEqual(len(loose), 4 + caps + arms)  # the two test roads' ends, road ends, unused arms
        houses = [o for o in isl.objects if cls.kind(o.name) == "building"]
        rects = [settle.object_rect(o, CITY_HOUSES[o.name.lower()].width / 2, CITY_HOUSES[o.name.lower()].depth / 2) for o in houses]
        for i, a in enumerate(rects):
            for b in rects[i + 1:]:
                self.assertFalse(a.overlaps(b))

    def test_capital_switch(self):
        eden = world_config.find_world(config.parse(CONFIG), "Eden")
        big, blocks, _ = enlarge(synthetic_island(), world_config.anchors_from_names(eden), Options(detail=0.0))
        city = settle.Hamlet("Bellerive", 5000.0, 6000.0, 200, "NameCity")
        text, _ = world_config.new_world_class(eden, "EdenXL", blocks, "Everon XL", [], city, "Westown")
        names = config.parse(text).get("CfgWorlds", "EdenXL", "Names")
        self.assertEqual(names.get("City01", "type"), "NameCity")
        self.assertEqual(names.get("Westown", "type"), "NameCityCapital")
        text, _ = world_config.new_world_class(eden, "EdenXL", blocks, "Everon XL", [], settle.Hamlet("Bellerive", 1, 2, 200))
        names = config.parse(text).get("CfgWorlds", "EdenXL", "Names")
        self.assertIsNone(names.get("City01", "type"))
        self.assertFalse(names.get("Westown", "type"))


class ForestCornerTests(unittest.TestCase):
    def test_corner_block_copies_keep_one_diagonal(self):
        """A corner block with whole blocks east (+aside) and north (+dir) of it: of its four
        copies the north-east one becomes whole, the south-west one goes, two stay corners."""
        isl = wrp.Island.flat(256, 10.0)
        tri = r"data3d\les trojuhelnik pruchozi.p3d"
        sq = r"data3d\les ctverec pruchozi_t1.p3d"
        isl.objects = [
            wrp.WorldObject(1, tri, ident(5025.0, 10.0, 5025.0)),
            wrp.WorldObject(2, sq, ident(5075.0, 10.0, 5025.0)),
            wrp.WorldObject(3, sq, ident(5025.0, 10.0, 5075.0)),
        ]
        big, _, report = enlarge(isl, [], Options(detail=0.0))
        near = [o for o in big.objects if abs(o.x - 10050.0) <= 25.1 and abs(o.z - 10050.0) <= 25.1]
        kinds = {(o.x > 10050.0, o.z > 10050.0): ("tri" if "trojuhelnik" in o.name else "sq") for o in near}
        self.assertEqual(kinds, {(True, True): "sq", (True, False): "tri", (False, True): "tri"})
        self.assertEqual(report.actions.get("forest corner copies left out"), 1)


class RoadEndTests(unittest.TestCase):
    def test_two_close_dead_ends_are_joined(self):
        isl = wrp.Island.flat(256, 10.0)
        a, *_ = lay_stock_road(isl, 2000.0, 2000.0, math.pi / 2, ["asfaltka25"] * 4 + ["asfaltka6konec"])
        b, *_ = lay_stock_road(isl, 2240.0, 2000.0, -math.pi / 2, ["asfaltka25"] * 4 + ["asfaltka6konec"], oid=100)
        isl.objects = a + b  # the two roads end 40 m apart, facing each other
        world = settle.World(isl, HOUSES, Classifier(), G, settle.SettleOptions())
        settle.join_road_ends(world)
        self.assertEqual(world.report.road_ends_joined, 1)
        objs = [o for o in isl.objects + world.new if id(o) not in world.gone]
        self.assertFalse(any("konec" in o.name for o in objs))
        self.assertEqual(len(joined(objs)), 2)  # one road: only its two far ends are free


class EditsTests(unittest.TestCase):
    def _island(self):
        isl = wrp.Island.flat(64, 10.0)
        isl.objects = [wrp.WorldObject(5, r"data3d\dum01.p3d", ident(500.0, 12.0, 500.0)),
                       wrp.WorldObject(6, r"data3d\dum01.p3d", ident(700.0, 12.0, 700.0)),
                       wrp.WorldObject(7, r"data3d\kolna.p3d", ident(900.0, 10.0, 900.0))]
        return isl

    def test_round_trip_and_apply(self):
        data = edits.empty()
        edits.record_move(data, 5, r"data3d\dum01.p3d", (500.0, 500.0), ident(520.0, 15.0, 510.0), 10.0)
        edits.record_delete(data, 7, r"data3d\kolna.p3d", (900.0, 900.0))
        edits.record_new(data, r"data3d\stodola.p3d", ident(300.0, 11.0, 300.0), 10.0)
        with tempfile.TemporaryDirectory() as d:
            edits.save(data, Path(d) / "e.json")
            data = edits.load(Path(d) / "e.json")
        isl = self._island()
        for i in range(isl.grid * isl.grid):
            isl.heights[i] = 20.0  # the land was rebuilt 10 m higher: edits keep their height above it
        out = edits.apply(isl, data, G)
        self.assertEqual((out.moved, out.deleted, out.added, out.unmatched), (1, 1, 1, []))
        moved = next(o for o in isl.objects if o.id == 5)
        self.assertEqual((moved.x, moved.y, moved.z), (520.0, 25.0, 510.0))
        self.assertFalse(any("kolna" in o.name for o in isl.objects))
        new = next(o for o in isl.objects if "stodola" in o.name)
        self.assertEqual((new.y, new.id), (21.0, 8))

    def test_height_edits_carry_what_stands_there(self):
        isl = self._island()
        data = edits.empty()
        data["heights"] = {"10,10": 30.0, "11,10": 30.0, "10,11": 30.0, "11,11": 30.0}  # round (500, 500)
        out = edits.apply(isl, data, G)
        self.assertEqual(out.heights, 4)
        self.assertEqual(isl.h(10, 10), 30.0)
        house = next(o for o in isl.objects if o.id == 5)
        self.assertAlmostEqual(house.y, 32.0)  # still 2 m above the ground
        self.assertEqual(next(o for o in isl.objects if o.id == 7).y, 10.0)

    def test_painted_ground_gets_borders(self):
        corners = [("tn", "pl")[k >> b & 1] for k in range(16) for b in range(4)]
        names = ["eden\\" + "".join(corners[k * 4:k * 4 + 4]) + ".pac" for k in range(16)] + ["eden\\pol.pac"]
        isl = wrp.Island.flat(16, 10.0)
        isl.textures = names  # every combination of grass and forest floor, and a field
        data = edits.empty()
        data["ground"] = {"5,5": "pl", "6,5": "pl", "8,8": "pol"}
        out = edits.apply(isl, data, G)
        self.assertEqual(out.painted, 3)
        tiles = ground.Tiles(isl.textures)
        self.assertEqual(tiles.corners(isl.t(5, 5)), ("pl",) * 4)
        self.assertEqual(tiles.corners(isl.t(4, 5)), ("tn", "pl", "tn", "pl"))  # a border to its west
        self.assertEqual(tiles.corners(isl.t(5, 4)), ("tn", "tn", "pl", "pl"))  # and to its south
        self.assertEqual(tiles.corners(isl.t(2, 2)), ("tn",) * 4)  # the rest stays as it was
        self.assertEqual(isl.textures[isl.t(8, 8)], "eden\\pol.pac")
        self.assertEqual(tiles.corners(isl.t(9, 8)), ("tn",) * 4)  # a texture of its own needs no border

    def test_resaved_but_unmoved_objects_are_left_alone(self):
        isl = self._island()
        isl.objects[0].matrix[1] = 0.09  # a slanted (sheared) block
        data = edits.empty()
        m = ident(500.0, 3.0, 500.0)  # same place and heading, slant lost
        edits.record_move(data, 5, r"data3d\dum01.p3d", (500.0, 500.0), m, 10.0)
        out = edits.apply(isl, data, G)
        self.assertEqual((out.moved, out.unchanged), (0, 1))
        self.assertEqual(isl.objects[0].matrix[1], 0.09)

    def test_placer_sets_heights_as_the_build_does(self):
        isl = self._island()
        for i in range(isl.grid):
            for j in range(isl.grid):
                isl.heights[j * isl.grid + i] = 10.0 + i  # a slope rising 1 m per 50 m east
        house = catalogue.Building(r"data3d\dum01.p3d", "house", 20.0, 10.0, 6.0, 1, 1, "house", "")
        house.ground_offset = 2.5
        lamps = [wrp.WorldObject(20 + k, r"data3d\lampazel.p3d", ident(100.0 * k, 0.0, 100.0)) for k in range(3)]
        for o in lamps:
            o.matrix[10] = isl.height_at(o.x, o.z, G) + 4.0
        isl.objects += lamps
        data = edits.empty()
        edits.record_move(data, 5, r"data3d\dum01.p3d", (500.0, 500.0), ident(600.0, 50.0, 500.0), 10.0)
        edits.record_new(data, r"data3d\lampazel.p3d", ident(800.0, 0.0, 800.0), 10.0)  # saved under the ground
        edits.record_new(data, r"data3d\other.p3d", ident(900.0, 5.0, 900.0), 10.0)  # saved 5 m under
        edits.apply(isl, data, G, edits.placer(isl, {r"data3d\dum01.p3d": house}, G))
        moved = next(o for o in isl.objects if o.id == 5)
        self.assertAlmostEqual(moved.y, isl.height_at(590.0, 500.0, G) + 2.5)  # lowest corner, west side
        lamp = next(o for o in isl.objects if "lampazel" in o.name and o.x == 800.0)
        self.assertAlmostEqual(lamp.y, isl.height_at(800.0, 800.0, G) + 4.0)
        other = next(o for o in isl.objects if "other" in o.name)
        self.assertAlmostEqual(other.y, isl.height_at(900.0, 900.0, G))

    def test_duplicate_ids_are_made_unique(self):
        isl = self._island()
        isl.objects.append(wrp.WorldObject(5, r"data3d\les ctverec.p3d", ident(100.0, 0.0, 100.0)))
        isl.objects.append(wrp.WorldObject(6, r"data3d\les ctverec.p3d", ident(200.0, 0.0, 100.0)))
        self.assertEqual(isl.unique_ids(), 2)
        self.assertEqual([o.id for o in isl.objects], [5, 6, 7, 8, 9])
        self.assertEqual(isl.unique_ids(), 0)

    def test_ids_that_moved_are_found_by_model_and_place(self):
        data = edits.empty()
        edits.record_delete(data, 99, r"data3d\dum01.p3d", (701.0, 699.0))  # the id changed in a rebuild
        edits.record_delete(data, 98, r"data3d\dum01.p3d", (100.0, 100.0))  # nothing there any more
        isl = self._island()
        out = edits.apply(isl, data, G)
        self.assertEqual(out.deleted, 1)
        self.assertEqual(len(out.unmatched), 1)
        self.assertEqual([o.id for o in isl.objects], [5, 7])

    def test_editing_an_added_object_updates_its_entry(self):
        data = edits.empty()
        edits.record_new(data, r"data3d\stodola.p3d", ident(300.0, 11.0, 300.0), 10.0)
        edits.record_move(data, 1234, r"data3d\stodola.p3d", (300.0, 300.0), ident(330.0, 11.0, 300.0), 10.0)
        self.assertEqual(data["objects"], {})
        self.assertEqual(data["new"][0]["matrix"][9], 330.0)
        edits.record_delete(data, 1234, r"data3d\stodola.p3d", (330.0, 300.0))
        self.assertEqual(data["new"], [])

    def test_mission_import(self):
        cfg = """class CfgVehicles { class All { simulation=""; }; class House: All { simulation="house"; };
                 class Land_Barn: House { model="\\o\\hous\\stodola2"; }; class Car: All { simulation="car"; model="jeep"; }; };"""
        sqm = """version=11; class Mission { class Vehicles { items=2;
                 class Item0 { position[]={1200.5,0.2,3400}; azimut=90; vehicle="Land_Barn"; };
                 class Item1 { position[]={10,0,10}; vehicle="Car"; }; }; };"""
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d) / "test.EdenXL"
            folder.mkdir()
            (folder / "mission.sqm").write_text(sqm, encoding="latin-1")
            data = edits.empty()
            n, skipped = edits.import_mission(data, folder, [cfg])
            self.assertEqual((n, skipped), (1, ["car"]))
            self.assertEqual(data["new"][0]["model"], "o\\hous\\stodola2.p3d")
            self.assertAlmostEqual(data["new"][0]["matrix"][6], 1.0)  # facing east
            edits.import_mission(data, folder, [cfg])
            self.assertEqual(len(data["new"]), 1)  # imported again: replaced, not doubled


class InstallTests(unittest.TestCase):
    def _folders(self, d):
        game, mod = Path(d) / "game", Path(d) / "mod"
        (game / "Worlds").mkdir(parents=True)
        (mod / "bin").mkdir(parents=True)
        (mod / "bin" / "config.bin").write_bytes(b"old config")
        m = mod / "missions" / "gp_campaign.Eden"
        m.mkdir(parents=True)
        (m / "mission.sqm").write_text("position[]={100.5,0,200};\nname=1;\n", encoding="latin-1")
        (m / "init.sqs").write_text("gpCampaign\n", encoding="latin-1")
        wrp_file = Path(d) / "edenxl.wrp"
        wrp_file.write_bytes(b"island")
        cfg = Path(d) / "edenxl_cfgworlds.cpp"
        cfg.write_text('class CfgWorlds { class EdenXL { worldName="edenxl.wrp"; }; };\n')
        return game, mod, wrp_file, cfg

    @staticmethod
    def _fake_merge(cmd, **kwargs):
        out = Path(cmd[cmd.index("-o") + 1])
        out.write_bytes(Path(cmd[3]).read_bytes() + b"+world edenxl.wrp")
        import subprocess as sp
        return sp.CompletedProcess(cmd, 0, "", "")

    def test_install(self):
        with tempfile.TemporaryDirectory() as d:
            game, mod, w, cfg = self._folders(d)
            install.install(str(w), str(cfg), str(mod), "tools", run=self._fake_merge, check_running=lambda: False)
            self.assertEqual((mod / "islands" / "edenxl.wrp").read_bytes(), b"island")
            self.assertEqual(list((game / "Worlds").iterdir()), [])  # the game folder is left alone
            self.assertIn('worldName="\\mod\\islands\\edenxl.wrp"', (mod / "islands" / "EdenXL.cpp").read_text())
            self.assertEqual((mod / "bin" / "config.bin").read_bytes(), b"old config+world edenxl.wrp")
            self.assertEqual((mod / "bin" / "config.bin.before-edenxl").read_bytes(), b"old config")
            mission = mod / "missions" / "gp_campaign.EdenXL"
            self.assertIn("position[]={201,0,400};", (mission / "mission.sqm").read_text())
            self.assertEqual((mission / "init.sqs").read_text(), "gpCampaign\n")
            # after `gr mod` rewrites the config, a new install merges into the new one
            (mod / "bin" / "config.bin").write_bytes(b"new config")
            install.install(str(w), str(cfg), str(mod), "tools", run=self._fake_merge, check_running=lambda: False)
            self.assertEqual((mod / "bin" / "config.bin").read_bytes(), b"new config+world edenxl.wrp")
            self.assertEqual((mod / "bin" / "config.bin.before-edenxl").read_bytes(), b"new config")

    def test_install_also_copies_the_island_into_other_mods(self):
        with tempfile.TemporaryDirectory() as d:
            game, mod, w, cfg = self._folders(d)
            (w.parent / "islands" / "zaklady").mkdir(parents=True)
            (w.parent / "islands" / "zaklady" / "kostel.p3d").write_bytes(b"foundation")
            other = Path(d) / "campaign" / "GhostRecon"
            (other / "bin").mkdir(parents=True)
            (other / "bin" / "config.bin").write_bytes(b"its config")
            install.install(str(w), str(cfg), str(mod), "tools", run=self._fake_merge, also=[str(other)],
                            check_running=lambda: False)
            self.assertEqual((other / "islands" / "edenxl.wrp").read_bytes(), b"island")
            self.assertEqual((other / "islands" / "zaklady" / "kostel.p3d").read_bytes(), b"foundation")
            self.assertIn('worldName="\\GhostRecon\\islands\\edenxl.wrp"', (other / "islands" / "EdenXL.cpp").read_text())
            self.assertEqual((other / "bin" / "config.bin").read_bytes(), b"its config")  # its own gr mod merges it
            self.assertFalse((other / "missions").exists())

    def test_install_waits_for_a_gr_mod_rebuild(self):
        with tempfile.TemporaryDirectory() as d:
            game, mod, w, cfg = self._folders(d)
            with self.assertRaises(RuntimeError):
                install.install(str(w), str(cfg), str(mod), "tools", run=self._fake_merge, check_running=lambda: True)
            self.assertFalse((mod / "islands").exists())


class HeightmapTests(unittest.TestCase):
    def test_png_round_trip_moves_objects_with_ground(self):
        isl = synthetic_island()
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "h.png"
            lo, hi = heightmap.export_png(isl, p)
            before = list(isl.heights)
            house = isl.objects[0]
            above = house.y - isl.height_at(house.x, house.z, G)
            heightmap.import_png(isl, p, G)
            step = (hi - lo) / 65535
            for a, b in zip(before, isl.heights):
                self.assertAlmostEqual(a, b, delta=step)
            # raise everything 10 m via the range and check objects follow
            heightmap.import_png(isl, p, G, lo + 10, hi + 10)
            house = isl.objects[0]
            self.assertAlmostEqual(house.y - isl.height_at(house.x, house.z, G), above, places=2)
            self.assertAlmostEqual(isl.heights[0], before[0] + 10, delta=step * 2)


if __name__ == "__main__":
    unittest.main()


class FinishTests(unittest.TestCase):
    def test_road_end_joined_by_its_first_connection_is_turned(self):
        isl = wrp.Island.flat(64, 10.0)
        road = wrp.WorldObject(1, r"data3d\asfaltka25.p3d", ident(500.0, 10.0, 484.375))  # its end at z 496.875
        end = wrp.WorldObject(2, r"data3d\asfaltka6konec.p3d", ident(500.0, 10.0, 500.0))  # first connection there
        isl.objects = [road, end]
        self.assertEqual(finish.turn_road_ends(isl, Classifier()), 1)
        self.assertEqual(end.matrix[8], -1)  # half a turn
        self.assertEqual((end.x, end.z), (500.0, 500.0))
        self.assertEqual(finish.turn_road_ends(isl, Classifier()), 0)  # now the right way round

    def test_trees_go_round_slabs_on_the_grass(self):
        isl = wrp.Island.flat(16, 10.0)
        isl.textures = [r"landtext\tntntntn.pac", r"o\beton.pac"]
        n = isl.grid
        for x, z in ((5, 5), (6, 5)):
            isl.tex[z * n + x] = 1
        import random

        placed = finish.square_trees(isl, Classifier(), {}, G, random.Random(1))
        self.assertEqual(placed, 24)  # 6 cell sides, 4 trees each
        slab = {(5, 5), (6, 5)}
        for o in isl.objects:
            self.assertNotIn((int(o.x // G), int(o.z // G)), slab)


class FoundationTests(unittest.TestCase):
    def _house(self):
        from gpisland import catalogue as c

        b = c.Building(r"data3d\dum01.p3d", "small house", 10.0, 8.0, 6.0, 1, 2, "house", "HouseX")
        b.centre_y, b.foot_x0, b.foot_x1, b.foot_z0, b.foot_z1 = 3.0, -5.0, 5.0, -4.0, 4.0
        return b

    def test_building_on_a_slope_stands_on_its_highest_ground_with_a_foundation(self):
        from gpisland import foundation

        isl = wrp.Island.flat(64, 10.0)
        for i in range(isl.grid):
            for j in range(isl.grid):
                isl.heights[j * isl.grid + i] = 10.0 + i  # rises 1 m per 50 m east
        b = self._house()
        o = wrp.WorldObject(1, b.model, ident(500.0, 0.0, 500.0))
        o.matrix[10] = isl.height_at(500.0, 500.0, G) + b.centre_y  # where the game would drop it
        isl.objects = [o]
        out = foundation.seat(isl, Classifier(), {b.model.lower(): b}, G, set(), None)
        top = isl.height_at(505.0, 500.0, G)  # its east (uphill) wall
        self.assertAlmostEqual(o.y, top + 0.02 + b.centre_y, places=3)
        self.assertEqual((out.buildings, out.with_foundation, out.sinking_after), (1, 1, 0))
        base = next(f for f in isl.objects if f.name.startswith(foundation.MOD_PATH))
        self.assertAlmostEqual(base.y, top + 0.02 - foundation.TOP_DROP, places=3)  # just under the floor
        self.assertEqual((base.x, base.z), (o.x, o.z))
        self.assertIn(base.name, foundation.keep_list(isl, Classifier(), {b.model.lower(): b}))

    def test_flat_ground_needs_no_foundation(self):
        from gpisland import foundation

        isl = wrp.Island.flat(64, 10.0)
        b = self._house()
        isl.objects = [wrp.WorldObject(1, b.model, ident(500.0, 13.0, 500.0))]
        out = foundation.seat(isl, Classifier(), {b.model.lower(): b}, G, set(), None)
        self.assertEqual((out.with_foundation, len(isl.objects)), (0, 1))

    def test_foundation_model_is_an_mlod_with_its_special_lods(self):
        import struct

        from gpisland import foundation, mlod

        data = foundation.foundation_mlod(self._house())
        self.assertEqual(data[:4], b"MLOD")
        self.assertEqual(struct.unpack("<I", data[8:12])[0], 5)
        self.assertEqual(data.count(b"SP3X"), 5)
        self.assertTrue(data.endswith(struct.pack("<f", mlod.LOD_ROADWAY)))

    def test_a_high_door_gets_steps_down_to_the_ground(self):
        from gpisland import foundation

        isl = wrp.Island.flat(64, 10.0)
        for i in range(isl.grid):
            for j in range(isl.grid):
                isl.heights[j * isl.grid + i] = 10.0 + 8.0 * i  # rises 8 m per 50 m east
        b = self._house()
        b.door_x, b.door_z = -5.0, 0.0  # on the west (downhill) wall
        isl.objects = [wrp.WorldObject(1, b.model, ident(500.0, 0.0, 500.0))]
        out = foundation.seat(isl, Classifier(), {b.model.lower(): b}, G, set(), None, steps=True)
        self.assertEqual(out.stairs, 1)
        stair = next(o for o in isl.objects if "schody" in o.name)
        self.assertEqual((round(stair.x, 3), round(stair.z, 3)), (495.0, 500.0))  # at the west wall
        self.assertEqual((stair.matrix[6], stair.matrix[8]), (-1.0, 0.0))  # facing west, away from the house
        self.assertAlmostEqual(stair.y, isl.objects[0].y - b.centre_y, places=3)  # its top at the floor


class SeaFloorTests(unittest.TestCase):
    def test_deep_ground_becomes_sea_floor_with_a_shore_band(self):
        corners = [("tn", "ps")[k >> b & 1] for k in range(16) for b in range(4)]
        names = ["eden\\" + "".join(corners[k * 4:k * 4 + 4]) + ".pac" for k in range(16)]
        isl = wrp.Island.flat(16, -10.0)
        isl.textures = names
        for j in range(isl.grid):
            for i in range(isl.grid):
                isl.heights[j * isl.grid + i] = 5.0 - 2.0 * i  # land in the west, sea deepening east
        changed = ground.sea_floor(isl)  # every cell was grass (tile 0: tntntntn)
        tiles = ground.Tiles(isl.textures)
        self.assertEqual(tiles.corners(isl.t(1, 5)), ("tn",) * 4)  # dry land stays
        self.assertEqual(tiles.corners(isl.t(8, 5)), ("ps",) * 4)  # 11 m down: sea floor
        self.assertEqual(tiles.corners(isl.t(3, 5)), ("tn", "ps", "tn", "ps"))  # the shore: a border tile
        self.assertGreater(len(changed), 0)
        self.assertEqual(ground.sea_floor(isl), [])


class ForestTests(unittest.TestCase):
    """Forest blocks as stock islands have them (gpisland/forest.py)."""

    def _island(self, names):
        from gpisland import forest

        isl = synthetic_island()
        for i in range(len(isl.heights)):
            isl.heights[i] = 20.0
        n = isl.grid
        isl.heights[4 * n + 5] = 25.0  # the cell (4, 4) falls differently on its two triangles
        isl.heights[5 * n + 5] = 22.0
        isl.objects = [wrp.WorldObject(i + 1, m, [1.0, 0.07, 0.0, 0.0, 1.0, 0.0, 0.0, 0.07, 1.0, 226.0, 40.0, 224.0])
                       for i, m in enumerate(names(forest))]
        return forest, isl

    def test_each_half_lies_on_its_own_triangle(self):
        forest, isl = self._island(lambda f: [f.T1, f.T2])
        self.assertGreater(forest.misfit(isl, G), 1.0)
        out = forest.relay(isl, Classifier(), {}, G)
        self.assertEqual((out.pairs, out.halves_added, len(isl.objects)), (2, 0, 2))
        self.assertAlmostEqual(forest.misfit(isl, G), 0.0, places=6)
        for o in isl.objects:  # any point of the half's triangle: the block's floor is the ground there
            b = forest.CENTRES[o.name]
            for px, pz in ((15.0, 5.0), (20.0, 20.0)) if o.name == forest.T1 else ((-15.0, -5.0), (-20.0, -20.0)):
                x, y, z = px - b[0], -b[1], pz - b[2]  # a point on the model's floor, about its centre
                m = o.matrix
                self.assertAlmostEqual(m[10] + x * m[1] + y * m[4] + z * m[7],
                                       isl.surface_y(225.0 + px, 225.0 + pz, G), places=3)

    def test_a_half_alone_gets_the_other(self):
        forest, isl = self._island(lambda f: [f.T2])
        self.assertEqual(forest.relay(isl, Classifier(), {}, G).halves_added, 1)
        self.assertEqual(sorted(o.name for o in isl.objects), [forest.T1, forest.T2])
        forest, isl = self._island(lambda f: [f.T2])  # unless it was taken out by hand
        self.assertEqual(forest.relay(isl, Classifier(), {}, G, {(4, 4)}).halves_added, 0)

    def test_corner_block_is_flat(self):
        forest, isl = self._island(lambda f: [f.CORNER])
        forest.relay(isl, Classifier(), {}, G)
        self.assertEqual((len(isl.objects), isl.objects[0].matrix[1], isl.objects[0].matrix[7]), (1, 0.0, 0.0))


class MilitaryTests(unittest.TestCase):
    def test_stock_ids_repeat(self):
        from gpisland import military

        stock = {42: [r"data3d\budova1.p3d", r"data3d\les ctverec pruchozi_t2.p3d"]}
        barracks = wrp.WorldObject(42, r"data3d\budova4_in.p3d", [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0])
        forest = wrp.WorldObject(42, r"data3d\les ctverec pruchozi_t2.p3d", [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0])
        self.assertEqual(military.stock_of(barracks, stock), r"data3d\budova1.p3d")  # swapped: what it was
        self.assertEqual(military.stock_of(forest, stock), r"data3d\les ctverec pruchozi_t2.p3d")

    def test_fence_runs(self):
        from gpisland import military

        def panel(x, z, a):
            ca, sa = math.cos(a), math.sin(a)
            return wrp.WorldObject(1, r"data3d\pletivo.p3d", [ca, 0, -sa, 0, 1, 0, sa, 0, ca, x, 0, z])

        line = [panel(6.0 * i, 0.0, 0.0) for i in range(4)]  # end to end along x
        side = [panel(30.0, 3.0 + 6.0 * i, math.pi / 2) for i in range(2)]  # a run at right angles
        apart = [panel(100.0, 0.0, 0.0)]  # same line, far off: a run of its own
        runs = military._runs(line + side + apart, 6.05)
        self.assertEqual(sorted(len(r) for r in runs), [1, 2, 4])

    def test_quarter_turn(self):
        from gpisland import military

        m = [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 5.0, 0.0, 5.0]
        military._turn(m)
        self.assertEqual((m[0], m[2], m[6], m[8]), (0.0, 1.0, -1.0, -0.0))


class VegcheckTests(unittest.TestCase):
    def test_forest_gaps_and_leaning_trees(self):
        from gpisland import forest, vegcheck

        h = array("f", [2.0 * (i % 4) for i in range(16)])  # ground rising 2 m a cell to the east
        isl = wrp.Island(4, h, array("H", [0] * 16), [""])
        flat = [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 75.0, 0.0, 75.0]
        block = wrp.WorldObject(1, forest.T1, list(flat))
        tree = wrp.WorldObject(2, r"data3d\str_lipa.p3d", [1, 0, 0, 0.1, 1, 0, 0, 0, 1, 20, 0, 20])
        isl.objects = [block, tree]
        cls = Classifier()
        c = vegcheck.check(isl, cls, G)
        self.assertGreater(max(c.forest[0].floats, c.forest[0].sinks), 0.9)  # a half laid flat on a slope
        self.assertEqual(len(c.tilted), 1)
        self.assertEqual(vegcheck.upright(isl, cls), 1)
        self.assertLess(vegcheck.tilt_deg(tree), 0.01)
        forest.relay(isl, cls, {}, G)
        c = vegcheck.check(isl, cls, G)
        self.assertEqual(c.blocks, 2)
        self.assertLess(max(max(s.floats, s.sinks) for s in c.forest), 0.01)

    def test_corner_block_must_be_flat(self):
        from gpisland import forest, vegcheck

        isl = wrp.Island(4, array("f", [2.0 * (i % 4) for i in range(16)]), array("H", [0] * 16), [""])
        corner = wrp.WorldObject(1, forest.CORNER, [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 75.0, 0.0, 75.0])
        isl.objects = [corner]
        self.assertEqual(vegcheck.block_gap(corner, isl, G), (0.0, 0.0))  # the engine bends it to the ground
        corner.matrix[1] = 0.04  # slanted to that ground as well: the slope counts twice
        self.assertGreater(vegcheck.block_gap(corner, isl, G)[0], 0.9)

