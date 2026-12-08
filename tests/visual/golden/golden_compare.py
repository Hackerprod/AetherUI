"""GOLDEN-01 comparison of one case: structure, geometry (absolute and parent-relative), text lines, tier-A computed properties.

Chrome side = Dump (golden_ref); Aether side = the `tree` object written by `VisCapture --dump-tree`.
"""
from __future__ import annotations

import difflib
from collections import Counter

import golden_norm as gn

GEO_THRESHOLDS = (0.5, 1.0, 2.0, 4.0)
# Chrome property -> (value that means "not used", note) for the engine-gap classification of failing elements.
# TABLES T1b: border-collapse / border-spacing are implemented, so a failing element no longer gets `no-style-support:border-collapse`
# (the property stays in golden_props.json `not_comparable`: the sidecar value has no flat computed-style field).
UNSUPPORTED_USES = ()
# V1a: vertical-align is implemented for inline-level content (baseline sub super middle text-top text-bottom <length> <percentage>),
# so an element is only tagged where the engine still has no support: table parts (T3a) and the top / bottom keywords (V1b).
# Blocks (the preflight `img{display:block;vertical-align:middle}` line) do not align anything and are never tagged.
VALIGN_TABLE_DISPLAYS = ("table-cell", "table-row", "table-row-group", "table-header-group", "table-footer-group")


def valign_unsupported(display, value) -> bool:
    if value in (None, "baseline"):
        return False
    return (display or "") in VALIGN_TABLE_DISPLAYS or value in ("top", "bottom")


# ---------------------------------------------------------------------------------------------- structure

def _depths(parents: list[int]) -> list[int]:
    d = [0] * len(parents)
    for i, p in enumerate(parents):
        d[i] = d[p] + 1 if p >= 0 else 0
    return d


def _path(tags: list[str], parents: list[int], i: int, limit: int = 8) -> str:
    out = []
    while i >= 0 and len(out) < limit:
        out.append(tags[i])
        i = parents[i]
    return ">".join(reversed(out))


def structure(dump, els: list[dict]) -> tuple[dict, list[tuple[int, int]]]:
    """-> (report, pairs). pairs = [(chrome index, aether index)] of the aligned elements."""
    ct, cp = dump.tags, dump.parents
    at = [e["tag"].lower() for e in els]
    ap = [e["parent"] for e in els]
    rep = {"n_chrome": len(ct), "n_aether": len(at)}
    if ct == at and cp == ap:
        rep.update(ok=True, matched=len(ct), matched_pct=100.0, first_mismatch=None)
        return rep, [(i, i) for i in range(len(ct))]
    n = min(len(ct), len(at))
    first = next((i for i in range(n) if ct[i] != at[i] or cp[i] != ap[i]), n)
    rep["first_mismatch"] = {
        "index": first,
        "chrome": {"tag": ct[first] if first < len(ct) else None, "parent": cp[first] if first < len(cp) else None,
                   "path": _path(ct, cp, first) if first < len(ct) else None},
        "aether": {"tag": at[first] if first < len(at) else None, "parent": ap[first] if first < len(ap) else None,
                   "path": _path(at, ap, first) if first < len(at) else None},
    }
    cs = list(zip(ct, _depths(cp)))
    as_ = list(zip(at, _depths(ap)))
    sm = difflib.SequenceMatcher(None, cs, as_, autojunk=False)
    pairs: list[tuple[int, int]] = []
    for blk in sm.get_matching_blocks():
        pairs.extend((blk.a + k, blk.b + k) for k in range(blk.size))
    rep.update(ok=False, matched=len(pairs), matched_pct=round(100.0 * len(pairs) / max(1, len(ct)), 2))
    # a short list of the divergences (extra / missing runs)
    ops = []
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag != "equal" and len(ops) < 12:
            ops.append({"op": tag, "chrome": [i1, i2, [t for t, _ in cs[i1:min(i2, i1 + 4)]]], "aether": [j1, j2, [t for t, _ in as_[j1:min(j2, j1 + 4)]]]})
    rep["diffs"] = ops
    return rep, pairs


# ---------------------------------------------------------------------------------------------- geometry

def _bbox_after(m, r):
    x, y, w, h = r
    pts = [gn.apply_pt(m, x, y), gn.apply_pt(m, x + w, y), gn.apply_pt(m, x, y + h), gn.apply_pt(m, x + w, y + h)]
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    return [min(xs), min(ys), max(xs) - min(xs), max(ys) - min(ys)]


def _cumulative_transforms(els: list[dict], env: dict) -> list:
    """Per Aether element: matrix applied to its own border box (ancestors' and own transform), None when identity."""
    cum: list = [None] * len(els)
    for i, e in enumerate(els):
        par = cum[e["parent"]] if e["parent"] >= 0 else None
        own = gn.transform_about_origin(e, env) if e.get("hasBox") and e.get("transforms") else None
        if par is None:
            cum[i] = own
        else:
            cum[i] = par if own is None else gn.mat_mul(par, own)
    return cum


def _aether_rect(e: dict, cum_parent, cum_self, edges=(0.0, 0.0)):
    """-> (rect or None, via) ; via in 'box' | 'inline-union' | 'inline-union+edges' | None

    INL-01a temporary measure until INL-01b publishes real inline boxes: the engine consumes the horizontal padding and border of
    an inline element in line layout (text x, following content) but has no box for it, so the union of its text pieces is only the
    content area. `edges` = (left, right) = padding + border of the first / last fragment (Chrome computed values of that element
    and of the nested inline elements that start / end on the same piece; margin excluded) widens the union to the border box. It
    validates text positions and widths, not that the engine resolved the edges itself."""
    if e.get("hasBox"):
        r = list(e["border"])
        if cum_self is not None:
            r = _bbox_after(cum_self, r)
        return r, "box"
    u = e.get("inlineUnion")
    if u:
        r = list(u)
        via = "inline-union"
        if edges[0] or edges[1]:
            r = [r[0] - edges[0], r[1], r[2] + edges[0] + edges[1], r[3]]
            via = "inline-union+edges"
        if cum_parent is not None:
            r = _bbox_after(cum_parent, r)
        return r, via
    return None, None


def _inline_edges(dump, els, pairs) -> dict:
    """ai -> (left, right) padding + border of the first / last fragment of a box-less inline element, from the Chrome computed style of
    the paired element. A nested inline element contributes to an ancestor when it starts (ends) on the ancestor's first (last) piece."""
    a2c = {ai: ci for ci, ai in pairs}

    def px(ci, prop):
        try:
            return float((dump.style(ci, prop) or "0").replace("px", ""))
        except ValueError:
            return 0.0

    def own(ai):
        ci = a2c.get(ai)
        if ci is None:
            return 0.0, 0.0
        if (dump.style(ci, "display") or "") not in ("inline", "contents"):
            return 0.0, 0.0
        return px(ci, "padding-left") + px(ci, "border-left-width"), px(ci, "padding-right") + px(ci, "border-right-width")

    out: dict = {}
    for ai, e in enumerate(els):
        u = e.get("inlineUnion")
        if e.get("hasBox") or not u:
            continue
        l, r = own(ai)
        if l or r:
            out[ai] = [out.get(ai, [0.0, 0.0])[0] + l, out.get(ai, [0.0, 0.0])[1] + r]
        # the ancestors that start / end on the same piece
        a = e["parent"]
        while a >= 0 and not els[a].get("hasBox") and els[a].get("inlineUnion"):
            ua = els[a]["inlineUnion"]
            share_l, share_r = abs(ua[0] - u[0]) < 0.01, abs((ua[0] + ua[2]) - (u[0] + u[2])) < 0.01
            if not (share_l or share_r):
                break
            cur = out.setdefault(a, [0.0, 0.0])
            if share_l:
                cur[0] += l
            if share_r:
                cur[1] += r
            a = els[a]["parent"]
    return {k: (v[0], v[1]) for k, v in out.items()}


def geometry(dump, els, pairs, env, top: int, classes_of) -> dict:
    n = dump.n
    c2a = dict(pairs)
    cum = _cumulative_transforms(els, env)
    inline_edges = _inline_edges(dump, els, pairs)
    # has_text: Chrome text rects anywhere in the subtree (selects the 1 px text tolerance)
    pref = [0] * (n + 1)
    for i in range(n):
        pref[i + 1] = pref[i] + (1 if dump.geo[i]["text"] else 0)
    rows: dict[int, dict] = {}
    within = Counter()
    compared = 0
    for ci, ai in pairs:
        e = els[ai]
        cb = dump.geo[ci]["box"]
        cum_parent = cum[e["parent"]] if e["parent"] >= 0 else None
        ar, via = _aether_rect(e, cum_parent, cum[ai], inline_edges.get(ai, (0.0, 0.0)))
        chrome_none = cb == [0.0, 0.0, 0.0, 0.0]
        if ci == 0 and not e.get("hasBox"):
            # the root element has no layout box of its own: its rect is the viewport/canvas, compared through body
            rows[ci] = {"ci": ci, "ai": ai, "chrome": cb, "aether": None, "via": None, "tol": 0.5, "transformed": False,
                        "presence": "none", "delta": None, "maxd": 0.0, "ok": True, "root": True}
            continue
        tol = 1.0 if (pref[dump.ends[ci]] - pref[ci]) else 0.5
        row = {"ci": ci, "ai": ai, "chrome": cb, "aether": ar, "via": via, "tol": tol, "transformed": cum[ai] is not None}
        if ar is None:
            row.update(presence="none" if chrome_none else "missing", delta=None, maxd=0.0 if chrome_none else float("inf"), ok=chrome_none)
        else:
            d = [ar[k] - cb[k] for k in range(4)]
            md = max(abs(x) for x in d)
            row.update(presence="extra" if (chrome_none and (ar[2] > 0 or ar[3] > 0)) else "both", delta=d, maxd=md, ok=md <= tol)
            if chrome_none and ar[2] == 0 and ar[3] == 0 and ar[0] == 0 and ar[1] == 0:
                row["presence"] = "none"
        rows[ci] = row
        if not (row["presence"] == "none"):
            compared += 1
            for t in GEO_THRESHOLDS:
                if row["maxd"] <= t:
                    within[t] += 1
    # relative to the parent
    rel_ok = 0
    n_rows = 0
    abs_ok = 0
    for ci, row in rows.items():
        if row["presence"] == "none":
            row["rel_ok"], row["ok"] = True, True
            abs_ok += 1; rel_ok += 1; n_rows += 1
            continue
        n_rows += 1
        abs_ok += row["ok"]
        p = dump.parents[ci]
        prow = rows.get(p) if p >= 0 else None
        if prow is None or prow["presence"] == "none" or row["aether"] is None or prow["aether"] is None:
            row["rel_ok"] = row["ok"]
            row["rel_delta"] = row["delta"]
        else:
            cx, cy = row["chrome"][0] - prow["chrome"][0], row["chrome"][1] - prow["chrome"][1]
            ax, ay = row["aether"][0] - prow["aether"][0], row["aether"][1] - prow["aether"][1]
            rd = [ax - cx, ay - cy, row["aether"][2] - row["chrome"][2], row["aether"][3] - row["chrome"][3]]
            row["rel_delta"] = rd
            row["rel_ok"] = max(abs(x) for x in rd) <= row["tol"]
        rel_ok += row["rel_ok"]
    # failing subtree sizes (Chrome tree), introducers
    sub_fail = [0] * n
    for ci in range(n - 1, -1, -1):
        r = rows.get(ci)
        sub_fail[ci] += 1 if (r is not None and not r["ok"]) else 0
        p = dump.parents[ci]
        if p >= 0:
            sub_fail[p] += sub_fail[ci]
    worst = []
    for ci, r in rows.items():
        if r["ok"]:
            continue
        p = dump.parents[ci]
        prow = rows.get(p) if p >= 0 else None
        r["introducer"] = (not r["rel_ok"]) and (prow is None or prow["ok"])
        r["sub_fail"] = sub_fail[ci]
        worst.append(r)
    worst.sort(key=lambda r: (not r["introducer"], -r["sub_fail"], -(r["maxd"] if r["maxd"] != float("inf") else 1e9)))
    out_worst = []
    for r in worst[:top]:
        ci = r["ci"]
        out_worst.append({
            "i": ci, "tag": dump.tags[ci], "cls": dump.cls[ci], "path": _path(dump.tags, dump.parents, ci),
            "chrome": [round(x, 3) for x in r["chrome"]], "aether": None if r["aether"] is None else [round(x, 3) for x in r["aether"]],
            "delta": None if r["delta"] is None else [round(x, 3) for x in r["delta"]], "presence": r["presence"],
            "introducer": r["introducer"], "subtree_fail": r["sub_fail"], "tags": classes_of(r),
        })
    intro = [r for r in worst if r["introducer"]]
    intro_cls: Counter = Counter()
    intro_cls_sub: Counter = Counter()
    for r in intro:
        ci = r["ci"]
        k = f"{dump.tags[ci]}.{dump.cls[ci]}"[:90] if dump.cls[ci] else dump.tags[ci]  # the whole class attribute: Tailwind classes verbatim
        intro_cls[k] += 1
        intro_cls_sub[k] += r["sub_fail"]
    return {
        "compared": n_rows, "abs_pct": round(100.0 * abs_ok / max(1, n_rows), 2), "rel_pct": round(100.0 * rel_ok / max(1, n_rows), 2),
        "within": {str(t): round(100.0 * within[t] / max(1, compared), 2) for t in GEO_THRESHOLDS},
        "max_delta": round(max([r["maxd"] for r in rows.values() if r["maxd"] != float("inf")] or [0.0]), 3),
        "presence_missing": sum(1 for r in rows.values() if r["presence"] == "missing"),
        "presence_extra": sum(1 for r in rows.values() if r["presence"] == "extra"),
        "via_inline_union": sum(1 for r in rows.values() if r["via"] in ("inline-union", "inline-union+edges")),
        "introducers": len(intro),
        "introducer_classes": {k: [intro_cls[k], intro_cls_sub[k]] for k in dict(intro_cls.most_common(40))},
        "worst": out_worst,
        "_rows": rows,
    }


# ---------------------------------------------------------------------------------------------- text

def _lines(rects: list[list[float]], ytol: float = 1.5):
    """Merge fragment rects into lines by centre y: [(x0, cy, w, h)]"""
    items = sorted(rects, key=lambda r: (r[1] + r[3] / 2, r[0]))
    lines: list[list] = []
    for x, y, w, h in items:
        cy = y + h / 2
        if lines and abs(lines[-1][1] - cy) <= ytol:
            L = lines[-1]
            x1 = max(L[0] + L[2], x + w)
            L[0] = min(L[0], x)
            L[2] = x1 - L[0]
            L[3] = max(L[3], h)
        else:
            lines.append([x, cy, w, h])
    return lines


def text_compare(dump, els, pairs) -> dict:
    owners = ok = line_mismatch = skipped_generated = extra = unobservable = 0
    fails = []
    per: dict[int, dict] = {}
    for ci, ai in pairs:
        ct = dump.geo[ci]["text"]
        at = els[ai].get("text") or []
        gen = any((dump.pseudo_content(ci, w) not in (None, "none", "normal")) for w in ("::before", "::after"))
        if not ct and not at:
            continue
        if gen:
            skipped_generated += 1
            continue
        if not ct and at:
            extra += 1
            per[ci] = {"ok": False, "reason": "aether has text, chrome has none", "lines": [0, len(_lines(at))]}
            continue
        if not at:
            # the painted text of anonymous boxes (text directly inside a flex/grid container, content of anonymous flex items) is
            # not part of the managed layout projection (LayoutInterop drops boxes without a managed element): not observable in tier A
            unobservable += 1
            continue
        owners += 1
        cl, al = _lines(ct), _lines(at)
        if len(cl) != len(al):
            line_mismatch += 1
            per[ci] = {"ok": False, "reason": "lines", "lines": [len(cl), len(al)]}
            fails.append({"i": ci, "tag": dump.tags[ci], "cls": dump.cls[ci], "reason": f"line count chrome {len(cl)} vs aether {len(al)}"})
            continue
        bad = None
        for k, (c, a) in enumerate(zip(cl, al)):
            if abs(c[0] - a[0]) > 1.0:
                bad = f"line {k} x {a[0]:.2f} vs {c[0]:.2f}"
            elif abs(c[2] - a[2]) > max(1.0, 0.005 * c[2]):
                bad = f"line {k} w {a[2]:.2f} vs {c[2]:.2f}"
            elif abs(c[1] - a[1]) > 1.0:
                bad = f"line {k} cy {a[1]:.2f} vs {c[1]:.2f}"
            if bad:
                break
        if bad:
            per[ci] = {"ok": False, "reason": bad, "lines": [len(cl), len(al)]}
            fails.append({"i": ci, "tag": dump.tags[ci], "cls": dump.cls[ci], "reason": bad})
        else:
            ok += 1
            per[ci] = {"ok": True, "lines": [len(cl), len(al)]}
    return {"owners": owners, "ok": ok, "pct": round(100.0 * ok / max(1, owners), 2), "line_count_mismatch": line_mismatch,
            "extra_aether_text": extra, "unobservable_no_aether_text": unobservable, "skipped_generated": skipped_generated, "examples": fails[:10], "_per": per}


# ---------------------------------------------------------------------------------------------- styles

def styles(dump, els, pairs, props: list[dict], tol: dict, env: dict, max_examples: int = 3) -> dict:
    prop_stats: dict[str, dict] = {p["name"]: {"fail": 0, "ok": 0, "na": 0, "examples": [], "failing_classes": Counter()} for p in props}
    elem_ok: dict[int, bool] = {}
    elem_fail_props: dict[int, list[str]] = {}
    boxed = 0
    nobox = 0
    for ci, ai in pairs:
        a = els[ai]
        tag = dump.tags[ci]
        if not a.get("hasBox"):
            nobox += 1
        else:
            boxed += 1
        ctx = {"chrome_style": (lambda name, ci=ci: dump.style(ci, name) or ""), "env": env,
               "chrome_hidden": dump.geo[ci]["box"] == [0.0, 0.0, 0.0, 0.0]}
        failed = []
        for p in props:
            name = p["name"]
            cv = dump.style(ci, name)
            if cv is None:
                continue
            av = gn.derive(name, a, env)
            if name == "display" and not a.get("hasBox"):
                av = "inline-or-none"
            state, ctext, atext = gn.compare(name, p["kind"], cv, av, tol, a, tag, ctx)
            st = prop_stats[name]
            st[state] += 1
            if state == "fail":
                failed.append(name)
                if len(st["examples"]) < max_examples:
                    st["examples"].append({"i": ci, "tag": tag, "cls": dump.cls[ci][:80], "chrome": ctext, "aether": atext})
                for c in dump.cls[ci].split():
                    st["failing_classes"][c] += 1
        if a.get("hasBox"):
            elem_ok[ci] = not failed
        if failed:
            elem_fail_props[ci] = failed
    ok_n = sum(1 for v in elem_ok.values() if v)
    out_props = []
    for name, st in prop_stats.items():
        tot = st["fail"] + st["ok"]
        out_props.append({"prop": name, "fail": st["fail"], "of": tot, "na": st["na"], "examples": st["examples"],
                          "classes": dict(st["failing_classes"].most_common(5))})
    out_props.sort(key=lambda x: -x["fail"])
    return {"boxed_elements": boxed, "no_box_elements": nobox, "all_props_pct": round(100.0 * ok_n / max(1, len(elem_ok)), 2),
            "props": out_props, "_elem_fail_props": elem_fail_props}


def not_comparable(dump, items: list[dict]) -> list[dict]:
    """Pages use these properties but tier A has no engine value: count elements whose Chrome value differs from the initial one."""
    out = []
    for it in items:
        name, init = it["name"], it.get("initial")
        n = sum(1 for i in range(dump.n) if (dump.style(i, name) not in (None, init)))
        out.append({"prop": name, "elements_non_initial": n})
    return out


# ---------------------------------------------------------------------------------------------- driver

def make_classes_of(dump, els, text_per, elem_fail_props, env):
    """Failure classification tags for geometry rows (see DESIGN.md section 4)."""
    main_bar = dump.doc.get("mainBar", 0)
    main_idx = next((i for i, t in enumerate(dump.tags) if t == "main"), -1)

    def in_main(ci):
        while ci >= 0:
            if ci == main_idx:
                return True
            ci = dump.parents[ci]
        return False

    def classes_of(r):
        ci = r["ci"]
        tags = []
        d = r["delta"]
        if main_bar == 6 and main_idx >= 0 and in_main(ci) and d and any(5.5 <= abs(d[k]) <= 6.5 for k in (0, 2)):
            tags.append("scrollbar_gutter")
        if r["via"] in ("inline-union", "inline-union+edges"):
            tags.append("inline-union")
            if r["via"] == "inline-union+edges":
                tags.append("inline-union+edges")
        if r["transformed"]:
            tags.append("transformed")
        if r["presence"] in ("missing", "extra"):
            tags.append("presence:" + r["presence"])
        t = text_per.get(ci)
        if t and not t["ok"] and t.get("reason") == "lines":
            tags.append("text-wrap")
        for prop, init in UNSUPPORTED_USES:
            v = dump.style(ci, prop)
            if v not in (None, init):
                tags.append(f"no-style-support:{prop}")
        if valign_unsupported(dump.style(ci, "display"), dump.style(ci, "vertical-align")):
            tags.append("no-style-support:vertical-align")
        v = dump.style(ci, "background-image")
        if v and v.startswith("radial-gradient"):
            tags.append("no-style-support:background-image(radial)")
        return tags
    return classes_of


def compare_case(dump, tree: dict, props: list[dict], tol: dict, not_comp: list[dict], top: int = 25) -> dict:
    els = tree["elements"]
    env = {"rem": dump.doc.get("rem") or _root_font(dump), "vw": float(dump.doc.get("iw", 0) or 0), "vh": float(dump.doc.get("ih", 0) or 0)}
    srep, pairs = structure(dump, els)
    txt = text_compare(dump, els, pairs)
    sty = styles(dump, els, pairs, props, tol, env)
    geo = geometry(dump, els, pairs, env, top, make_classes_of(dump, els, txt["_per"], sty["_elem_fail_props"], env))
    rows = geo.pop("_rows")
    txt.pop("_per")
    sty.pop("_elem_fail_props")
    by_class: Counter = Counter()
    for r in rows.values():
        if not r["ok"]:
            for t in make_classes_of(dump, els, {}, {}, env)(r):
                by_class[t] += 1
    return {"structure": srep, "geometry": geo, "text": txt, "style": sty, "classes": dict(by_class),
            "not_comparable": not_comparable(dump, not_comp)}


def _root_font(dump) -> float:
    v = gn.parse_px(dump.style(0, "font-size"))
    return v if v else 16.0
