# B0 source session (v1)

`aether/aether_b0_source.h` is an additive C11 ABI. It is not HTML profile 1/2
or the interactive R3.1 session. Discovery returns additive bits
`AETHER_B0_SOURCE_STATIC_STYLESHEET_CONTROLS` and
`AETHER_B0_SOURCE_STATIC_SEMANTIC_PAGE`,
`AETHER_B0_SOURCE_STATIC_INLINE_WRAP` and
`AETHER_B0_SOURCE_STATIC_ROUNDED_BOXES` (bit 8). All operations are synchronous
and confined to the thread that created the session. Wrong-thread calls return
`INVALID_STATE` without modifying outputs. Destroying NULL succeeds. Stale
handles and concurrent destruction are caller errors.

This increment supports immutable HTML with stylesheet/class/id cascade and
static text/password inputs and buttons, at fixed size and DPI 1. It does not
support resize, media queries, interaction, network-fetched external resources, authentication,
or general browser HTML/CSS. Images arrive only through the caller's image
registry (registered bytes, never fetched over the network). Another size needs another independent session.

Create copies HTML and regular/bold fonts. The caller may release them on return.
Create parses once, compiles styles through the production compiler, resolves,
validates, lays out and prepares the scene but publishes no pixels. Render uses
the existing software/A8 renderer and transactional FrameStore. First success
has sequence 1; later renders are no-ops. Failure leaves confirmed pixels intact.
Copy has no borrowed memory; NULL/0 queries metadata. An undersized destination
receives no pixels but metadata is returned. Other errors preserve outputs.
Metadata and pixels may not overlap. Bytes beyond `byte_count` are not written.
Pixels are top-down premultiplied BGRA8, stride `width*4`, alpha included.

All structures require exact size, version 1 and zero reserved fields. The
optional caller-owned diagnostic contains numeric status/stage/reason only,
with UINT64_MAX for unavailable indices/offsets. A malformed diagnostic is not
written. Diagnostics report only the first reached failure, not all blockers.
Password authored bytes remain in the private original HTML/DOM; this is not a
secure-erasure guarantee. Visible password products/runs contain generated
U+2022 bullets, one per scalar, never the authored value.

## Limits and subset

* HTML: valid UTF-8 without embedded NUL, at most 64 KiB.
* Fonts: both required, combined at most 16 MiB. Alias AetherB0 binds directly
  to these bytes; there is no system-font search or fallback.
* Frame: positive dimensions <=8192, at most 64 MiB, DPI 1.
* Postparse: <=256 elements, depth <=16, <=32 controls; <=4096 visible scalars,
  <=256 scalars per control. These limits do not bound all parsing allocations.
* Text: U+0020..U+007E and U+00A0..U+00FF excluding U+00AD; authored bullets
  are not admitted. Sizes 8..48 integer px, weights 400/700, line-height integer
  px >=size and <=96. Missing glyph rejects. Direct leaf text only; no mixed
  inline markup, wrapping or shaping extension. Simple interior spaces only.
* Background images (single layer only): `background-image: url('...')` with
  a registered source (unquoted `url(...)` also accepted; no data-URLs, no
  shorthand `background`, no multi-layer values), `background-repeat` one of
  repeat/no-repeat/repeat-x/repeat-y/space/round, `background-position` one
  word (left/center/right/top/bottom) or one length (`Npx`/`N%`, 0..100 for %),
  `background-size` auto/cover/contain or one length (`Npx`/`N%`, 0..8192 for %).
  Only on boxes with radius 0. Budgets: input bytes <=64 MiB per image,
  decoded dimensions 1..8192 each, decoded bytes <=16 MiB per image, decoded
  bytes total <=64 MiB per frame, <=16384 tiles per layer. An unregistered
  source rejects with UNSUPPORTED at stage PREPARATION (8), never paints
  without the image.
* Image elements (`<img>`, cycle 12): explicit `width` and `height` px required
  (inline or class); registered raster `src` only (`alt` ignored); unregistered
  `src` rejects with UNSUPPORTED at stage PREPARATION (8); `<img/>` and
  `</img>` render (tolerant parser).
* Text shadows (`text-shadow`, cycle 13): blur 0 only; offsets on
  the 1/64 grid up to 8192; inherited from `body`/`html`; controls
  reject with UNSUPPORTED at stage STYLE (4); off-grid offsets
  render with UNSUPPORTED at stage RASTER (9).
* Block/static/content-box, width auto/px, height auto or px 1..2048 in
  non-root block boxes (`img` keeps its unit-only check without range),
  nonnegative px edges, uniform solid/none border, opaque text/solid
  background or transparent background. No authored display:none, flex,
  positions, percentages, calc, custom properties, gradients, shadows or
  transforms. Horizontal and vertical scroll containers with offset 0 are
  admitted since cycles 14-15 (overflow-x and overflow-y in
  {visible,hidden,auto,scroll,clip}); root scroll and offset > 0 remain
  unsupported. A subset rejection is -10/3/4 (CSS/CSS_LOSS); a
  computed-style rejection is -10/4/3 (STYLE/UNSUPPORTED); overflow on
  `<body>` is rejected in `verify_style` (Q3). `height` px 1..2048 is
  admitted in non-root block boxes (checked in `verify_style`;
  `height:0px` and `height` > 2048px reject with -10/4/3,
  `height:8193px`+ with -10/3/4 because the subset rejects > 8192);
  `height` in html/body/controls rejects with -10/4/3.
  Uniform circular radii have the limited additive contract below.

UA v1 is private and precedes authors: zero box edges, auto width/height,
transparent backgrounds, block display, AetherB0 16/400/24, #202020, nowrap,
ltr/start. Metadata head/title/style/meta is hidden and never enters the font
provider. Root clips to viewport and remains transparent. Body background is
propagated by the existing native builder to the viewport; transparent body
leaves transparent black. Static inputs use existing atomic-control presentation:
placeholder gray (0.42,0.45,0.5,1), vertical centering and content clipping.

Any CSS loss rejects, including nonmatching rules and inline declarations. The
runtime-owned DOM association proves each style's live identity, exact bytes,
epochs, handle and document order. Merely adding identical CSS through the
public stylesheet function does not cover a DOM source. Compiler accounting is
aggregated once, never cleared or replaced with a coverage flag. All at-rules
are outside B0. AST subset evidence is collected by the existing compiler;
there is no second CSS parser.

The provider retains its existing cache/payload/raster limits. Those are partial
instrumented domains, not a total process-memory quota. The historical login,
full browser coverage, reference-backend parity and P4 remain separate gates.

## B1 static semantic page

B1 adds main/section/aside as ordinary block containers in body or other flow
containers, with the same UA defaults as div. Native tag identity is preserved
for selectors and diagnostics. No accessibility, navigation or ARIA behavior is
implied. Leaf/control and metadata content restrictions still apply to the
parsed DOM, not to unparsed source spelling.

In head, one exact `meta name="viewport" content="width=device-width, initial-scale=1"`
is accepted (only those two attributes). Existing `meta charset="utf-8"` remains
accepted. Values, spelling and whitespace are compared after native HTML parsing.
This acknowledges a declaration compatible with the caller's fixed CSS viewport
and physical dimensions at scale 1, not general viewport emulation. Duplicates,
additional attributes, numeric widths, zoom, viewport-fit, min/max-scale and
user-scalable are unsupported. Metadata remains unpainted. ABI structs and their
version stay unchanged; discover this extension by its capability bit.

The new b1_semantic_page fixture is not the historical page. A separate
semantic_equivalence/div_control pair changes only element tags, retaining the
same class selectors, specificity and source order for exact pixel comparison.
Tag selector identity/cascade is verified independently. No flex, inline text,
wrapping, extra controls, media queries, automatic fonts or effects are added.

## Static rounded boxes (capability bit 8)

The source session admits one integral numeric `border-radius` value from 0 to
32px, or unitless zero. Integral forms such as `1.0px` and `1e1px` are allowed;
fractional values, other units, multiple values, slash syntax and corner
longhands are not. Unsupported declarations still reject in nonmatching rules.
The existing CSS compiler and native used-value normalization remain authoritative.

Positive radii are supported on div/main/section/aside/form/h1/h2/p/label and
static input/button boxes only. html/body, metadata, inline elements and br must
retain zero radius. Positive-radius boxes must have nonempty used border boxes.
The radius is normalized against both border-box dimensions and can become
fractional; it is never rounded to an integer. An effective uniform solid border
must be no more than 8px and no thicker than that **used** radius. Equality is
supported (square inner corner and circular outer corner). These new bounds do
not restrict existing square boxes. Unsupported used geometry rejects at layout
stage 6 with reason UNSUPPORTED; CSS syntax rejection remains stage 3/CSS_LOSS
and disallowed computed node styles stage 4/UNSUPPORTED.

Solid backgrounds may be opaque or transparent. Radius does not clip descendants:
overflow remains visible except inside an admitted scroll container
(cycles 14-15), where the container clips to its padding box. Input text retains its existing rectangular content-box
clip, including long values/placeholders and masked password bullets. Rounded
clips, nested rounded clipping, shadows and gradients are not added.
Background images are supported only in square (radius 0) boxes; see Limits
and subset.
Text/control profiles 1/2 and interactive sessions retain their historical square
box admission and exact focus-ring checks; source box authorization is a separate
internal policy. Public structure sizes and ABI version 1 are unchanged.

`native/tests/fixtures/b0/source_rounded_boxes.html` is a new, explicitly limited
example with real static controls and B2 text. Capture it using the installed
`native-b0-source` adapter (see `tests/visual_compare/B0_SOURCE.md`), at 480x640
and 320x640. It is not the historical login fixture or a browser-parity test.
Memory, work and viewport limits, transactional failure and no-op behavior are
unchanged. Dense pages can still exceed the renderer work budget.

### B2 margins after inline composition

Nonnegative admitted margins now retain B2 provenance across the layout's
subsequent subtree translations. See [the construction and test contract](b2-margin-translation.md).
The complete `native/tests/fixtures/b0/source_margin_boxes.html` keeps original
margins, rounded boxes and authentic controls; the A19 rounded fixture is retained
unchanged. This correction does not extend CSS admission or add B3 support.
