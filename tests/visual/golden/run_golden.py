"""GOLDEN-01: Aether vs the Chrome reference set (dumps + screenshots) for real pages.

    python -I tests/visual/golden/run_golden.py [--set main|setup|all] [--page a,b] [--lang en,es,de] [--width 320,375,768,1280,1920]
          [--quick] [--no-pixels] [--out DIR] [--top 25] [--jobs 4] [--props FILE] [--baseline FILE [--fail-on-regression] [--update-baseline]]
          [--self-test [--with-render]]

Environment: AETHER_GOLDEN_DIR (reference set), AETHER_GOLDEN_HTML (static html snapshots), AETHER_NATIVE_DLL (or --native-dll).
Never writes into the reference or the snapshot directories. Not part of ctest. Exit codes as run_visual.py:
0 ok, 1 regression against --baseline, 2 setup error, 3 render did not settle, 77 prerequisite missing.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))  # vis_env

import golden_compare as gc  # noqa: E402
import golden_html as gh  # noqa: E402
import golden_pixels as gp  # noqa: E402
import golden_ref as gr  # noqa: E402
import golden_report as grep  # noqa: E402
import vis_env  # noqa: E402
from vis_env import REPO, SetupError, Skip  # noqa: E402

DEFAULT_WIDTHS = [320, 375, 768, 1280, 1920]
DEFAULT_LANGS = ["en", "es", "de"]
QUICK_WIDTHS = [375, 1280]
SCROLLBAR = 6


def default_out() -> Path:
    env = os.environ.get("AETHER_GOLDEN_OUT")
    if env:
        return Path(env)
    sibling = REPO.parent / "work" / "GOLDEN-01"
    return sibling / "out" if sibling.is_dir() else REPO / "artifacts" / "golden"


def main_steps(doc: dict, names: list[str]) -> list[tuple[str, float]]:
    """Scroll positions of the `mainK` shots from the Chrome doc metrics: ch, 2ch, ... maxTop."""
    ch, sh = doc.get("mainCH", -1), doc.get("mainSH", -1)
    if ch is None or ch <= 0 or sh <= ch:
        return []
    max_top = sh - ch
    pos, k = [], 1
    while ch * k < max_top and len(pos) < 11:
        pos.append(ch * k)
        k += 1
    pos.append(max_top)
    return [(f"main{i + 1}", float(p)) for i, p in enumerate(pos) if f"main{i + 1}" in names]


def plan_cases(ref: gr.Reference, args) -> tuple[list[gr.Case], list[str]]:
    sets = ref.sets() if args.set == "all" else [args.set]
    widths = [int(x) for x in args.width.split(",")] if args.width else (QUICK_WIDTHS if args.quick else DEFAULT_WIDTHS)
    langs = args.lang.split(",") if args.lang else (["en"] if args.quick else DEFAULT_LANGS)
    pages_f = set(args.page.split(",")) if args.page else None
    cases, notes = [], []
    for s in sets:
        for page in ref.pages(s):
            if pages_f and page not in pages_f:
                continue
            have = ref.langs_widths(s, page)
            for lang in langs:
                for w in widths:
                    h = int(args.height)
                    c = gr.Case(s, page, lang, w, h)
                    if ref.has_dump(c) or ref.shot_path(c, "top").is_file():
                        cases.append(c)
                    elif not any(l == lang and ww == w for l, ww, _ in have):
                        notes.append(f"no reference for {c.key}")
    return cases, notes


def run_case(c: gr.Case, ctx: dict) -> dict:
    ref, exe, work, out = ctx["ref"], ctx["exe"], ctx["work"], ctx["out"]
    res = {"set": c.set, "page": c.page, "lang": c.lang, "width": c.width, "height": c.height, "key": c.key}
    html_root = ctx["html_root"]
    src = html_root / c.set / c.page / f"{c.lang}.html" if html_root else None
    if src is None or not src.is_file():
        res.update(status="missing-html", detail=str(src))
        return res
    tag = f"{c.set}_{c.page}_{c.lang}_{c.width}"
    render = work / "render" / c.set / c.page / f"{c.lang}.html"
    with ctx["lock_html"]:
        if not render.is_file() or render.stat().st_mtime < src.stat().st_mtime:
            res["html"] = gh.build_render_copy(src, render)
    t0 = time.time()
    case_dir = out / "cases" / c.set / c.page
    case_dir.mkdir(parents=True, exist_ok=True)
    png = case_dir / f"{c.lang}-{c.width}x{c.height}.aether.png"
    tree_json = work / "trees" / c.set / c.page / f"{c.lang}-{c.width}x{c.height}.tree.json"
    tree_json.parent.mkdir(parents=True, exist_ok=True)
    dump = ref.load_dump(c)
    steps: list[tuple[str, float]] = []
    if ctx["pixels"] and dump is not None:
        steps = main_steps(dump.get("doc", {}), ref.shot_names(c))
    try:
        data = aether_dump_tree(exe, render, c.width, c.height, png, tree_json, work, tag,
                                        scroll_steps=("tag:main", [p for _, p in steps]) if steps else None,
                                        classic=ctx.get("scrollbars", "classic") == "classic")
    except SetupError as e:
        res.update(status="render-failed", detail=str(e))
        if e.code == 3:
            res["status"] = "no-settle"
        return res
    tree = data["tree"]
    res["seconds"] = round(time.time() - t0, 1)
    res["aether_n"] = tree["n"]
    if dump is not None:
        d = gr.Dump(ref, c.set, dump)
        cmp_ = gc.compare_case(d, tree, ctx["props"], ctx["tol"], ctx["not_comp"], ctx["top"])
        res.update(cmp_)
        res["chrome_n"] = d.n
        res["doc"] = {k: dump["doc"].get(k) for k in ("mainBar", "mainSH", "mainCH", "sw", "sh")}
        res["status"] = "ok"
    else:
        res["status"] = "no-dump"
        d = None
    if ctx["pixels"]:
        res["pixels"] = pixel_shots(ref, c, d, dump, tree, png, steps, out)
    # compact the case file; the tree stays in work/ for debugging
    (case_dir / f"{c.lang}-{c.width}x{c.height}.json").write_text(json.dumps(res, indent=1), "utf-8")
    return res


def pixel_shots(ref, c, d, dump, tree, png, steps, out) -> list[dict]:
    if not gp.available():
        return [{"shot": "top", "status": "skipped: numpy/Pillow not importable"}]
    shots = []
    names = ref.shot_names(c) or ["top"]
    todo = [("top", png)] + [(n, png.with_name(png.stem + f".step{i + 1}.png")) for i, (n, _) in enumerate(steps)]
    for name, apng in todo:
        cpng = ref.shot_path(c, name)
        if not cpng.is_file():
            shots.append({"shot": name, "status": "no-reference-shot"})
            continue
        if not apng.is_file():
            shots.append({"shot": name, "status": "no-aether-shot"})
            continue
        mask, trects = [], []
        if d is not None:
            main = next((i for i, t in enumerate(d.tags) if t == "main"), -1)
            if main >= 0 and d.doc.get("mainBar") == SCROLLBAR:
                x, y, w, h = d.geo[main]["box"]
                mask.append((x + w - SCROLLBAR, y, SCROLLBAR, h))
            if name == "top":
                for g in d.geo:
                    trects.extend(g["text"])
        mask += [(b["x"], b["y"], b["w"], b["h"]) for b in tree.get("scrollbars", [])]
        m = gp.compare_files(cpng, apng, mask, trects if name == "top" else None)
        m.update(shot=name, aether=str(apng), chrome=str(cpng), mask=mask)
        shots.append(m)
    skipped = [n for n in names if n not in {s["shot"] for s in shots}]
    if skipped:
        shots.append({"shot": ",".join(skipped), "status": "not-compared (nested scroll containers / beyond main scroll steps)"})
    return shots


def aether_dump_tree(exe: Path, html: Path, w: int, h: int, out_png: Path, out_json: Path, work: Path, tag: str,
                     scroll_steps=None, classic: bool = True) -> dict:
    """One VisCapture --dump-tree run (screenshot + element tree in Chrome order). Raises SetupError (code 3 = did not settle)."""
    for p in [out_png, out_json] + list(out_png.parent.glob(out_png.stem + ".step*.png")):
        p.unlink(missing_ok=True)
    cmd = [str(exe), "--html", str(html), "--width", str(w), "--height", str(h), "--out-png", str(out_png), "--dump-tree", str(out_json)]
    if classic:  # SCROLL-GUTTER: the golden Chrome ran WITHOUT --hide-scrollbars, so the engine opts into classic scrollbars
        cmd += ["--scrollbars", "classic"]
    if scroll_steps:
        cmd += ["--scroll-steps", f"{scroll_steps[0]}=" + ",".join(f"{y:g}" for y in scroll_steps[1])]
    rc, data = vis_env.run_tool_json(cmd, work, tag, timeout=240)
    if rc == 5:
        raise SetupError(f"capture tool: ABI mismatch or native load failure: {data.get('error')}")
    if rc == 3:
        raise SetupError(f"render did not settle for {tag}: {data.get('error')}", 3)
    if rc != 0 or not out_json.is_file():
        raise SetupError(f"capture tool failed for {tag} (exit {rc}): {data.get('error')}")
    return json.loads(out_json.read_text("utf-8"))


def prepare(args):
    vis_env.import_imaging()  # numpy/Pillow (skip policy of the harness)
    if sys.platform != "win32":
        vis_env.skip_or_fail("not Windows")
    dotnet, dotnet_version = vis_env.find_dotnet()
    dll = Path(args.native_dll or os.environ.get("AETHER_NATIVE_DLL") or vis_env.INSTALLED_DLL).resolve()
    info = vis_env.abi_preflight(dll)
    work = Path(args.out).resolve() / "work"
    work.mkdir(parents=True, exist_ok=True)
    exe = vis_env.build_tool(dotnet, dll, work, info)
    tool = vis_env.tool_abi_check(exe, work, info)
    return {"dll": info, "work": work, "exe": exe, "tool_abi": tool.get("abi"), "dotnet": dotnet_version}


def run(args) -> int:
    t_start = time.time()
    args.out = str(Path(args.out or default_out()))
    try:
        root = gr.golden_root(args.golden)
    except gr.RefError as e:
        print(f"SKIP: {e}")
        return 77
    html_root = gr.html_root(args.html)
    if html_root is None or not html_root.is_dir():
        print(f"SKIP: html snapshots not configured: set {gr.ENV_HTML} or --html")
        return 77
    ref = gr.Reference(root)
    env = prepare(args)
    props_file = Path(args.props) if args.props else HERE / "golden_props.json"
    spec = json.loads(props_file.read_text("utf-8"))
    props = [p for p in spec["props"] if p.get("enabled", True)]
    cases, notes = plan_cases(ref, args)
    if not cases:
        print("no cases selected (check --set/--page/--lang/--width and the reference set)")
        return 2
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    import threading
    ctx = {"ref": ref, "exe": env["exe"], "work": env["work"], "out": out, "html_root": html_root, "props": props, "tol": spec["tolerances"],
           "not_comp": spec["not_comparable"], "top": args.top, "pixels": not args.no_pixels, "lock_html": threading.Lock(),
           "scrollbars": args.scrollbars}
    # warm the blob table once on the main thread (shared, read-only afterwards)
    for s in {c.set for c in cases}:
        ref.blobs(s)
    results: list[dict] = []

    def one(c):
        try:
            return run_case(c, ctx)
        except SetupError as e:
            return {"key": c.key, "set": c.set, "page": c.page, "lang": c.lang, "width": c.width, "status": "error", "detail": str(e)}
        except Exception as e:  # keep the run going; the case is reported
            import traceback
            return {"key": c.key, "set": c.set, "page": c.page, "lang": c.lang, "width": c.width, "status": "error",
                    "detail": f"{type(e).__name__}: {e}", "trace": traceback.format_exc()[-1500:]}
    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as ex:
        for r in ex.map(one, cases):
            results.append(r)
            print(grep.case_line(r), flush=True)
    meta = {"dll": env["dll"], "tool_abi": env["tool_abi"], "dotnet": env["dotnet"], "golden": str(root), "html": str(html_root),
            "notes": notes, "scrollbars": args.scrollbars, "seconds": round(time.time() - t_start, 1), "argv": sys.argv[1:], "props": [p["name"] for p in props]}
    grep.write_reports(out, results, meta, args.top)
    print(f"report: {out / 'summary.md'}")
    rc = 0
    if args.baseline:
        rc = grep.baseline_check(Path(args.baseline), results, args.update_baseline, args.fail_on_regression)
    return rc


def main(argv=None) -> int:
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--set", default="all", choices=["main", "setup", "all"])
    ap.add_argument("--page", help="comma separated page / wizard step names")
    ap.add_argument("--lang", help="comma separated (default en,es,de; --quick: en)")
    ap.add_argument("--width", help="comma separated (default 320,375,768,1280,1920; --quick: 375,1280)")
    ap.add_argument("--height", default="900")
    ap.add_argument("--quick", action="store_true", help="subset: lang en, widths 375 and 1280")
    ap.add_argument("--no-pixels", action="store_true")
    ap.add_argument("--golden", help=f"reference set (default ${gr.ENV_GOLDEN})")
    ap.add_argument("--html", help=f"html snapshots (default ${gr.ENV_HTML})")
    ap.add_argument("--out", help="output directory (default: <repo>/../work/GOLDEN-01/out if present, else <repo>/artifacts/golden; AETHER_GOLDEN_OUT)")
    ap.add_argument("--native-dll")
    ap.add_argument("--props", help="property list (default golden_props.json)")
    ap.add_argument("--top", type=int, default=25)
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--scrollbars", choices=["classic", "overlay"], default="classic",
                    help="engine scrollbar model (default classic: the golden Chrome ran without --hide-scrollbars, bars take layout space)")
    ap.add_argument("--baseline", help="baseline json with per-case rates")
    ap.add_argument("--update-baseline", action="store_true")
    ap.add_argument("--fail-on-regression", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--with-render", action="store_true", help="--self-test: also render the synthetic fixture through the capture tool")
    args = ap.parse_args(argv)
    try:
        if args.self_test:
            import golden_selftest
            return golden_selftest.run(args)
        return run(args)
    except Skip as s:
        print(f"SKIP: {s}")
        return 77
    except SetupError as e:
        print(f"ERROR: {e}", file=sys.stderr)
        return e.code
    except gr.RefError as e:
        print(f"ERROR: {e}", file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
