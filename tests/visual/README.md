# Visual and geometry comparison harness (VIS-01)

Renders one HTML file with the engine through the .NET binding (Direct2D, WARP, offscreen) and with headless Chrome at the same exact
viewport, then compares geometry, computed style, hit testing, text lines and pixels. Work item notes: `work/VIS-01/`.

## Run

```
python -I tests/visual/run_visual.py                       # every fixture
python -I tests/visual/run_visual.py --item P0-02          # one roadmap item
python -I tests/visual/run_visual.py --item P0-03 --fixture tw_chains
python -I tests/visual/run_visual.py --native-dll D:\path\aether_core.dll
python -I tests/visual/run_visual.py --self-test           # harness self-tests (see below)
python -I tests/visual/run_visual.py --item P0-02 --update-expected   # explicit only: rewrites expected/ from the fresh Chrome run
python -I tests/visual/run_visual.py --use-expected        # no Chrome: Aether half against the checked-in Chrome PNG/geometry
```

Prerequisites: Windows, Python 3.13 with numpy and Pillow (under `-I` the per-user site is added back for exactly that one directory),
.NET SDK 10 (the version pinned by `global.json`), Chrome (`CHROME_PATH`, `--chrome`, or the standard install paths), the Visual C++
runtime for `aether_core.dll`. Build outputs go to `--work-dir` (default `<repo>/artifacts/visual`); reports to `<work-dir>/out/report.json` and
per case `<work-dir>/out/<ITEM>/<fixture>@WxH.{chrome,aether,diff,cmp}.png` (`cmp` = Chrome | engine | diff; red = gate violation,
amber = allowed edge/text difference, grey = unchanged).

ctest (Windows only, label `visual`, `RUN_SERIAL`, `TIMEOUT 900`, skip code 77): `aether.visual-fixtures` and `aether.visual-selftest`.
Both pass `$<TARGET_FILE:aether_core>`, so the DLL under test is the one built by the same build tree.

## Exit codes

| code | meaning |
|---|---|
| 0 | all cases pass (listed strict-xfails count as pass) |
| 1 | a comparison failed, or a strict-xfail started passing (XPASS) |
| 2 | setup/harness error: ABI mismatch, DLL load failure, tool build failure, missing declared font, Chrome timeout twice, viewport not exact |
| 3 | the render did not settle (capture tool exit 3) |
| 77 | skipped: not Windows, no Chrome, no .NET SDK 10, no numpy/Pillow. `AETHER_VISUAL_REQUIRE=1` turns every skip into exit 2 |

An ABI mismatch is never a skip.

## Native DLL selection

The DLL is chosen explicitly: `--native-dll`, else `AETHER_NATIVE_DLL`, else the installed `artifacts/native/win-x64/bin/aether_core.dll`
(`--ci` makes `--native-dll` mandatory). The runner loads it with ctypes and compares `aether_abi_version()` with
`NativeAbiContract.ExpectedMajor/Minor/Patch` (binding) and `AETHER_ABI_VERSION_*` (`native/include/aether/aether.h`); it then builds
`bindings/dotnet/tools/AetherUI.Validator.VisCapture` with `-p:AetherNativeLibraryPath=<dll> -o <work>/bin --no-incremental`, force-copies the DLL
next to the tool, verifies the sha256 and asks the tool (`--print-abi`) which module path it actually loaded. The report records path,
sha256, mtime and ABI; a divergent installed copy is a warning.

The capture tool's exit codes: 0 ok, 2 bad arguments, 3 render did not settle, 4 internal error, 5 ABI mismatch or native load failure.
It prints one JSON line on stdout.

## What is compared

Chrome side: `--headless=new --disable-gpu --no-first-run --disable-extensions --allow-file-access-from-files --force-device-scale-factor=1
--disable-lcd-text --hide-scrollbars --user-data-dir=<unique> --window-size=(W+120,H+200)`. The fixture is loaded in an `<iframe>` of exactly
WxH CSS px, so media queries and `vw/vh/dvh` resolve against that size on any monitor scaling. stdout/stderr are redirected to files, every
launch has a 120 s hard timeout with one retry, only that process tree and processes carrying the run's unique profile prefix are killed
(never by image name), profiles are deleted.

| gate | rule (defaults in `tolerances.default.json`) |
|---|---|
| element set | 1:1 by key (`#id`, else DOM path `body>div[2]>span[0]` over element children, identical on both sides). Starts at `body`, skips `head/script/style` and `display:none` subtrees. Missing or extra element fails. |
| boxes | border box (layout box, transforms disabled in Chrome) within 0.5 px, or 1.0 px when the element contains text |
| computed style | `display position overflow-x overflow-y` exact, `opacity` and alpha +-0.01, `color` / `background-color` +-1/255 per channel |
| hit test | 25 integer points (5x5 grid); points within 1 px of any box edge are skipped (engine hit test is edge-inclusive, Chrome is half-open). Engine `LayoutResult.HitTest` vs Chrome `elementFromPoint` |
| text lines | per owner element: line count, words per line, line centre y and x within 1 px, width within max(1 px, 0.5 %) |
| flat pixels | pixels whose 3x3 neighbourhood in the Chrome image spreads <= 8 and that are not near text: `|delta| <= 1/255`, 0 outliers; engine alpha must be 255 everywhere |
| edge pixels | a pixel differing by > 8 outside text must be within 1 px of a Chrome box edge (fractional-edge anti-aliasing); safety net 0.5 % of the viewport |
| text pixels | no per-pixel gate. Per line the ink bbox is within 1 px in x / 2 px in y, and the total ink ratio engine/Chrome is in [0.88, 1.12] |

There is no global percent-differing gate. Measured behaviour: flat colours are exact, fractional box edges are one anti-aliased pixel row,
engine text ink is about 4 to 8 % heavier than Chrome's.

## Fixtures

`fixtures/<ITEM>/<name>.html` plus `<name>.json`:

```json
{
  "viewports": [[360, 640], [768, 800]],
  "fonts": ["Arial"],
  "tolerance": {"_why": "mandatory comment for every override", "pixels": {"edge_safety_ratio": 0.01}},
  "xfail": [
    {"id": "box:#a", "viewports": ["360x640"], "reason": "mandatory, names the engine gap"}
  ]
}
```

Strict xfail: every deviation must be covered by an entry (`*` is the only wildcard; `[` and `]` are literal) and every applicable entry must
match at least one deviation, otherwise the run fails (the entry is stale: remove it). Finding ids: `elements:missing|extra:<key>`, `box:<key>`,
`style:<key>:<prop>`, `hit:<x>,<y>`, `text:<owner>:lines|missing|extra`, `text:<owner>:<n>:words|x|y|w`, `size`, `pixels:alpha`, `pixels:flat:<key>`,
`pixels:edge-away:<key>`, `pixels:edge-safety`, `pixels:text-bbox:<owner>:<n>`, `pixels:text-ink`. Never loosen a tolerance to hide an engine gap.

Fixture rules (from the validation):

1. `<html lang="en">`, `<meta charset>`, opaque white `html`/`body` background, `margin:0` unless margins are the point.
2. Set `color` explicitly on `html,body` (the engine UA stylesheet gives the root the colour `#202124`, Chrome's default is black). Do not rely on UA defaults.
3. Fonts: explicit `font-family: Arial` (or `Segoe UI`) on `html`; generic families and fallback lists only in `P0-09` (since phase 4 the host maps `monospace` -> Consolas,
   `sans-serif` -> Arial, `serif` -> Times New Roman, `system-ui` -> Segoe UI, `Helvetica` -> Arial, `Courier` -> Courier New; `ui-*` and unknown names -> Times New Roman like Chrome on Windows).
   A fixture must not depend on fonts that differ across machines: the generic fixtures rely on the stock Windows fonts Arial, Consolas, Times New Roman, Segoe UI and
   Courier New, listed in `"fonts"` so the preflight fails (exit 2) where one is missing; anything else (Menlo, Inter, SF Mono, cursive/fantasy) is not portable and stays out. Weights 400 and 700 only, integer px font sizes. The runner checks every family listed
   in `"fonts"` in Chrome (installed, and probe width pinned in `tolerances.default.json`) and fails with exit 2 otherwise. `@font-face` works since
   P0-09 phase 3 (ttf/otf only, see "Synthetic fonts" below): declare the face in the fixture itself with a `url()` relative to the fixture
   (`../../fonts/<file>.ttf`); Chrome loads it through `file://` (`--allow-file-access-from-files`, the wrapper waits for `document.fonts.ready`) and VisCapture
   resolves the same url against the HTML file's directory (`UiHostOptions.FontBasePath`). Never list a synthetic family in `"fonts"` (that list is the installed-family preflight).
4. `line-height`: unitless, px, rem, em and `%` values are all honoured by the engine host since LH-01 (used value per element, `normal` = the font's natural spacing,
   lengths and percentages inherit as computed px); see `fixtures/LH-01`. Since LH-03 the UA text defaults (colour, family, size, line-height) sit on `html` (`html, body:root`), so a declaration on `html` alone reaches `body` like in Chrome (`fixtures/LH-03`); declare `line-height` and `font-family` explicitly anyway, the unstyled defaults (Segoe UI, `#202124`; since LH-03b line-height is `normal` like Chrome) differ from Chrome's. The `font` shorthand
   slice is still P1-11.
5. Keep every wrapping decision at least 5 % of the container width away from a break; avoid text-dependent box sizes except in text fixtures; give text
   containers fixed `width/height` where possible.
6. Prefer integer coordinates unless the fractional case is the point (`VIS-01/flex_rem`). Content taller than the viewport is fine (`--hide-scrollbars`).
7. Tailwind-like pages: include the preflight `*{border-width:0;border-style:solid}` if the page relies on it (the engine does not apply the CSS initial
   `medium` border width, see `VIS-01/border_default_width`).
8. Atomic inline boxes (`display:inline-block`, `<button>`, `<a>` blocks) are aligned on the line baseline since LH-02 (strut as ascent/descent pair, baseline of the
   last line box / first flex item / bottom margin edge for empty, scroll-container and replaced boxes), so icon rows with `line-height` 1.5 / 24px / normal are
   exact (`fixtures/LH-02`). Since LH-02b an inline element with its own font-size/line-height contributes its strut also without text (`fixtures/LH-02b`); a plain inline
   element has no layout box in the engine (INL-01), so give every one an id starting with `s` and strict-xfail `elements:missing:#s*` / `text:#s*:missing`. Since P0-05 `display:inline-flex` is an atomic inline box (fixtures `P0-05/*`), shrink-to-fit sizes an atom with `width:auto` (min(max-content, max(min-content, line width))) and, with the same opt-in, the collapsible space between two adjacent atoms is kept. Children of an inline-flex (flex items) report the specified `display` instead of the blockified one: strict-xfail `style:#id:display` (see `P0-05/chip_basic`). Not supported yet, keep them out of fixtures or strict-xfail them with the reason (`LH-02/ib_gaps`): `vertical-align` other than
   baseline, an `<img>` with default display, `last baseline`, `align-items:baseline` in column flex / grid (start), `wrap-reverse`. Since P0-05b flex rows honour `align-items|self:baseline` (first baseline, Chrome line metrics only), `justify-content:space-around|space-evenly` and `align-content` on `flex-wrap` containers (`fixtures/P0-05b`; use `display:block` items, bare text in a flex container needs the anonymous-item text xfail). Since LAY-01 `order` (stable sort, with `row-reverse` / `wrap`), `width|min-width|max-width|flex-basis: min-content|max-content|fit-content` and a declaration the engine does not support (it is dropped at parse time, the rest of the page lays out) are covered by `fixtures/LAY-01`; the host reads every computed style through `aether_computed_style_copy`, which never fails for private measure state.

## Synthetic fonts (P0-08/P0-09)

`fonts/*.ttf` are tiny TrueType fonts of filled rectangles with known advances (units-per-em 1000): `aethersyn-400/900` (A 600/700, B 500/600, C 400/500, space 300),
`aethericons-900` (U+F00C advance 1000, U+F00D 800), `aethertall-400` (natural height 1.4em). They are original work (CC0, licence in the name table), generated by
`fonts/make_synthetic_fonts.py` with `SOURCE_DATE_EPOCH` pinned and `fonttools==4.69.1` so the bytes are reproducible (`pip install --target <dir> fonttools==4.69.1`, then
`python fonts/make_synthetic_fonts.py --pylib <dir>`); CI uses the committed files and needs no Python packages for them. Icon fixtures put the glyph on `display:inline-block;line-height:1`
boxes, which are exactly `font-size` tall; the harness has no text gate for generated-content glyph pixels (strict xfail `pixels:edge-away:*` documents the rasterizer difference).
Known host difference (documented, not fixed): a glyph missing from a face is drawn from DirectWrite's system fallback (Segoe UI), Chrome falls to the next family of the list
(`P0-09/missing_glyph`, strict xfail).

## Expected files

`expected/<ITEM>/<name>@WxH.chrome.{png,geo.json}` are produced by `--update-expected` with the Chrome version in `chrome_version.txt`. By default a fresh Chrome
capture is used and compared with the checked-in files (drift is a warning only). `--use-expected` runs without Chrome. `.png` files are binary,
the geometry JSON is LF/UTF-8 without BOM.

## Self-test (`--self-test`)

Unit checks of the gates, then four end-to-end runs (identical page passes; Chrome page with a block shifted 3 px fails on `#a`; 2/255 colour error fails on
`#a`; 1/255 passes), strict-xfail through the full pipeline, an ABI-mismatch simulation (a copy of the DLL whose `aether_abi_version()` is patched one minor
lower must exit 2, never 77) and the skip policy (nonexistent `CHROME_PATH`: 77, with `AETHER_VISUAL_REQUIRE=1`: 2).
