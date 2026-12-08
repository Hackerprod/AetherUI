"""VIS-01 harness self-tests: python -I tests/visual/run_visual.py --self-test --native-dll <dll>

Proves the gates bite (a 3 px shift and a 2/255 colour error fail on the right element, 1/255 passes), the strict xfail,
the ABI preflight (a DLL of another version exits 2, never 77) and the skip policy (77 without AETHER_VISUAL_REQUIRE, 2 with it).
"""
from __future__ import annotations

import json
import os
import re
import subprocess
import sys
from pathlib import Path

import vis_env
from vis_env import REPO, SetupError

HERE = Path(__file__).resolve().parent
SELF = HERE / "selftest"
RUNNER = HERE / "run_visual.py"

results: list[tuple[str, bool, str]] = []


def check(name: str, ok: bool, detail: str = "") -> None:
    results.append((name, bool(ok), detail))
    print(f"{'ok  ' if ok else 'FAIL'}  {name}" + (f"  ({detail})" if detail and not ok else ""))


def unit_tests() -> None:
    import numpy as np
    import vis_compare as vc
    tol = vc.load_tolerances(HERE / "tolerances.default.json", {})

    def geo(x, color=(255, 0, 0, 1)):
        el = {"key": "#a", "tag": "div", "x": x, "y": 20, "w": 100, "h": 60, "px": x, "py": 20, "pw": 100, "ph": 60, "hasText": False,
              "style": {"display": "block", "position": "absolute", "overflowX": "visible", "overflowY": "visible", "opacity": 1,
                        "color": [0, 0, 0, 1], "backgroundColor": list(color)}}
        return {"elements": [el], "text": [], "hits": []}

    check("unit: identical geometry has no findings", not vc.compare_geometry(geo(20), geo(20), tol).findings)
    ids = [f.id for f in vc.compare_geometry(geo(20), geo(23), tol).findings]
    check("unit: 3 px shift fails box:#a", ids == ["box:#a"], str(ids))
    check("unit: 0.4 px passes the fixed-size gate", not vc.compare_geometry(geo(20), geo(20.4), tol).findings)
    ids = [f.id for f in vc.compare_geometry(geo(20), geo(20, (253, 0, 0, 1)), tol).findings]
    check("unit: 2/255 colour fails style:#a:backgroundColor", ids == ["style:#a:backgroundColor"], str(ids))
    check("unit: 1/255 colour passes", not vc.compare_geometry(geo(20), geo(20, (254, 0, 0, 1)), tol).findings)

    # UA-C opt-in style keys: only compared when the fixture lists them; auto/start fold to default/left; absent keys are skipped.
    def xgeo(**extra):
        g = geo(20)
        g["elements"][0]["style"].update(extra)
        return g
    xs = ("cursor", "textAlign", "borderTopStyle", "borderTopLeftRadius")
    check("unit: extra keys are ignored unless the fixture opts in", not vc.compare_geometry(xgeo(cursor="auto"), xgeo(cursor="pointer"), tol).findings)
    ids = [f.id for f in vc.compare_geometry(xgeo(cursor="pointer"), xgeo(cursor="default"), tol, "hits", xs).findings]
    check("unit: opt-in cursor mismatch fails style:#a:cursor", ids == ["style:#a:cursor"], str(ids))
    check("unit: cursor auto folds to default", not vc.compare_geometry(xgeo(cursor="auto"), xgeo(cursor="default"), tol, "hits", xs).findings)
    check("unit: text-align start/end fold to left/right", not vc.compare_geometry(
        xgeo(textAlign="start", borderTopLeftRadius="3.7500px"), xgeo(textAlign="left", borderTopLeftRadius="3.75px"), tol, "hits", xs).findings)
    ids = [f.id for f in vc.compare_geometry(xgeo(borderTopLeftRadius="50%"), xgeo(borderTopLeftRadius="0px"), tol, "hits", xs).findings]
    check("unit: radius mismatch fails style:#a:borderTopLeftRadius", ids == ["style:#a:borderTopLeftRadius"], str(ids))
    check("unit: an opted-in key missing on one side is skipped (old expected files)", not vc.compare_geometry(geo(20), xgeo(cursor="pointer"), tol, "hits", xs).findings)

    def img(x, color):
        im = np.full((100, 300, 3), 255, np.uint8)
        im[20:80, x:x + 100] = color
        return im

    def rgba(im):
        return np.concatenate([im, np.full(im.shape[:2] + (1,), 255, np.uint8)], axis=2)
    base = img(20, (255, 0, 0))
    r, _ = vc.compare_pixels(base, rgba(img(23, (255, 0, 0))), geo(20), tol)
    check("unit: 3 px shifted pixels fail", any(f.id.startswith("pixels:") for f in r.findings), str([f.id for f in r.findings]))
    r, _ = vc.compare_pixels(base, rgba(img(20, (253, 0, 0))), geo(20), tol)
    check("unit: 2/255 flat pixels fail pixels:flat:#a", [f.id for f in r.findings] == ["pixels:flat:#a"], str([f.id for f in r.findings]))
    r, _ = vc.compare_pixels(base, rgba(img(20, (254, 0, 0))), geo(20), tol)
    check("unit: 1/255 flat pixels pass", not r.findings, str([f.id for f in r.findings]))
    r, _ = vc.compare_pixels(base, rgba(base), geo(20), tol)
    check("unit: identical pixels pass", not r.findings)
    a = rgba(base)
    a[0, 0, 3] = 200
    r, _ = vc.compare_pixels(base, a, geo(20), tol)
    check("unit: translucent engine output fails pixels:alpha", any(f.id == "pixels:alpha" for f in r.findings))

    # P0-07: ellipsis lines. Chrome lists EVERY word of an ellipsized line (also the ones under the clip); the engine reports the kept
    # prefix, a "…" box owned by the container, then the hidden words with their real geometry.
    def word(owner, text, x, w, y=0.0, h=12.0):
        return {"owner": owner, "text": text, "x": x, "y": y, "w": w, "h": h}

    def chrome_ell(cr=100.0, flag=True, width=100.0):
        el = {"key": "#a", "x": 0, "y": 0, "w": width, "h": 12}
        if flag:
            el.update({"ellipsis": True, "cr": cr})
        return {"elements": [el], "text": [word("#a", "The", 0, 20), word("#a", "quick", 24, 30), word("#a", "brown", 58, 36), word("#a", "fox", 98, 20)]}

    def engine_ell(prefix="b", ell_x=64.0, tail=True, ell=True):
        text = [word("#a", "The", 0, 20), word("#a", "quick", 24, 30)]
        if prefix:
            text.append(word("#a", prefix, 58, 6))
        if ell:
            text.append(word("#a", "…", ell_x, 5))
        if tail:
            text += [word("#a", "fox", 98, 20)]
        return {"text": text}

    def ids(chrome, engine):
        return sorted(f.id for f in vc.compare_text(chrome, engine, tol).findings)
    check("unit: ellipsis line (kept prefix + hidden tail) passes", ids(chrome_ell(), engine_ell()) == [])
    check("unit: ellipsis line passes without the flag (checked-in expected files)", ids(chrome_ell(flag=False), engine_ell()) == [])
    check("unit: spurious ellipsis (Chrome line fits) fails", ids(chrome_ell(cr=300.0, width=300.0), engine_ell()) == ["text:#a:0:ellipsis"],
          str(ids(chrome_ell(cr=300.0, width=300.0), engine_ell())))
    check("unit: spurious ellipsis fails without the flag", ids(chrome_ell(flag=False, width=300.0), engine_ell()) == ["text:#a:0:ellipsis"])
    check("unit: missing ellipsis (Chrome ellipsizes, engine paints the whole line) fails",
          ids(chrome_ell(), {"text": chrome_ell()["text"]}) == ["text:#a:0:ellipsis"], str(ids(chrome_ell(), {"text": chrome_ell()["text"]})))
    check("unit: kept prefix that is not a prefix of Chrome's line fails words", ids(chrome_ell(), engine_ell(prefix="x")) == ["text:#a:0:words"])
    check("unit: ellipsis beyond the content edge fails w", ids(chrome_ell(), engine_ell(ell_x=130.0)) == ["text:#a:0:w"])
    check("unit: an ellipsis-only owner is ignored (no text:<owner>:extra)",
          ids({"elements": [], "text": []}, {"text": [word("#b", "…", 0, 5)]}) == [])
    check("unit: an owner reduced to the ellipsis box (its words are hidden under the clip) is not 'missing'",
          ids({"elements": [], "text": [word("#b", "BBB", 60, 15)]}, {"text": [word("#b", "…", 60, 5), word("#b", "BBB", 60, 15)]}) == [])
    check("unit: a line without ellipsis keeps the normal gates", ids({"elements": [], "text": chrome_ell()["text"]}, {"text": chrome_ell()["text"][:3]}) == ["text:#a:0:words"])
    # a Chrome line that is NOT ellipsized does not get the new gate
    check("unit: a fitting plain line still passes", ids({"elements": [], "text": chrome_ell()["text"]}, {"text": chrome_ell()["text"]}) == [])

    # P0-11: scroll metrics are compared only when BOTH sides carry them; scrollbar masking; native hit source; rebuild stamp.
    def scroller(sh, oy, with_metrics=True, overflow="auto"):
        e = geo(20)["elements"][0]
        e["style"] = {**e["style"], "overflowY": overflow}
        if with_metrics:
            e.update(sw=100, sh=sh, cw=100, ch=60, ox=0, oy=oy)
        return {"elements": [e], "text": [], "hits": [], "hitsNative": []}
    check("unit: equal scroll metrics pass", not vc.compare_geometry(scroller(300, 0), scroller(300, 0), tol).findings)
    ids = sorted(f.id for f in vc.compare_geometry(scroller(300, 0), scroller(60, 0), tol).findings)
    check("unit: scrollHeight mismatch fails scroll:#a:sh", ids == ["scroll:#a:sh"], str(ids))
    ids = sorted(f.id for f in vc.compare_geometry(scroller(300, 120), scroller(300, 0), tol).findings)
    check("unit: scroll offset mismatch fails scroll:#a:oy", ids == ["scroll:#a:oy"], str(ids))
    check("unit: 1 px scrollHeight difference passes", not vc.compare_geometry(scroller(300, 0), scroller(300.9, 0), tol).findings)
    check("unit: old expected file (no metric keys) is not compared", not vc.compare_geometry(scroller(0, 0, with_metrics=False), scroller(300, 0), tol).findings)
    check("unit: a non-scroller (overflow visible) is not compared",
          not vc.compare_geometry(scroller(300, 0, overflow="visible"), scroller(60, 0, overflow="visible"), tol).findings)
    c_doc, a_doc = {**scroller(300, 0), "doc": {"sw": 100, "sh": 700}}, {**scroller(300, 0), "doc": {"sw": 100, "sh": 500}}
    check("unit: document scroll height mismatch fails scroll:doc:sh", [f.id for f in vc.compare_geometry(c_doc, a_doc, tol).findings] == ["scroll:doc:sh"])
    ch_hit, en = {**scroller(300, 0), "hits": [{"x": 5, "y": 5, "key": "#a"}]}, scroller(300, 0)
    en.update(hits=[{"x": 5, "y": 5, "key": "#a"}], hitsNative=[{"x": 5, "y": 5, "key": "#b"}])
    check("unit: default hit source is the managed hit test", not vc.compare_geometry(ch_hit, en, tol).findings)
    check("unit: hit source hitsNative gates the native hit test", [f.id for f in vc.compare_geometry(ch_hit, en, tol, "hitsNative").findings] == ["hit:5,5"])
    base_img = img(20, (255, 0, 0))
    thumb = rgba(base_img).copy()
    thumb[30:60, 100:104, :3] = (10, 10, 10)
    r, _ = vc.compare_pixels(base_img, thumb, geo(20), tol)
    check("unit: an unmasked engine scrollbar thumb is a pixel finding", any(f.id.startswith("pixels:") for f in r.findings))
    r, _ = vc.compare_pixels(base_img, thumb, geo(20), tol, [{"x": 98, "y": 28, "w": 8, "h": 34}])
    check("unit: a masked scrollbar rect is ignored", not r.findings, str([f.id for f in r.findings]))
    check("unit: the tool rebuild stamp covers AetherUI.Core sources",
          any(p.name == "UiDocumentHost.cs" for p in vis_env._binding_sources()))

    f1, f2 = vc.Finding("box:body>div[2]", "x"), vc.Finding("style:#a:color", "y")
    unexp, exp, xp = vc.apply_xfail([f1, f2], [{"id": "box:body>div[2]", "reason": "r"}], "1x1")
    check("unit: xfail covers only the listed finding ('[' is literal)", [f.id for f in unexp] == ["style:#a:color"] and len(exp) == 1 and not xp)
    unexp, exp, xp = vc.apply_xfail([], [{"id": "box:#a", "reason": "r"}], "1x1")
    check("unit: strict xfail reports XPASS when nothing fails", len(xp) == 1 and not unexp)
    unexp, exp, xp = vc.apply_xfail([], [{"id": "box:#a", "reason": "r", "viewports": ["9x9"]}], "1x1")
    check("unit: xfail scoped to another viewport does not apply", not xp)
    try:
        vc.apply_xfail([], [{"id": "box:#a", "reason": " "}], "1x1")
        check("unit: xfail without a reason is rejected", False)
    except ValueError:
        check("unit: xfail without a reason is rejected", True)


def e2e_tests(env) -> None:
    import run_visual as rv
    ctx = rv.Context(env["work"], env["exe"], env["chrome"], False, False)
    spec = {"viewports": [[300, 120]], "fonts": []}
    base = SELF / "base.html"

    def case(label, chrome_page):
        return rv.run_case(ctx, "selftest", label, base, spec, 300, 120, chrome_html=SELF / f"{chrome_page}.html", xfail_override=[])
    r = case("control", "base")
    check("e2e: engine vs identical page passes", r["status"] == "PASS" and not r["unexpected"], str(r["unexpected"]))
    r = case("shift3", "shift3")
    ids = [u["id"] for u in r["unexpected"]]
    check("e2e: 3 px shift FAILs on #a (box and pixels)", r["status"] == "FAIL" and "box:#a" in ids and any(i.startswith("pixels:") for i in ids), str(ids))
    r = case("color2", "color2")
    ids = [u["id"] for u in r["unexpected"]]
    check("e2e: 2/255 colour FAILs (computed colour and flat pixels)",
          r["status"] == "FAIL" and "style:#a:backgroundColor" in ids and "pixels:flat:#a" in ids, str(ids))
    r = case("color1", "color1")
    check("e2e: 1/255 colour passes", r["status"] == "PASS", str([u["id"] for u in r["unexpected"]]))
    # strict xfail through the full pipeline
    r = rv.run_case(ctx, "selftest", "xfail", base, spec, 300, 120, chrome_html=SELF / "shift3.html",
                    xfail_override=[{"id": "box:#a", "reason": "selftest"}, {"id": "pixels:*", "reason": "selftest"}])
    check("e2e: listed deviations become xfail (PASS)", r["status"] == "PASS" and len(r["xfail"]) >= 2, str(r["unexpected"]))
    r = rv.run_case(ctx, "selftest", "xpass", base, spec, 300, 120, chrome_html=SELF / "base.html",
                    xfail_override=[{"id": "box:#a", "reason": "selftest"}])
    check("e2e: xfail that starts passing FAILs as XPASS", r["status"] == "FAIL" and len(r["xpass"]) == 1)


def wrap_tests(env) -> None:
    """P0-06 harness: a word Chrome breaks across lines yields one text record per line segment (split by grapheme
    cluster); a word on one line stays ONE record, so the existing expected files are unchanged."""
    chrome = env["chrome"]
    out = env["work"] / "selftest-wrap"
    geo = chrome.capture(SELF / "wrap.html", 300, 120, "selftest-wrap", out / "wrap.png")
    long_pieces = [t for t in geo["text"] if t["owner"] == "#w"]
    short_words = [t for t in geo["text"] if t["owner"] == "#s"]
    check("wrap: a broken word becomes several records", len(long_pieces) >= 3, str(len(long_pieces)))
    check("wrap: the pieces concatenate to the word", "".join(t["text"] for t in long_pieces) == "abcdefghijklmnopqrstuvwxyz0123456789")
    tops = [round(t["y"]) for t in long_pieces]
    check("wrap: every piece is on its own line, top to bottom", tops == sorted(set(tops)) and len(set(tops)) == len(tops), str(tops))
    check("wrap: each piece is one line high", all(abs(t["h"] - long_pieces[0]["h"]) < 0.5 and t["h"] < 25 for t in long_pieces))
    check("wrap: pieces stay inside the 60px box", all(t["x"] >= 9.9 and t["x"] + t["w"] <= 70.1 for t in long_pieces))
    check("wrap: single-line words are one record each", [t["text"] for t in short_words] == ["short", "word"])


def run_runner(args: list[str], env_extra: dict, drop: tuple[str, ...], log: Path) -> tuple[int, str]:
    env = {k: v for k, v in os.environ.items() if k not in drop}
    env.update(env_extra)
    with open(log, "wb") as out:
        rc = subprocess.run([sys.executable, "-I", str(RUNNER)] + args, stdout=out, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                            env=env, timeout=900).returncode
    return rc, log.read_text("utf-8", "replace")


def make_fake_dll(src: Path, dst: Path) -> bool:
    """Copy of the DLL whose aether_abi_version() returns minor-1: patch `mov eax, 0x00MM0000; ret`."""
    data = bytearray(src.read_bytes())
    m = re.search(rb"\xB8\x00\x00([\x01-\xff])\x00\xC3", bytes(data))
    if not m or len(list(re.finditer(rb"\xB8\x00\x00([\x01-\xff])\x00\xC3", bytes(data)))) != 1:
        return False
    data[m.start() + 3] -= 1
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(bytes(data))
    return True


def policy_tests(env) -> None:
    work = env["work"] / "selftest"
    work.mkdir(parents=True, exist_ok=True)
    fake = work / "fake" / "aether_core.dll"
    if make_fake_dll(env["dll"], fake):
        rc, text = run_runner(["--ci", "--native-dll", str(fake), "--item", "VIS-01", "--fixture", "boxes_text", "--work-dir", str(work / "fakework")],
                              {}, ("AETHER_VISUAL_REQUIRE",), work / "abi.log")
        check("policy: DLL of another ABI version exits 2 (not 77)", rc == 2 and "ABI mismatch" in text, f"rc={rc} {text[-300:]}")
    else:
        check("policy: DLL of another ABI version exits 2 (not 77)", False, "could not patch aether_abi_version in the DLL under test")
    missing = str(work / "no-such-chrome.exe")
    rc, text = run_runner(["--ci", "--native-dll", str(env["dll"]), "--item", "VIS-01", "--work-dir", str(work / "w2")],
                          {"CHROME_PATH": missing}, ("AETHER_VISUAL_REQUIRE",), work / "skip.log")
    check("policy: no Chrome and no AETHER_VISUAL_REQUIRE exits 77", rc == 77, f"rc={rc} {text[-200:]}")
    rc, text = run_runner(["--ci", "--native-dll", str(env["dll"]), "--item", "VIS-01", "--work-dir", str(work / "w2")],
                          {"CHROME_PATH": missing, "AETHER_VISUAL_REQUIRE": "1"}, (), work / "require.log")
    check("policy: no Chrome with AETHER_VISUAL_REQUIRE=1 exits 2", rc == 2 and "AETHER_VISUAL_REQUIRE" in text, f"rc={rc} {text[-200:]}")


def run(args) -> int:
    vis_env.import_imaging()
    if sys.platform != "win32":
        vis_env.skip_or_fail("not Windows")
    unit_tests()
    import run_visual as rv
    env = rv.prepare(args, need_cases=False)
    try:
        e2e_tests(env)
        wrap_tests(env)
    finally:
        if env["chrome"] is not None:
            env["chrome"].sweep()
    policy_tests(env)
    bad = [r for r in results if not r[1]]
    print(f"\nself-test: {len(results) - len(bad)}/{len(results)} checks passed")
    return 1 if bad else 0
