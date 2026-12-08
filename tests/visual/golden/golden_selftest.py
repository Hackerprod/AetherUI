"""GOLDEN-01 self-tests: a tiny synthetic reference set, snapshot and engine tree; no external data, no Chrome, no .NET needed
(`--with-render` additionally renders the synthetic snapshot through the capture tool and checks the dumped boxes).
Run: python -I tests/visual/golden/run_golden.py --self-test [--with-render]
"""
from __future__ import annotations

import gzip
import json
import math
import sys
import tempfile
from pathlib import Path

import golden_compare as gc
import golden_html as gh
import golden_norm as gn
import golden_pixels as gp
import golden_ref as gr
import golden_report as grep

_failures: list[str] = []


def check(name: str, cond: bool, detail: str = "") -> None:
    print(("PASS  " if cond else "FAIL  ") + name + (f"  [{detail}]" if detail and not cond else ""))
    if not cond:
        _failures.append(name)


NAMES = ["display", "width", "color", "box-shadow", "transform", "z-index"]


def make_reference(root: Path) -> None:
    (root / "main" / "dumps" / "pg").mkdir(parents=True)
    (root / "main" / "shots" / "pg" / "en-100").mkdir(parents=True)
    (root / "main" / "propnames.json").write_text(json.dumps(NAMES))
    vals = [
        ["block", "100px", "rgb(0, 0, 0)", "none", "none", "auto"],          # html
        ["block", "100px", "rgb(0, 0, 0)", "none", "none", "auto"],          # body
        ["block", "60px", "rgb(255, 0, 0)", "rgba(0, 0, 0, 0.5) 0px 4px 8px 0px", "matrix(1, 0, 0, 1, 10, 0)", "5"],  # div
        ["inline", "auto", "rgb(0, 0, 0)", "none", "none", "auto"],          # span
    ]
    with open(root / "main" / "blobs.jsonl", "w") as f:
        for i, v in enumerate(vals):
            f.write(json.dumps({"h": f"h{i:015d}", "v": "\x01".join(v) + "\x04"}) + "\n")
    dump = {
        "n": 4, "tags": ["html", "body", "div", "span"], "parents": [-1, 0, 1, 2],
        "hs": [f"h{i:015d}" for i in range(4)], "sid": [0, 1, 2, 3],
        "geo": ["0,0,100,100|100,100,100,100,0,0|-2|", "0,0,100,100|100,100,100,100,0,0|-2|",
                "20,10,60,30|60,30,60,30,0,0|1|", "32,12,30,16|0,0,0,0,0,0|2|32,12,30,16"],
        "clsTable": ["", "box"], "cls": [0, 0, 1, 0], "doc": {"iw": 100, "ih": 100, "mainBar": 0}, "errors": [], "url": "/",
    }
    with gzip.open(root / "main" / "dumps" / "pg" / "en-100x100.json.gz", "wt") as f:
        json.dump(dump, f)
    (root / "main" / "shots-pg_en-100.json").write_text('["top"]')
    try:
        import numpy as np
        from PIL import Image
        img = np.full((100, 100, 3), 255, dtype="uint8")
        img[10:40, 20:80] = (255, 0, 0)
        Image.fromarray(img).save(root / "main" / "shots" / "pg" / "en-100" / "top.png")
    except ImportError:
        pass


def tree_for(ok: bool = True) -> dict:
    off = 0.0 if ok else 3.0
    els = [
        {"i": 0, "tag": "html", "parent": -1, "hasBox": False, "text": [], "textStr": []},
        {"i": 1, "tag": "body", "parent": 0, "hasBox": True, "border": [0, 0, 100, 100], "margin": [0, 0, 100, 100], "padding": [0, 0, 100, 100],
         "content": [0, 0, 100, 100], "transforms": [], "origin": [[50, "%"], [50, "%"]], "text": [], "textStr": [], "style": _style()},
        {"i": 2, "tag": "div", "parent": 1, "hasBox": True, "border": [10, 10 + off, 60, 30], "margin": [10, 10 + off, 60, 30],
         "padding": [10, 10 + off, 60, 30], "content": [10, 10 + off, 60, 30],
         "transforms": [{"kind": "translate", "x": [10, "px"], "y": [0, "px"], "sx": 0, "sy": 0, "angle": 0, "m": [0] * 6}],
         "origin": [[50, "%"], [50, "%"]], "text": [], "textStr": [],
         "style": _style(color=[255, 0, 0, 1], shadows=[{"OffsetX": 0, "OffsetY": 4, "blur": 8, "spread": 0, "color": [0, 0, 0, 0.5], "Inset": False},
                                                       {"OffsetX": 0, "OffsetY": 0, "blur": 0, "spread": 0, "color": [0, 0, 0, 0], "Inset": False}])},
        {"i": 3, "tag": "span", "parent": 2, "hasBox": False, "inlineUnion": [22, 12 + off, 30, 16], "text": [[22, 12 + off, 30, 16]], "textStr": ["hi"]},
    ]
    return {"n": 4, "elements": els, "scrollbars": []}


def _style(color=(0, 0, 0, 1), shadows=()) -> dict:
    return {"display": "block", "position": "static", "overflowX": "visible", "overflowY": "visible", "opacity": 1, "color": list(color),
            "backgroundColor": [0, 0, 0, 0], "backgroundImage": "none", "textGradient": False, "boxSizing": "contentbox",
            "borderColors": [[0, 0, 0, 0]] * 4, "borderStyles": ["none"] * 4, "borderRadii": [[[0, "px"], [0, "px"]]] * 4, "borderRadius": [0, "px"],
            "fontSize": 15, "fontWeight": 400, "fontFamily": "Inter", "inset": [[0, "auto"]] * 4, "boxShadows": list(shadows), "flexBasis": ["auto", [0, "auto"]],
            "gap": 0, "visible": True, "transition": {"props": 0, "duration": 0, "delay": 0}}


def run(args) -> int:
    try:
        import vis_env
        vis_env.import_imaging()  # under -I the per-user site is re-added for numpy/Pillow like in run_visual.py
    except Exception:
        pass
    with tempfile.TemporaryDirectory(prefix="golden-selftest-") as tmp:
        tmp = Path(tmp)
        # ---------------------------------------------------------------- html loader
        site = tmp / "site"
        (site / "css").mkdir(parents=True)
        (site / "p").mkdir()
        (site / "css" / "a.css").write_text('@import "b.css";\n@font-face{font-family:F;src:url(../fonts/f.ttf)}\n.x{background:url("../img/i.png")}')
        (site / "css" / "b.css").write_text(".b{color:red}")
        (site / "p" / "en.html").write_text(
            '<html><head><link rel="stylesheet" href="../css/a.css" media="(min-width:10px)"><link rel="stylesheet" href="../css/gone.css">'
            '<script>alert(1)</script></head><body><img src="../img/i.png"></body></html>')
        rep = gh.build_render_copy(site / "p" / "en.html", tmp / "render" / "en.html")
        out = (tmp / "render" / "en.html").read_text()
        check("html: link inlined in place with media wrapper", "@media (min-width:10px)" in out and "<link" not in out)
        check("html: @import expanded", ".b{color:red}" in out and "@import" not in out)
        check("html: url() absolute file URL", 'url("file:///' in out and "fonts/f.ttf" in out and "../fonts" not in out)
        check("html: script dropped, img src absolute", "alert" not in out and 'src="file:///' in out)
        check("html: missing stylesheet reported", any("gone.css" in m for m in rep["missing"]), str(rep["missing"]))
        check("html: source untouched", "<link" in (site / "p" / "en.html").read_text())

        # ---------------------------------------------------------------- reference reader + comparison
        ref_root = tmp / "golden"
        make_reference(ref_root)
        ref = gr.Reference(ref_root)
        c = gr.Case("main", "pg", "en", 100, 100)
        check("ref: discovery", ref.pages("main") == ["pg"] and ref.has_dump(c) and ref.sets() == ["main"])
        d = gr.Dump(ref, "main", ref.load_dump(c))
        check("ref: styles, ends, geo", d.style(2, "width") == "60px" and d.ends == [4, 4, 4, 4] and d.geo[3]["text"] == [[32.0, 12.0, 30.0, 16.0]])
        props = [{"name": "display", "kind": "keyword"}, {"name": "width", "kind": "px"}, {"name": "color", "kind": "color"},
                 {"name": "box-shadow", "kind": "shadow"}, {"name": "transform", "kind": "matrix"}]
        tol = {"px": 0.5, "color_channel": 1.0, "color_alpha": 0.01, "number": 0.01, "matrix": 0.01, "shadow_px": 0.5}
        res = gc.compare_case(d, tree_for(True), props, tol, [{"name": "z-index", "initial": "auto"}])
        check("compare: identical tree matches (structure, geometry with transform, inline union)",
              res["structure"]["ok"] and res["geometry"]["abs_pct"] == 100.0 and res["geometry"]["via_inline_union"] == 1, json.dumps(res["geometry"])[:300])
        check("compare: styles incl. zero shadow layer dropped and translate matrix",
              res["style"]["all_props_pct"] == 100.0, json.dumps([p for p in res["style"]["props"] if p["fail"]])[:300])
        check("compare: not comparable counted", res["not_comparable"] == [{"prop": "z-index", "elements_non_initial": 1}])
        res = gc.compare_case(d, tree_for(False), props, tol, [])
        g = res["geometry"]
        check("compare: 3 px shift detected, introducer is the div, descendant counted",
              g["abs_pct"] < 100 and g["worst"][0]["i"] == 2 and g["worst"][0]["introducer"] and g["worst"][0]["subtree_fail"] == 2, json.dumps(g["worst"])[:300])
        t = tree_for(True)
        t["elements"].insert(3, {"i": 3, "tag": "p", "parent": 2, "hasBox": False, "text": [], "textStr": []})
        t["elements"][4]["i"] = 4
        t["elements"][4]["parent"] = 2
        res = gc.compare_case(d, t, props, tol, [])
        check("structure: extra element reported and aligned", not res["structure"]["ok"] and res["structure"]["matched"] == 4
              and res["structure"]["first_mismatch"]["index"] == 3, json.dumps(res["structure"])[:300])

        # ---------------------------------------------------------------- inline boxes (INL-01b, ABI 0.49)
        class _Stub:
            n, tags, parents, ends = 3, ["html", "body", "span"], [-1, 0, 1], [3, 3, 3]
            cls = ["", "", ""]
            geo = [{"box": [0.0, 0.0, 200.0, 20.0], "text": []}, {"box": [0.0, 0.0, 200.0, 20.0], "text": []},
                   {"box": [18.0, 0.0, 56.5, 20.0], "text": [[28.0, 0.0, 36.5, 20.0]]}]

        def stub_els(shift, box=True):
            span = {"i": 2, "tag": "span", "parent": 1, "hasBox": False, "inlineUnion": [28 + shift, 0, 36.5, 20], "text": [], "textStr": []}
            if box:
                span["inlineBox"] = [18 + shift, 0, 56.5, 20]
            return [{"i": 0, "tag": "html", "parent": -1, "hasBox": False, "text": [], "textStr": []},
                    {"i": 1, "tag": "body", "parent": 0, "hasBox": True, "border": [0, 0, 200, 20], "transforms": [], "text": [], "textStr": []},
                    span]
        pairs3 = [(0, 0), (1, 1), (2, 2)]
        g_ok = gc.geometry(_Stub, stub_els(0), pairs3, {}, 5, lambda r: [], True)
        g_bad = gc.geometry(_Stub, stub_els(5), pairs3, {}, 5, lambda r: [], True)
        check("compare: the engine's own inline box is compared as published (inline-box), a 5 px shift fails",
              g_ok["abs_pct"] == 100.0 and g_ok["via_inline_box"] == 1 and g_ok["via_inline_union"] == 0 and g_bad["abs_pct"] < 100.0,
              json.dumps([g_ok["abs_pct"], g_bad["abs_pct"]]))
        g_none = gc.geometry(_Stub, stub_els(0, box=False), pairs3, {}, 5, lambda r: [], True)
        g_old = gc.geometry(_Stub, stub_els(0, box=False), pairs3, {}, 5, lambda r: [], False)
        check("compare: an element without a published fragment is presence:missing when the tool has the capability, the text union is only the fallback of an older tool",
              g_none["presence_missing"] == 1 and g_none["via_inline_union"] == 0 and g_old["via_inline_union"] == 1 and g_old["presence_missing"] == 0,
              json.dumps([g_none["presence_missing"], g_old["via_inline_union"]]))

        # ---------------------------------------------------------------- normalisers
        check("norm: colour/shadow/matrix parsing",
              gn.parse_color("rgba(1, 2, 3, 0.5)") == (1.0, 2.0, 3.0, 0.5)
              and gn.parse_shadows("rgba(0, 0, 0, 0.1) 0px 1px 3px 0px, rgb(1, 2, 3) 0px 0px 0px 2px inset")[1][5] is True
              and gn.parse_matrix("matrix(1, 0, 0, 1, 5, 6)") == (1.0, 0.0, 0.0, 1.0, 5.0, 6.0))
        m = gn.mat_mul((1, 0, 0, 1, 10, 0), (2, 0, 0, 2, 0, 0))
        check("classifier: vertical-align tag only for table parts and top/bottom",
              gc.valign_unsupported("table-cell", "middle") and gc.valign_unsupported("table-row", "top")
              and gc.valign_unsupported("inline", "top") and gc.valign_unsupported("inline-block", "bottom")
              and not gc.valign_unsupported("block", "middle") and not gc.valign_unsupported("inline", "middle")
              and not gc.valign_unsupported("inline", "super") and not gc.valign_unsupported("table-cell", "baseline")
              and not gc.valign_unsupported("inline", None))
        check("norm: matrix composition (apply right first)", gn.apply_pt(m, 1, 1) == (12.0, 2.0))
        check("norm: flow-start/flex-start and replaced overflow:clip",
              gn.chrome_keyword("align-items", "flow-start", "div") == "flex-start" and gn.chrome_keyword("overflow-x", "clip", "img") == "hidden")

        # ---------------------------------------------------------------- pixels
        if gp.available():
            import numpy as np
            a = np.full((100, 100, 3), 255, dtype="uint8")
            b = a.copy()
            r0 = gp.compare_arrays(a, b)
            check("pixels: identical -> 100 % close, ssim 1", r0["close_pct"] == 100.0 and r0["ssim"] == 1.0 and r0["mae"] == 0.0)
            b[:, 94:] = 0
            r1 = gp.compare_arrays(a, b)
            mask = gp.build_mask(a.shape, [(94, 0, 6, 100)])
            r2 = gp.compare_arrays(a, b, mask)
            check("pixels: 6 % differing, masked strip excluded", abs(r1["close_pct"] - 94.0) < 0.01 and r2["close_pct"] == 100.0 and r2["masked_px"] == 600)
            check("pixels: size mismatch is reported", gp.compare_arrays(a, a[:50])["status"] == "size-mismatch")
            check("pixels: worst tile found", gp.compare_arrays(a, np.where(np.indices(a.shape)[1] > 70, 0, a).astype("uint8"))["worst_tile"]["x"] == 64)
        else:
            print("SKIP  pixels (numpy/Pillow not importable)")

        # ---------------------------------------------------------------- reports and baseline
        case = {"key": "main/pg/en-100x100", "set": "main", "page": "pg", "lang": "en", "width": 100, "height": 100, "status": "ok", "seconds": 0.1,
                "chrome_n": 4, "aether_n": 4, **gc.compare_case(d, tree_for(True), props, tol, [{"name": "z-index", "initial": "auto"}]),
                "pixels": [{"shot": "top", "status": "ok", "close_pct": 99.0, "mae": 0.001, "ssim": 0.99, "worst_tile": {"x": 0, "y": 0, "mae": 0}}]}
        meta = {"dll": {"path": "x", "abi": "0", "sha256": "0" * 64, "mtime": "-"}, "golden": str(ref_root), "html": str(site), "notes": [], "seconds": 0, "props": ["a"]}
        grep.write_reports(tmp / "o", [case, {"key": "main/zz/en-100x100", "set": "main", "page": "zz", "lang": "en", "width": 100, "status": "missing-html"}], meta, 5)
        md = (tmp / "o" / "summary.md").read_text()
        check("report: summary.md sections", all(s in md for s in ("## Per case", "## Per page", "Failing properties", "Introducers", "Pixel similarity", "missing-html")))
        bl = tmp / "base.json"
        grep.baseline_check(bl, [case], True, False)
        worse = json.loads(json.dumps(case))
        worse["geometry"]["abs_pct"] = 50.0
        check("baseline: regression detected / clean run passes",
              grep.baseline_check(bl, [worse], False, True) == 1 and grep.baseline_check(bl, [case], False, True) == 0)

        # ---------------------------------------------------------------- optional end to end render of the synthetic snapshot
        if getattr(args, "with_render", False):
            rc = _render_test(args, tmp)
            check("render: capture tool --dump-tree on the synthetic page", rc)
    print(f"\n{'FAILED: ' + ', '.join(_failures) if _failures else 'all golden self-tests passed'}")
    return 1 if _failures else 0


def _render_test(args, tmp: Path) -> bool:
    import os
    import run_golden as rg
    from vis_env import REPO
    html = tmp / "synthetic.html"
    html.write_text('<!doctype html><html><head><meta charset="utf-8"><style>html,body{margin:0;background:#fff;color:#000;font-family:Arial}'
                    '#a{position:absolute;left:20px;top:10px;width:60px;height:30px;background:#f00;border:2px solid #00f;padding:3px;margin:0}'
                    '#n{display:none}</style></head><body><div id="a"><span>hi</span></div><div id="n"></div><script>1</script></body></html>')
    ns = type("A", (), {"native_dll": getattr(args, "native_dll", None), "out": str(tmp / "out")})()
    env = rg.prepare(ns)
    data = rg.aether_dump_tree(env["exe"], html, 100, 100, tmp / "s.png", tmp / "s.json", env["work"], "selftest")
    els = {e["tag"] + e.get("id", ""): e for e in data["tree"]["elements"]}
    a = els.get("div" + "a")
    n = els.get("div" + "n")
    tags = [e["tag"] for e in data["tree"]["elements"]]
    ok = (tags == ["html", "body", "div", "span", "div"] and a and a["hasBox"] and a["border"] == [20, 10, 70, 40]
          and abs((a["content"][2]) - 60) < 0.01 and abs(a["padding"][0] - 22) < 0.01 and not (n and n["hasBox"]) and (tmp / "s.png").is_file())
    if not ok:
        print("   tags", tags, "a", a and {k: a[k] for k in ("border", "padding", "content")})
    return bool(ok)
