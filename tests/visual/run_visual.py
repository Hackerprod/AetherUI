"""VIS-01: Aether (.NET binding, Direct2D/WARP) vs headless Chrome, geometry and pixels.

    python -I tests/visual/run_visual.py [--item P0-01] [--fixture name] [--native-dll PATH] [--update-expected] [--use-expected] [--self-test]

Exit codes: 0 pass, 1 comparison failure, 2 setup/ABI/harness error, 3 render did not settle, 77 skipped (missing prerequisite;
AETHER_VISUAL_REQUIRE=1 turns every skip into exit 2). See tests/visual/README.md.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))  # python -I does not put the script directory on sys.path

import vis_env  # noqa: E402
from vis_env import REPO, SetupError, Skip  # noqa: E402

FIXTURES = HERE / "fixtures"
EXPECTED = HERE / "expected"
DEFAULT_TOL = HERE / "tolerances.default.json"


class Context:
    def __init__(self, work: Path, exe: Path | None, chrome, use_expected: bool, update: bool, tol_default: Path = DEFAULT_TOL):
        self.work, self.exe, self.chrome = work, exe, chrome
        self.use_expected, self.update = use_expected, update
        self.warnings: list[str] = []
        self.tol_default = tol_default


def discover(item: str | None, fixture: str | None) -> list[tuple[str, str, Path, dict]]:
    found = []
    for html in sorted(FIXTURES.glob("*/*.html")):
        it, name = html.parent.name, html.stem
        if item and it != item:
            continue
        if fixture and name != fixture:
            continue
        spec = html.with_suffix(".json")
        if not spec.is_file():
            raise SetupError(f"fixture {html} has no {spec.name} (viewports/fonts/tolerance/xfail)")
        found.append((it, name, html, json.loads(spec.read_text("utf-8"))))
    return found


def vp_tag(w: int, h: int) -> str:
    return f"{w}x{h}"


def write_json(path: Path, data) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=1, sort_keys=True) + "\n", encoding="utf-8", newline="\n")


def run_case(ctx: Context, item: str, name: str, html: Path, spec: dict, w: int, h: int, chrome_html: Path | None = None,
             xfail_override: list | None = None) -> dict:
    """One fixture at one viewport. chrome_html lets the self-tests feed a mutated page to Chrome only."""
    import numpy as np
    from PIL import Image
    import vis_compare as vc

    vp = vp_tag(w, h)
    tag = f"{item}__{name}@{vp}"
    out = ctx.work / "out" / item
    out.mkdir(parents=True, exist_ok=True)
    exp_png = EXPECTED / item / f"{name}@{vp}.chrome.png"
    exp_geo = EXPECTED / item / f"{name}@{vp}.chrome.geo.json"
    chrome_png = out / f"{name}@{vp}.chrome.png"

    # P0-11 fixture keys (all optional): "scroll" {id: [x, y]} offsets applied on both sides, "scroll_metrics" (default: true when "scroll"
    # is declared) adds the scroll metric gates, "hit_points" extra hit-test points, "hit": "native" gates the host's native hit test.
    scroll = spec.get("scroll") or {}
    # DPI-01: optional "dpr" (default 1, unchanged behaviour). Viewports stay logical (CSS px); the images are physical round(w*dpr) x round(h*dpr);
    # geometry (both sides) is compared in logical px, pixels in device px.
    dpr = float(spec.get("dpr", 1))
    pw, ph = (w, h) if dpr == 1 else (round(w * dpr), round(h * dpr))
    metrics = bool(spec.get("scroll_metrics", bool(scroll)))
    # SCROLL-GUTTER: "scrollbars": "classic" drops --hide-scrollbars for Chrome and enables the classic scrollbar model in the engine.
    classic = spec.get("scrollbars") == "classic"
    points = spec.get("hit_points") or []
    # TEXT-EDIT P1: optional "edit" {id, selection:[a,b], caret_min_run, caret, ...}: focus + selection on both sides, the caret / scroll gate below.
    edit = spec.get("edit") or None
    t0 = time.time()
    if ctx.use_expected:
        if not (exp_png.is_file() and exp_geo.is_file()):
            raise SetupError(f"--use-expected but {exp_png.name}/{exp_geo.name} are not checked in for {tag}")
        shutil.copyfile(exp_png, chrome_png)
        chrome_geo = json.loads(exp_geo.read_text("utf-8"))
    else:
        chrome_geo = ctx.chrome.capture(chrome_html or html, w, h, tag.replace("@", "_"), chrome_png,
                                        scroll=scroll, metrics=metrics, points=points, dpr=dpr, classic=classic,
                                        viewport_bar=bool(spec.get("viewport_scrollbar")),
                                        extra_style=spec.get("style_extra") or [], edit=edit)
        if ctx.update:
            exp_png.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(chrome_png, exp_png)
            write_json(exp_geo, chrome_geo)
        elif chrome_html is None and exp_png.is_file() and exp_geo.is_file():
            ctx.warnings.extend(drift(tag, chrome_png, chrome_geo, exp_png, exp_geo))
        elif chrome_html is None:
            ctx.warnings.append(f"{tag}: no checked-in expected files (run with --update-expected)")
    t1 = time.time()

    aether_png, aether_json = out / f"{name}@{vp}.aether.png", out / f"{name}@{vp}.aether.json"
    aether = vis_env.aether_capture(ctx.exe, html, pw, ph, aether_png, aether_json, ctx.work, tag.replace("@", "_"),
                                    scroll=scroll, points=points, dpr=dpr, classic=classic, edit=edit)
    t2 = time.time()

    tol = vc.load_tolerances(ctx.tol_default, spec)
    findings = []
    geo = vc.compare_geometry(chrome_geo, aether, tol, "hitsNative" if spec.get("hit") == "native" else "hits",
                             spec.get("style_extra") or [])
    txt = vc.compare_text(chrome_geo, aether, tol)
    c_rgb = np.asarray(Image.open(chrome_png).convert("RGB"))
    a_rgba = np.asarray(Image.open(aether_png).convert("RGBA"))
    c_pix, a_pix = c_rgb, a_rgba
    if edit:
        # VIS-03: the value text, the caret and the UA focus ring of a form control are not comparable pixel by pixel (DirectWrite vs Skia glyphs, different
        # focus ring painter); the control's border box (+4 css px for the ring) is blanked on both sides for the pixel gates and checked by the edit gates.
        c_pix, a_pix = vc.mask_control(c_rgb, a_rgba, chrome_geo, "#" + edit["id"], dpr)
    if dpr == 1:
        pix, diff = vc.compare_pixels(c_pix, a_pix, chrome_geo, tol, aether.get("scrollbars"))
    else:
        pix, diff = vc.compare_pixels(c_pix, a_pix, vc.scale_geometry(chrome_geo, dpr), tol,
                                      vc.scale_rects(aether.get("scrollbars"), dpr))
    findings = geo.findings + txt.findings + pix.findings
    caret_stats = {}
    if edit:
        caret = vc.compare_edit(c_rgb, a_rgba, chrome_geo, aether, spec, dpr, tol)
        findings += caret.findings
        caret_stats = caret.stats
    Image.fromarray(diff).save(out / f"{name}@{vp}.diff.png")
    montage = Image.new("RGB", (pw * 3 + 8, ph), (40, 40, 40))
    montage.paste(Image.fromarray(c_rgb), (0, 0))
    montage.paste(Image.fromarray(a_rgba[:, :, :3]), (pw + 4, 0))
    montage.paste(Image.fromarray(diff), (2 * pw + 8, 0))
    montage.save(out / f"{name}@{vp}.cmp.png")

    xf = spec.get("xfail", []) if xfail_override is None else xfail_override
    unexpected, expected, xpass = vc.apply_xfail(findings, xf, vp)
    status = "PASS" if not unexpected and not xpass else "FAIL"
    return {
        "item": item, "fixture": name, "viewport": vp, "status": status,
        "unexpected": [{"id": f.id, "detail": f.detail} for f in unexpected],
        "xfail": [{"id": f.id, "detail": f.detail, "reason": r} for f, r in expected],
        "xpass": [{"id": e["id"], "reason": e["reason"]} for e in xpass],
        "stats": {**geo.stats, **txt.stats, **pix.stats, **caret_stats},
        "files": {"chrome": str(chrome_png), "aether": str(aether_png), "diff": str(out / f"{name}@{vp}.diff.png"),
                  "montage": str(out / f"{name}@{vp}.cmp.png"), "aether_geometry": str(aether_json)},
        "seconds": {"chrome": round(t1 - t0, 1), "aether": round(t2 - t1, 1)},
    }


def drift(tag: str, png: Path, geo: dict, exp_png: Path, exp_geo: Path) -> list[str]:
    """Fresh Chrome vs checked-in expected: a warning only (Chrome version drift), never a failure."""
    import numpy as np
    from PIL import Image
    warns = []
    old = json.loads(exp_geo.read_text("utf-8"))
    a = {e["key"]: e for e in old["elements"]}
    b = {e["key"]: e for e in geo["elements"]}
    worst = max([abs(a[k][f] - b[k][f]) for k in a.keys() & b.keys() for f in "xywh"] or [0])
    if a.keys() != b.keys() or worst > 0.02:
        warns.append(f"{tag}: Chrome geometry drifted from the checked-in expected (element set equal={a.keys() == b.keys()}, max delta {worst:.3f})")
    pa, pb = np.asarray(Image.open(png).convert("RGB")).astype(int), np.asarray(Image.open(exp_png).convert("RGB")).astype(int)
    if pa.shape != pb.shape or (np.abs(pa - pb).max(axis=2) > 1).any():
        warns.append(f"{tag}: Chrome pixels differ from the checked-in expected PNG (Chrome version/machine drift?)")
    return warns


def font_preflight(ctx: Context, families: set[str]) -> None:
    if not families or ctx.use_expected:
        return
    import vis_compare as vc
    probes = json.loads(ctx.tol_default.read_text("utf-8")).get("font_probes", {})
    result = ctx.chrome.probe_fonts(sorted(families))
    for fam in sorted(families):
        r = result.get(fam)
        if not r or not r["installed"]:
            raise SetupError(f"font family '{fam}' is not installed (or Chrome substitutes it): fixtures must use installed families (Arial, Segoe UI)")
        pin = probes.get(fam)
        if pin and pin.get("width") and abs(r["width"] - pin["width"]) > pin.get("tol", 0.5):
            raise SetupError(f"font '{fam}' probe width {r['width']:.2f} differs from the pinned {pin['width']} (font replaced or different version?)")


def prepare(args, need_cases: bool = True) -> dict:
    """Prerequisites (skip policy), native DLL preflight, tool build, Chrome. Raises Skip (77) or SetupError (2)."""
    vis_env.import_imaging()
    if sys.platform != "win32":
        vis_env.skip_or_fail("not Windows (the capture tool targets net10.0-windows / Direct2D)")
    chrome_exe = vis_env.find_chrome(args.chrome)
    if chrome_exe is None and not args.use_expected:
        vis_env.skip_or_fail("Chrome not found (set CHROME_PATH or pass --chrome; or use --use-expected for the checked-in Chrome side)")
    prebuilt = getattr(args, "prebuilt", False)
    if prebuilt:  # shards: no dotnet probing or building, nothing shared is written
        dotnet = None
        vf = Path(args.work_dir).resolve() / "dotnet-version.txt" if args.work_dir else None
        dotnet_version = vf.read_text().strip() if vf and vf.is_file() else "prebuilt"
    else:
        dotnet, dotnet_version = vis_env.find_dotnet()

    cases = discover(args.item, args.fixture) if need_cases else []
    if need_cases and not cases:
        raise SetupError(f"no fixtures match item={args.item} fixture={args.fixture} under {FIXTURES}")

    if args.ci and not args.native_dll:
        raise SetupError("--ci requires --native-dll (the DLL under test must be chosen explicitly, never by search path)")
    dll = Path(args.native_dll or os.environ.get("AETHER_NATIVE_DLL") or vis_env.INSTALLED_DLL).resolve()
    dll_info = vis_env.abi_preflight(dll)
    warnings: list[str] = []
    installed = vis_env.INSTALLED_DLL
    if installed.is_file() and installed.resolve() != dll and vis_env.sha256(installed) != dll_info["sha256"]:
        warnings.append(f"installed DLL {installed} differs from the DLL under test {dll}")

    work = Path(args.work_dir).resolve() if args.work_dir else REPO / "artifacts" / "visual"
    work.mkdir(parents=True, exist_ok=True)
    if prebuilt:
        exe = vis_env.use_prebuilt_tool(dll, work, dll_info)
        tool_info = vis_env.tool_abi_check(exe, work / "runs", dll_info, f"print-abi-{os.getpid()}")
    else:
        exe = vis_env.build_tool(dotnet, dll, work, dll_info)
        (work / "dotnet-version.txt").write_text(dotnet_version + "\n")
        tool_info = vis_env.tool_abi_check(exe, work, dll_info)

    chrome = None
    chrome_ver = "n/a (--use-expected)"
    if chrome_exe is not None and not args.use_expected:
        from vis_chrome import Chrome
        chrome = Chrome(chrome_exe, work)
        chrome_ver = vis_env.chrome_version(chrome_exe)
        stamp = HERE / "chrome_version.txt"
        if stamp.is_file() and stamp.read_text().strip() != chrome_ver:
            warnings.append(f"Chrome {chrome_ver} differs from the version the expected files were made with ({stamp.read_text().strip()})")
        if args.update_expected:
            stamp.write_text(chrome_ver + chr(10))
    return {"cases": cases, "dll": dll, "dll_info": dll_info, "work": work, "exe": exe, "tool_info": tool_info, "chrome": chrome,
            "chrome_ver": chrome_ver, "dotnet_version": dotnet_version, "warnings": warnings}


def shard_items() -> list[str]:
    """Fixture item directories (one ctest shard each, aether.visual.<ITEM>)."""
    return sorted({h.parent.name for h in FIXTURES.glob("*/*.html")})


def check_shards(registered: list[str]) -> int:
    """aether.visual-fixtures: the registered shard list must equal the fixture directories (no Chrome, no render)."""
    found = shard_items()
    cases = discover(None, None)
    n = sum(len(spec["viewports"]) for *_, spec in cases)
    per = {i: sum(len(spec["viewports"]) for it, *_, spec in cases if it == i) for i in found}
    print(f"{len(found)} fixture items, {len(cases)} fixtures, {n} cases; shards: " + ", ".join(f"{i}={per[i]}" for i in found))
    missing, stale = sorted(set(found) - set(registered)), sorted(set(registered) - set(found))
    if missing or stale:
        print(f"ERROR: shard list out of date (re-run cmake configure). unregistered items: {missing}; shards without fixtures: {stale}", file=sys.stderr)
        return 1
    return 0


def run(args) -> int:
    t_start = time.time()
    env = prepare(args)
    cases, dll_info, work, exe, chrome = env["cases"], env["dll_info"], env["work"], env["exe"], env["chrome"]
    chrome_ver, dotnet_version, tool_info, warnings = env["chrome_ver"], env["dotnet_version"], env["tool_info"], env["warnings"]
    dll = env["dll"]
    ctx = Context(work, exe, chrome, args.use_expected, args.update_expected)
    results = []
    try:
        font_preflight(ctx, {f for *_, spec in cases for f in spec.get("fonts", [])})
        for item, name, html, spec in cases:
            for w, h in spec["viewports"]:
                r = run_case(ctx, item, name, html, spec, w, h)
                results.append(r)
                print_case(r)
    finally:
        if chrome is not None:
            chrome.sweep()
    warnings += ctx.warnings

    failed = [r for r in results if r["status"] != "PASS"]
    items: dict[str, dict] = {}
    for r in results:
        d = items.setdefault(r["item"], {"cases": 0, "failed": 0, "unexpected": 0, "xfail": 0})
        d["cases"] += 1
        d["failed"] += r["status"] != "PASS"
        d["unexpected"] += len(r["unexpected"]) + len(r["xpass"])
        d["xfail"] += len(r["xfail"])
    report = {"chrome": chrome_ver, "dotnet": dotnet_version, "dll": dll_info, "tool_abi": tool_info.get("abi"), "warnings": warnings,
              "items": items, "results": results, "seconds": round(time.time() - t_start, 1)}
    report_name = "report.json" if not args.item else "report-" + args.item + ("-" + args.fixture if args.fixture else "") + ".json"
    write_json(work / "out" / report_name, report)
    for wmsg in warnings:
        print(f"WARN  {wmsg}")
    print(f"\n{len(results) - len(failed)}/{len(results)} cases pass; per item: " + ", ".join(
        f"{k}: {v['cases'] - v['failed']}/{v['cases']} (xfail entries hit: {v['xfail']})" for k, v in sorted(items.items())))
    print(f"native DLL {dll_info['path']} abi {dll_info['abi']} sha256 {dll_info['sha256'][:16]}; Chrome {chrome_ver}; report {work / 'out' / report_name}")
    return 1 if failed else 0


def print_case(r: dict) -> None:
    s = r["stats"]
    print(f"{r['status']}  {r['item']}/{r['fixture']}@{r['viewport']}  elements={s.get('elements')} box_maxd={s.get('max_box_delta')} "
          f"flat_out={s.get('flat_outliers')} edge>8={s.get('edge_diff_gt8')} maxd_px={s.get('max_delta')} text_ink={s.get('text_ink_ratio')} "
          f"xfail={len(r['xfail'])} unexpected={len(r['unexpected'])} xpass={len(r['xpass'])}  [{r['seconds']['chrome']}s chrome, {r['seconds']['aether']}s aether]")
    for u in r["unexpected"]:
        print(f"      FAIL   {u['id']}: {u['detail']}")
    for x in r["xpass"]:
        print(f"      XPASS  {x['id']} now passes; remove it from the xfail list ({x['reason']})")
    for x in r["xfail"]:
        print(f"      xfail  {x['id']}: {x['detail']}  [{x['reason']}]")
    if r["status"] != "PASS":
        print(f"      diff: {r['files']['montage']}")


def main(argv=None) -> int:
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--item")
    ap.add_argument("--fixture")
    ap.add_argument("--native-dll", help="aether_core.dll under test (ctest passes $<TARGET_FILE:aether_core>)")
    ap.add_argument("--chrome", help="chrome.exe (default: CHROME_PATH, then Program Files)")
    ap.add_argument("--work-dir", help="build/output directory (default <repo>/artifacts/visual)")
    ap.add_argument("--ci", action="store_true", help="strict: --native-dll is mandatory")
    ap.add_argument("--update-expected", action="store_true", help="rewrite expected/ from the fresh Chrome capture (explicit only)")
    ap.add_argument("--use-expected", action="store_true", help="use the checked-in Chrome PNG/geometry instead of launching Chrome")
    ap.add_argument("--build-tool-only", action="store_true", help="build the capture tool into <work-dir>/bin and exit (ctest setup fixture aether.visual-build)")
    ap.add_argument("--prebuilt", action="store_true", help="use the tool built by --build-tool-only, write nothing shared (parallel shards)")
    ap.add_argument("--check-shards", metavar="ITEMS", help="comma separated shard list registered in ctest; fails if it differs from tests/visual/fixtures/*")
    ap.add_argument("--self-test", action="store_true", help="run the harness self-tests (shift, colour, ABI, skip policy)")
    args = ap.parse_args(argv)
    try:
        if args.check_shards is not None:
            return check_shards([x for x in args.check_shards.split(",") if x])
        if args.build_tool_only:
            prepare(args, need_cases=False)
            print("capture tool built")
            return 0
        if args.self_test:
            import selftest
            return selftest.run(args)
        return run(args)
    except Skip as s:
        print(f"SKIP: {s}")
        return 77
    except SetupError as e:
        print(f"ERROR: {e}", file=sys.stderr)
        return e.code
    except KeyboardInterrupt:
        return 130


if __name__ == "__main__":
    sys.exit(main())
