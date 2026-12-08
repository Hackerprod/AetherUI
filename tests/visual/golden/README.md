# Golden comparison (GOLDEN-01, tier A)

Compares the engine (through the .NET binding, Direct2D/WARP, the same capture tool as the visual harness) with an external
Chrome reference set for real pages: element structure, geometry, text lines, a configurable list of computed properties and screenshots.
It is **not part of ctest**: the reference set and the html snapshots are external data.

```
python -I tests/visual/golden/run_golden.py --quick                       # en, widths 375 + 1280, every page that has a reference
python -I tests/visual/golden/run_golden.py                               # default matrix: all pages x en,es,de x 320,375,768,1280,1920
python -I tests/visual/golden/run_golden.py --page login,admin-admin --lang en --width 1280
python -I tests/visual/golden/run_golden.py --set setup --no-pixels
python -I tests/visual/golden/run_golden.py --baseline base.json --update-baseline   # record per-case rates
python -I tests/visual/golden/run_golden.py --baseline base.json --fail-on-regression
python -I tests/visual/golden/run_golden.py --self-test [--with-render]  # synthetic fixture, no external data
```

Environment: `AETHER_GOLDEN_DIR` (reference set), `AETHER_GOLDEN_HTML` (html snapshots), `AETHER_NATIVE_DLL` or `--native-dll`,
`AETHER_GOLDEN_OUT` or `--out` (default `<repo>/../work/GOLDEN-01/out` when that directory exists, else `<repo>/artifacts/golden`).
Nothing is ever written into the reference set or the snapshot directory. Exit codes: 0 ok, 1 regression against `--baseline`,
2 setup error (ABI mismatch, tool build, missing DLL), 3 render did not settle, 77 prerequisite missing (no reference/html configured, no .NET 10, no numpy/Pillow).
A case whose snapshot, dump or shot is missing is reported (`missing-html`, `no-dump`, `no-reference-shot`) and the rest of the run goes on.

## Inputs

* Reference set (`main/` routes and `setup/` wizard steps): per page x language x width an idle dump (`tags[]`, `parents[]`, per element a
  geometry string with the border box including transforms, scroll/client sizes and text fragment rects, and a style blob with Chrome's
  computed value of 480 longhands) and viewport screenshots (`top` and `main1..N`, W x 900, DPR 1).
* Html snapshots: `<root>/<set>/<page>/<lang>.html`, one file serves every width. The engine does not fetch `<link rel=stylesheet>`:
  `golden_html.py` writes a render copy (into `<out>/work/render/`) in which every stylesheet link is replaced in place by an inline
  `<style>` (`@import` expanded, `media=` kept as `@media`, every `url()` rewritten to an absolute `file:///` URL relative to the css file, so
  `@font-face` ttf siblings resolve), scripts are dropped and relative `src=` are made absolute.

## What is compared (per case = page x lang x width)

| gate | rule |
|---|---|
| structure | `tags[]` and `parents[]` equal (element-only DFS from `html`, skipping `script style link meta title head noscript base template`). On a mismatch the two sequences are aligned with `difflib` on (tag, depth) and only matched elements are compared; `matched_pct` is reported. |
| geometry | border box vs Chrome `geo` (viewport coordinates). Transforms of the element and its ancestors are applied to the engine box (bbox of the transformed corners), inline elements use the engine's own inline box fragments (ABI 0.49, `inlineBox` = the `RectF::Union` fold of the per-line rectangles, `via = inline-box`; an element the engine publishes nothing for is `presence:missing`; the union of the text pieces `inline-union` is only the fallback for a capture tool without the capability), `display:none` (Chrome rect 0,0,0,0) matches an element without a box. Tolerance 0.5 px, 1 px for elements whose subtree has text (roadmap section 4); the report also prints the share within 0.5/1/2/4 px. |
| geometry, parent relative | the same comparison of (child - parent border box origin) so that one wrong block does not fail everything below it; **introducers** = elements that fail the relative test while their parent passes the absolute one (where an error is born), ranked by the number of failing descendants. |
| text | per owner element: line count, and per line x (1 px), width (max(1 px, 0.5 %)), centre y (1 px) of the merged fragments. Owners with generated content (`::before/::after`) are skipped. Text that the managed layout projection does not expose (anonymous flex items) is counted separately as unobservable and excluded from the percentage. |
| properties | `golden_props.json`: each Chrome longhand is compared with the value derived on the engine side: used `width/height/margin/padding/border-width` from the four boxes (margin, border, padding, content), colours, border style/colour/radius, font, flex, alignment, gap, box-shadow, transform (composed matrix), ... See the file for tolerances and the list of properties that are **not comparable** in tier A (`z-index`, `line-height`, `letter-spacing`, `white-space`, `text-overflow`, ...): those are listed with the number of elements that use them and never counted as a pass. Elements without a layout box (inline) only take part in the `display` check. |
| pixels | viewport screenshots: `close_pct` (share of pixels with max channel delta <= 8/255), `mae`, SSIM on luma (7x7 uniform window, numpy only), worst 64x64 tile. The 6 px `main` scrollbar strip of the Chrome image and the engine's scrollbar rects (since SCROLL-GUTTER: the whole reserved gutter) are masked; a second number masks the dilated text rects. `mainK` shots are rendered by scrolling the first `<main>` to the Chrome positions (`ch, 2ch, ..., maxTop`). Montages (Chrome - engine - diff) can be produced from `golden_pixels.montage`. |

Failing geometry rows carry classification tags: `scrollbar_gutter` (inside a `main` that has a 6 px scrollbar in Chrome and a 6 px delta), `inline-box` (a failing inline box row), `inline-union` (fallback only),
`transformed`, `text-wrap`, `presence:missing|extra`, `no-style-support:<prop>` (element uses a radial gradient, or `vertical-align` on a table part (T3a) / with `top`/`bottom` (V1b); the other `vertical-align` values are implemented since V1a; `border-collapse` / `border-spacing` are implemented since TABLES T1b and no longer tagged).

## Output (`--out`)

* `cases/<set>/<page>/<lang>-<W>x<H>.json` per case (structure, geometry with worst elements, text, per property failures with examples, classes, pixels),
  `cases/.../<lang>-<W>x<H>.aether.png` (+ `.stepK.png` scroll shots), `work/trees/...` the raw engine tree dumps, `work/render/...` the render copies.
* `summary.json` and `summary.md`: per case table, per page means, property ranking over the run (failing elements, pages, examples with class strings),
  not-comparable properties, classification counts, introducers by `tag.class`, structural mismatches, worst elements, pixel similarity per shot.
* `--baseline FILE` stores/compares per-case rates (`matched_pct, geo_abs, geo_rel, text, style, close_pct`); `--fail-on-regression` exits 1 when a rate drops by more than 0.5 point.

## Engine side: `VisCapture --dump-tree`

`bindings/dotnet/tools/AetherUI.Validator.VisCapture` gets a read-only mode (the engine is untouched): `--html F --width W --height H --out-png P --dump-tree J
[--scroll-steps tag:main=420,840]` writes `J` with, in Chrome's document order, per element: tag, parent index, id, class, `hasBox`, the border/margin/padding/content
boxes (viewport coordinates, scroll shifted), scroll/client sizes, text pieces per owner, the union of the text pieces for inline elements, the transform operations and origin
and a tier A style object. `--scroll` also accepts `tag:<name>` targets. The existing JSON mode of the tool is unchanged.

Known limits of tier A: the managed layout projection drops boxes that have no managed element (anonymous flex-item wrappers), so text placed directly in a flex/grid container
and the inline children of such a wrapper have no box and no text in the dump; the root `html` element has no box of its own; computed values that exist only in the native struct
or the sidecar (z-index, white-space, letter-spacing, line-height, ...) are not available until a read-only "computed value as text" API exists (proposed GOLDEN-02).

Files: `run_golden.py` (CLI), `golden_ref.py` (reference reader), `golden_html.py` (loader), `golden_compare.py` (structure/geometry/text/style),
`golden_norm.py` (normalisers and derivation), `golden_props.json`, `golden_pixels.py`, `golden_report.py`, `golden_selftest.py`.

`--scrollbars classic|overlay` (default `classic`, SCROLL-GUTTER / ABI 0.47): the golden Chrome ran WITHOUT `--hide-scrollbars`, so the capture tool opts into the classic scrollbar model (bars take layout space, `::-webkit-scrollbar{width:6px}` from site.css applies). `overlay` reproduces the pre-0.47 numbers (bars paint over content).
