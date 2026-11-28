"""Put an enlarged island where the game finds it, for a test.

Everything goes in the mod, so the game folder is not touched:
- <mod>\\islands\\<name>.wrp, the island. Config can name a file in an enabled mod's folder
  as \\<mod folder>\\... (QBStream.cpp, ResolveModRootAlias).
- <mod>\\islands\\<World>.cpp, the island's CfgWorlds text. `gr mod` merges every .cpp in
  that folder into the bin\\config.bin it writes and writes a campaign mission for it,
  so the island survives a rebuild.
- That merge and the campaign template mission are also done here, so the island works
  without running `gr mod`.

Merging runs PoseidonTools (without --force-overwrite: the stock world classes in the
island's text are empty stubs, which that option would let strip their inheritance).
"""

from __future__ import annotations

import re
import shutil
import subprocess
from pathlib import Path

POSITION = re.compile(r"(position\[\]=\{)(-?[\d.]+),(-?[\d.]+),(-?[\d.]+)(\};)")


def add_world(wrp: Path, mod: Path, name: str) -> Path:
    folder = mod / "islands"
    folder.mkdir(exist_ok=True)
    target = folder / f"{name}.wrp"
    shutil.copyfile(wrp, target)
    # the foundation models the island names (gpisland/foundation.py), built next to it
    models = wrp.parent / "islands" / "zaklady"
    if models.is_dir():
        dest = folder / "zaklady"
        if dest.is_dir():
            shutil.rmtree(dest)
        shutil.copytree(models, dest)
    return target


def island_config(cfg: Path, mod: Path, name: str, world: str) -> Path:
    """The island's config, pointing at its file in the mod's islands folder."""
    text = cfg.read_text(encoding="latin-1")
    world_name = f'worldName="{name}.wrp"'
    if world_name not in text:
        raise ValueError(f"{cfg} has no {world_name}")
    text = text.replace(world_name, f'worldName="\\{mod.resolve().name}\\islands\\{name}.wrp"')
    target = mod / "islands" / f"{world}.cpp"
    target.write_text(text, encoding="latin-1")
    return target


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


def gr_mod_running() -> bool:
    """Whether a `PoseidonTools gr mod` rebuild is running anywhere on this machine (it
    rewrites a mod's islands and config while it runs)."""
    try:
        out = subprocess.run(["powershell", "-NoProfile", "-Command",
                              "Get-CimInstance Win32_Process -Filter \"Name='PoseidonTools.exe'\" | "
                              "ForEach-Object { $_.CommandLine }"],
                             capture_output=True, text=True, timeout=60).stdout
    except (OSError, subprocess.SubprocessError):
        return False
    return any(" gr mod" in line for line in (out or "").splitlines())


def copy_island(wrp: str, cfg: str, mod: str, world: str = "EdenXL") -> list[str]:
    """The island's three files in another mod's islands folder (its .wrp, its <World>.cpp,
    zaklady\\ with the foundation models), for a mod that loads the island from there and
    merges islands\\*.cpp in its own `gr mod` (the campaign and graphics mods). Its config
    is not touched: its next `gr mod` merges the .cpp."""
    mod_dir = Path(mod)
    name = world.lower()
    target = add_world(Path(wrp), mod_dir, name)
    config_text = island_config(Path(cfg), mod_dir, name, world)
    return [f"copied {target}, {config_text.name} and zaklady\\ (its config left for its own gr mod)"]


def install(wrp: str, cfg: str, mod: str, tools: str, world: str = "EdenXL", run=subprocess.run,
            also: list[str] | None = None, check_running=gr_mod_running) -> list[str]:
    """The island into `mod` (copied, config merged, campaign mission written), and its
    files into each mod of `also` (copied only). Refused while a `gr mod` rebuild runs."""
    if check_running():
        raise RuntimeError("a `gr mod` rebuild is running: install again when it has finished")
    mod_dir = Path(mod)
    name = world.lower()
    target = add_world(Path(wrp), mod_dir, name)
    config_text = island_config(Path(cfg), mod_dir, name, world)
    lines = [f"copied {target}", merge_config(tools, config_text, mod_dir, world, run), add_mission(mod_dir, world)]
    for other in also or []:
        lines += copy_island(wrp, cfg, other, world)
    return lines
