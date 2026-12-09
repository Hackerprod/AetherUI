"""VIS-01 comparison: geometry, computed style, hit test, text lines, pixels, strict-xfail.

Every deviation becomes a Finding with a stable id, so a fixture json can list it as a strict xfail:
  elements:missing:<key>  elements:extra:<key>  box:<key>  style:<key>:<prop>  hit:<x>,<y>
  text:<owner>:missing|extra|lines  text:<owner>:<n>:words|x|y|w
  scroll:<key>:sw|sh|cw|ch|ox|oy  scroll:doc:sw|sh  (P0-11, only when BOTH sides carry the metric keys)
  edit:caret:x|top|bottom|count|missing  edit:scroll  edit:selection  (TEXT-EDIT P1, only fixtures with an "edit" key)
  size  pixels:alpha  pixels:flat:<key>  pixels:edge-away:<key>  pixels:edge-safety  pixels:text-bbox:<owner>:<n>  pixels:text-ink
"""
from __future__ import annotations

import copy
import re
import json
import math
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

STYLE_PROPS = ("display", "position", "overflowX", "overflowY", "opacity", "color", "backgroundColor")
# UA-C: opt-in extra computed properties (fixture json key "style_extra"); never compared unless a fixture lists them, so every
# older fixture and expected file is unchanged.
EXTRA_STYLE_PROPS = ("cursor", "textAlign", "borderTopStyle", "borderTopLeftRadius")


def _norm_extra(prop: str, v):
    """Fold Chrome/engine spellings: cursor auto -> default (the engine has no distinct auto), text-align start/end -> left/right
    (LTR), border style lower-cased; radius = horizontal radius ("Npx" rounded to 2 decimals, or "N%")."""
    v = str(v).strip().lower()
    if prop == "cursor":
        return "default" if v == "auto" else v
    if prop == "textAlign":
        return {"start": "left", "end": "right"}.get(v, v)
    if prop == "borderTopLeftRadius":
        tok = v.split()[0] if v else v
        for unit in ("px", "%"):
            if tok.endswith(unit):
                try:
                    return "%g%s" % (round(float(tok[:-len(unit)]), 2), unit)
                except ValueError:
                    return tok
        return tok
    return v


@dataclass
class Finding:
    id: str
    detail: str


@dataclass
class Result:
    findings: list[Finding] = field(default_factory=list)
    stats: dict = field(default_factory=dict)


def merge(base: dict, over: dict) -> dict:
    out = copy.deepcopy(base)
    for k, v in over.items():
        if k.startswith("_"):
            continue
        if isinstance(v, dict) and isinstance(out.get(k), dict):
            out[k] = merge(out[k], v)
        else:
            out[k] = copy.deepcopy(v)
    return out


def load_tolerances(default_path: Path, fixture: dict) -> dict:
    return merge(json.loads(default_path.read_text("utf-8")), fixture.get("tolerance", {}))


# ------------------------------------------------------------------------------------------------ geometry / style / hit

SCROLL_KEYS = ("sw", "sh", "cw", "ch", "ox", "oy")
NOT_SCROLLER = ("visible", "clip")


def compare_geometry(chrome: dict, aether: dict, tol: dict, hit_source: str = "hits", extra_style=()) -> Result:
    """hit_source: "hits" (managed LayoutResult.HitTest, the default every pre-P0-11 fixture is tuned to) or "hitsNative"
    (the host's native, clip- and scroll-aware hit test; fixtures opt in with "hit": "native")."""
    res = Result()
    g = tol["geometry"]
    c_el = {e["key"]: e for e in chrome["elements"]}
    a_el = {e["key"]: e for e in aether["elements"]}
    for k in c_el:
        if k not in a_el:
            res.findings.append(Finding(f"elements:missing:{k}", "Chrome has a box, the engine has none"))
    for k in a_el:
        if k not in c_el:
            res.findings.append(Finding(f"elements:extra:{k}", "the engine has a box, Chrome has none (display:none/contents/head)"))
    worst = 0.0
    for k, c in c_el.items():
        a = a_el.get(k)
        if a is None:
            continue
        limit = g["box_text"] if c.get("hasText") else g["box_fixed"]
        d = [a["x"] - c["x"], a["y"] - c["y"], a["w"] - c["w"], a["h"] - c["h"]]
        worst = max(worst, max(abs(v) for v in d))
        if max(abs(v) for v in d) > limit:
            res.findings.append(Finding(f"box:{k}", "chrome x,y,w,h=%s engine=%s delta=%s limit=%.2f" % (
                _r([c["x"], c["y"], c["w"], c["h"]]), _r([a["x"], a["y"], a["w"], a["h"]]), _r(d), limit)))
        cs, as_ = c["style"], a["style"]
        for prop in STYLE_PROPS:
            bad = _style_differs(prop, cs[prop], as_[prop], tol["color"], g)
            if bad:
                res.findings.append(Finding(f"style:{k}:{prop}", f"chrome={cs[prop]} engine={as_[prop]}"))
        for prop in extra_style:
            if prop not in EXTRA_STYLE_PROPS:
                raise ValueError(f"style_extra: unknown property {prop!r} (allowed: {EXTRA_STYLE_PROPS})")
            if prop not in cs or prop not in as_:
                continue
            if _norm_extra(prop, cs[prop]) != _norm_extra(prop, as_[prop]):
                res.findings.append(Finding(f"style:{k}:{prop}", f"chrome={cs[prop]} engine={as_[prop]}"))
        # P0-11 scroll metrics: only when both sides carry them (checked-in expected files of older items have none) and only
        # for scroll containers (body/html are the viewport, covered by `doc`).
        if "sw" in c and "sw" in a and k != "body" and not (cs["overflowX"] in NOT_SCROLLER and cs["overflowY"] in NOT_SCROLLER):
            lim = g.get("scroll", 1.0)
            for m in SCROLL_KEYS:
                if abs(a[m] - c[m]) > lim:
                    res.findings.append(Finding(f"scroll:{k}:{m}", f"chrome={c[m]} engine={a[m]:.2f} limit={lim}"))
    if isinstance(chrome.get("doc"), dict) and isinstance(aether.get("doc"), dict):
        for m in ("sw", "sh"):
            if abs(aether["doc"][m] - chrome["doc"][m]) > g.get("scroll", 1.0):
                res.findings.append(Finding(f"scroll:doc:{m}", f"chrome={chrome['doc'][m]} engine={aether['doc'][m]:.2f}"))
    c_hit = {(h["x"], h["y"]): h["key"] for h in chrome["hits"]}
    edges = []  # (x0, y0, x1, y1) of every Chrome box, layout and painted
    for e in chrome["elements"]:
        edges.append((e["x"], e["y"], e["x"] + e["w"], e["y"] + e["h"]))
        edges.append((e["px"], e["py"], e["px"] + e["pw"], e["py"] + e["ph"]))

    def ambiguous(x, y):
        return any(((abs(x - x0) <= 1 or abs(x - x1) <= 1) and y0 - 1 <= y <= y1 + 1) or
                   ((abs(y - y0) <= 1 or abs(y - y1) <= 1) and x0 - 1 <= x <= x1 + 1) for x0, y0, x1, y1 in edges)
    checked = 0
    for h in aether[hit_source]:
        want = c_hit.get((h["x"], h["y"]))
        if want is None or ambiguous(h["x"], h["y"]):
            continue
        checked += 1
        if want != h["key"]:
            res.findings.append(Finding(f"hit:{int(h['x'])},{int(h['y'])}", f"chrome={want} engine={h['key']}"))
    res.stats.update(elements=len(c_el), max_box_delta=round(worst, 4), hits_checked=checked)
    return res


def _r(values):
    return [round(v, 3) for v in values]


def _style_differs(prop: str, c, a, ctol: dict, g: dict) -> bool:
    if prop in ("color", "backgroundColor"):
        if c[3] <= 0.004 and a[3] <= 0.004:
            return False
        return any(abs(c[i] - a[i]) > ctol["channel"] for i in range(3)) or abs(c[3] - a[3]) > ctol["alpha"]
    if prop == "opacity":
        return abs(c - a) > ctol["alpha"]
    return c != a


# ------------------------------------------------------------------------------------------------ text lines

def group_lines(words: list[dict]) -> dict[str, list[dict]]:
    """owner -> lines. A line is {text, x, y(center), w, top, bottom}. Whitespace-only boxes are dropped."""
    owners: dict[str, list[dict]] = {}
    for wd in words:
        if not str(wd["text"]).strip():
            continue
        owners.setdefault(wd["owner"], []).append(wd)
    out: dict[str, list[dict]] = {}
    for owner, ws in owners.items():
        lines: list[dict] = []
        for wd in ws:
            cy = wd["y"] + wd["h"] / 2
            line = lines[-1] if lines else None
            if line is None or abs(cy - line["cy"]) > max(2.0, 0.5 * wd["h"]):
                line = {"words": [], "cy": cy, "x0": wd["x"], "x1": wd["x"] + wd["w"], "top": wd["y"], "bottom": wd["y"] + wd["h"]}
                lines.append(line)
            line["words"].append(str(wd["text"]).strip())
            line["x0"] = min(line["x0"], wd["x"])
            line["x1"] = max(line["x1"], wd["x"] + wd["w"])
            line["top"] = min(line["top"], wd["y"])
            line["bottom"] = max(line["bottom"], wd["y"] + wd["h"])
        for ln in lines:
            ln["text"] = " ".join(ln["words"])
            ln["w"] = ln["x1"] - ln["x0"]
        out[owner] = lines
    return out


ELLIPSIS = "…"


def split_engine_ellipsis(words: list[dict], elements: dict | None = None) -> tuple[list[dict], dict[str, list[tuple[float, float]]], dict[str, str]]:
    """P0-07. The engine reports a text box "..." (U+2026, owner = the container) after the kept prefix of an ellipsized
    line, then the hidden words of that line with their real geometry. Returns the records without the "..." boxes and
    without the hidden tail, and per owner the (line centre y, right edge of the ellipsis) of every ellipsized line. INL-01b: the third
    result maps an inline owner whose line was cut to the container that owns the ellipsis box (its content edge is the clip). `elements`
    (Chrome element rects by key) tells which other owners sit inside that container: an inline child of the container has its own owner
    since INL-01b, a sibling block on the same row (a grid / flex neighbour) starts at or after the container's right edge and is not cut."""
    kept: list[dict] = []
    cuts: dict[str, list[tuple[float, float]]] = {}
    container_of: dict[str, str] = {}
    for wd in words:
        # INL-01b: the "..." box belongs to the container, but it ends the line of EVERY owner whose words sit on that line (text of a plain
        # inline element has its own owner now), so a hidden word is recognised by the line, whatever its owner
        cy = wd["y"] + wd["h"] / 2
        line_tol = max(2.0, 0.5 * wd["h"])

        def hidden_by_cut() -> bool:
            for owner_key, lst in cuts.items():
                if not any(abs(cy - c) <= line_tol for c, _ in lst):
                    continue
                if wd["owner"] == owner_key:
                    return True
                container = elements.get(container_of.get(owner_key, owner_key)) if elements else None
                own = elements.get(wd["owner"]) if elements else None
                if container is None or own is None:
                    continue
                right = container.get("cr", container["x"] + container["w"])
                if container["x"] - 0.5 <= own["x"] < right - 0.5:
                    return True   # an inline child that starts inside the container's clip
            return False

        if str(wd["text"]).strip() == ELLIPSIS:
            cuts.setdefault(wd["owner"], []).append((cy, wd["x"] + wd["w"]))
            # the owner of the last kept word of that line is the owner whose Chrome line is cut
            for prev in reversed(kept):
                if abs(prev["y"] + prev["h"] / 2 - cy) <= max(2.0, 0.5 * wd["h"]):
                    if prev["owner"] != wd["owner"]:
                        cuts.setdefault(prev["owner"], []).append((cy, wd["x"] + wd["w"]))
                        container_of[prev["owner"]] = wd["owner"]
                    break
            continue
        if hidden_by_cut():
            continue  # hidden by the ellipsis (same line, after it)
        kept.append(wd)
    return kept, cuts, container_of


def _squash(text: str) -> str:
    return "".join(str(text).split())


def _clusters(text: str) -> int:
    import unicodedata
    return sum(1 for ch in text if not unicodedata.combining(ch) and ch not in "‍️")


def compare_text(chrome: dict, aether: dict, tol: dict) -> Result:
    res = Result()
    g = tol["geometry"]
    elements = {e["key"]: e for e in chrome.get("elements", [])}
    engine_words, cuts, container_of = split_engine_ellipsis(aether["text"], elements)
    cl, al = group_lines(chrome["text"]), group_lines(engine_words)
    for owner in cl:
        # an owner whose only engine record is the ellipsis (first atom kept, or the first word cut away entirely) keeps its hidden words
        # under the clip in Chrome: nothing to compare, the ellipsis box itself is gated by the pixel text gates
        if owner not in al and owner not in cuts:
            res.findings.append(Finding(f"text:{owner}:missing", "Chrome has text lines, the engine has none"))
    for owner in al:
        if owner not in cl:
            res.findings.append(Finding(f"text:{owner}:extra", "the engine has text lines, Chrome has none"))
    for owner, clines in cl.items():
        alines = al.get(owner)
        if alines is None:
            continue
        if len(clines) != len(alines):
            res.findings.append(Finding(f"text:{owner}:lines", f"line count chrome={len(clines)} engine={len(alines)}"))
            continue
        owner_el = elements.get(owner)
        right = None
        if owner_el is not None:
            right = owner_el.get("cr", owner_el["x"] + owner_el["w"])
        container_el = elements.get(container_of.get(owner, ""))
        if container_el is not None:
            right = container_el.get("cr", container_el["x"] + container_el["w"])   # the clip edge belongs to the container
        for i, (c, a) in enumerate(zip(clines, alines)):
            ell = [x1 for cy, x1 in cuts.get(owner, []) if abs(cy - a["cy"]) <= max(2.0, 0.5 * (a["bottom"] - a["top"]))]
            if ell:
                # ellipsized engine line: Chrome still lists every word of the line (also those under the clip), so the gate is
                # "the kept prefix is a prefix of Chrome's line", the line must really overflow in Chrome (without the flag the
                # border box is the reference), and the ellipsis must end inside the container (a single kept cluster may overhang).
                if right is not None and c["x1"] <= right + 0.5:
                    res.findings.append(Finding(f"text:{owner}:{i}:ellipsis", f"engine ellipsizes a line that fits in Chrome (line end {c['x1']:.2f} <= {right:.2f})"))
                    continue
                if not _squash(c["text"]).startswith(_squash(a["text"])):
                    res.findings.append(Finding(f"text:{owner}:{i}:words", f"chrome='{c['text']}' engine kept prefix='{a['text']}'"))
                    continue
                if abs(a["cy"] - c["cy"]) > g["line_xy"]:
                    res.findings.append(Finding(f"text:{owner}:{i}:y", f"line centre y chrome={c['cy']:.2f} engine={a['cy']:.2f}"))
                if abs(a["x0"] - c["x0"]) > g["line_xy"]:
                    res.findings.append(Finding(f"text:{owner}:{i}:x", f"line x chrome={c['x0']:.2f} engine={a['x0']:.2f}"))
                if right is not None and ell[0] > right + 0.5 and _clusters(_squash(a["text"])) > 1:
                    res.findings.append(Finding(f"text:{owner}:{i}:w", f"ellipsis ends at {ell[0]:.2f}, beyond the content edge {right:.2f}"))
                continue
            if owner_el is not None and owner_el.get("ellipsis") and c["x1"] > right + 0.5:
                res.findings.append(Finding(f"text:{owner}:{i}:ellipsis", f"Chrome ellipsizes this line (ends at {c['x1']:.2f} > {right:.2f}), the engine does not"))
                continue
            if c["text"] != a["text"]:
                res.findings.append(Finding(f"text:{owner}:{i}:words", f"chrome='{c['text']}' engine='{a['text']}'"))
                continue
            if abs(a["cy"] - c["cy"]) > g["line_xy"]:
                res.findings.append(Finding(f"text:{owner}:{i}:y", f"line centre y chrome={c['cy']:.2f} engine={a['cy']:.2f}"))
            if abs(a["x0"] - c["x0"]) > g["line_xy"]:
                res.findings.append(Finding(f"text:{owner}:{i}:x", f"line x chrome={c['x0']:.2f} engine={a['x0']:.2f}"))
            lim = max(g["line_width_abs"], g["line_width_rel"] * c["w"])
            if abs(a["w"] - c["w"]) > lim:
                res.findings.append(Finding(f"text:{owner}:{i}:w", f"line width chrome={c['w']:.2f} engine={a['w']:.2f} limit={lim:.2f}"))
    res.stats["text_lines"] = sum(len(v) for v in cl.values())
    return res


# ------------------------------------------------------------------------------------------------ pixels

def scale_geometry(geo: dict, dpr: float) -> dict:
    """DPI-01: Chrome geometry is logical (CSS px); the pixel gates work on device pixels, so every rect is multiplied by dpr.
    Only used when a fixture declares dpr != 1."""
    out = copy.deepcopy(geo)
    for e in out["elements"]:
        for k in ("x", "y", "w", "h", "px", "py", "pw", "ph"):
            if k in e:
                e[k] = e[k] * dpr
    for t in out["text"]:
        for k in ("x", "y", "w", "h"):
            t[k] = t[k] * dpr
    return out


def scale_rects(rects: list[dict] | None, dpr: float) -> list[dict] | None:
    if not rects:
        return rects
    return [{"x": r["x"] * dpr, "y": r["y"] * dpr, "w": r["w"] * dpr, "h": r["h"] * dpr} for r in rects]


def _spread_mask(c: np.ndarray, thr: int) -> np.ndarray:
    h, w = c.shape[:2]
    p = np.pad(c, ((1, 1), (1, 1), (0, 0)), mode="edge")
    stack = [p[dy:dy + h, dx:dx + w] for dy in range(3) for dx in range(3)]
    return (np.maximum.reduce(stack) - np.minimum.reduce(stack)).max(axis=2) > thr


def _rect_slice(x0, y0, x1, y1, w, h):
    return (slice(max(0, int(math.floor(y0))), min(h, int(math.ceil(y1)))), slice(max(0, int(math.floor(x0))), min(w, int(math.ceil(x1)))))


def mask_scrollbars(chrome_rgb: np.ndarray, aether_rgba: np.ndarray, rects: list[dict]) -> np.ndarray:
    """P0-11: the engine paints a 4 px overlay thumb, Chrome runs with --hide-scrollbars. Inside the engine's scrollbar rects the
    engine pixels are replaced by Chrome's, so neither side is judged there (a scrollbar has no layout effect in either)."""
    out = aether_rgba.copy()
    h, w = chrome_rgb.shape[:2]
    for r in rects:
        ys, xs = _rect_slice(r["x"], r["y"], r["x"] + r["w"], r["y"] + r["h"], w, h)
        out[ys, xs, :3] = chrome_rgb[ys, xs]
    return out


def compare_pixels(chrome_rgb: np.ndarray, aether_rgba: np.ndarray, chrome_geo: dict, tol: dict,
                   mask_rects: list[dict] | None = None) -> tuple[Result, np.ndarray]:
    """Returns (result, diff_rgb_image). mask_rects = engine overlay scrollbar rects, ignored on both sides."""
    if mask_rects and aether_rgba.shape[:2] == chrome_rgb.shape[:2]:
        aether_rgba = mask_scrollbars(chrome_rgb, aether_rgba, mask_rects)
    res = Result()
    pt = tol["pixels"]
    h, w = chrome_rgb.shape[:2]
    if aether_rgba.shape[:2] != (h, w):
        res.findings.append(Finding("size", f"chrome {chrome_rgb.shape[1]}x{chrome_rgb.shape[0]} engine {aether_rgba.shape[1]}x{aether_rgba.shape[0]}"))
        return res, np.zeros((h, w, 3), np.uint8)
    c = chrome_rgb.astype(np.int16)
    a = aether_rgba[:, :, :3].astype(np.int16)
    delta = np.abs(a - c).max(axis=2)

    if (aether_rgba[:, :, 3] != 255).any():
        res.findings.append(Finding("pixels:alpha", f"{int((aether_rgba[:, :, 3] != 255).sum())} engine pixels are not opaque"))

    # element label map (deepest, document order = last wins) for attribution
    els = [{**e, "x": e["px"], "y": e["py"], "w": e["pw"], "h": e["ph"]} for e in chrome_geo["elements"]]  # painted bounds
    labels = np.full((h, w), -1, np.int32)
    for i, e in enumerate(els):
        sl = _rect_slice(e["x"], e["y"], e["x"] + e["w"], e["y"] + e["h"], w, h)
        labels[sl] = i

    # text regions from Chrome per-word rects
    lines = group_lines(chrome_geo["text"])
    text_mask = np.zeros((h, w), bool)
    ink_window = np.zeros((h, w), bool)
    regions = []
    ex, iw_ = pt["text_mask_expand"], pt["text_ink_window"]
    for owner, ls in lines.items():
        for i, ln in enumerate(ls):
            text_mask[_rect_slice(ln["x0"] - ex, ln["top"] - ex, ln["x1"] + ex, ln["bottom"] + ex, w, h)] = True
            regions.append((owner, i, _rect_slice(ln["x0"] - iw_, ln["top"] - iw_, ln["x1"] + iw_, ln["bottom"] + iw_, w, h)))

    edge = _spread_mask(c, pt["edge_spread"])
    flat = ~edge & ~text_mask

    near = np.zeros((h, w), bool)
    m = pt["edge_margin"]
    for e in els:
        if e["w"] <= 0 or e["h"] <= 0:
            continue
        x0, y0, x1, y1 = e["x"], e["y"], e["x"] + e["w"], e["y"] + e["h"]
        for ex_ in (x0, x1):  # vertical edge lines: pixel columns within `m` px of the line
            near[max(0, int(math.floor(y0 - m))):min(h, int(math.ceil(y1 + m))),
                 max(0, int(math.floor(ex_ - 1 - m))):min(w, int(math.floor(ex_ + m)) + 1)] = True
        for ey in (y0, y1):
            near[max(0, int(math.floor(ey - 1 - m))):min(h, int(math.floor(ey + m)) + 1),
                 max(0, int(math.floor(x0 - m))):min(w, int(math.ceil(x1 + m)))] = True

    flat_bad = flat & (delta > pt["flat_delta"])
    edge_diff = ~flat & ~text_mask & (delta > pt["edge_diff_threshold"])
    edge_away = edge_diff & ~near

    def attribute(mask: np.ndarray, prefix: str, what: str):
        if not mask.any():
            return
        ids, counts = np.unique(labels[mask], return_counts=True)
        for idx, cnt in zip(ids, counts):
            key = els[idx]["key"] if idx >= 0 else "html"
            ys, xs = np.nonzero(mask & (labels == idx))
            res.findings.append(Finding(f"{prefix}:{key}", f"{cnt} {what} px, bbox x{xs.min()}..{xs.max()} y{ys.min()}..{ys.max()}, max delta {int(delta[mask & (labels == idx)].max())}"))

    if int(flat_bad.sum()) > pt["flat_outliers"]:
        attribute(flat_bad, "pixels:flat", f"flat pixels with |delta|>{pt['flat_delta']}")
    attribute(edge_away, "pixels:edge-away", "edge pixels (>%d) away from any box edge" % pt["edge_diff_threshold"])
    safety = pt["edge_safety_ratio"] * w * h
    if int(edge_diff.sum()) > safety:
        res.findings.append(Finding("pixels:edge-safety", f"{int(edge_diff.sum())} edge pixels differ by >{pt['edge_diff_threshold']} (limit {safety:.0f} = {pt['edge_safety_ratio'] * 100:.2f}% of the viewport)"))

    # text ink statistics
    ink_c_total = ink_a_total = 0.0
    for owner, i, sl in regions:
        rc, ra = c[sl], a[sl]
        if rc.size == 0:
            continue
        flatc = rc.reshape(-1, 3)
        vals, cnt = np.unique(flatc, axis=0, return_counts=True)
        bg = vals[cnt.argmax()]
        dc = np.abs(rc - bg).astype(np.float64).mean(axis=2)
        da = np.abs(ra - bg).astype(np.float64).mean(axis=2)
        ink_c_total += float(dc.sum())
        ink_a_total += float(da.sum())
        bc, ba = _ink_bbox(np.abs(rc - bg).max(axis=2) > 32), _ink_bbox(np.abs(ra - bg).max(axis=2) > 32)
        if bc and (ba is None or any(abs(ba[j] - bc[j]) > (pt["text_bbox_x"] if j in (0, 2) else pt["text_bbox_y"]) for j in range(4))):
            res.findings.append(Finding(f"pixels:text-bbox:{owner}:{i}", f"ink bbox (x0,y0,x1,y1) chrome={bc} engine={ba}"))
    ratio = (ink_a_total / ink_c_total) if ink_c_total > 0 else None
    if ratio is not None and not (pt["text_ink_ratio"][0] <= ratio <= pt["text_ink_ratio"][1]):
        res.findings.append(Finding("pixels:text-ink", f"ink ratio engine/chrome {ratio:.3f} outside {pt['text_ink_ratio']}"))

    res.stats.update(
        diff_any=int((delta > 0).sum()), diff_gt1=int((delta > 1).sum()), diff_gt8=int((delta > 8).sum()), max_delta=int(delta.max()),
        flat_pixels=int(flat.sum()), flat_outliers=int(flat_bad.sum()), edge_diff_gt8=int(edge_diff.sum()), edge_away_gt8=int(edge_away.sum()),
        text_pixels=int(text_mask.sum()), text_diff_gt8=int(((delta > 8) & text_mask).sum()),
        text_ink_ratio=None if ratio is None else round(ratio, 4))

    diff = (np.clip(chrome_rgb.astype(np.int32) // 4 + 190, 0, 255)).astype(np.uint8)
    diff[edge_diff] = (255, 200, 0)
    diff[(delta > 8) & text_mask] = (255, 200, 0)
    diff[flat_bad | edge_away] = (255, 0, 0)
    return res, diff


def _ink_bbox(mask: np.ndarray):
    ys, xs = np.nonzero(mask)
    if len(xs) == 0:
        return None
    return (int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max()))


# ------------------------------------------------------------------------------------------------ strict xfail

def apply_xfail(findings: list[Finding], entries: list[dict], viewport: str):
    """Returns (unexpected findings, expected-failure findings with reason, xpass entries).
    Every finding must be covered by an entry; every applicable entry must cover at least one finding (strict)."""
    def matches(pattern: str, fid: str) -> bool:
        # only '*' is a wildcard; '[' ']' appear in DOM-path keys and must match literally
        return re.fullmatch(".*".join(re.escape(part) for part in pattern.split("*")), fid, re.S) is not None

    applicable = [e for e in entries if not e.get("viewports") or viewport in e["viewports"]]
    for e in applicable:
        if not e.get("reason", "").strip():
            raise ValueError(f"xfail entry {e.get('id')} has no reason")
    matched: set[int] = set()
    unexpected, expected = [], []
    for f in findings:
        hit = next((i for i, e in enumerate(applicable) if matches(e["id"], f.id)), None)
        if hit is None:
            unexpected.append(f)
        else:
            matched.add(hit)
            expected.append((f, applicable[hit]["reason"]))
    xpass = [e for i, e in enumerate(applicable) if i not in matched]
    return unexpected, expected, xpass


# ------------------------------------------------------------------------------------------------ TEXT-EDIT P1: caret / scroll gate
def _caret_columns(rgb, box, min_run: int):
    """Columns inside the given box (the control's border box inset by the focus ring) that hold a dark vertical run of at least `min_run` px (a caret is taller than any glyph stem of the
    fixture font). Returns [(x, top, bottom_exclusive)] with adjacent columns of one caret merged to the left-most; values in device px.
    VIS-03 note: the harness still does not compare the control's text; this gate is the only check of what the engine paints for the caret."""
    x0, y0 = max(0, int(math.floor(box[0]))), max(0, int(math.floor(box[1])))
    x1, y1 = min(rgb.shape[1], int(math.ceil(box[0] + box[2]))), min(rgb.shape[0], int(math.ceil(box[1] + box[3])))
    sub = rgb[y0:y1, x0:x1].astype(int)
    luma = (sub[:, :, 0] * 299 + sub[:, :, 1] * 587 + sub[:, :, 2] * 114) // 1000
    dark = luma < 110
    found = []
    for cx in range(dark.shape[1]):
        col = dark[:, cx]
        best, run, start, best_start = 0, 0, 0, 0
        for cy in range(len(col)):
            if col[cy]:
                if run == 0:
                    start = cy
                run += 1
                if run > best:
                    best, best_start = run, start
            else:
                run = 0
        if best >= min_run:
            found.append((x0 + cx, y0 + best_start, y0 + best_start + best))
    return found


def mask_control(chrome_rgb, aether_rgba, chrome_geo: dict, key: str, dpr: float, margin: float = 4.0):
    """Copies of both images with the control's border box (+margin css px) blanked to white, for the pixel gates (see run_case)."""
    box = next((e for e in chrome_geo["elements"] if e["key"] == key), None)
    c, a = chrome_rgb.copy(), aether_rgba.copy()
    if box is None:
        return c, a
    x0 = max(0, int(math.floor((box["x"] - margin) * dpr)))
    y0 = max(0, int(math.floor((box["y"] - margin) * dpr)))
    x1 = min(c.shape[1], int(math.ceil((box["x"] + box["w"] + margin) * dpr)))
    y1 = min(c.shape[0], int(math.ceil((box["y"] + box["h"] + margin) * dpr)))
    c[y0:y1, x0:x1] = 255
    a[y0:y1, x0:x1] = 255
    return c, a


def compare_edit(chrome_rgb, aether_rgb, chrome_geo: dict, aether_geo: dict, spec: dict, dpr: float, tol: dict) -> Result:
    """Caret rectangle (+-1 device px, both ends), horizontal scroll (+-1 px) and selection (exact) of the control named by the fixture's "edit" key."""
    res = Result()
    edit = spec["edit"]
    key = "#" + edit["id"]
    box = next((e for e in chrome_geo["elements"] if e["key"] == key), None)
    if box is None:
        res.findings.append(Finding("edit:caret:missing", f"{key} is not in the Chrome element list"))
        return res
    # Chrome's focus ring (2 px dark, drawn over the border) forms dark vertical runs at the box edges: search inside the box inset by `inset` css px.
    inset = float(edit.get("inset", 3.0))
    rect = ((box["x"] + inset) * dpr, (box["y"] + inset) * dpr, max(0.0, box["w"] - 2 * inset) * dpr, max(0.0, box["h"] - 2 * inset) * dpr)
    min_run = int(edit.get("caret_min_run", 18))
    c = _caret_columns(chrome_rgb, rect, min_run)
    a = _caret_columns(aether_rgb[:, :, :3], rect, min_run)
    res.stats["edit_caret"] = {"chrome": c, "aether": a}
    expect = edit.get("caret", True)
    if not expect:
        if c or a:
            res.findings.append(Finding("edit:caret:count", f"no caret expected, chrome {c}, aether {a}"))
    elif len(c) != 1 or len(a) != 1:
        res.findings.append(Finding("edit:caret:count", f"expected one caret column per side, chrome {c}, aether {a}"))
    else:
        lim = float(edit.get("caret_tolerance", 1.0)) * max(1.0, dpr)
        (cx, ct, cb), (ax, at, ab) = c[0], a[0]
        if abs(cx - ax) > lim:
            res.findings.append(Finding("edit:caret:x", f"caret column chrome {cx}, aether {ax}"))
        if abs(ct - at) > lim:
            res.findings.append(Finding("edit:caret:top", f"caret top chrome {ct}, aether {at}"))
        if abs(cb - ab) > lim:
            res.findings.append(Finding("edit:caret:bottom", f"caret bottom chrome {cb}, aether {ab}"))
    ce, ae = chrome_geo.get("edit"), aether_geo.get("edit")
    if ce and ae:
        res.stats["edit_scroll"] = {"chrome": ce["sl"], "aether": ae["sl"]}
        if abs(ce["sl"] - ae["sl"]) > float(edit.get("scroll_tolerance", 1.0)):
            res.findings.append(Finding("edit:scroll", f"scrollLeft chrome {ce['sl']}, aether {ae['sl']}"))
        if (ce["ss"], ce["se"]) != (ae["ss"], ae["se"]):
            res.findings.append(Finding("edit:selection", f"selection chrome {(ce['ss'], ce['se'])}, aether {(ae['ss'], ae['se'])}"))
    elif ce or ae:
        res.findings.append(Finding("edit:selection", f"only one side reports the edit state (chrome {bool(ce)}, aether {bool(ae)})"))
    return res
