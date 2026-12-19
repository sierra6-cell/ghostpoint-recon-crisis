"""Just enough of the engine's text config syntax (config.cpp, as `Tools config debin`
writes it) to read an island's CfgWorlds class and write the new island's class.
"""

from __future__ import annotations

import re
from dataclasses import dataclass, field

TOKEN = re.compile(
    r'\s*(?:(//[^\n]*)|(/\*.*?\*/)|("(?:[^"]|"")*")|'
    r"([-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?(?![A-Za-z0-9_]))|"  # a number, unless letters follow (class 6g30)
    r"([A-Za-z0-9_]+)|(\[\])|(.))",
    re.S,
)


@dataclass
class ConfigClass:
    name: str
    base: str | None = None
    entries: dict = field(default_factory=dict)  # name -> value | ConfigClass
    forward: bool = False  # "class X;"

    def get(self, *path):
        node = self
        for p in path:
            if not isinstance(node, ConfigClass):
                return None
            node = next((v for k, v in node.entries.items() if k.lower() == p.lower()), None)
            if node is None:
                return None
        return node


def _tokens(text: str):
    for m in TOKEN.finditer(text):
        comment1, comment2, string, number, ident, brackets, other = m.groups()
        if comment1 or comment2:
            continue
        if string is not None:
            yield ("str", string[1:-1].replace('""', '"'))
        elif ident is not None:
            yield ("id", ident)
        elif number is not None:
            yield ("num", float(number) if any(c in number for c in ".eE") else int(number))
        elif brackets is not None:
            yield ("[]", "[]")
        elif other is not None and not other.isspace():
            yield ("op", other)


class _Parser:
    def __init__(self, text: str):
        self.toks = list(_tokens(text))
        self.i = 0

    def peek(self):
        return self.toks[self.i] if self.i < len(self.toks) else (None, None)

    def take(self, value=None):
        tok = self.peek()
        if value is not None and tok[1] != value:
            raise ValueError(f"config: expected {value!r}, got {tok[1]!r} (token {self.i})")
        self.i += 1
        return tok

    def body(self, cls: ConfigClass, until: str | None):
        while True:
            kind, val = self.peek()
            if kind is None:
                if until:
                    raise ValueError("config: unexpected end inside a class")
                return
            if val == until:
                self.take()
                return
            if kind == "op" and val == ";":
                self.take()
                continue
            if kind == "id" and val == "class":
                self.take()
                _, name = self.take()
                base = None
                if self.peek()[1] == ":":
                    self.take()
                    _, base = self.take()
                if self.peek()[1] == ";":
                    self.take()
                    cls.entries[name] = ConfigClass(name, base, forward=True)
                    continue
                self.take("{")
                child = ConfigClass(name, base)
                self.body(child, "}")
                if self.peek()[1] == ";":
                    self.take()
                cls.entries[name] = child
                continue
            if kind == "id" and val in ("enum",):  # skip enums
                while self.take()[1] != "}":
                    pass
                continue
            _, name = self.take()
            is_array = self.peek()[0] == "[]"
            if is_array:
                self.take()
            self.take("=")
            value = self.array() if is_array else self.scalar()
            cls.entries[name] = value
            if self.peek()[1] == ";":
                self.take()

    def scalar(self):
        kind, val = self.take()
        if kind == "op" and val == "-":  # "- 5"
            return -self.take()[1]
        if kind == "id":  # unquoted words in old configs
            parts = [val]
            while self.peek()[0] in ("id", "num") and self.peek()[1] != ";":
                parts.append(str(self.take()[1]))
            return " ".join(parts)
        return val

    def array(self):
        self.take("{")
        items = []
        while self.peek()[1] != "}":
            if self.peek()[1] == "{":
                items.append(self.array())
            else:
                items.append(self.scalar())
            if self.peek()[1] == ",":
                self.take()
        self.take("}")
        return items


def parse(text: str) -> ConfigClass:
    root = ConfigClass("")
    _Parser(text).body(root, None)
    return root


def _fmt(v) -> str:
    if isinstance(v, str):
        return '"' + v.replace('"', '""') + '"'
    if isinstance(v, float):
        return f"{v:.3f}".rstrip("0").rstrip(".") if v != int(v) else str(int(v))
    if isinstance(v, list):
        return "{" + ",".join(_fmt(x) for x in v) + "}"
    return str(v)


def emit(cls: ConfigClass, indent: int = 0) -> str:
    pad = "\t" * indent
    head = f"{pad}class {cls.name}" + (f": {cls.base}" if cls.base else "")
    if cls.forward:
        return head + ";\n"
    out = [head + "\n" + pad + "{\n"]
    for k, v in cls.entries.items():
        if isinstance(v, ConfigClass):
            out.append(emit(v, indent + 1))
        elif isinstance(v, list):
            out.append(f"{pad}\t{k}[]={_fmt(v)};\n")
        else:
            out.append(f"{pad}\t{k}={_fmt(v)};\n")
    out.append(pad + "};\n")
    return "".join(out)
