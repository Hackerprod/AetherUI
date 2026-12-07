"""GOLDEN-01 value normalisers and tier-A property derivation.

Chrome side: serialised computed values of the reference blobs (longhands). Aether side (tier A): used values derived from the four
layout boxes (border/padding/content/margin) and the managed ComputedStyle emitted by `VisCapture --dump-tree`.
`derive(prop, ctx)` returns a value in Chrome's vocabulary, or NA (not derivable for this element, e.g. no layout box).
`compare(kind, chrome_value, aether_value, tol, ctx)` -> (ok, detail).
"""
from __future__ import annotations

import math
import re

NA = object()  # not derivable / not applicable for this element: neither pass nor fail

REPLACED = frozenset({"img", "input", "textarea", "select", "video", "canvas", "svg", "iframe", "button", "object", "embed"})


# ---------------------------------------------------------------------------------------------- parsing

def parse_px(v: str | None):
    """'12.5px' -> 12.5, '0' -> 0.0; keywords/percentages -> None."""
    if v is None:
        return None
    v = v.strip()
    m = re.fullmatch(r"(-?\d+(?:\.\d+)?(?:e-?\d+)?)(px)?", v)
    return float(m.group(1)) if m else None


_COLOR = re.compile(r"rgba?\(\s*([\d.]+)\s*,\s*([\d.]+)\s*,\s*([\d.]+)\s*(?:,\s*([\d.]+)\s*)?\)")


def parse_color(v: str | None):
    if v is None:
        return None
    v = v.strip().lower()
    if v == "transparent":
        return (0.0, 0.0, 0.0, 0.0)
    m = _COLOR.fullmatch(v)
    if not m:
        return None
    return (float(m.group(1)), float(m.group(2)), float(m.group(3)), float(m.group(4)) if m.group(4) is not None else 1.0)


def split_top(s: str, sep: str = ",") -> list[str]:
    """Split at top-level separators (not inside parentheses)."""
    out, depth, cur = [], 0, []
    for ch in s:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == sep and depth == 0:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    out.append("".join(cur).strip())
    return out


def parse_shadows(v: str | None):
    """Chrome box-shadow -> list of (color4, x, y, blur, spread, inset); 'none' -> []. None if unparsable."""
    if v is None:
        return None
    v = v.strip()
    if v in ("none", ""):
        return []
    out = []
    for layer in split_top(v):
        inset = "inset" in layer.split()
        m = re.search(r"rgba?\([^)]*\)", layer)
        color = parse_color(m.group(0)) if m else (0.0, 0.0, 0.0, 1.0)
        rest = (layer[:m.start()] + " " + layer[m.end():]) if m else layer
        nums = [float(x) for x in re.findall(r"-?\d+(?:\.\d+)?(?=px|\s|$)", rest.replace("inset", ""))]
        if len(nums) < 2 or color is None:
            return None
        nums += [0.0] * (4 - len(nums))
        out.append((color, nums[0], nums[1], nums[2], nums[3], inset))
    return out


def parse_matrix(v: str | None):
    if v is None:
        return None
    v = v.strip()
    if v == "none":
        return "none"
    m = re.fullmatch(r"matrix\(([^)]*)\)", v)
    if not m:
        return None
    vals = [float(x) for x in m.group(1).split(",")]
    return tuple(vals) if len(vals) == 6 else None


# ---------------------------------------------------------------------------------------------- 2D affine helpers (a b c d e f)

IDENT = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)


def mat_mul(p, q):
    """p * q (apply q first, then p), column vectors, CSS matrix(a,b,c,d,e,f)."""
    a1, b1, c1, d1, e1, f1 = p
    a2, b2, c2, d2, e2, f2 = q
    return (a1 * a2 + c1 * b2, b1 * a2 + d1 * b2, a1 * c2 + c1 * d2, b1 * c2 + d1 * d2,
            a1 * e2 + c1 * f2 + e1, b1 * e2 + d1 * f2 + f1)


def apply_pt(m, x, y):
    return (m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5])


def length_px(l, ref: float, font_size: float, rem: float, vw: float, vh: float):
    """A `Len` json value [value, unit, ...] -> px, or None for auto/unknown."""
    if not l:
        return None
    v, unit = float(l[0]), l[1]
    if unit == "px":
        return v
    if unit == "%":
        return ref * v / 100.0
    if unit == "em":
        return font_size * v
    if unit == "rem":
        return rem * v
    if unit == "vw":
        return vw * v / 100.0
    if unit == "vh":
        return vh * v / 100.0
    if unit == "vmin":
        return min(vw, vh) * v / 100.0
    if unit == "vmax":
        return max(vw, vh) * v / 100.0
    if unit == "linear" and len(l) >= 7:
        return v + ref * l[2] / 100.0 + font_size * l[3] + rem * l[4] + vw * l[5] / 100.0 + vh * l[6] / 100.0
    return None


def transform_matrix(a: dict, env: dict):
    """Aether transform ops of one element -> matrix about the element's origin (None when no transform)."""
    ops = a.get("transforms") or []
    if not ops:
        return None
    w, h = a["border"][2], a["border"][3]
    fs = a["style"]["fontSize"]
    m = IDENT
    for op in ops:
        k = op["kind"]
        if k == "translate":
            x = length_px(op["x"], w, fs, env["rem"], env["vw"], env["vh"]) or 0.0
            y = length_px(op["y"], h, fs, env["rem"], env["vw"], env["vh"]) or 0.0
            t = (1.0, 0.0, 0.0, 1.0, x, y)
        elif k == "scale":
            t = (op["sx"], 0.0, 0.0, op["sy"], 0.0, 0.0)
        elif k == "rotate":
            c, s = math.cos(op["angle"]), math.sin(op["angle"])
            t = (c, s, -s, c, 0.0, 0.0)
        elif k == "skewx":
            t = (1.0, 0.0, math.tan(op["angle"]), 1.0, 0.0, 0.0)
        elif k == "skewy":
            t = (1.0, math.tan(op["angle"]), 0.0, 1.0, 0.0, 0.0)
        else:
            mm = op["m"]
            t = tuple(mm)
        m = mat_mul(m, t)
    return m


def transform_about_origin(a: dict, env: dict):
    """Full matrix in viewport coordinates: T(origin) * M * T(-origin), or None."""
    m = transform_matrix(a, env)
    if m is None:
        return None
    x, y, w, h = a["border"]
    fs = a["style"]["fontSize"]
    ox = length_px(a["origin"][0], w, fs, env["rem"], env["vw"], env["vh"])
    oy = length_px(a["origin"][1], h, fs, env["rem"], env["vw"], env["vh"])
    ox = w / 2 if ox is None else ox
    oy = h / 2 if oy is None else oy
    return mat_mul(mat_mul((1.0, 0.0, 0.0, 1.0, x + ox, y + oy), m), (1.0, 0.0, 0.0, 1.0, -(x + ox), -(y + oy)))


# ---------------------------------------------------------------------------------------------- derivation (Aether side)

_DISPLAY_CHROME = {"flow-root": "block"}
_FLEX_DIR = {"Row": "row", "Column": "column", "RowReverse": "row-reverse", "ColumnReverse": "column-reverse"}
_ALIGN_ITEMS = {"Stretch": "stretch", "Start": "flex-start", "Center": "center", "End": "flex-end", "Baseline": "baseline"}
_ALIGN_SELF = {"Auto": "auto", "Stretch": "stretch", "Start": "flex-start", "Center": "center", "End": "flex-end", "Baseline": "baseline"}
_JUSTIFY = {"Start": "flex-start", "Center": "center", "End": "flex-end", "SpaceBetween": "space-between", "LogicalStart": "start",
            "LogicalEnd": "end", "SpaceAround": "space-around", "SpaceEvenly": "space-evenly"}
_SIDES = ("top", "right", "bottom", "left")


def _edge(a: dict, prop: str):
    """Margin/padding/border width per side from the four boxes: (outer rect, inner rect)."""
    border, margin, padding, content = a["border"], a["margin"], a["padding"], a["content"]
    side = None
    for s in _SIDES:
        if f"-{s}" in prop:
            side = s
    kind = prop.split("-")[0]
    outer, inner = {"margin": (margin, border), "padding": (padding, content), "border": (border, padding)}[kind]
    # (outer edge distance) = inner edge - outer edge
    if side == "left":
        return inner[0] - outer[0]
    if side == "top":
        return inner[1] - outer[1]
    if side == "right":
        return (outer[0] + outer[2]) - (inner[0] + inner[2])
    return (outer[1] + outer[3]) - (inner[1] + inner[3])


def _first_family(v: str) -> str:
    first = split_top(v)[0].strip().strip("\"'").strip()
    return first.lower()


def derive(prop: str, a: dict, env: dict):
    """Aether value of one Chrome longhand for element record `a` (a dict of the dump-tree), or NA."""
    if not a.get("hasBox"):
        if prop == "display":
            return "inline-or-none"  # resolved against the Chrome value in compare(): no layout box
        return NA
    s = a["style"]
    rem, vw, vh = env["rem"], env["vw"], env["vh"]
    if prop == "display":
        return _DISPLAY_CHROME.get(s["display"], s["display"])
    if prop == "position":
        return s["position"]
    if prop in ("overflow-x", "overflow-y"):
        return s["overflowX" if prop.endswith("x") else "overflowY"]
    if prop == "visibility":
        return "visible" if s["visible"] else "hidden"
    if prop == "opacity":
        return s["opacity"]
    if prop == "color":
        return tuple(s["color"])
    if prop == "background-color":
        return tuple(s["backgroundColor"])
    if prop == "background-image":
        return "linear" if (s["backgroundImage"] == "linear" or s.get("textGradient")) else "none"
    if prop == "box-sizing":
        return {"borderbox": "border-box", "contentbox": "content-box"}.get(s["boxSizing"], s["boxSizing"])
    if prop in ("width", "height"):
        b = a["border"] if s["boxSizing"] == "borderbox" else a["content"]
        return b[2] if prop == "width" else b[3]
    if re.fullmatch(r"(margin|padding)-(top|right|bottom|left)", prop) or re.fullmatch(r"border-(top|right|bottom|left)-width", prop):
        return _edge(a, prop)
    m = re.fullmatch(r"border-(top|right|bottom|left)-style", prop)
    if m:
        return s["borderStyles"][("left", "top", "right", "bottom").index(m.group(1))]
    m = re.fullmatch(r"border-(top|right|bottom|left)-color", prop)
    if m:
        return tuple(s["borderColors"][("left", "top", "right", "bottom").index(m.group(1))])
    m = re.fullmatch(r"border-(top-left|top-right|bottom-right|bottom-left)-radius", prop)
    if m:
        idx = ("top-left", "top-right", "bottom-right", "bottom-left").index(m.group(1))
        c = s["borderRadii"][idx]
        w, h = a["border"][2], a["border"][3]
        fs = s["fontSize"]
        hz, vt = length_px(c[0], w, fs, rem, vw, vh), length_px(c[1], h, fs, rem, vw, vh)
        if not (hz or vt) and s.get("borderRadius"):
            hz = vt = length_px(s["borderRadius"], min(w, h), fs, rem, vw, vh)
        cap = min(w, h) / 2.0
        return (min(hz or 0.0, cap), min(vt or 0.0, cap)) if cap > 0 else (0.0, 0.0)
    if prop in ("top", "right", "bottom", "left"):
        l = s["inset"][("left", "top", "right", "bottom").index(prop)]
        if l[1] in ("auto", "%", "linear") or s["position"] == "static":
            return NA  # percentages need the containing block; auto resolves to a used px value in Chrome
        return length_px(l, 0.0, s["fontSize"], rem, vw, vh)
    if prop == "font-size":
        return s["fontSize"]
    if prop == "font-weight":
        return float(s["fontWeight"])
    if prop == "font-family":
        return _first_family(s["fontFamily"])
    if prop == "text-align":
        return {"start": "left", "end": "right"}.get(s["textAlign"], s["textAlign"])
    if prop == "text-transform":
        return s["textTransform"]
    if prop == "cursor":
        return s["cursor"]
    if prop == "pointer-events":
        return s["pointerEvents"]
    if prop == "flex-direction":
        return _FLEX_DIR.get(s["flexDirection"], s["flexDirection"].lower())
    if prop == "flex-wrap":
        return "wrap" if s["flexWrap"] else "nowrap"
    if prop == "flex-grow":
        return s["flexGrow"]
    if prop == "flex-shrink":
        return s["flexShrink"]
    if prop == "flex-basis":
        kind, ln = s["flexBasis"]
        if kind == "auto":
            return "auto"
        if kind == "content":
            return "content"
        return ("len", ln)
    if prop == "align-items":
        return _ALIGN_ITEMS.get(s["alignItems"], s["alignItems"].lower())
    if prop == "align-self":
        return _ALIGN_SELF.get(s["alignSelf"], s["alignSelf"].lower())
    if prop == "justify-content":
        return _JUSTIFY.get(s["justifyContent"], s["justifyContent"].lower())
    if prop in ("row-gap", "column-gap"):
        return s["gap"]
    if prop == "box-shadow":
        out = []
        for b in s["boxShadows"]:
            ox, oy = b.get("OffsetX", 0.0), b.get("OffsetY", 0.0)
            inset = b.get("Inset", False)
            # the reference generator drops non-inset layers that paint nothing (all-zero offsets/blur/spread)
            if not inset and not (ox or oy or b["blur"] or b["spread"]):
                continue
            out.append((tuple(b["color"]), ox, oy, b["blur"], b["spread"], inset))
        return out
    if prop == "transform":
        return transform_matrix(a, env) or "none"
    if prop == "transition-duration":
        return s["transition"]["duration"]
    return NA


# ---------------------------------------------------------------------------------------------- comparison

def _color_ok(c, a, tol):
    if c is None or a is None:
        return False
    if c[3] <= tol["color_alpha"] and a[3] <= tol["color_alpha"]:
        return True
    return all(abs(c[i] - a[i]) <= tol["color_channel"] for i in range(3)) and abs(c[3] - a[3]) <= tol["color_alpha"]


def _fmt(v) -> str:
    if isinstance(v, float):
        return f"{v:.3f}".rstrip("0").rstrip(".")
    if isinstance(v, tuple) and len(v) == 4 and all(isinstance(x, (int, float)) for x in v):
        return "rgba(" + ", ".join(_fmt(float(x)) for x in v) + ")"
    return str(v)


def chrome_keyword(prop: str, v: str, tag: str) -> str:
    v = v.strip()
    if prop in ("align-items", "align-self", "justify-content"):
        v = v.replace("flow-start", "flex-start").replace("flow-end", "flex-end")
        if prop == "align-items" and v == "normal":
            v = "stretch"
        if prop == "justify-content" and v in ("normal", "left"):
            v = "flex-start"
        if v == "start" and prop != "justify-content":
            v = "flex-start"
        if v == "end" and prop != "justify-content":
            v = "flex-end"
        if prop == "justify-content" and v == "start":
            v = "flex-start"
        if prop == "justify-content" and v == "end":
            v = "flex-end"
    if prop in ("overflow-x", "overflow-y") and v == "clip" and tag in REPLACED:
        v = "hidden"
    if prop == "display":
        v = _DISPLAY_CHROME.get(v, v)
    if prop == "text-align":
        v = {"start": "left", "end": "right", "-webkit-left": "left", "-webkit-right": "right", "-webkit-center": "center"}.get(v, v)
    if prop == "cursor" and v == "auto":
        v = "default"
    if prop == "background-image":
        v = "linear" if v.startswith("linear-gradient") else "radial" if v.startswith("radial-gradient") else "url" if v.startswith("url(") else v
    if prop == "font-family":
        v = _first_family(v)
    return v


def normalise_aether_keyword(prop: str, v, tag: str):
    if isinstance(v, str):
        if prop in ("overflow-x", "overflow-y") and v == "clip" and tag in REPLACED:
            return "hidden"
        if prop in ("align-items", "align-self", "justify-content"):
            return {"start": "flex-start", "end": "flex-end"}.get(v, v) if prop != "justify-content" or v in ("start", "end") else v
    return v


def compare(prop: str, kind: str, chrome: str, aether, tol: dict, a: dict, tag: str, ctx: dict):
    """-> (state, chrome_text, aether_text): state 'ok' | 'fail' | 'na'."""
    if aether is NA:
        return "na", chrome, ""
    px_tol = tol["px"]
    if prop == "display" and aether == "inline-or-none":
        if tag == "html":
            return "na", chrome, ""  # the root element has no layout box of its own in the engine
        cv = chrome_keyword(prop, chrome, tag)
        # a box-less element is correct when it is inline, none/contents, or lies inside a display:none subtree (Chrome rect 0,0,0,0)
        return ("ok" if (cv in ("inline", "none", "contents") or ctx.get("chrome_hidden")) else "fail"), cv, "(no layout box)"
    if kind == "keyword":
        cv = chrome_keyword(prop, chrome, tag)
        av = normalise_aether_keyword(prop, aether, tag)
        return ("ok" if cv == av else "fail"), cv, str(av)
    if kind == "number":
        try:
            cv = float(chrome.split(",")[0].replace("s", ""))
        except ValueError:
            return "na", chrome, ""
        return ("ok" if abs(cv - float(aether)) <= tol["number"] else "fail"), _fmt(cv), _fmt(float(aether))
    if kind == "px":
        if prop in ("top", "right", "bottom", "left"):
            cv = parse_px(chrome)
            if cv is None:
                return "na", chrome, ""
        elif prop in ("row-gap", "column-gap"):
            cv = 0.0 if chrome.strip() == "normal" else parse_px(chrome)
        else:
            cv = parse_px(chrome)
        if cv is None:
            return "na", chrome, ""  # auto / percentage / not a rendered box
        return ("ok" if abs(cv - float(aether)) <= (px_tol if prop not in ("font-size",) else 0.01) else "fail"), _fmt(cv), _fmt(float(aether))
    if kind == "color":
        if prop.startswith("border-") and prop.endswith("-color"):
            side = prop.split("-")[1]
            w = parse_px(ctx["chrome_style"](f"border-{side}-width"))
            if not w:
                return "na", chrome, ""
        cv, av = parse_color(chrome), tuple(aether)
        return ("ok" if _color_ok(cv, av, tol) else "fail"), (_fmt(cv) if cv else chrome), _fmt(av)
    if kind == "radius":
        parts = chrome.split()
        w, h = a["border"][2], a["border"][3]
        vals = []
        for i, p in enumerate(parts[:2]):
            ref = w if i == 0 else h
            if p.endswith("%"):
                vals.append(float(p[:-1]) * ref / 100.0)
            else:
                pv = parse_px(p)
                if pv is None:
                    return "na", chrome, ""
                vals.append(pv)
        if len(vals) == 1:
            vals.append(vals[0])
        cap = min(w, h) / 2.0
        cv = (min(vals[0], cap), min(vals[1], cap))
        ok = abs(cv[0] - aether[0]) <= px_tol and abs(cv[1] - aether[1]) <= px_tol
        return ("ok" if ok else "fail"), f"{_fmt(cv[0])} {_fmt(cv[1])}", f"{_fmt(aether[0])} {_fmt(aether[1])}"
    if kind == "matrix":
        cm = parse_matrix(chrome)
        if cm is None:
            return "na", chrome, ""
        am = None if aether == "none" else aether
        if am is not None and all(abs(am[i] - IDENT[i]) < 1e-6 for i in range(6)):
            am = None
        if cm != "none" and all(abs(cm[i] - IDENT[i]) < 1e-6 for i in range(6)):
            cm = "none"
        if cm == "none" or am is None:
            return ("ok" if (cm == "none" and am is None) else "fail"), (cm if cm == "none" else "matrix" + str(cm)), ("none" if am is None else "matrix" + str(tuple(round(x, 3) for x in am)))
        ok = all(abs(cm[i] - am[i]) <= tol["matrix"] * (1 if i < 4 else 50) for i in range(6))
        return ("ok" if ok else "fail"), "matrix" + str(cm), "matrix" + str(tuple(round(x, 3) for x in am))
    if kind == "flexbasis":
        c = chrome.strip()
        if aether in ("auto", "content"):
            return ("ok" if c == aether else "fail"), c, str(aether)
        ln = aether[1]
        fs = a["style"]["fontSize"]
        if c.endswith("%") and ln[1] == "%":
            return ("ok" if abs(float(c[:-1]) - ln[0]) <= 0.01 else "fail"), c, f"{ln[0]}%"
        cv = parse_px(c)
        av = length_px(ln, 0.0, fs, ctx["env"]["rem"], ctx["env"]["vw"], ctx["env"]["vh"])
        if cv is None or av is None:
            return ("fail" if ln[1] != "%" and cv is None and c in ("auto", "content") else "na"), c, str(ln)
        return ("ok" if abs(cv - av) <= px_tol else "fail"), c, _fmt(av) + "px"
    if kind == "shadow":
        cs = parse_shadows(chrome)
        if cs is None:
            return "na", chrome, ""
        # the managed list is back-to-front (first CSS shadow paints on top): try both orders
        def same(x, y):
            if len(x) != len(y):
                return False
            return all(_color_ok(p[0], q[0], tol) and all(abs(p[i] - q[i]) <= tol["shadow_px"] for i in range(1, 5)) and p[5] == q[5]
                       for p, q in zip(x, y))
        ok = same(cs, aether) or same(cs, list(reversed(aether)))
        def show(l):
            return "; ".join(f"{_fmt(t[1])} {_fmt(t[2])} {_fmt(t[3])} {_fmt(t[4])} {_fmt(t[0])}{' inset' if t[5] else ''}" for t in l) or "none"
        return ("ok" if ok else "fail"), show(cs), show(aether)
    return "na", chrome, ""
