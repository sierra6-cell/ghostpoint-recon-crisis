import math
import struct
import sys
import tempfile
import unittest
from array import array
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from gpisland import config, heightmap, lzss, preview, world_config, wrp  # noqa: E402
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
            # same ground under it, same height above it
            self.assertAlmostEqual(self.big.height_at(n.x, n.z, G), self.src.height_at(o.x, o.z, G), places=3)
            self.assertAlmostEqual(n.y, o.y, places=3)

    def test_stretched_land(self):
        # far from towns, the new ground at 2p follows the old ground at p (plus noise)
        for x, z in ((6400, 3000), (4000, 9500), (8800, 9800)):
            old = self.src.height_at(x, z, G)
            new = self.big.height_at(2 * x, 2 * z, G)
            self.assertAlmostEqual(new, old, delta=2.5)
        # textures: 2x2 cells per old cell
        self.assertEqual(self.big.t(2 * 121, 2 * 80), self.src.t(121, 80))
        self.assertEqual(self.big.t(2 * 121 + 1, 2 * 80 + 1), self.src.t(121, 80))

    def test_forest_and_road(self):
        forest = [o for o in self.big.objects if "les" in o.name]
        self.assertEqual(len(forest), 4 * 16)
        xs = sorted({o.x for o in forest})
        self.assertEqual(xs, [12000 + 25 + 50 * i for i in range(8)])  # tiles the doubled area exactly
        road = sorted((o for o in self.big.objects if "asfaltka" in o.name), key=lambda o: o.x)
        self.assertEqual(len(road), 20)
        gaps = [b.x - a.x for a, b in zip(road, road[1:])]
        self.assertTrue(all(abs(g - 25) < 1e-3 for g in gaps), gaps)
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
