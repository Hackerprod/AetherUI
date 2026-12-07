using System.Diagnostics;
using System.Globalization;
using System.Text.Json;
using System.Text.Json.Serialization;
using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Dom;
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
            if (o is null) return Fail(2, "usage: VisCapture --print-abi | --html <file> --width <px> --height <px> --out-png <file> --out-json <file> [--dpr 1] [--driver warp]");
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

    private static int Capture(Options o)
    {
        var html = File.ReadAllText(o.Html);
        var w = o.Width; var h = o.Height;
        var dpiOk = HiddenWindow.TryConfigureDpi();
        using var window = new HiddenWindow(w, h);
        using var backend = new Direct2DRenderBackend(window.Handle, w, h, o.Dpr, DriverType.Warp);
        var component = new AetherUI.Validator.RawHtmlFileComponent(html);
        using var host = new UiDocumentHost(component, backend, backend,
            new UiHostOptions
            {
                Width = w, Height = h, ClearColor = new ColorRgba(1, 1, 1, 1),
                // @font-face url() values in the page resolve against the HTML file's directory, like in Chrome.
                FontBasePath = Path.GetDirectoryName(Path.GetFullPath(o.Html)),
            });
        host.SetViewport(w, h, o.Dpr);

        var frames = 0;
        do { host.Render(); frames++; } while ((host.NeedsRender || host.HasActiveTransitions) && frames < 8);
        if (host.NeedsRender || host.HasActiveTransitions) return Fail(3, $"render did not settle after {frames} frames");

        backend.BeginDiagnosticCapture(new CaptureRequest(1, w, h, o.Dpr));
        host.Render();
        var frame = backend.TakeDiagnosticCapture(1);
        if (frame.PixelWidth != w || frame.PixelHeight != h) return Fail(4, $"captured {frame.PixelWidth}x{frame.PixelHeight}, expected {w}x{h}");
        PngWriter.Write(o.OutPng, PngWriter.ToRgba(frame.BgraPremultiplied, w, h, frame.RowStride), w, h);

        var layout = host.Layout ?? throw new InvalidOperationException("no layout after render");
        var doc = host.Document ?? throw new InvalidOperationException("no document after render");
        var body = doc.Body ?? throw new InvalidOperationException("document has no body");

        var elements = new List<object>();
        var keys = new Dictionary<ElementNode, string>();
        Walk(body, "body", layout, elements, keys);

        var text = new List<object>();
        foreach (var box in layout.Root.DescendantsAndSelf())
        {
            if (box.Kind != LayoutBoxKind.Text || box.Text is null) continue;
            if (!keys.TryGetValue(box.Element, out var owner)) continue;
            var b = box.BorderBox;
            text.Add(new { owner, text = box.Text, x = b.X, y = b.Y, w = b.Width, h = b.Height });
        }

        var hits = new List<object>();
        for (var iy = 0; iy < FixedGrid; iy++)
            for (var ix = 0; ix < FixedGrid; ix++)
            {
                // integer points; the harness skips points within 1 px of a box edge (engine HitTest is edge-inclusive, Chrome is half-open and fuzzy at fractions)
                float x = MathF.Floor(w * (ix * 2 + 1) / (FixedGrid * 2f)), y = MathF.Floor(h * (iy * 2 + 1) / (FixedGrid * 2f));
                var hit = layout.HitTest(new PointF(x, y));
                hits.Add(new { x, y, key = hit is not null && keys.TryGetValue(hit, out var k) ? k : "html" });
            }

        var abi = Abi();
        File.WriteAllText(o.OutJson, JsonSerializer.Serialize(new
        {
            ok = true, width = w, height = h, dpr = o.Dpr, dpiAwarenessSet = dpiOk, frames, abi,
            overflowX = layout.ViewportOverflowX.ToString(), overflowY = layout.ViewportOverflowY.ToString(),
            elements, text, hits,
        }, Json));
        Console.WriteLine(JsonSerializer.Serialize(new { ok = true, width = w, height = h, elements = elements.Count, text = text.Count, abi }, Json));
        return 0;
    }

    private static void Walk(ElementNode e, string path, LayoutResult layout, List<object> output, Dictionary<ElementNode, string> keys)
    {
        var id = e.Id;
        var key = string.IsNullOrEmpty(id) ? path : "#" + id;
        var box = layout.FindPrimaryBox(e);
        if (box is not null)
        {
            keys[e] = key;
            var b = box.BorderBox; var s = box.Style;
            output.Add(new
            {
                key, tag = e.TagName, x = b.X, y = b.Y, w = b.Width, h = b.Height,
                style = new
                {
                    display = DisplayName(s.Display), position = s.Position.ToString().ToLowerInvariant(),
                    overflowX = s.OverflowX.ToString().ToLowerInvariant(), overflowY = s.OverflowY.ToString().ToLowerInvariant(),
                    opacity = s.Opacity, color = Rgba(s.Color), backgroundColor = Rgba(s.BackgroundColor),
                },
            });
        }
        var index = 0;
        foreach (var child in e.Children)
        {
            if (child is not ElementNode ce) continue;
            Walk(ce, $"{path}>{ce.TagName}[{index}]", layout, output, keys);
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

    private sealed record Options(bool PrintAbi, string Html, int Width, int Height, string OutPng, string OutJson, float Dpr)
    {
        public static Options? Parse(string[] args)
        {
            string? html = null, png = null, json = null; int w = 0, h = 0; float dpr = 1; var printAbi = false;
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
                    case "--driver": if (!Next().Equals("warp", StringComparison.OrdinalIgnoreCase)) return null; break;
                    default: return null;
                }
            }
            if (printAbi) return new Options(true, "", 0, 0, "", "", 1);
            if (html is null || png is null || json is null || w < 16 || h < 16 || w > 8192 || h > 8192 || dpr <= 0) return null;
            return new Options(false, html, w, h, png, json, dpr);
        }
    }
}
