"""Sort placed objects into the kinds the enlarger treats differently.

The stock islands name their models in Czech (data3d\\les ctverec.p3d, asfaltka12.p3d,
dum01.p3d ...). The default rules below cover the usual names; anything they miss is
"other", which is simply moved. Run `gpisland classify` on the real island to see what
each model was sorted into, and pass a rules file (`--rules`) to correct it.

Rules file: one rule per line, `kind  regex`, first match wins, `#` starts a comment.
"""

from __future__ import annotations

import re
from pathlib import Path

KINDS = ("forest", "tree", "bush", "road", "bridge", "building", "fence", "other")

# kind, pattern on the lower-case model file name (no folder)
DEFAULT_RULES: list[tuple[str, str]] = [
    ("bridge", r"^most|bridge"),
    ("road", r"^(asfaltka|asfatlka|asf|silnice|cesta|road|kr_|dlazba)"),
    ("forest", r"^les|forest"),
    (
        "tree",
        r"^(str|strom|smrk|dub|buk|briza|bor|jablon|hruska|hrusen|oliva|sakura|tree|vrba|lipa|jasan|kastan|topol|palma)",
    ),
    ("bush", r"^(ker|krovi|bush|krovisko|trn)"),
    # before buildings: farm walls and gates are statek_*
    (
        "fence",
        r"^(statek_plot|statek_brana|plot|zed|zidka|fence|wall|ohrada|branka|brana|vrata|pletivo|newplot|plutek|"
        r"helfenburk_zed|zavora|uzaverka)",
    ),
    (
        "building",
        r"^(dum|domek|domy|hospoda|hospital|kostel|kaple|statek|stodola|hangar|budova|garaz|"
        r"kasarna|nemocnice|hotel|obchod|skola|posta|radnice|mlyn|majak|hrad|helfenburk|"
        r"panelak|kancelar|fabrika|tovarna|sklad|stan|bunkr|vez|house|building|barn|church|"
        r"mesto_dum|bouda|ryb_domek|zvonice|fuelstation|repair_center|hlaska)",
    ),
]


class Classifier:
    def __init__(self, rules: list[tuple[str, str]] | None = None):
        self.rules = [(k, re.compile(p)) for k, p in (rules or DEFAULT_RULES)]
        for kind, _ in self.rules:
            if kind not in KINDS:
                raise ValueError(f"unknown object kind {kind!r} (one of {', '.join(KINDS)})")
        self._cache: dict[str, str] = {}

    @staticmethod
    def base(name: str) -> str:
        n = name.replace("/", "\\").rsplit("\\", 1)[-1].lower()
        return n[:-4] if n.endswith(".p3d") else n

    def kind(self, name: str) -> str:
        k = self._cache.get(name)
        if k is None:
            b = self.base(name)
            k = next((kind for kind, rx in self.rules if rx.search(b)), "other")
            self._cache[name] = k
        return k


def load_rules(path: str | Path) -> list[tuple[str, str]]:
    rules = []
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        kind, _, pattern = line.partition(" ")
        rules.append((kind.strip(), pattern.strip()))
    return rules


ROAD_LENGTH = re.compile(r"(\d+)")

# The short pieces are named for rounded lengths: on Everon, consecutive asfaltka12
# pieces are 12.5 m apart and asfaltka6 6.25 m.
ROAD_TRUE_LENGTH = {6: 6.25, 12: 12.5}


def road_length(name: str) -> float | None:
    """Length of a straight stock road piece from its name (asfaltka25 -> 25 m).
    Curves (two numbers, e.g. 'asfaltka10 75') and ends return None."""
    b = Classifier.base(name)
    nums = ROAD_LENGTH.findall(b)
    if len(nums) != 1 or "konec" in b or "kriz" in b:
        return None
    n = int(nums[0])
    return float(ROAD_TRUE_LENGTH.get(n, n))
