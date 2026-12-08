using System.Runtime.InteropServices;
using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>V1a (native ABI 0.48): the managed font metrics provider registers through aether_layout_set_font_metrics and clears again.</summary>
internal static class FontMetricsInteropTests
{
    internal static void Run()
    {
        using var native = new NativeLayoutInterop((_, _, _) => default);
        if (Marshal.SizeOf<NativeFontMetrics>() != 16) throw new InvalidOperationException("NativeFontMetrics must be 16 bytes.");
        // Registration, replacement and clearing all succeed outside a layout (INVALID_STATE would throw).
        native.SetFontMetrics(_ => new NativeFontMetrics(16, 14, 3, 8.3f));
        native.SetFontMetrics(_ => null);
        native.SetFontMetrics(null);
        native.SetFontMetrics(_ => new NativeFontMetrics(16, 14, 3, 8.3f));
        native.SetFontMetrics(null);
        RoundTrip();
    }

    // V1a: `vertical-align: middle` reads the PARENT font's x-height through the managed ITextMeasurerFontMetrics. Arial 50px / line-height 60px,
    // 20x20 inline-block (Chrome 159: top 24.031 = 10 - round64(25.9277 / 2); the 0.56 x ascent fallback gives 24.125 instead).
    private static void RoundTrip()
    {
        var exact = new ArialLike(true);
        var fallback = new ArialLike(false);
        var withHost = IbTop(exact);
        var without = IbTop(fallback);
        if (exact.FontMetricsCalls < 1) throw new InvalidOperationException("font metrics: the managed provider was never asked");
        if (MathF.Abs(withHost - 24.031f) > .02f) throw new InvalidOperationException($"font metrics: middle with the host x-height gave {withHost}, expected 24.031 (Chrome)");
        if (MathF.Abs(without - 24.031f) < .05f || MathF.Abs(without - 24.031f) > 1f)
            throw new InvalidOperationException($"font metrics: the fallback (0.56 x ascent) must differ slightly from the exact value, got {without}");
        // A layout without middle / text-top / text-bottom never calls the provider.
        var quiet = new ArialLike(true);
        using (var renderer = new Recorder())
        using (var host = new UiDocumentHost(new Page("#c{font-size:20px;line-height:24px}", "Hello <span style='vertical-align:super'>2</span>"), quiet, renderer, new UiHostOptions()))
        {
            host.SetViewport(400, 300, 1); host.Render();
        }
        if (quiet.FontMetricsCalls != 0) throw new InvalidOperationException("font metrics: super must not ask the host for font metrics");
    }

    private static float IbTop(ArialLike measurer)
    {
        using var renderer = new Recorder();
        using var host = new UiDocumentHost(new Page("#c{font-family:Arial;font-size:50px;line-height:60px;width:400px}",
            "Hello <span id='ib' style='display:inline-block;width:20px;height:20px;vertical-align:middle'></span> world"), measurer, renderer, new UiHostOptions());
        host.SetViewport(400, 300, 1); host.Render();
        var layout = host.Layout!;
        var c = layout.FindPrimaryBox(host.Document!.GetElementById("c")!)!;
        var ib = layout.FindPrimaryBox(host.Document!.GetElementById("ib")!)!;
        return ib.BorderBox.Y - c.BorderBox.Y;
    }

    private sealed class Recorder : IRenderBackend
    {
        public void Resize(int width, int height, float dpi) { }
        public void Render(DisplayList list, ColorRgba clear) { }
        public void Dispose() { }
    }

    private sealed class Page(string css, string body) : UiComponent
    {
        protected override void BuildRenderTree(MarkupWriter w) =>
            w.WriteLiteral("<style>html,body{margin:0}" + css + "</style><body><div id='c'>" + body + "</div></body>");
    }

    /// <summary>Arial-like line metrics (ChromeLineMetrics, 1854 / 434 / 67 per 2048) with the Arial sxHeight 1062 / 2048 as the optional host answer.</summary>
    private sealed class ArialLike(bool provideFontMetrics) : ITextMeasurer, ITextMeasurerLineHeight, ITextMeasurerFontMetrics
    {
        public int FontMetricsCalls { get; private set; }

        public TextMetrics MeasureText(string text, ComputedStyle style, float maxWidth = float.PositiveInfinity) => MeasureText(text, style, -1f, maxWidth);

        public TextMetrics MeasureText(string text, ComputedStyle style, float usedLineHeight, float maxWidth = float.PositiveInfinity)
        {
            var line = ChromeLineMetrics.Compute(1854f, 434f, 67f, 2048f, style.FontSize, usedLineHeight);
            return new TextMetrics(text.Length * style.FontSize * .5f, line.Pitch, line.Baseline);
        }

        public FontFaceMetrics GetFontMetrics(ComputedStyle style)
        {
            ++FontMetricsCalls;
            if (!provideFontMetrics) return default;
            var line = ChromeLineMetrics.Compute(1854f, 434f, 67f, 2048f, style.FontSize, -1f);
            return new FontFaceMetrics(line.Ascent, line.Descent, 1062f / 2048f * style.FontSize);
        }
    }
}
