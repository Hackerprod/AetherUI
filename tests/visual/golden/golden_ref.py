"""GOLDEN-01 reader of the Chrome reference set (format: see README.md, section "Reference set").

Root: AETHER_GOLDEN_DIR. Sets: `main/` (routes) and `setup/` (wizard steps). Read-only: this module never writes into the set.
"""
from __future__ import annotations

import gzip
import json
import os
import re
from pathlib import Path

ENV_GOLDEN = "AETHER_GOLDEN_DIR"
ENV_HTML = "AETHER_GOLDEN_HTML"

SKIP_TAGS = frozenset({"script", "style", "link", "meta", "title", "head", "noscript", "base", "template"})


class RefError(Exception):
    """The reference set is missing or malformed."""


def golden_root(explicit: str | None = None) -> Path:
    p = explicit or os.environ.get(ENV_GOLDEN)
    if not p:
        raise RefError(f"reference set not configured: set {ENV_GOLDEN} or pass --golden")
    root = Path(p)
    if not root.is_dir():
        raise RefError(f"reference set directory does not exist: {root}")
    return root


def html_root(explicit: str | None = None) -> Path | None:
    p = explicit or os.environ.get(ENV_HTML)
    return Path(p) if p else None


class Case:
    """One (set, page, lang, width, height) comparison unit."""

    def __init__(self, set_: str, page: str, lang: str, width: int, height: int = 900):
        self.set, self.page, self.lang, self.width, self.height = set_, page, lang, width, height

    @property
    def key(self) -> str:
        return f"{self.set}/{self.page}/{self.lang}-{self.width}x{self.height}"

    @property
    def html_rel(self) -> str:
        return f"{self.set}/{self.page}/{self.lang}.html"

    def __repr__(self) -> str:
        return f"Case({self.key})"


class Reference:
    def __init__(self, root: Path):
        self.root = root
        self._blobs: dict[str, dict[str, str]] = {}
        self._names: dict[str, list[str]] = {}
        self._cache: dict[str, dict | None] = {}

    # ------------------------------------------------------------------ discovery
    def sets(self) -> list[str]:
        return [s for s in ("main", "setup") if (self.root / s / "dumps").is_dir()]

    def _dump_path(self, c: Case) -> Path:
        base = self.root / c.set / "dumps"
        if c.set == "setup":
            return base / "setup" / f"{c.page}-{c.lang}-{c.width}.json.gz"
        return base / c.page / f"{c.lang}-{c.width}x{c.height}.json.gz"

    def pages(self, set_: str) -> list[str]:
        base = self.root / set_ / "dumps"
        if not base.is_dir():
            return []
        if set_ == "setup":
            names = set()
            for p in (base / "setup").glob("*.json.gz"):
                m = re.match(r"^(.*)-([a-z]{2})-(\d+)\.json\.gz$", p.name)
                if m:
                    names.add(m.group(1))
            return sorted(names)
        return sorted(d.name for d in base.iterdir() if d.is_dir())

    def langs_widths(self, set_: str, page: str) -> list[tuple[str, int, int]]:
        """All idle dumps of a page: (lang, width, height)."""
        out = []
        base = self.root / set_ / "dumps"
        if set_ == "setup":
            for p in (base / "setup").glob(f"{page}-*.json.gz"):
                m = re.match(rf"^{re.escape(page)}-([a-z]{{2}})-(\d+)\.json\.gz$", p.name)
                if m:
                    out.append((m.group(1), int(m.group(2)), 900))
        else:
            for p in (base / page).glob("*.json.gz"):
                m = re.match(r"^([a-z]{2})-(\d+)x(\d+)\.json\.gz$", p.name)
                if m:
                    out.append((m.group(1), int(m.group(2)), int(m.group(3))))
        return sorted(out)

    # ------------------------------------------------------------------ data
    def has_dump(self, c: Case) -> bool:
        return self._dump_path(c).is_file()

    def load_dump(self, c: Case) -> dict | None:
        p = self._dump_path(c)
        if not p.is_file():
            return None
        try:
            with gzip.open(p, "rt", encoding="utf-8") as f:
                return json.load(f)
        except (OSError, ValueError) as ex:
            raise RefError(f"cannot read {p}: {ex}") from ex

    def propnames(self, set_: str) -> list[str]:
        if set_ not in self._names:
            p = self.root / set_ / "propnames.json"
            if not p.is_file():
                raise RefError(f"missing {p}")
            self._names[set_] = json.loads(p.read_text("utf-8"))
        return self._names[set_]

    def blobs(self, set_: str) -> dict[str, str]:
        """hash -> blob string. The whole file is loaded once per set (90 MB for main)."""
        if set_ not in self._blobs:
            p = self.root / set_ / "blobs.jsonl"
            if not p.is_file():
                raise RefError(f"missing {p}")
            t: dict[str, str] = {}
            with open(p, encoding="utf-8") as f:
                for line in f:
                    line = line.strip()
                    if line:
                        o = json.loads(line)
                        t[o["h"]] = o["v"]
            self._blobs[set_] = t
        return self._blobs[set_]

    def shot_names(self, c: Case) -> list[str]:
        key = f"setup_{c.page}-{c.lang}-{c.width}" if c.set == "setup" else f"{c.page}_{c.lang}-{c.width}"
        p = self.root / c.set / f"shots-{key}.json"
        if not p.is_file():
            return []
        return json.loads(p.read_text("utf-8"))

    def shot_path(self, c: Case, name: str) -> Path:
        if c.set == "setup":
            return self.root / "setup" / "shots" / "setup" / f"{c.page}-{c.lang}-{c.width}" / f"{name}.png"
        return self.root / c.set / "shots" / c.page / f"{c.lang}-{c.width}" / f"{name}.png"

    def shot_widths(self, set_: str, page: str, lang: str) -> list[int]:
        out = []
        if set_ == "setup":
            base = self.root / "setup" / "shots" / "setup"
            for d in base.glob(f"{page}-{lang}-*"):
                m = re.search(r"-(\d+)$", d.name)
                if m and d.is_dir():
                    out.append(int(m.group(1)))
        else:
            base = self.root / set_ / "shots" / page
            for d in base.glob(f"{lang}-*"):
                m = re.search(r"-(\d+)$", d.name)
                if m and d.is_dir():
                    out.append(int(m.group(1)))
        return sorted(out)


# ---------------------------------------------------------------------------------------------- dump decoding

def parse_geo(g: str) -> dict:
    """'x,y,w,h|sw,sh,cw,ch,scrollTop,scrollLeft|offsetParent|rect;rect...' -> dict"""
    a = g.split("|")
    box = [float(x) for x in a[0].split(",")]
    sc = [float(x) for x in a[1].split(",")] if len(a) > 1 and a[1] else [0.0] * 6
    op = int(a[2]) if len(a) > 2 and a[2] != "" else -2
    tr = [[float(x) for x in r.split(",")] for r in (a[3].split(";") if len(a) > 3 else []) if r]
    return {"box": box, "scroll": sc, "offsetParent": op, "text": tr}


def parse_blob(v: str):
    """blob string -> (own values list, {pseudo: values list})"""
    parts = v.split("\x04")
    own = parts[0].split("\x01")
    ps: dict[str, list[str]] = {}
    if len(parts) > 1 and parts[1]:
        for seg in parts[1].split("\x03"):
            k, _, b = seg.partition("\x02")
            ps[k] = b.split("\x01")
    return own, ps


class Dump:
    """Decoded idle dump: arrays indexed by element index, lazily resolved styles."""

    def __init__(self, ref: Reference, set_: str, raw: dict):
        self.raw = raw
        self.n = raw["n"]
        self.tags: list[str] = raw["tags"]
        self.parents: list[int] = raw["parents"]
        self.doc: dict = raw.get("doc", {})
        self.geo = [parse_geo(g) for g in raw["geo"]]
        self.cls = [raw["clsTable"][i] for i in raw["cls"]]
        self._hs = raw["hs"]
        self._sid = raw["sid"]
        self._ref, self._set = ref, set_
        self._names = ref.propnames(set_)
        self._index = {n: i for i, n in enumerate(self._names)}
        self._parsed: dict[str, tuple] = {}
        self.ends = self._compute_ends()

    def _compute_ends(self) -> list[int]:
        ends = list(range(1, self.n + 1))
        for i in range(self.n - 1, 0, -1):
            p = self.parents[i]
            if p >= 0 and ends[i] > ends[p]:
                ends[p] = ends[i]
        return ends

    def _blob(self, i: int):
        h = self._hs[self._sid[i]]
        r = self._parsed.get(h)
        if r is None:
            v = self._ref.blobs(self._set).get(h)
            if v is None:
                raise RefError(f"style blob {h} missing in blobs.jsonl")
            r = parse_blob(v)
            self._parsed[h] = r
        return r

    def style(self, i: int, prop: str) -> str | None:
        idx = self._index.get(prop)
        if idx is None:
            return None
        own = self._blob(i)[0]
        return own[idx] if idx < len(own) else None

    def pseudo(self, i: int) -> dict[str, list[str]]:
        return self._blob(i)[1]

    def pseudo_content(self, i: int, which: str) -> str | None:
        vals = self._blob(i)[1].get(which)
        idx = self._index.get("content")
        if vals is None or idx is None:
            return None
        return vals[idx]
