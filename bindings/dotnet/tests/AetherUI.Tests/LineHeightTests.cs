using AetherUI.Core.Native;
using AetherUI.Layout;

namespace AetherUI.Tests;

/// <summary>
/// LH-01: Chrome line metrics (pure), the opt-in contextual measurer route through the native engine, and
/// the ABI mirror of the text-measure option. Numbers were measured in Chrome 159 (headless, DPR 1).
/// </summary>
internal static class LineHeightTests
{
    // Design-unit metrics from IDWriteFontFace.Metrics (upem, ascent, descent, line gap).
    private static readonly (string Name, float Upem, float Asc, float Desc, float Gap)[] Faces =
    [
        ("Arial", 2048, 1854, 434, 67),
        ("Segoe UI", 2048, 2210, 514, 0),
        ("Times New Roman", 2048, 1825, 443, 87),
        ("Inter", 2048, 1984, 494, 0),
        ("Font Awesome Solid", 512, 459, 75, 0),
        ("Consolas", 2048, 1884, 514, 0),
        ("Calibri", 2048, 1950, 550, 0),
    ];

    // size, used (-1 = normal) -> pitch, baseline, per face (Chrome).
    private static readonly (string Face, float Size, float Used, float Pitch, float Baseline)[] Expected =
    [
        ("Arial", 16, -1, 18, 14), ("Arial", 16, 16, 16, 13), ("Arial", 16, 20, 20, 15), ("Arial", 16, 24, 24, 17),
        ("Arial", 40, -1, 45, 36), ("Arial", 40, 40, 40, 34), ("Arial", 40, 50, 50, 39), ("Arial", 40, 60, 60, 44), ("Arial", 40, 24, 24, 26),
        ("Arial", 100, -1, 115, 92), ("Arial", 100, 100, 100, 85), ("Arial", 100, 125, 125, 97), ("Arial", 100, 150, 150, 110), ("Arial", 100, 24, 24, 47),
        ("Segoe UI", 16, -1, 21, 17), ("Segoe UI", 40, -1, 53, 43), ("Segoe UI", 100, -1, 133, 108),
        ("Times New Roman", 16, -1, 18, 14), ("Times New Roman", 40, -1, 47, 37), ("Times New Roman", 100, -1, 115, 91),
        ("Inter", 16, -1, 20, 16), ("Inter", 40, -1, 49, 39), ("Inter", 100, -1, 121, 97),
        ("Inter", 16, 16, 16, 14), ("Inter", 40, 40, 40, 34), ("Inter", 100, 100, 100, 86),
        ("Font Awesome Solid", 16, -1, 16, 14), ("Font Awesome Solid", 40, -1, 42, 36), ("Font Awesome Solid", 100, -1, 105, 90),
        ("Font Awesome Solid", 16, 16, 16, 14), ("Font Awesome Solid", 40, 40, 40, 35), ("Font Awesome Solid", 100, 100, 100, 87),
        ("Consolas", 16, -1, 19, 15), ("Consolas", 100, -1, 117, 92),
    ];

    internal static void ChromeLineMetricsMatchChrome()
    {
        foreach (var (face, size, used, pitch, baseline) in Expected)
        {
            var f = Faces.Single(x => x.Name == face);
            var r = ChromeLineMetrics.Compute(f.Asc, f.Desc, f.Gap, f.Upem, size, used);
            Require(r.Pitch == pitch && r.Baseline == baseline,
                $"{face} {size}px used={used}: expected {pitch}/{baseline}, got {r.Pitch}/{r.Baseline}");
        }

        // Explicit line-height is used exactly, `normal` is A + D + G, a negative gap is clamped, NaN is normal.
        var arial = ChromeLineMetrics.Compute(1854, 434, 67, 2048, 100, -1);
        Require(arial.Ascent == 91 && arial.Descent == 21 && arial.LineGap == 3 && arial.Natural == 115, "Arial 100 A/D/G");
        Require(ChromeLineMetrics.Compute(1854, 434, -500, 2048, 16, -1).Pitch == 17, "negative gap clamps to 0");
        Require(ChromeLineMetrics.Compute(1854, 434, 67, 2048, 16, float.NaN).Pitch == 18, "non-finite used line-height is normal");
        Require(ChromeLineMetrics.Compute(1854, 434, 67, 0, 16, -1).Pitch == 0, "zero units-per-em does not divide");
    }

    // Host double that follows the Chrome model for Arial and records what the engine passes.
    private sealed class ArialHost
    {
        public readonly List<float> Used = [];
        public int EmptyCalls;

        public NativeTextMetrics Measure(string text, NativeComputedStyle style, float used, float maxWidth)
        {
            var r = ChromeLineMetrics.Compute(1854, 434, 67, 2048, style.FontSize, used);
            if (text.Length == 0)
            {
                EmptyCalls++;
                return new NativeTextMetrics(0, r.Pitch, r.Baseline);
            }

            Used.Add(used);
            return new NativeTextMetrics(text.Length * style.FontSize * .5f, r.Pitch, r.Baseline);
        }
    }

    private static (float Height, List<float> Used, int EmptyCalls) LayoutHeight(string css, string text, bool opted)
    {
        var host = new ArialHost();
        using var doc = NativeDomDocument.Parse(
            $"<!doctype html><html><body><div id='p'><div id='c'>{text}</div></div></body></html>");
        using var runtime = new StyleRuntimeInterop(800, 600, 1);
        runtime.Load(doc, "", "html,body,div{display:block;margin:0;padding:0}body{line-height:normal}" + css);
        var count = doc.EnumerateElementHandles().Count();
        _ = runtime.Resolve(new int[count], 800, 600, 1);
        var handles = doc.EnumerateElementHandles().ToArray();
        using var map = runtime.CreateResolvedStyleMap(doc);
        using var engine = opted
            ? new NativeLayoutInterop((_, _, _) => default, host.Measure)
            : new NativeLayoutInterop((t, s, _) => host.Measure(t, s, -1f, 0f));
        using var layout = engine.Layout(doc, map, 800, 600, _ => default);
        var target = handles.Single(h => doc.GetAttributes(h).Any(a => a.Key == "id" && a.Value == "c"));
        NativeLayoutBox? found = null;
        void Walk(NativeLayoutBox b)
        {
            if (b.Element == target) found ??= b;
            for (var i = 0; i < b.ChildCount; i++) Walk(layout.GetChild(b, i));
        }

        Walk(layout.Root);
        return (found!.Value.BorderBox.Height, host.Used, host.EmptyCalls);
    }

    internal static void ContextualMeasurerReceivesUsedLineHeight()
    {
        void Case(string css, string text, float height, float used)
        {
            var (h, usedValues, _) = LayoutHeight(css, text, opted: true);
            Require(MathF.Abs(h - height) < .01f, $"'{css}' '{text}': expected height {height}, got {h}");
            Require(usedValues.Count > 0 && MathF.Abs(usedValues[^1] - used) < .01f,
                $"'{css}': expected used {used}, got {(usedValues.Count > 0 ? usedValues[^1] : float.NaN)}");
        }

        Case("#c{font-size:16px;width:200px}", "Hello", 18, -1);                                // normal: 18, not 19.2/20
        Case("#c{font-size:16px;width:200px;line-height:1.5}", "Hello", 24, 24);
        Case("#c{font-size:16px;width:200px;line-height:24px}", "Hello", 24, 24);               // px was a multiplier (384)
        Case("#c{font-size:16px;width:200px;line-height:1.5rem}", "Hello", 24, 24);
        Case("#c{font-size:16px;width:200px;line-height:150%}", "Hello", 24, 24);
        Case("#c{font-size:100px;width:600px;line-height:1}", "Hello", 100, 100);                // was 114.99
        Case("#c{font-size:100px;width:600px;line-height:24px}", "Hello", 24, 24);               // baseline 47 > height 24
        Case("#c{font-size:100px;width:300px;line-height:24px}", "Hello Hello Hello", 72, 24);
        Case("#c{font-size:16px;width:60px}", "Hello Hello Hello", 54, -1);
        Case("#p{font-size:16px;line-height:150%}#c{font-size:40px;width:300px}", "Hello", 24, 24);   // lengths inherit as px
        Case("#p{font-size:16px;line-height:1.5}#c{font-size:40px;width:300px}", "Hello", 60, 60);    // numbers inherit as numbers
        Case("#p{font-size:16px;line-height:24px}#c{font-size:40px;width:300px;line-height:normal}", "Hello", 45, -1);

        // Without the opt-in (every other host) the contract is unchanged: normal arrives as 1.2 x font-size
        // through the legacy callback: the 1.2 strut (19.2) wins over the 18px fragment.
        var (legacy, _, empty) = LayoutHeight("#c{font-size:16px;width:200px}", "Hello", opted: false);
        Require(MathF.Abs(legacy - 19.2f) < .01f && empty == 0, "legacy registration is unchanged: 1.2 x font-size strut, no strut measure");
    }

    internal static void NormalStrutIsMeasuredByTheHost()
    {
        var (_, _, empty) = LayoutHeight("#c{font-size:16px;width:200px}",
            "<span style='display:inline-block;width:10px;height:10px'></span>", opted: true);
        Require(empty >= 1, "a `normal` inline formatting context asks the host for its strut (empty text)");
    }

    // LH-02: an opted-in host (the strut for "" is a baseline pair) gets baseline-aligned atomic inline boxes.
    // Chrome 159, Arial 16px: Hello [inline-block 20x16] x in a 1.5 line is 24 tall with the box 1px down; a
    // 32px box makes the line 39 (32 + strut descent 7) with the box at 0; a 100px/24px line followed by a
    // zero-size atom is 95. A host that did not opt in keeps the top-aligned geometry (24 / 0).
    internal static void AtomicInlineBoxIsAlignedOnTheBaseline()
    {
        (float Height, float Top) Atom(string css, string html, bool opted)
        {
            var host = new ArialHost();
            using var doc = NativeDomDocument.Parse(
                $"<!doctype html><html><body><div id='p'><div id='c'>{html}</div></div></body></html>");
            using var runtime = new StyleRuntimeInterop(800, 600, 1);
            runtime.Load(doc, "", "html,body,div,span{display:block;margin:0;padding:0}body{line-height:normal}" + css);
            var count = doc.EnumerateElementHandles().Count();
            _ = runtime.Resolve(new int[count], 800, 600, 1);
            var handles = doc.EnumerateElementHandles().ToArray();
            using var map = runtime.CreateResolvedStyleMap(doc);
            using var engine = opted
                ? new NativeLayoutInterop((_, _, _) => default, host.Measure)
                : new NativeLayoutInterop((t, s, _) => host.Measure(t, s, -1f, 0f));
            using var layout = engine.Layout(doc, map, 800, 600, _ => default);
            NativeLayoutBox? paragraph = null, atom = null;
            void Walk(NativeLayoutBox b)
            {
                var id = doc.GetAttributes(b.Element).FirstOrDefault(a => a.Key == "id").Value;
                if (id == "c") paragraph ??= b;
                if (id == "b") atom ??= b;
                for (var i = 0; i < b.ChildCount; i++) Walk(layout.GetChild(b, i));
            }

            Walk(layout.Root);
            return (paragraph!.Value.BorderBox.Height, atom!.Value.BorderBox.Y - paragraph.Value.BorderBox.Y);
        }

        void Case(string css, string html, bool opted, float height, float top, string what)
        {
            var (h, t) = Atom(css, html, opted);
            Require(MathF.Abs(h - height) < .01f && MathF.Abs(t - top) < .01f,
                $"{what}: expected height {height} / top {top}, got {h} / {t}");
        }

        const string small = "Hello <span id='b' style='display:inline-block;width:20px;height:16px'></span> x";
        const string tall = "Hello <span id='b' style='display:inline-block;width:20px;height:32px'></span> x";
        const string line = "#c{font-size:16px;width:300px;line-height:1.5}";
        Case(line, small, true, 24, 1, "opted 16px atom in a 1.5 line");
        Case(line, tall, true, 39, 0, "opted 32px atom in a 1.5 line");
        Case(line, small, false, 24, 0, "non-opted host stays top aligned (16px)");
        Case(line, tall, false, 32, 0, "non-opted host stays top aligned (32px)");
        Case("#c{font-size:100px;width:300px;line-height:24px}",
            "Hello Hello Hello<span id='b' style='display:inline-block;width:0;height:0'></span>", true, 95, 95,
            "opted 100px/24px zero atom: the strut ascent (47) exceeds the line height");
    }

    // LH-02b: an inline element with its own font-size/line-height contributes its strut also without text
    // (Chrome 159, Arial 16px / 1.5 parent: 48 tall with an icon box or nothing inside the 32px/1.5 span).
    internal static void InlineElementStrutWithoutText()
    {
        const string css = "#c{font-size:16px;width:300px;line-height:1.5}";
        var (icon, _, _) = LayoutHeight(css,
            "<span style='font-size:32px;line-height:1.5'><i style='display:inline-block;width:1em;height:1em'></i></span>", opted: true);
        Require(MathF.Abs(icon - 48) < .01f, $"opted span 32px/1.5 holding an icon box: expected 48, got {icon}");
        var (empty, _, _) = LayoutHeight(css, "Hello <span style='font-size:32px;line-height:1.5'></span> x", opted: true);
        Require(MathF.Abs(empty - 48) < .01f, $"opted empty span 32px/1.5: expected 48, got {empty}");
        var (plain, _, _) = LayoutHeight(css, "Hello <span></span> x", opted: true);
        Require(MathF.Abs(plain - 24) < .01f, $"opted span without own metrics adds nothing: expected 24, got {plain}");
        var (_, _, calls) = LayoutHeight(css, "Hello <span style='font-size:32px;line-height:1.5'></span> x", opted: false);
        Require(calls == 0, "non-opted host gets no empty-text strut measures");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
