# C++ visual comparison contracts

The C++20 tool `aether_visual_compare` has separate routes for contract
inspection, opt-in static native capture, and future visual comparison. The
default build uses the C++ standard library and does not require .NET, Aether
binaries, Windows headers or a WebView2 SDK. It produces no PNGs.

## Choose a route

| Request | Binary built with adapters OFF | Binary built with adapters ON | What the result establishes |
| --- | --- | --- | --- |
| `inspect` without native flags | v1 inspection | Same | Exit 0 and a validated v1 set establish byte and inventory inspection only |
| `capture` without `--backend` | v1, normally exit 11 | Same | No inputs read, no PNG; the marker may commit a failure report |
| `capture --backend native-html-ltr --profile 1` or `2`, with two fonts | v2, normally exit 11 | Capture using the selected LTR profile | Exit 0 and a validated v2 success set establish capture for that profile only |
| `capture --backend native-b0-source`, with two fonts and no `--profile` | v3, normally exit 11 | Capture using the installed B0 source ABI | Exit 0 and a validated v3 success set establish static capture through that ABI only |

“Normally” assumes valid CLI arguments, a new permitted output directory, and
no cancellation or publication failure. For well-formed native requests, an OFF
binary neither reads the inputs nor falls back to another engine. Despite its
name, `AETHER_VISUAL_COMPARE_NATIVE_HTML_LTR` enables both adapters. When ON,
CMake uses `find_package(AetherUI CONFIG REQUIRED)`: an unresolvable package
fails configuration, not a tool invocation with exit 11. An enabled adapter
that detects an ABI mismatch reports `NATIVE_ABI_MISMATCH` (exit 14).

Both native CLI routes use scale 1, viewports of 1–2048 per axis, and two
distinct inventoried TTF files selected by `--regular-font` and `--bold-font`.
Follow the capture adapter's input limits below, not the general parser scale
range or the limits of a direct ABI caller.

- **v1 inspection:** replace `/abs/fixtures` with the absolute path to
  [the actual fixture directory](fixtures/). Use a new output directory whose
  parent already exists. An empty inventory does not certify self-containment.

  ```sh
  aether_visual_compare inspect --html /abs/fixtures/solid_text.html \
    --resource-root /abs/fixtures --manifest /abs/fixtures/resources-empty.json \
    --out /abs/new-inspect --viewport 480x320 --scale 1
  ```

- **v2 LTR capture:** see the [profile 2 command](#opt-in-public-native-profile-capture-report2-artifacts2)
  for `profile2-static-controls.html` and its two inventoried fonts from
  [the native resources manifest](fixtures/native/resources.json).
- **v3 B0 source capture:** see [the B0 source guide](B0_SOURCE.md) for the
  command using a prepared input directory. The
  [B0 check script](scripts/check_b0_source.py) shows how the page, versioned
  fonts and byte inventory are prepared. B0 source is a backend, not profile 3.

The tool publishes the marker last. A `complete` marker does not imply exit 0,
and a PNG alone does not imply success. See the
[v1 marker contract](#v1-candidate-reports-and-commit-marker) and the native
artifact contracts below. Check the result's version, scope,
identity, status, exit code, and artifact sizes and hashes. All three versions
reconstruct the result by scope and compare regenerated JSON, log and marker
byte for byte. For a successful capture, require exit 0 and use the verifier
with the PNG. v3 uses the closed B0 report model and additionally checks the
success PNG structure via `valid_b0_png`; see the
[v3 report and artifact contract](#opt-in-b0-source-report3-and-artifacts3).

Capture is not comparison against an independent browser reference, fixture
coverage, focus/hover/scroll validation, or multi-DPI validation. The B0 C11
oracle shares the renderer and checks transport and encoding, not independent
visual parity.

## v1 contract inspection and legacy capture

The source includes six opt-in contract-test executables. Their CMake option
`AETHER_VISUAL_COMPARE_BUILD_CONTRACT_TESTS` defaults to `OFF`; enabling it only
adds build targets. Configuration/build do not register or launch tests. Source,
compilation, test execution and visual validation are separate milestones.

### v1 command line

- `--help` and `--version` are standalone informational commands without file I/O.
- `inspect --html PATH --resource-root PATH --manifest PATH --out PATH --viewport WIDTHxHEIGHT --scale SCALE`
- `capture` accepts exactly the same options as `inspect`.

All six options are required, each exactly once. Unknown options, duplicates,
missing values, invalid paths and invalid numeric syntax exit with code 2 and a
sanitized stderr message before file access. No implicit command, abbreviations,
network flag or permissive partial-capture mode exists. CLI file paths must be
absolute portable local paths, using forward slashes. Width and height are
unsigned decimal integers from 1 through 16384. Scale is exactly `1`, `1.25`,
`1.5` or `2`. Requested physical dimensions use half-up rounding of CSS size
multiplied by scale and cannot exceed 32768. These are requested dimensions;
effective dimensions remain unavailable.

`inspect` checks bytes, a manifest and listed resources. It does not parse HTML,
CSS, SVG or embedded data, discover references, resolve imports, decode images,
load fonts or prove that a manifest lists everything needed by a page. An empty
manifest does not prove self-containment. Success means only that the requested
contract inspection completed and its reports were committed.

`capture` validates arguments and prepares a fresh permitted output directory,
then reports `NOT_IMPLEMENTED`, normally exit 11. It does not open HTML, manifest
or resource inputs, check their existence, or initialize engines. Input sizes
and hashes are null, and input inspection stages remain `not_run`. Cancellation,
output I/O and internal failures can take precedence over exit 11.

### v1 resource manifest and file policy

`schema/resources-v1.schema.json` defines `aether.resources/1`. Root keys are
exactly `schema_version` and `entries`. Each of at most 1024 entries has exactly
`path`, `mime`, `size_bytes`, `sha256` and `role`. Roles are stylesheet, image,
font and other. MIME values are text/css, image/png, image/jpeg, image/gif,
image/svg+xml, font/ttf, font/otf, font/woff, font/woff2 and
application/octet-stream. A MIME is an inventory label, not a decoding promise.
Hashes are lowercase hexadecimal SHA-256 of all file bytes. Paths and keys must
be unique. SHA-256 follows the algorithm in NIST FIPS 180-4; its source tests
include standard known-answer vectors and chunked updates.

JSON must be valid UTF-8 with no comments, trailing content, duplicate object
keys, invalid Unicode or incomplete surrogate escapes. Parsing is bounded by
1 MiB per manifest, depth 8 and 4096 decoded UTF-8 bytes per string. Resource
sizes are nonnegative integer literals, at most 16 MiB each and 64 MiB in total.
The HTML limit is 2 MiB. Limits are checked before opening and while reading
bounded blocks, with cancellation checks between blocks. A matching declared
size does not replace the streaming limit. HTML must be valid UTF-8.

Resource paths have nonempty ASCII `[A-Za-z0-9_.-]` segments separated by `/`.
Dot segments, trailing dots/spaces, Windows device basenames (also with an
extension), colons, backslashes, percent escapes, absolute paths, drive paths,
UNC and URI forms are rejected. The explicit resource root must be absolute
and existing. HTML and manifest must be contained in its canonical path.
Inspected ancestors from the filesystem root and all path components are
checked with `symlink_status`: directory ancestors, regular file inputs and no
symlinks. Uncertain type, containment or permissions fail closed. Special files,
including FIFOs and devices, are not opened. Denied reads yield INPUT_UNREADABLE
without a retry or permission escalation.

This policy is for stable, user-controlled files. `std::filesystem` checks do
**not** prevent concurrent replacement or guarantee detection of every platform
reparse mechanism. `filesystem_race_hardening=not_implemented` is explicit. The
inspection is not a sandbox for adversarial content or a future capture engine.

### v1 reports, states and exit codes

`schema/report-v1.schema.json` defines the closed report and its
`$defs/artifactMarker` defines the commit marker. `report.json` is UTF-8/LF in a
fixed field order, with finite numeric values only. `report.log` is a readable
summary of the same result, not an independent result schema. Unknown schema
versions must not be interpreted heuristically. Input paths and contents are
never copied to reports: the input label is `input.html`; resource labels are
`r0001` through `r1024`. Errors and stage reasons use only closed sanitized
codes. Exceptions are not serialized.

The fixed stage order is arguments, output_prepare, input_read, manifest_parse,
resource_validation, aether_capture, webview2_capture, comparison, coverage,
output_commit. Stage states are not_run, passed, failed, blocked,
not_implemented or cancelled. After an inspection failure, subsequent inspection
stages stay not_run; output closure may still run. Engines always expose
implementation_status=not_implemented, runtime_version=null,
capture_status=not_run, content_status=not_evaluated and metrics=null.
Comparison is not_run with null metrics. Coverage is not_evaluated with null
expected/evaluated counts. No fixture metadata is promoted to evaluated coverage.
References and font availability are not_evaluated; decoding is not_implemented.
Only the host's optional steady-clock inspection duration is recorded.

Exit codes are:

| Code | Meaning |
| --- | --- |
| 0 | Requested contract scope complete, subject to matching marker |
| 2 | Invalid arguments, without file I/O or reports |
| 3 | Dependency/ABI/platform; reserved, not evaluated here |
| 4 | Invalid, missing or unreadable input, manifest or resource |
| 5 | Unsupported render operation; reserved |
| 6 | Navigation/readiness timeout; reserved |
| 7 | Render/capture failure; reserved |
| 8 | Comparison failure; reserved |
| 9 | Coverage incomplete; reserved |
| 10 | Explicit permission/capability policy block |
| 11 | Not implemented |
| 12 | Cancelled |
| 13 | Output I/O failure |
| 14 | Internal failure |

Priority is 13, 14, 10, 12, 2, 3, 4, 5, 6, 7, 8, 9, 11, 0. The first discovered
error at the highest priority is primary. The error list preserves discovery
order and removes identical `(code, stage, resource_label, detail_code)` tuples.
Reserved engine codes do not mean that any engine operation has been run.

### v1 candidate reports and commit marker

The output directory must not exist, and its immediate parent must already
exist. All existing parent ancestors must be non-symlink directories. The tool
creates only that final directory, never missing ancestors; existing outputs are
not reused, deleted or cleaned. An output failure has no automatic fallback
location. A partial directory may remain.

The output protocol writes, flushes and closes `report.log.tmp` and
`report.json.tmp`, checking each operation, then promotes each report separately.
It hashes the closed final report bytes. Only after both reports are ready does
it write, flush, close and promote `manifest.json.tmp` to `manifest.json`.
The marker rename is the final filesystem operation of the publication protocol.
The marker has schema `aether.visual-compare.artifacts/1`, commit_state=complete,
run_id, requested_scope, overall_status, exit_code, and exactly the `report.log`
and `report.json` artifacts with relative name, byte size and hash. It does not
hash itself. The report's own artifacts array is empty, avoiding hash cycles.

Every report says `commit.state=requires_marker`. Temporary files and promoted
reports are candidates until the marker is validated. Consumers must reject a
missing, incomplete or inconsistent marker, and recheck both report hashes,
sizes, run ID, schema, scope and overall result. A candidate may contain
`overall.status=passed` yet provide **no valid success evidence** without its
matching marker. A marker's `complete` says the reports are committed, not that
capture or inspection succeeded.

On an output failure, stderr and exit 13 are authoritative. There is no promise
to rewrite an already promoted candidate, repair a failed commit or produce a
valid marker after a failed write. This is neither atomic publication of the
whole file set nor a guarantee of power-loss durability. Consumers always
revalidate content.

SIGINT only sets a `sig_atomic_t` flag; its handler performs no I/O. Cancellation
is sampled between phases/blocks. The last sample, immediately before report
serialization, freezes the reported result. Cancellation before that boundary
is reported as cancelled when possible. After it, the fixed result is published
or fails without a valid marker; a later signal cannot revoke a completed
result. Forceful process termination may leave no report. Tests inject a token
rather than send signals. No console-window handler is installed.

### v1 notes on future visual comparison

The v1 capture interfaces describe request generation, cancellation, approved assets
and explicit pixel-buffer ownership. They do not instantiate an adapter or
claim runtime lifecycle correctness. A future implementation must reject stale
generations and validate that captured pixels really exist. Host callbacks,
stream lifetimes and platform shutdown need independent implementation/testing.

The future WebView2 reference route requires Windows, suitable Aether and
platform SDKs, WebView2 Runtime/loader, system libraries and an explicitly
identified C++ toolchain/architecture. Depending on linkage, a Visual C++
Redistributable may be needed. These are not requirements for the current
installed-package native adapters. Avoiding .NET does not mean a self-contained
executable; CRT linkage is not changed or chosen by this increment. Invisible
capture and fresh raster pixels from the reference engine, validated SVG/text
rendering, comparison and full fixture coverage remain future work for that
route. The public flexbox fixture's declared 403 cases are provenance, not a
result. No claim of visual validation follows from compiling these contracts.

## Experimental command preparation (internal version 1)

`AETHER_VISUAL_COMPARE_BUILD_PREPARATION_TESTS` defaults to OFF. When enabled it
builds a separate preparation library and three synthetic test executables, with
no automatic execution. The public ABI header from this checkout is an explicit
compile dependency for the library and tests; no Aether core library is linked.
The CLI does not depend on this library. This is source for preparation, not a
raster backend, ABI runtime validation, image capture or measured engine work.

`AetherApi` is an injected table of six function pointers typed from the real
header, with no defaults or symbol-loader implementation. Version must exactly
match `AETHER_ABI_VERSION_CURRENT`, DISPLAY_LIST capability must be present, and
the command size must match `sizeof(aether_paint_command_t)` before count/get.
The provider and list must be trusted, alive, stable and synchronized throughout
copying. ABI callbacks must not throw, including free. A successful get arms a
same-provider RAII release; a failed get is not freed. No list ownership is taken.
Bounded scans require legitimately readable memory through NUL or the entire
scan bound; they do not make arbitrary pointers safe. A null text pointer is
rejected before scanning.

The supported snapshot/preparation tags are fill rounded rectangle, stroke
rounded rectangle, text, push/pop clip, push/pop transform and begin/end paint
chunk. All ten other known tags return UNSUPPORTED_TAG without adapter reads of
their payload; unrecognized tags return UNKNOWN_TAG. Provider-side free remains
the provider's responsibility even for rejected acquired commands. Neither error
diagnoses core corruption. Chunks are metadata and text is not measured or drawn.

Snapshots own values and UTF-8 strings. Preparation revalidates even manually
constructed or modified snapshots: at most 65,536 commands, 256 total active
transform/clip/chunk scopes, 65,536 text bytes per command excluding NUL, and
8 MiB aggregate text plus family bytes excluding NUL. ABI text scans inspect at
most 65,537 bytes; family must terminate within 64 bytes. Owned strings must not
contain NUL; family has at most 63 bytes. Empty text is allowed. Every used float
must be finite, dimensions/radii/stroke nonnegative, RGBA in [0,1], weight 1..1000,
alignment one of the six header values and wrap exactly false/true. Positive
font size and nonempty family are adapter policies, not core guarantees; zero
size may be legitimate invisible text from the core but is rejected here with
INVALID_PAYLOAD. These choices do not promise support for all core text commands.

Transform composition is row-vector local * ancestor, computed in double and
checked for finite float range before narrowing. It does not promise bitwise
agreement with float-only renderers. Singular and reflected transforms are legal;
there is no inversion. Clip push events retain local geometry, all eight radii,
the entry matrix and entry transform depth. Geometry is not replaced by an AABB.
The three stacks are independent. Transform pop rejects active clips entered at
or within that transform; clip pop may close an outer clip while an inner
transform remains. Chunk IDs must be positive and paired, not globally unique.
Unclosed scopes are errors; no automatic repair is performed.

`PreparedFrame` can only be created by successful full preflight, owns its event
values, and exposes const access only. A prepared event records the command,
current matrix and transform depth after the stack operation (at clip push these
are the entry matrix/depth). There are zero sink calls during preflight, including
late failure. Replay emits events in source order and never reads the ABI again.
A sink receives a reference valid for that callback only and must copy if it
retains the event. A false result or non-allocation exception becomes SINK_FAILED;
`std::bad_alloc` becomes OUT_OF_MEMORY. Replay may leave partial sink effects on
failure or cancellation: preflight transactionality does not promise rollback.
Errors contain only code and optional index/numeric tag, requiring no allocation.
Allocation failures in copying/preflight also return OUT_OF_MEMORY, without
exposing a partial snapshot/frame.

Cancellation callbacks are `noexcept` and sampled at entry, before each
command/event, and before successful return, including empty operations. Copying
also checks after each successful acquisition under its release guard. There is
no interruption inside a synchronous ABI call. Inputs must not be mutated from
callbacks or concurrently; no locking/threading is supplied. A callback violating
its no-throw ABI/cancellation/clock contract is outside the supported contract.

`PreparationMetrics` is independent bookkeeping, not automatic instrumentation or
serialization. A caller explicitly begins/finishes snapshot_copy then preflight,
with preflight allowed only after successful copy. Its injected `Clock` is
`noexcept`, returns optional nonnegative monotonic int64 nanoseconds, and has no
real default implementation. Valid begin/finish each sample exactly once;
invalid transitions neither consume clock samples nor replace previous results.
No destructor finalization occurs. Missing or invalid endpoints leave duration
absent without changing functional success/failure/cancellation; missing endpoints
take precedence over invalid endpoints. Equal valid times yield measured zero;
not_run slots never invent zero. Only adapter copy/preflight may use these slots,
not replay, layout, drawing, image encoding, GPU or process metrics. Synthetic
clock samples in tests demonstrate arithmetic only.

This experimental preparation path does not capture an image. Legacy capture
without a backend still reports `NOT_IMPLEMENTED` in report/1, with its engine
null/`not_run` values unchanged; that status does not describe the opt-in
native routes below. No snapshot or sink trace is an image; preparation does
not establish fixture, SVG/text, raster or visual-comparison coverage.

## Opt-in public native profile capture (report/2, artifacts/2)

Legacy invocation without `--backend` retains report/1 and `capture` exit 11,
without reading inputs or creating a PNG. `inspect` retains report/1 and rejects
native-only flags. No browser fallback or automatic build/test/CI execution is added.

Configure this standalone consumer with an **installed** package:

```sh
cmake -S tests/visual_compare -B /absolute/new-build \
  -DAETHER_VISUAL_COMPARE_NATIVE_HTML_LTR=ON \
  -DAETHER_VISUAL_COMPARE_BUILD_CONTRACT_TESTS=ON \
  -DCMAKE_PREFIX_PATH=/absolute/installed-prefix
cmake --build /absolute/new-build
/absolute/new-build/aether_visual_compare capture \
  --html /absolute/fixtures/native/profile2-static-controls.html \
  --resource-root /absolute/fixtures/native \
  --manifest /absolute/fixtures/native/resources.json \
  --out /absolute/new-output --viewport 480x320 --scale 1 \
  --backend native-html-ltr --profile 2 \
  --regular-font fonts/DejaVuSans.ttf --bold-font fonts/DejaVuSans-Bold.ttf
```

`AETHER_VISUAL_COMPARE_NATIVE_HTML_LTR` defaults OFF. Explicit native invocation
in that build returns NOT_IMPLEMENTED with report/2, never another renderer.
All four native options are mandatory together, accepted only for capture.
Font selection uses distinct portable relative paths, not filename/order inference.
Both must be inventoried `font/ttf` with role `font`. Missing/empty/duplicate
selection is `NATIVE_FONT_SELECTION`; any extra/unconsumed or incompatible asset
is `NATIVE_RESOURCE_UNSUPPORTED`. Actual TTF decoding remains in the core.

Inspection optionally transfers owning snapshots of HTML and verified resources.
Rendering never reopens input files. Report hashes identify those exact bytes.
Containment, link refusal, sanitized errors and cancellation checks are retained;
this is not race-free filesystem sandboxing. HTML is limited before/during reading
to 65536 bytes (over-limit read is INPUT_UNREADABLE); assets total at most 16 MiB.
Native scale is 1, 1.25, 1.5 or 2 (scale_quarters 4, 5, 6 or 8). Viewport is CSS 1..2048 per axis; physical pixels are half-up(CSS x quarters / 4), capped at 2048 per axis for native-html-ltr and at 8192 per axis / 64 MiB per frame for native-b0-source. Font-size, line-height and border radius round half-up to integers in the flat projection and the inventory when the scale is fractional; other lengths stay float. No image rescaling occurs.
Frame buffers, encoded PNG and library temporaries can coexist; the per-frame
limit is not a total-process-memory promise.

The adapter calls only installed public `aether/aether.h` symbols. It checks ABI
version/capabilities and struct sizes, creates and destroys the surface on the
calling thread, and verifies queried/copied BGRA8 metadata and sequence. The
manifest parser's older preparation include dependency is unchanged and is not
renderer access. The synchronous ABI cannot be interrupted: cancellation is
sampled before and after rendering/copy/encoding; cancelled pixels are discarded.

Public status maps to closed `NATIVE_INVALID_ARGUMENT` (exit 2),
`NATIVE_UNSUPPORTED` (10), `NATIVE_LIMIT_EXCEEDED` (8), and
`NATIVE_OUT_OF_MEMORY`/`NATIVE_INTERNAL` (14). ABI/frame mismatches also use 14;
resource selection/type uses 6. Existing input (4), cancellation (12), and output
publication (13) precedence remains. Reports preserve the actual public status
when available; no HTML line/column is invented.

The original dependency-free encoder emits RGBA8 PNG with stored DEFLATE blocks,
not compressed-size optimization. For each premultiplied channel c and alpha a,
straight channel = `min(255,(c*255+a/2)/a)`; a=0 gives RGB=0. See
`src/NATIVE_PNG.md`. This is file encoding, not a host renderer.

Native report/2's scope is `native_profile_capture`. Exit 0 certifies only this
capture, not pixel parity, general CSS/HTML, functional login or completed audit
stages. Comparison/WebView2/coverage remain unexecuted. Profile 1 mask 3 and
profile 2 mask 15 are published; profile 1's absent bits do not certify interaction
or accessibility. Both profiles remain noninteractive here. Fonts and input/output
hashes, effective viewport, ABI/runtime identity and frame sequence are explicit.
The runtime version identifies ABI version, not a Git commit or loaded file path.
For deployment provenance, record the relocated installed DSO's hash and loader
resolution alongside the run (for example `ldd` on Linux); do not infer provenance
from a version number alone.

The output directory must be new. PNG and reports are written, flushed, closed,
read back and hash-checked before publishing `manifest.json` last. artifacts/2
binds run_id, scope, status, exit code, artifact names, sizes and SHA-256. A PNG by
itself is not acceptance. `verify_committed(marker,json,log,png)` verifies native
success; the three-argument API still verifies historical v1. Each invocation has
a fresh run_id; frame sequence is 1 in this synchronous one-shot adapter. There is
no asynchronous generation or stale worker acceptance. Cancellation sampled at
commit removes successful capture from the accepted report; leftover candidates
are not accepted. A publication failure leaves no trustworthy committed set.

Manual validation (output directories must not exist except PNG test directory):

```sh
/absolute/new-build/aether_visual_compare_test_native_capture \
  /absolute/fixtures/native /absolute/existing-png-test-dir
python3 scripts/check_native_png.py /absolute/installed/lib/libaether_core.so \
  /absolute/fixtures/native /absolute/existing-png-test-dir
python3 scripts/check_native_cli.py /absolute/new-build/aether_visual_compare \
  /absolute/fixtures /absolute/new-integration-output
```

The PNG oracle needs Pillow and independently calls the public ABI through ctypes;
it compares all decoded pixels, including transparent and fractional-alpha samples.
The CLI matrix uses Python's standard library. Run the six legacy contract tests,
four optional preparation tests, the installed-package gate documented in
`native/README.md`, and native surface/HTML/static-controls regressions as well.
Do not reinterpret original solid_text or flexbox rejection as rendered pages.
Independent D must rebuild and inspect actual PNG pixels before publication.

## Opt-in B0 source report/3 and artifacts/3

`capture --backend native-b0-source --regular-font INVENTORY_PATH --bold-font
INVENTORY_PATH` uses the independent installed B0 source ABI. `--profile` is
forbidden. The six original input/output options remain mandatory. This is
capture only; the existing native build option enables both public ABI adapters.
Backend-disabled requests produce exit 11 / NOT_IMPLEMENTED, never fallback.
The scope is `native_b0_source_capture`, tool implementation `native-b0-source`,
version `0.3.0-b0-source`. Report/1 and report/2 serialization is unchanged.

The v3 report adds `b0_source_capture` (not `native_capture`). Its `metadata` is
null before ABI discovery, otherwise contains `abi_version`, `source_version`,
`runtime_version`, nullable `public_status`, nullable `diagnostic`, frame width,
height, stride, sequence, B0 `capabilities`, and the two consumed font hashes.
`public_status` is null until an actual status-returning ABI call. Diagnostics
contain numeric status/stage/reason and nullable node_ordinal, command_index and
source_byte_offset; UINT64_MAX is represented as null. An unavailable, unchanged
or malformed diagnostic is not promoted into authentic diagnostic evidence.
There are no invented line/column positions, HTML strings or private paths.
Copy/destroy errors carry status with no diagnostic. Pre-ABI failures do not
invent a public status. All required capability bits (1|2|4) must be present;
future bits are permitted, and no LTR profile limitations are used.

Error exits follow the existing native vocabulary: invalid arguments/parse 2,
resource/selection 6, limit 8, unsupported 10, disabled 11, cancellation 12,
publication I/O 13, ABI/frame/internal/allocation failure 14. Successful frames
require sequence 1, source version 1, bounded 2048x2048 DPI-1 RGBA PNG; the
verifier validates the encoder's canonical stored-DEFLATE PNG structure, CRC,
Adler32, dimensions and scanline lengths before accepting a success set.

Artifacts/3 follows manifest-last publication and binds report, log and PNG
hashes, sizes, run_id, schema and scope. The verifier restores the closed v3
model and requires exact canonical reserialization of report/log/manifest;
unknown fields, version/scope mixing, altered diagnostics and artifacts reject.
Only the successful capture includes `aether.png`. Committed failure reports
are not successful capture sets. Cancellation before commit removes the PNG
from the report; synchronous ABI work is not internally interruptible.
Comparison, browser parity, general CSS/typography, interaction and accessibility
remain unexecuted/not evaluated. Filesystem checks are not race-proof sandboxing.
