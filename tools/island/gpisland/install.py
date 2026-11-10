"""Put an enlarged island where the game finds it, for a test.

- worlds\\<name>.wrp goes in the game folder. It is only ever added: a different file of
  that name stops the install, because that folder holds the stock game.
- The island's CfgWorlds text is merged into the mod's bin\\config.bin. `gr mod` rewrites
  that file, so run this again after `gr mod`.
- The campaign template mission is copied for the new world, with the team's start
  moved to the matching place on the bigger island.

Merging runs PoseidonTools (without --force-overwrite: the stock world classes in the
island's text are empty stubs, which that option would let strip their inheritance).
"""

from __future__ import annotations

import re
import shutil
import subprocess
from pathlib import Path

POSITION = re.compile(r"(position\[\]=\{)(-?[\d.]+),(-?[\d.]+),(-?[\d.]+)(\};)")


def add_world(wrp: Path, game: Path, name: str) -> str:
    worlds = next((d for d in game.iterdir() if d.is_dir() and d.name.lower() == "worlds"), game / "Worlds")
    target = worlds / f"{name}.wrp"
    data = wrp.read_bytes()
    if target.exists():
        if target.read_bytes() == data:
            return f"{target} is already this island"
        raise FileExistsError(f"{target} exists and is different: nothing in the game folder is replaced")
    with open(target, "xb") as out:  # refuses to open an existing file
        out.write(data)
    return f"added {target}"


def double_positions(text: str, scale: int = 2) -> str:
    def repl(m: re.Match) -> str:
        return f"{m.group(1)}{float(m.group(2)) * scale:g},{m.group(3)},{float(m.group(4)) * scale:g}{m.group(5)}"

    return POSITION.sub(repl, text)


def add_mission(mod: Path, world: str, template: str = "gp_campaign.Eden") -> str:
    source = mod / "missions" / template
    if not source.is_dir():
        raise FileNotFoundError(f"{source} not found: run gr mod first")
    target = mod / "missions" / f"{template.rsplit('.', 1)[0]}.{world}"
    target.mkdir(exist_ok=True)
    for f in source.iterdir():
        if f.name.lower() == "mission.sqm":
            (target / f.name).write_text(double_positions(f.read_text(encoding="latin-1")), encoding="latin-1")
        elif f.is_file():
            shutil.copyfile(f, target / f.name)
    return f"wrote {target}"


def merge_config(tools: str, cfg: Path, mod: Path, world: str, run=subprocess.run) -> str:
    """Merge the island's config into the mod's current one (`gr mod` may have just
    rewritten it), first keeping a copy of it if it doesn't have this island yet."""
    bin_dir = next(d for d in mod.iterdir() if d.is_dir() and d.name.lower() == "bin")
    target = next(f for f in bin_dir.iterdir() if f.name.lower() == "config.bin")
    backup = target.with_name(f"{target.name}.before-{world.lower()}")
    if f"{world.lower()}.wrp".encode() not in target.read_bytes():
        shutil.copyfile(target, backup)
    temp = target.with_name(f"{target.name}.new")
    result = run([tools, "config", "merge", str(target), str(cfg), "-o", str(temp)], capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError(f"config merge failed: {result.stderr}")
    temp.replace(target)
    return f"merged {cfg.name} into {target} (old file kept as {backup.name})"


def install(wrp: str, cfg: str, game: str, mod: str, tools: str, world: str = "EdenXL", run=subprocess.run) -> list[str]:
    game_dir, mod_dir = Path(game), Path(mod)
    return [
        add_world(Path(wrp), game_dir, world.lower()),
        merge_config(tools, Path(cfg), mod_dir, world, run),
        add_mission(mod_dir, world),
    ]
