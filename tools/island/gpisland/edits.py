"""Hand edits to a built island, kept in a file and applied after every rebuild.

The file is JSON:

    {
      "version": 1,
      "objects": {"<object id>": {"model": "...", "was": [x, z], "matrix": [12 numbers]}  # moved
                  "<object id>": {"model": "...", "was": [x, z], "deleted": true}},
      "new": [{"model": "...", "matrix": [12 numbers], "source": "blender" | "mission:<name>"}]
    }

A matrix is the engine's (aside, up, dir, position), except that its height is the height
above the ground, so an edit still sits on the ground if a rebuild changes the land.

A generated island gets the same object ids from the same inputs, but a change to the
generator can shift them, so an edit names its object by id and also by model and
position (`was`): if the id no longer holds that model there, the nearest object of that
model within a few metres is taken instead. Edits that match nothing are reported.
"""

from __future__ import annotations

import json
import math
from dataclasses import dataclass, field
from pathlib import Path

from . import config
from .wrp import Island, WorldObject

VERSION = 1
SAME_PLACE = 1.0  # metres: the object is still where it was edited
NEAR = 4.0  # metres: a moved-id fallback may look this far


def empty() -> dict:
    return {"version": VERSION, "objects": {}, "new": []}


def load(path: str | Path) -> dict:
    p = Path(path)
    if not p.exists():
        return empty()
    data = json.loads(p.read_text(encoding="utf-8"))
    data.setdefault("objects", {})
    data.setdefault("new", [])
    return data


def save(data: dict, path: str | Path) -> None:
    Path(path).write_text(json.dumps(data, indent=1, sort_keys=True) + "\n", encoding="utf-8")


def to_stored(matrix: list[float], ground: float) -> list[float]:
    """An engine matrix with its height made relative to the ground."""
    m = [round(float(v), 4) for v in matrix]
    m[10] = round(float(matrix[10]) - ground, 4)
    return m


def from_stored(stored: list[float], ground: float) -> list[float]:
    m = [float(v) for v in stored]
    m[10] = m[10] + ground
    return m


@dataclass
class Applied:
    moved: int = 0
    deleted: int = 0
    added: int = 0
    unmatched: list[str] = field(default_factory=list)

    def text(self) -> str:
        line = f"Hand edits: {self.moved} moved, {self.deleted} deleted, {self.added} added"
        if self.unmatched:
            line += f"; {len(self.unmatched)} no longer match anything: " + "; ".join(self.unmatched[:20])
        return line


def _find(island: Island, by_id: dict, oid: str, entry: dict) -> WorldObject | None:
    model = entry.get("model", "").lower()
    wx, wz = entry.get("was", [None, None])[:2]
    o = by_id.get(int(oid)) if oid.lstrip("-").isdigit() else None
    if o is not None and o.name.lower() == model and (wx is None or math.hypot(o.x - wx, o.z - wz) <= SAME_PLACE):
        return o
    if wx is None:
        return None
    best = None
    for c in island.objects:
        if c.name.lower() == model:
            d = math.hypot(c.x - wx, c.z - wz)
            if d <= NEAR and (best is None or d < best[0]):
                best = (d, c)
    return best[1] if best else None


def apply(island: Island, data: dict, land_grid: float = 50.0) -> Applied:
    """Move and delete the edited objects, then add the new ones."""
    out = Applied()
    by_id = {o.id: o for o in island.objects}
    next_id = island.max_object_id() + 1  # before deleting: a deleted object's id is not given out again
    gone: set[int] = set()
    for oid, entry in data.get("objects", {}).items():
        o = _find(island, by_id, oid, entry)
        if o is None:
            was = entry.get("was", ["?", "?"])
            out.unmatched.append(f"{entry.get('model', '?')} at ({was[0]:.0f}, {was[1]:.0f})" if was[0] != "?" else str(oid))
            continue
        if entry.get("deleted"):
            gone.add(id(o))
            out.deleted += 1
        elif "matrix" in entry:
            m = entry["matrix"]
            o.matrix[:] = from_stored(m, island.height_at(m[9], m[11], land_grid))
            out.moved += 1
    if gone:
        island.objects = [o for o in island.objects if id(o) not in gone]
    for entry in data.get("new", []):
        m = entry["matrix"]
        island.objects.append(WorldObject(next_id, entry["model"], from_stored(m, island.height_at(m[9], m[11], land_grid))))
        next_id += 1
        out.added += 1
    return out


# ---------------------------------------------------------------- recording edits


def record_move(data: dict, oid: int, model: str, was: tuple[float, float], matrix: list[float], ground: float) -> None:
    """A loaded object now stands somewhere else. An object that an earlier edit added
    is updated in the `new` list instead (its id is not stable)."""
    hit = _new_entry(data, model, was, ground_of=None)
    if hit is not None:
        hit["matrix"] = to_stored(matrix, ground)
        return
    data["objects"][str(oid)] = {"model": model, "was": [round(was[0], 3), round(was[1], 3)], "matrix": to_stored(matrix, ground)}


def record_delete(data: dict, oid: int, model: str, was: tuple[float, float]) -> None:
    hit = _new_entry(data, model, was, ground_of=None)
    if hit is not None:
        data["new"].remove(hit)
        return
    data["objects"][str(oid)] = {"model": model, "was": [round(was[0], 3), round(was[1], 3)], "deleted": True}


def record_new(data: dict, model: str, matrix: list[float], ground: float, source: str = "blender") -> None:
    data["new"].append({"model": model, "matrix": to_stored(matrix, ground), "source": source})


def _new_entry(data: dict, model: str, was: tuple[float, float], ground_of=None) -> dict | None:
    for entry in data.get("new", []):
        m = entry["matrix"]
        if entry["model"].lower() == model.lower() and math.hypot(m[9] - was[0], m[11] - was[1]) <= SAME_PLACE:
            return entry
    return None


# ---------------------------------------------------------------- objects placed in a mission


STATIC = ("house", "church", "thing", "thingeffect", "fountain", "streetlamp", "flag")


def vehicle_models(config_texts: list[str]) -> dict[str, tuple[str, str]]:
    """CfgVehicles class -> (shape name, simulation), following inheritance."""
    from .catalogue import shape_name

    classes: dict[str, config.ConfigClass] = {}
    for text in config_texts:
        vehicles = config.parse(text).get("CfgVehicles")
        if isinstance(vehicles, config.ConfigClass):
            for name, cls in vehicles.entries.items():
                if isinstance(cls, config.ConfigClass) and not cls.forward:
                    classes[name.lower()] = cls

    def find(name: str, key: str, depth: int = 0):
        cls = classes.get(name.lower())
        while cls is not None and depth < 50:
            value = cls.entries.get(key)
            if value is not None:
                return value
            cls = classes.get((cls.base or "").lower())
            depth += 1
        return None

    out = {}
    for name in classes:
        model, sim = find(name, "model"), find(name, "simulation")
        if isinstance(model, str) and model and isinstance(sim, str):
            out[name] = (shape_name(model), sim.lower())
    return out


def mission_objects(sqm_text: str, models: dict[str, tuple[str, str]]) -> tuple[list[tuple[str, list[float], float]], list[str]]:
    """The static objects (houses, walls, props) a mission places itself, as (model,
    matrix with height above ground, ...). Units, waypoints and triggers are left out.
    Returns (objects, classes skipped)."""
    root = config.parse(sqm_text)
    vehicles = root.get("Mission", "Vehicles")
    out, skipped = [], []
    if not isinstance(vehicles, config.ConfigClass):
        return out, skipped
    for item in vehicles.entries.values():
        if not isinstance(item, config.ConfigClass):
            continue
        cls = str(item.get("vehicle") or "").lower()
        pos = item.get("position")
        known = models.get(cls)
        if not known or not isinstance(pos, list) or len(pos) < 3:
            skipped.append(cls or "?")
            continue
        shape, sim = known
        if sim not in STATIC:
            skipped.append(cls)
            continue
        a = math.radians(float(item.get("azimut") or 0.0))
        ca, sa = math.cos(a), math.sin(a)
        x, above, z = float(pos[0]), float(pos[1]), float(pos[2])
        out.append((shape, [ca, 0.0, -sa, 0.0, 1.0, 0.0, sa, 0.0, ca, x, above, z]))
    return out, skipped


def import_mission(data: dict, sqm: str | Path, config_texts: list[str]) -> tuple[int, list[str]]:
    """Put a mission's static objects into the edits as new objects. Importing the same
    mission again replaces what it brought before. Returns (objects, classes skipped)."""
    path = Path(sqm)
    if path.is_dir():
        path = path / "mission.sqm"
    source = f"mission:{path.parent.name}"
    objects, skipped = mission_objects(path.read_text(encoding="latin-1"), vehicle_models(config_texts))
    data["new"] = [e for e in data.get("new", []) if e.get("source") != source]
    for model, matrix in objects:
        m = [round(v, 4) for v in matrix]  # height is already above the ground
        data["new"].append({"model": model, "matrix": m, "source": source})
    return len(objects), sorted(set(skipped))
