"""Town anchors from an island's CfgWorlds class, and the new island's CfgWorlds class."""

from __future__ import annotations

import copy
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
        return Anchor("Airfield (ILS)", float(ils[0]), float(ils[-1]), radius, "airfield")
    return None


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


def _move_positions(cls: config.ConfigClass, blocks, changed: list[str], path: str) -> None:
    for key, v in list(cls.entries.items()):
        here = f"{path}{key}"
        if isinstance(v, config.ConfigClass):
            if not v.forward:
                _move_positions(v, blocks, changed, here + ".")
            continue
        if not isinstance(v, list):
            continue
        if key.lower().startswith("ilstaxi") and len(v) % 2 == 0 and all(isinstance(c, (int, float)) for c in v):
            # taxi paths: x, z pairs (WorldInit.cpp GetPosArray)
            flat = []
            for i in range(0, len(v), 2):
                x, z = transform_point(blocks, float(v[i]), float(v[i + 1]))
                flat += [round(x, 2), round(z, 2)]
            cls.entries[key] = flat
            changed.append(here)
            continue
        if not key.lower().endswith("position"):
            continue
        if len(v) == 2 and all(isinstance(c, (int, float)) for c in v):
            x, z = transform_point(blocks, float(v[0]), float(v[1]))
            cls.entries[key] = [round(x, 2), round(z, 2)]
            changed.append(here)
        elif len(v) == 3 and all(isinstance(c, (int, float)) for c in v):
            # x, z first (UIMap reads centerPosition[0] and [1]), then a height
            x, z = transform_point(blocks, float(v[0]), float(v[1]))
            cls.entries[key] = [round(x, 2), round(z, 2), v[2]]
            changed.append(here)


def new_world_class(world_cls: config.ConfigClass, new_name: str, blocks, description: str) -> tuple[str, list[str]]:
    """CfgWorlds text for the enlarged island: derives from the stock island and
    overrides only what moved (every *Position entry, including Names, and the
    airfield taxi paths)."""
    moved = config.ConfigClass(new_name, world_cls.name)
    changed: list[str] = []
    body = copy.deepcopy(world_cls)
    _move_positions(body, blocks, changed, "")
    for path in changed:
        top = path.split(".", 1)[0]
        moved.entries[top] = body.entries[top]
    moved.entries["description"] = description
    root = config.ConfigClass("CfgWorlds")
    root.entries[world_cls.name] = config.ConfigClass(world_cls.name, forward=True)
    root.entries[new_name] = moved
    header = (
        f"// {new_name}: {world_cls.name} at twice the width, written by tools/island (gpisland enlarge).\n"
        f"// Merge into the mod's config (Tools config merge) and put {new_name.lower()}.wrp in worlds\\.\n"
    )
    return header + config.emit(root), changed
