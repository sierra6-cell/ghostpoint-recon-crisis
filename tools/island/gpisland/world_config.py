"""Town anchors from an island's CfgWorlds class, and the new island's CfgWorlds class."""

from __future__ import annotations

import copy
import re
from pathlib import Path

from . import config
from .enlarge import Anchor, transform_point

SKIP_TYPES = {"namemarine", "viewpoint", "namevillage_marine"}


def find_world(root: config.ConfigClass, world: str) -> config.ConfigClass:
    cls = root.get("CfgWorlds", world)
    if not isinstance(cls, config.ConfigClass) or cls.forward:
        raise ValueError(f"CfgWorlds >> {world} not found in the config")
    return cls


def anchors_from_names(world_cls: config.ConfigClass) -> list[Anchor]:
    names = world_cls.get("Names")
    out = []
    if not isinstance(names, config.ConfigClass):
        return out
    for key, item in names.entries.items():
        if not isinstance(item, config.ConfigClass):
            continue
        pos = item.get("position")
        kind = str(item.get("type") or "")
        if not isinstance(pos, list) or len(pos) < 2 or kind.lower() in SKIP_TYPES:
            continue
        out.append(Anchor(str(item.get("name") or key), float(pos[0]), float(pos[1]), None, kind))
    return out


def airfield_anchor(world_cls: config.ConfigClass, radius: float) -> Anchor | None:
    """The runway is ground texture, not objects, so it is kept whole around the
    ILS point (the runway threshold) or it would come out twice as wide."""
    ils = world_cls.get("ilsPosition")
    if isinstance(ils, list) and len(ils) >= 2:
        anchor = Anchor("Airfield (ILS)", float(ils[0]), float(ils[1]), radius, "airfield")
        anchor.ground = _runway_ground(world_cls, anchor.x, anchor.z)
        return anchor
    return None


RUNWAY_LENGTH = 1150.0  # metres of runway beyond the ILS point (Everon's is 1127)
RUNWAY_MARGIN = 75.0


def _runway_ground(world_cls: config.ConfigClass, x: float, z: float) -> tuple[float, float, float]:
    """The circle of ground that must keep its size: the runway runs from the ILS point
    against the landing direction."""
    d = world_cls.get("ilsDirection")
    dx, dz = float(d[0]), float(d[-1]) if isinstance(d, list) and len(d) >= 3 else (0.0, 0.0)
    norm = (dx * dx + dz * dz) ** 0.5
    half = RUNWAY_LENGTH / 2
    if norm == 0:
        return x, z, RUNWAY_LENGTH + RUNWAY_MARGIN
    return x - dx / norm * half, z - dz / norm * half, half + RUNWAY_MARGIN


def load_anchor_file(path: str | Path) -> list[Anchor]:
    """Extra places to move whole, one per line: `name, x, z[, radius]`."""
    out = []
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        parts = [p.strip() for p in line.split(",")]
        r = float(parts[3]) if len(parts) > 3 and parts[3] else None
        out.append(Anchor(parts[0], float(parts[1]), float(parts[2]), r, "extra"))
    return out


_SUM = re.compile(r"\s*[-+]?\d+(?:\.\d+)?(?:\s*[-+]\s*\d+(?:\.\d+)?)*\s*")
_TERM = re.compile(r"[-+]?\s*\d+(?:\.\d+)?")


def _number(v) -> float | None:
    """A config array item as a number. Everon's taxi paths are written as
    expressions in strings ("4772+69"), which the engine evaluates."""
    if isinstance(v, (int, float)):
        return float(v)
    if isinstance(v, str) and _SUM.fullmatch(v):
        return sum(float(t.replace(" ", "")) for t in _TERM.findall(v))
    return None


def _numbers(v: list) -> list[float] | None:
    out = [_number(c) for c in v]
    return None if any(c is None for c in out) else out


def _move_positions(cls: config.ConfigClass, blocks, changed: list[str], path: str) -> None:
    for key, v in list(cls.entries.items()):
        here = f"{path}{key}"
        if isinstance(v, config.ConfigClass):
            if not v.forward:
                _move_positions(v, blocks, changed, here + ".")
            continue
        if not isinstance(v, list):
            continue
        nums = _numbers(v)
        if nums is None:
            continue
        if key.lower().startswith("ilstaxi") and len(nums) % 2 == 0:
            # taxi paths: x, z pairs (WorldInit.cpp GetPosArray)
            flat = []
            for i in range(0, len(nums), 2):
                x, z = transform_point(blocks, nums[i], nums[i + 1])
                flat += [round(x, 2), round(z, 2)]
            cls.entries[key] = flat
            changed.append(here)
            continue
        if not key.lower().endswith(("position", "pos")):
            continue
        if len(nums) == 2:
            x, z = transform_point(blocks, nums[0], nums[1])
            cls.entries[key] = [round(x, 2), round(z, 2)]
            changed.append(here)
        elif len(nums) == 3:
            # x, z first (UIMap reads centerPosition[0] and [1]), then a height
            x, z = transform_point(blocks, nums[0], nums[1])
            cls.entries[key] = [round(x, 2), round(z, 2), v[2]]
            changed.append(here)


def new_world_class(world_cls: config.ConfigClass, new_name: str, blocks, description: str, hamlets=(),
                    city=None, capital: str | None = None, keep: list[str] | None = None) -> tuple[str, list[str]]:
    """CfgWorlds text for the enlarged island: derives from the stock island and
    overrides its file name and whatever moved (every *Position entry, including
    Names, and the airfield taxi paths). A CfgWorldList entry puts it in the game's
    island lists."""
    moved = config.ConfigClass(new_name, world_cls.name)
    # The stock world is read-only (access=3) and the new class would inherit that, so a
    # later merge of a rebuilt island could not update it.
    moved.entries["access"] = 0
    changed: list[str] = []
    body = copy.deepcopy(world_cls)
    _move_positions(body, blocks, changed, "")
    for path in changed:
        top = path.split(".", 1)[0]
        moved.entries[top] = body.entries[top]
    names = moved.entries.get("Names")
    for i, h in enumerate(hamlets, 1):
        place = config.ConfigClass(f"Hamlet{i:02d}")
        place.entries["name"] = h.name
        place.entries["position"] = [round(h.x, 2), round(h.z, 2), 30]
        names.entries[place.name] = place
    if city is not None:
        place = config.ConfigClass("City01")
        place.entries["name"] = city.name
        place.entries["position"] = [round(city.x, 2), round(city.z, 2), 300]
        if city.kind:
            place.entries["type"] = city.kind
        names.entries[place.name] = place
    if capital:
        # the campaign makes the biggest town the capital unless a name says otherwise
        old = next((c for c in names.entries.values()
                    if isinstance(c, config.ConfigClass) and str(c.get("name") or "").lower() == capital.lower()), None)
        if old is None:
            raise ValueError(f"no Names entry called {capital!r} to keep as the capital")
        old.entries["type"] = "NameCityCapital"
    # models the island raises a little above where the game would drop them (see
    # catalogue.HEIGHT_FIX; the engine keeps their height only when they are listed)
    from .catalogue import HEIGHT_FIX

    moved.entries["keepBuildingHeights"] = keep if keep is not None else sorted(m for m, fix in HEIGHT_FIX.items() if fix > 0)
    moved.entries["worldName"] = f"{new_name.lower()}.wrp"  # otherwise inherited: the stock island would load
    moved.entries["description"] = description
    root = config.ConfigClass("CfgWorlds")
    # Empty stubs with the real inheritance, not `class X;`: the engine's text parser
    # stops at a forward declaration, and `config merge` then adds nothing and says
    # nothing. The stock classes have access=3, so these leave them untouched.
    if world_cls.base:
        root.entries[world_cls.base] = config.ConfigClass(world_cls.base)
    root.entries[world_cls.name] = config.ConfigClass(world_cls.name, world_cls.base)
    root.entries[new_name] = moved
    world_list = config.ConfigClass("CfgWorldList")
    world_list.entries[new_name] = config.ConfigClass(new_name)
    header = (
        f"// {new_name}: {world_cls.name} at twice the width, written by tools/island (gpisland enlarge).\n"
        f"// Merge into the mod's config (Tools config merge) and put {new_name.lower()}.wrp in worlds\\.\n"
    )
    return header + config.emit(root) + config.emit(world_list), changed
