using System.Diagnostics;
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Serialization;
using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Dom;
using AetherUI.Events;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Runtime;
using AetherUI.Windows.Graphics;
using Vortice.Direct3D;

namespace AetherUI.Validator.VisCapture;

/// <summary>
/// VIS-01 capture tool. One call renders one HTML file at an exact viewport through the .NET binding
/// (Direct2D, WARP, offscreen) and dumps engine geometry. stdout is always one JSON line.
/// Exit codes: 0 ok, 2 bad arguments, 3 render did not settle, 4 internal error, 5 ABI mismatch or native DLL load failure.
/// </summary>
internal static class Program
{
    private const int FixedGrid = 5;
    private static readonly JsonSerializerOptions Json = new() { DefaultIgnoreCondition = JsonIgnoreCondition.Never, WriteIndented = false };

    [STAThread]
    private static int Main(string[] args)
    {
        try
        {
            var o = Options.Parse(args);
            if (o is null) return Fail(2, "usage: VisCapture --print-abi | --html <file> --width <px> --height <px> --out-png <file> --out-json <file> [--dpr 1] [--driver warp] | --html <file> --width <px> --height <px> --out-png <file> --dump-tree <file> [--scroll-steps <target>=<y1>,<y2>..]");
            var abi = CheckAbi();
            if (abi is not null) return Fail(5, abi, Abi());
            if (o.PrintAbi)
            {
                Console.WriteLine(JsonSerializer.Serialize(new { ok = true, abi = Abi() }, Json));
                return 0;
            }
            return Capture(o);
        }
        catch (Exception ex) when (ex is DllNotFoundException or BadImageFormatException or EntryPointNotFoundException
                                   || (ex is TypeInitializationException t && t.InnerException is DllNotFoundException or BadImageFormatException))
        {
            return Fail(5, "native library load failure: " + ex.Message, Abi());
        }
        catch (Exception ex)
        {
            return Fail(4, ex.GetType().Name + ": " + ex.Message);
        }
    }

    private static string? CheckAbi()
    {
        try { NativeAbiContract.EnsureCompatible(); return null; }
        catch (InvalidOperationException ex) { return ex.Message; }
        catch (PlatformNotSupportedException ex) { return ex.Message; }
        catch (Exception ex) when (ex is DllNotFoundException or BadImageFormatException or EntryPointNotFoundException)
        { return "native library load failure: " + ex.Message; }
    }

    private static object Abi()
    {
        string? module = null;
        try
        {
            foreach (ProcessModule m in Process.GetCurrentProcess().Modules)
                if (m.ModuleName.Equals("aether_core.dll", StringComparison.OrdinalIgnoreCase)) { module = m.FileName; break; }
        }
        catch (Exception) { /* informational only */ }
        return new { expected = NativeAbiContract.ExpectedVersionText, expectedHex = $"0x{NativeAbiContract.ExpectedVersion:X8}", module };
    }

    private static int Fail(int code, string message, object? abi = null)
    {
        Console.WriteLine(JsonSerializer.Serialize(new { ok = false, code, error = message, abi }, Json));
        return code;
    }

    // SCROLL-GUTTER: set by Capture for "scrollbars":"classic" fixtures (changes how client metrics are derived).
    private static bool ClassicScrollbars;

    private static float ViewportGutter(UiDocumentHost host, ElementNode body)
    {
        var bar = host.GetScrollbarGeometry(body);
        return bar.VerticalVisible ? bar.VerticalTrack.Width : 0f;
    }

    // Space the layout reserved between the border and the padding (bars and mirrored gutters): content box edge minus the
    // padding. Padding other than px is not resolved here (the classic fixtures use px paddings).
    internal static (float Width, float Height) ClientGutter(LayoutBox box)
    {
        static float Px(CssLength length) => length.Unit == CssUnit.Pixels ? length.Value : 0f;
        var pad = box.Style.Padding;
        var pb = box.PaddingBox; var cb = box.ContentBox;
        var width = (cb.X - pb.X - Px(pad.Left)) + (pb.Right - cb.Right - Px(pad.Right));
        var height = (cb.Y - pb.Y - Px(pad.Top)) + (pb.Bottom - cb.Bottom - Px(pad.Bottom));
        return (Math.Max(0f, width), Math.Max(0f, height));
    }

    private static int Capture(Options o)
    {
        ClassicScrollbars = o.Scrollbars;
        TreeDump.Classic = o.Scrollbars;
        var html = File.ReadAllText(o.Html);
        var w = o.Width; var h = o.Height;
        var dpiOk = HiddenWindow.TryConfigureDpi();
        using var window = new HiddenWindow(w, h);
        // DPI-01 (physical contract): --width/--height are PHYSICAL pixels; the engine scales by `dpr` through the style
        // environment, the backend draws the display list 1:1 (dpi 1). Reported geometry is divided by dpr (CSS px).
        var dpr = o.Dpr;
        TreeDump.Dpr = dpr;
        using var backend = new Direct2DRenderBackend(window.Handle, w, h, 1f, DriverType.Warp);
        var component = new AetherUI.Validator.RawHtmlFileComponent(html);
        using var host = new UiDocumentHost(component, backend, backend,
            new UiHostOptions
            {
                Width = w, Height = h, ClearColor = new ColorRgba(1, 1, 1, 1),
                // @font-face url() values in the page resolve against the HTML file's directory, like in Chrome.
                FontBasePath = Path.GetDirectoryName(Path.GetFullPath(o.Html)),
                // SCROLL-GUTTER: fixtures that run Chrome WITHOUT --hide-scrollbars compare against classic layout-taking bars.
                ClassicScrollbars = o.Scrollbars,
                // INL-01b (ABI 0.49): the per-line rectangles of plain inline elements (hasBox rows for spans, br rects)
                InlineFragments = true,
            });
        host.SetViewport(w, h, dpr);

        var frames = 0;
        string? editTargetId = null;
        do { host.Render(); frames++; } while ((host.NeedsRender || host.HasActiveTransitions) && frames < 8);
        if (host.NeedsRender || host.HasActiveTransitions) return Fail(3, $"render did not settle after {frames} frames");

        // TEXT-EDIT P1: "--edit <id> [--edit-ops S:a,b;T:text;B:n;D:n]" focuses a text control and replays what a user does through the host
        // (S = setSelectionRange, T = typed text, B = Backspace presses, D = Delete presses), like the fixture's "edit" key does in Chrome through focus()
        // + setSelectionRange / execCommand. The caret stays visible (no blink interval is set on this host).
        if (o.Edit is not null)
        {
            var editDocument = host.Document ?? throw new InvalidOperationException("no document after render");
            var editTarget = ResolveTarget(editDocument, o.Edit) ?? throw new InvalidOperationException("edit target not found: " + o.Edit);
            if (!host.FocusElement(editTarget)) throw new InvalidOperationException("edit target cannot take the focus: " + o.Edit);
            foreach (var op in (o.EditOps ?? string.Empty).Split(';', StringSplitOptions.RemoveEmptyEntries))
            {
                var value = op[2..];
                switch (op[0])
                {
                    case 'S':
                        var range = value.Split(',');
                        host.SetTextSelection(int.Parse(range[0], CultureInfo.InvariantCulture), int.Parse(range[1], CultureInfo.InvariantCulture));
                        break;
                    case 'T': host.TextInput(value); break;
                    case 'B': for (var i = int.Parse(value, CultureInfo.InvariantCulture); i > 0; i--) host.KeyPressed(UiKey.Backspace); break;
                    case 'D': for (var i = int.Parse(value, CultureInfo.InvariantCulture); i > 0; i--) host.KeyPressed(UiKey.Delete); break;
                    default: throw new InvalidOperationException("unknown edit operation: " + op);
                }
            }
            do { host.Render(); frames++; } while ((host.NeedsRender || host.HasActiveTransitions) && frames < 24);
            if (host.NeedsRender || host.HasActiveTransitions) return Fail(3, $"render did not settle after the edit setup ({frames} frames)");
            editTargetId = o.Edit;
        }

        // P0-11: programmatic scroll offsets ("id=x,y;id=x,y", applied in order, outer containers first), then settle again so the
        // frame is produced by the host's incremental scroll render path.
        if (o.Scroll is not null)
        {
            var document = host.Document ?? throw new InvalidOperationException("no document after render");
            foreach (var entry in o.Scroll.Split(';', StringSplitOptions.RemoveEmptyEntries))
            {
                var eq = entry.IndexOf('=');
                var xy = entry[(eq + 1)..].Split(',');
                var target = ResolveTarget(document, entry[..eq]) ?? throw new InvalidOperationException("scroll target not found: " + entry[..eq]);
                host.SetScrollOffset(target, new ScrollOffset(
                    float.Parse(xy[0], CultureInfo.InvariantCulture) * dpr, float.Parse(xy[1], CultureInfo.InvariantCulture) * dpr));
                do { host.Render(); frames++; } while ((host.NeedsRender || host.HasActiveTransitions) && frames < 24);
            }
            if (host.NeedsRender || host.HasActiveTransitions) return Fail(3, $"render did not settle after scrolling ({frames} frames)");
        }

        backend.BeginDiagnosticCapture(new CaptureRequest(1, w, h, 1f));
        host.Render();
        var frame = backend.TakeDiagnosticCapture(1);
        if (frame.PixelWidth != w || frame.PixelHeight != h) return Fail(4, $"captured {frame.PixelWidth}x{frame.PixelHeight}, expected {w}x{h}");
        PngWriter.Write(o.OutPng, PngWriter.ToRgba(frame.BgraPremultiplied, w, h, frame.RowStride), w, h);

        var layout = host.Layout ?? throw new InvalidOperationException("no layout after render");
        var doc = host.Document ?? throw new InvalidOperationException("no document after render");
        if (o.DumpTree is not null) return DumpTreeMode(o, host, backend, layout, doc, w, h, frames);
        var body = doc.Body ?? throw new InvalidOperationException("document has no body");

        var elements = new List<object>();
        var keys = new Dictionary<ElementNode, string>();
        var scrollbars = new List<object>();
        Walk(host, body, "body", layout, elements, keys, scrollbars, 0f, 0f, dpr);

        var text = new List<object>();
        foreach (var box in layout.Root.DescendantsAndSelf())
        {
            if (box.Kind != LayoutBoxKind.Text || box.Text is null) continue;
            if (!keys.TryGetValue(box.Element, out var owner)) continue;
            var b = box.BorderBox;
            var (tx, ty) = ScrollShift(host, layout, box.Element, includeSelf: true);
            text.Add(new { owner, text = box.Text, x = (b.X - tx) / dpr, y = (b.Y - ty) / dpr, w = b.Width / dpr, h = b.Height / dpr });
        }

        var hits = new List<object>();
        var hitsNative = new List<object>();
        var points = new List<(float X, float Y)>();
        var lw = w / dpr; var lh = h / dpr;   // logical (CSS) viewport; hit points are CSS px like Chrome's
        for (var iy = 0; iy < FixedGrid; iy++)
            for (var ix = 0; ix < FixedGrid; ix++)
                // integer points; the harness skips points within 1 px of a box edge (engine HitTest is edge-inclusive, Chrome is half-open and fuzzy at fractions)
                points.Add((MathF.Floor(lw * (ix * 2 + 1) / (FixedGrid * 2f)), MathF.Floor(lh * (iy * 2 + 1) / (FixedGrid * 2f))));
        if (o.Points is not null)
            foreach (var pair in o.Points.Split(';', StringSplitOptions.RemoveEmptyEntries))
            {
                var xy = pair.Split(',');
                points.Add((float.Parse(xy[0], CultureInfo.InvariantCulture), float.Parse(xy[1], CultureInfo.InvariantCulture)));
            }
        foreach (var (x, y) in points)
        {
            // `hits`: the managed LayoutResult.HitTest (no clip, no scroll offsets; what every pre-P0-11 fixture is tuned to).
            var hit = layout.HitTest(new PointF(x * dpr, y * dpr));
            hits.Add(new { x, y, key = hit is not null && keys.TryGetValue(hit, out var k) ? k : "html" });
            // `hitsNative`: the host's real pointer hit test (native, clip- and scroll-aware); gated only by fixtures with "hit": "native".
            var nativeHit = host.ElementFromPoint(new PointF(x * dpr, y * dpr));
            hitsNative.Add(new { x, y, key = nativeHit is not null && keys.TryGetValue(nativeHit, out var nk) ? nk : "html" });
        }

        // document scroll size: the viewport root (body) base is the viewport height; Chrome's documentElement.scrollHeight is max(viewport, content)
        var rootBox = layout.FindPrimaryBox(body);
        var docSize = new
        {
            // classic model: the viewport bar takes part of the viewport (documentElement.clientWidth = innerWidth - bar)
            sw = Math.Max(lw - (ClassicScrollbars ? ViewportGutter(host, body) / dpr : 0f), ((rootBox?.PaddingBox.Width ?? w) + (rootBox?.ScrollableOverflowX ?? 0f)) / dpr),
            sh = Math.Max(lh, lh + (rootBox?.ScrollableOverflowY ?? 0f) / dpr),
        };

        var abi = Abi();
        File.WriteAllText(o.OutJson, JsonSerializer.Serialize(new
        {
            ok = true, width = w, height = h, dpr, dpiAwarenessSet = dpiOk, frames, abi,
            overflowX = layout.ViewportOverflowX.ToString(), overflowY = layout.ViewportOverflowY.ToString(),
            elements, text, hits, hitsNative, doc = docSize, scrollbars,
            // TEXT-EDIT P1: the focused control's horizontal scroll (CSS px) and selection (min, max), only for fixtures with an "edit" key.
            edit = editTargetId is null || host.GetTextSelection() is not { } sel ? null
                : new { id = editTargetId, sl = host.TextScrollOffset / dpr, ss = Math.Min(sel.Anchor, sel.Focus), se = Math.Max(sel.Anchor, sel.Focus) },
        }, Json));
        Console.WriteLine(JsonSerializer.Serialize(new { ok = true, width = w, height = h, elements = elements.Count, text = text.Count, abi }, Json));
        return 0;
    }

    // GOLDEN-01: a scroll target is an element id, or "tag:<name>" for the first element with that tag.
    private static ElementNode? ResolveTarget(DocumentNode document, string name) =>
        name.StartsWith("tag:", StringComparison.Ordinal) ? document.GetElementsByTagName(name[4..]).FirstOrDefault() : document.GetElementById(name);

    internal static string DisplayNameOf(DisplayKind d) => DisplayName(d);

    // Horizontal corner radius as Chrome prints it ("Npx" in CSS px, or "N%"); anything else (em/calc) is printed as its pixel term.
    private static string RadiusText(CssLength l, float dpr) => l.Unit == CssUnit.Percent
        ? FormattableString.Invariant($"{Math.Round(l.Value, 2)}%")
        : FormattableString.Invariant($"{Math.Round(l.Value / dpr, 2)}px");

    // GOLDEN-01 `--dump-tree`: write the full element tree (Chrome document order) after the first capture, then optionally render the
    // successive scroll positions of one container ("--scroll-steps tag:main=420,840") into <out-png stem>.step<k>.png.
    private static int DumpTreeMode(Options o, UiDocumentHost host, Direct2DRenderBackend backend, LayoutResult layout, DocumentNode doc,
                                    int w, int h, int frames)
    {
        var (tree, count) = TreeDump.Build(host, layout, doc);
        var abi = Abi();
        File.WriteAllText(o.DumpTree!, JsonSerializer.Serialize(new { ok = true, width = w, height = h, dpr = o.Dpr, frames, abi, tree }, Json));
        var steps = 0;
        if (o.ScrollSteps is not null)
        {
            var eq = o.ScrollSteps.IndexOf('=');
            var target = ResolveTarget(doc, o.ScrollSteps[..eq]);
            if (target is not null)
            {
                var stem = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(o.OutPng))!, Path.GetFileNameWithoutExtension(o.OutPng));
                foreach (var y in o.ScrollSteps[(eq + 1)..].Split(',', StringSplitOptions.RemoveEmptyEntries))
                {
                    host.SetScrollOffset(target, new ScrollOffset(0, float.Parse(y, CultureInfo.InvariantCulture) * TreeDump.Dpr));
                    var f = 0;
                    do { host.Render(); f++; } while ((host.NeedsRender || host.HasActiveTransitions) && f < 24);
                    var captureId = (long)(steps + 2);  // ids must increase monotonically; the first capture used 1
                    backend.BeginDiagnosticCapture(new CaptureRequest(captureId, w, h, 1f));
                    host.Render();
                    var frame = backend.TakeDiagnosticCapture(captureId);
                    if (frame.PixelWidth != w || frame.PixelHeight != h) return Fail(4, $"captured {frame.PixelWidth}x{frame.PixelHeight}, expected {w}x{h}");
                    steps++;
                    PngWriter.Write($"{stem}.step{steps}.png", PngWriter.ToRgba(frame.BgraPremultiplied, w, h, frame.RowStride), w, h);
                }
            }
        }
        Console.WriteLine(JsonSerializer.Serialize(new { ok = true, width = w, height = h, elements = count, steps, abi }, Json));
        return 0;
    }

    // Sum of the scroll offsets that move an element's painted box relative to its layout position: every ancestor (and the element
    // itself for its text content). Stops below a position:fixed element (fixed is not moved by ancestor scrolling; the nested
    // fixed-in-scroller escape is P0-11b).
    private static (float X, float Y) ScrollShift(UiDocumentHost host, LayoutResult layout, ElementNode element, bool includeSelf)
    {
        float x = 0, y = 0;
        for (var cur = includeSelf ? element : element.Parent as ElementNode; cur is not null; cur = cur.Parent as ElementNode)
        {
            var offset = host.GetScrollOffset(cur);
            x += offset.X; y += offset.Y;
            if (layout.FindPrimaryBox(cur)?.Style.Position == PositionKind.Fixed) break;
        }
        return (x, y);
    }

    private static void Walk(UiDocumentHost host, ElementNode e, string path, LayoutResult layout, List<object> output, Dictionary<ElementNode, string> keys,
                             List<object> scrollbars, float shiftX, float shiftY, float dpr)
    {
        var id = e.Id;
        var key = string.IsNullOrEmpty(id) ? path : "#" + id;
        var box = layout.FindPrimaryBox(e);
        var childX = shiftX; var childY = shiftY;
        if (box is null)
        {
            // INL-01b (ABI 0.49): a plain inline element has no layout box but the engine publishes one rectangle per line; the
            // union (gfx::RectF::Union fold, rect_f.cc:135-144) is its getBoundingClientRect. Registering the key also lets the text
            // lines of the element find their owner.
            var fragments = host.GetInlineFragments(e);
            var computed = fragments.Count > 0 ? host.GetComputedStyle(e) : null;
            if (computed is not null)
            {
                keys[e] = key;
                float ux = 0, uy = 0, uw = 0, uh = 0;
                foreach (var f in fragments)
                {
                    var r = f.BorderBox;
                    if (uw == 0 || uh == 0) { ux = r.X; uy = r.Y; uw = r.Width; uh = r.Height; continue; }
                    if (r.Width == 0 || r.Height == 0) continue;
                    var nx = MathF.Min(ux, r.X); var ny = MathF.Min(uy, r.Y);
                    var nr = MathF.Max(ux + uw, r.X + r.Width); var nb = MathF.Max(uy + uh, r.Y + r.Height);
                    ux = nx; uy = ny; uw = nr - nx; uh = nb - ny;
                }
                output.Add(new
                {
                    key, tag = e.TagName, x = (ux - shiftX) / dpr, y = (uy - shiftY) / dpr, w = uw / dpr, h = uh / dpr,
                    style = new
                    {
                        display = computed.Display == DisplayKind.LineBreak ? "inline" : DisplayName(computed.Display), position = computed.Position.ToString().ToLowerInvariant(),
                        overflowX = computed.OverflowX.ToString().ToLowerInvariant(), overflowY = computed.OverflowY.ToString().ToLowerInvariant(),
                        opacity = computed.Opacity, color = Rgba(computed.Color), backgroundColor = Rgba(computed.BackgroundColor),
                    },
                });
            }
        }
        if (box is not null)
        {
            keys[e] = key;
            var s = box.Style;
            // Chrome getBoundingClientRect is scroll-shifted; the engine layout box is not. A fixed box ignores ancestor scrolling.
            var (sx, sy) = s.Position == PositionKind.Fixed ? (0f, 0f) : (shiftX, shiftY);
            var b = box.BorderBox; var pb = box.PaddingBox;
            var offset = host.GetScrollOffset(e);
            if (s.Position == PositionKind.Fixed) { childX = 0; childY = 0; }
            childX += offset.X; childY += offset.Y;
            var bar = host.GetScrollbarGeometry(e);
            foreach (var (visible, rect) in new[] { (bar.HorizontalVisible, bar.HorizontalTrack), (bar.VerticalVisible, bar.VerticalTrack) })
                if (visible) scrollbars.Add(new { x = rect.X / dpr, y = rect.Y / dpr, w = rect.Width / dpr, h = rect.Height / dpr });
            if (bar.Corner.Width > 0 && bar.Corner.Height > 0) scrollbars.Add(new { x = bar.Corner.X / dpr, y = bar.Corner.Y / dpr, w = bar.Corner.Width / dpr, h = bar.Corner.Height / dpr });
            // SCROLL-GUTTER: clientWidth/Height exclude the reserved bars in the classic model (the padding box includes them),
            // including the mirrored side of `scrollbar-gutter: stable both-edges`.
            var (gutterW, gutterH) = ClassicScrollbars ? ClientGutter(box) : (0f, 0f);
            output.Add(new
            {
                key, tag = e.TagName, x = (b.X - sx) / dpr, y = (b.Y - sy) / dpr, w = b.Width / dpr, h = b.Height / dpr,
                // P0-11 scroll metrics (compared by the harness only when the Chrome side has them): scrollWidth/Height = padding box + overflow
                sw = (pb.Width - gutterW + box.ScrollableOverflowX) / dpr, sh = (pb.Height - gutterH + box.ScrollableOverflowY) / dpr,
                cw = (pb.Width - gutterW) / dpr, ch = (pb.Height - gutterH) / dpr, ox = offset.X / dpr, oy = offset.Y / dpr,
                style = new
                {
                    display = DisplayName(s.Display), position = s.Position.ToString().ToLowerInvariant(),
                    overflowX = s.OverflowX.ToString().ToLowerInvariant(), overflowY = s.OverflowY.ToString().ToLowerInvariant(),
                    opacity = s.Opacity, color = Rgba(s.Color), backgroundColor = Rgba(s.BackgroundColor),
                    // UA-C opt-in keys (compared only when the fixture lists them in "style_extra")
                    cursor = s.Cursor.ToString().ToLowerInvariant(), textAlign = s.TextAlign.ToString().ToLowerInvariant(),
                    borderTopStyle = s.BorderStyles.Top.ToString().ToLowerInvariant(),
                    borderTopLeftRadius = RadiusText(s.BorderRadii.TopLeft.Horizontal, dpr),
                },
            });
        }
        var index = 0;
        foreach (var child in e.Children)
        {
            if (child is not ElementNode ce) continue;
            Walk(host, ce, $"{path}>{ce.TagName}[{index}]", layout, output, keys, scrollbars, childX, childY, dpr);
            index++;
        }
    }

    private static string DisplayName(DisplayKind d) => d switch
    {
        DisplayKind.InlineBlock => "inline-block", DisplayKind.LineBreak => "line-break",
        DisplayKind.TableRow => "table-row", DisplayKind.TableCell => "table-cell",
        DisplayKind.ListItem => "list-item", DisplayKind.TableRowGroup => "table-row-group", DisplayKind.TableHeaderGroup => "table-header-group",
        DisplayKind.InlineFlex => "inline-flex", DisplayKind.Grid => "grid", DisplayKind.TableFooterGroup => "table-footer-group", DisplayKind.TableCaption => "table-caption",
        _ => d.ToString().ToLowerInvariant(),
    };

    // 0..255 channels (alpha 0..1) so both sides compare in Chrome's computed-colour units.
    private static double[] Rgba(ColorRgba c) =>
        [Math.Round(c.R * 255.0, 3), Math.Round(c.G * 255.0, 3), Math.Round(c.B * 255.0, 3), Math.Round(c.A, 4)];

    private sealed record Options(bool PrintAbi, string Html, int Width, int Height, string OutPng, string OutJson, float Dpr, string? Scroll = null, string? Points = null, string? DumpTree = null, string? ScrollSteps = null, bool Scrollbars = false, string? Edit = null, string? EditOps = null)
    {
        public static Options? Parse(string[] args)
        {
            string? html = null, png = null, json = null, scroll = null, points = null, dump = null, steps = null, edit = null, editOps = null; int w = 0, h = 0; float dpr = 1; var printAbi = false; var scrollbars = false;
            for (var i = 0; i < args.Length; i++)
            {
                string Next() => i + 1 < args.Length ? args[++i] : throw new ArgumentException("missing value for " + args[i]);
                switch (args[i])
                {
                    case "--print-abi": printAbi = true; break;
                    case "--html": html = Next(); break;
                    case "--width": w = int.Parse(Next(), CultureInfo.InvariantCulture); break;
                    case "--height": h = int.Parse(Next(), CultureInfo.InvariantCulture); break;
                    case "--out-png": png = Next(); break;
                    case "--out-json": json = Next(); break;
                    case "--dpr": dpr = float.Parse(Next(), CultureInfo.InvariantCulture); break;
                    case "--scroll": scroll = Next(); break;
                    case "--points": points = Next(); break;
                    case "--dump-tree": dump = Next(); break;
                    case "--scroll-steps": steps = Next(); break;
                    case "--edit": edit = Next(); break;
                    case "--edit-ops": editOps = Next(); break;
                    case "--scrollbars": scrollbars = Next().Equals("classic", StringComparison.OrdinalIgnoreCase); break;
                    case "--driver": if (!Next().Equals("warp", StringComparison.OrdinalIgnoreCase)) return null; break;
                    default: return null;
                }
            }
            if (printAbi) return new Options(true, "", 0, 0, "", "", 1);
            if (dump is not null && json is null) json = dump;  // --dump-tree replaces --out-json
            if (html is null || png is null || json is null || w < 16 || h < 16 || w > 8192 || h > 8192 || dpr <= 0) return null;
            return new Options(false, html, w, h, png, json, dpr, scroll, points, dump, steps, scrollbars, edit, editOps);
        }
    }
}
