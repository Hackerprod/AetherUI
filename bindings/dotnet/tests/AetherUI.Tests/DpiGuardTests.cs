using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>
/// DPI-01 guard: the ENGINE owns the device scale (physical contract). The host hands the engine a PHYSICAL viewport and the dpi, the
/// renderer draws the display list 1:1 (dpi 1), nobody scales a second time. This is the regression that painted everything 1.5x too
/// big at Windows scale 150%: layout was physical (dpi applied by the engine) and the backend applied the dpi again.
/// Checks at dpi 1.25 / 1.5 / 2.0 against the same page at dpi 1: every border box must be exactly dpi times larger, and the renderer
/// must never be asked to scale (Resize dpi == 1 with the physical size).
/// </summary>
internal static class DpiGuardTests
{
    private const string Markup = """
        <style>
          html,body{margin:0;padding:0}
          #wrap{width:300px}
          #box{width:100px;height:40px;background:#f00}
          #rem{width:10rem;height:2rem}
          #em{font-size:20px;width:5em;height:1em}
          #vw{width:50vw;height:10px}
          #calc{width:calc(50% - 10px);height:calc(1rem + 4px)}
          #pad{padding:10px 20px;border:2px solid #000;width:100px;height:20px}
          #t{font-size:16px;line-height:20px;margin:8px 0 0 0}
          #media{width:60px;height:10px}
          @media (min-width:700px){#media{width:160px}}
        </style>
        <body><div id="wrap"><div id="box"></div><div id="rem"></div><div id="em"></div><div id="vw"></div>
        <div id="calc"></div><div id="pad"></div><div id="media"></div></div><p id="t">Hello</p></body>
        """;

    private static readonly string[] Ids = ["wrap", "box", "rem", "em", "vw", "calc", "pad", "t", "media"];

    private sealed class MarkupComponent(string markup) : UiComponent
    {
        protected override void BuildRenderTree(MarkupWriter writer) => writer.WriteLiteral(markup);
    }

    private sealed class SpyRenderer : IRenderBackend
    {
        public (int W, int H, float Dpi)? LastResize;
        public void Resize(int pixelWidth, int pixelHeight, float dpiScale) => LastResize = (pixelWidth, pixelHeight, dpiScale);
        public void Render(DisplayList displayList, ColorRgba clearColor) { }
        public void Dispose() { }
    }

    private static Dictionary<string, RectF> Measure(float dpi, out SpyRenderer spy, int logicalSize = 450)
    {
        spy = new SpyRenderer();
        using var host = new UiDocumentHost(new MarkupComponent(Markup), new ApproximateTextMeasurer(), spy, new UiHostOptions());
        var physical = (int)MathF.Round(logicalSize * dpi);
        host.SetViewport(physical, physical, dpi);
        host.Render();
        var result = new Dictionary<string, RectF>();
        foreach (var id in Ids)
            result[id] = host.Layout!.FindPrimaryBox(host.Document!.GetElementById(id)!)!.BorderBox;
        return result;
    }

    internal static void HostDoesNotScaleTwice()
    {
        var reference = Measure(1f, out var refSpy);
        Check(refSpy.LastResize is { W: 450, H: 450, Dpi: 1f }, $"dpi 1 renderer resize {refSpy.LastResize}");
        // the page really is what the test says it is at dpi 1
        Near(reference["box"].Width, 100, 0.01f, "box width @1");
        Near(reference["box"].Height, 40, 0.01f, "box height @1");
        Near(reference["rem"].Width, 160, 0.01f, "10rem @1");
        Near(reference["vw"].Width, 225, 0.01f, "50vw @1");
        Near(reference["media"].Width, 60, 0.01f, "media (min-width:700px) must not match 450 css px @1");

        foreach (var dpi in new[] { 1.25f, 1.5f, 2.0f })
        {
            var scaled = Measure(dpi, out var spy);
            var physical = (int)MathF.Round(450 * dpi);
            // 1. the backend draws display-list coordinates 1:1: it must never be handed a dpi (physical size, dpi 1).
            Check(spy.LastResize is { } r && r.W == physical && r.H == physical && r.Dpi == 1f,
                $"dpi {dpi}: renderer must be resized to {physical}x{physical} @ dpi 1 (the engine owns the scale), got {spy.LastResize}");
            // 2. layout is physical: box = dpi * (dpi-1 box). 0.51 px absorbs the engine's single 1/64 snap.
            foreach (var id in Ids)
            {
                var a = reference[id]; var b = scaled[id];
                // the 16px text line: ApproximateTextMeasurer is not a font (its height model is not linear in the size), so only the
                // position of the paragraph is gated, not its height
                var tol = 0.51f;
                if (id == "t") { Near(b.X, a.X * dpi, tol, $"dpi {dpi} #t.X"); Near(b.Y, a.Y * dpi, tol, $"dpi {dpi} #t.Y"); continue; }
                Near(b.X, a.X * dpi, tol, $"dpi {dpi} #{id}.X");
                Near(b.Y, a.Y * dpi, tol, $"dpi {dpi} #{id}.Y");
                Near(b.Width, a.Width * dpi, tol, $"dpi {dpi} #{id}.Width");
                Near(b.Height, a.Height * dpi, tol, $"dpi {dpi} #{id}.Height");
            }
            // explicit numbers: 100x40 CSS px box
            Near(scaled["box"].Width, 100 * dpi, 0.01f, $"dpi {dpi} red box width");
            Near(scaled["box"].Height, 40 * dpi, 0.01f, $"dpi {dpi} red box height");
            // 3. the media query compares CSS px (450), not the physical viewport (>= 562)
            Near(scaled["media"].Width, 60 * dpi, 0.01f, $"dpi {dpi} media min-width:700px must not match");
        }
        if (Problems.Count > 0) throw new InvalidOperationException(string.Join(" | ", Problems));
    }

    private static void Check(bool ok, string message)
    {
        if (!ok) Problems.Add(message);
    }

    private static readonly List<string> Problems = [];

    private static void Near(float actual, float expected, float tolerance, string context)
    {
        if (!float.IsFinite(actual) || MathF.Abs(actual - expected) > tolerance)
            Problems.Add($"{context}: expected {expected} (+-{tolerance}), actual {actual}");
    }
}
