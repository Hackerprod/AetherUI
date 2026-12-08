using System.Runtime.InteropServices;
using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>INL-01b (native ABI 0.49): the host publishes the per-line rectangles of plain inline elements (getClientRects of a boxed inline) once it opts in.
/// Numbers: Arial 16px / line-height 20px, Chrome 159: a plain span in the 20px line is {y 1, h 17}; `<br>` is a zero-width rectangle of the enclosing font.</summary>
internal static class InlineFragmentsInteropTests
{
    internal static void Run()
    {
        if (Marshal.SizeOf<NativeInlineFragment>() != 60) throw new InvalidOperationException("NativeInlineFragment must be 60 bytes.");
        var html = "x <span id='s'>Hello</span> y<br id='b'><span id='w' style='padding:0 6px;background:#eee'>ab</span>";
        using (var on = Open(html, true))
        {
            var span = on.GetInlineFragments(on.Document!.GetElementById("s")!);
            if (span.Count != 1) throw new InvalidOperationException($"inline fragments: expected 1 rectangle for the span, got {span.Count}");
            var f = span[0];
            var c = on.Layout!.FindPrimaryBox(on.Document!.GetElementById("c")!)!;
            if (MathF.Abs(f.BorderBox.Height - 17f) > .02f || MathF.Abs(f.BorderBox.Y - c.BorderBox.Y - 1f) > .02f)
                throw new InvalidOperationException($"inline fragments: plain span expected y 1 h 17 (Arial font box), got y {f.BorderBox.Y - c.BorderBox.Y} h {f.BorderBox.Height}");
            if ((f.Flags & InlineBoxFragmentFlags.Boxed) != 0) throw new InvalidOperationException("inline fragments: a plain span is culled");
            var br = on.GetInlineFragments(on.Document!.GetElementById("b")!);
            if (br.Count != 1 || br[0].BorderBox.Width != 0f || (br[0].Flags & InlineBoxFragmentFlags.LineBreak) == 0)
                throw new InvalidOperationException("inline fragments: <br> is one zero-width control rectangle");
            var chip = on.GetInlineFragments(on.Document!.GetElementById("w")!);
            if (chip.Count != 1 || (chip[0].Flags & InlineBoxFragmentFlags.Boxed) == 0 || chip[0].Padding.Left != 6f || chip[0].Padding.Right != 6f)
                throw new InvalidOperationException("inline fragments: a padded background span is boxed with sliced padding");
            if (on.GetComputedStyle(on.Document!.GetElementById("s")!) is null) throw new InvalidOperationException("GetComputedStyle must answer for an element without a layout box");
        }
        using (var off = Open(html, false))
        {
            if (off.GetInlineFragments(off.Document!.GetElementById("s")!).Count != 0)
                throw new InvalidOperationException("inline fragments: nothing is published without the opt-in");
        }
    }

    private static UiDocumentHost Open(string body, bool optIn)
    {
        var host = new UiDocumentHost(new Page("#c{font-family:Arial;font-size:16px;line-height:20px;width:400px}", body), new ArialLike(), new Recorder(),
            new UiHostOptions { InlineFragments = optIn });
        host.SetViewport(400, 300, 1);
        host.Render();
        return host;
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

    private sealed class ArialLike : ITextMeasurer, ITextMeasurerLineHeight, ITextMeasurerFontMetrics
    {
        public TextMetrics MeasureText(string text, ComputedStyle style, float maxWidth = float.PositiveInfinity) => MeasureText(text, style, -1f, maxWidth);

        public TextMetrics MeasureText(string text, ComputedStyle style, float usedLineHeight, float maxWidth = float.PositiveInfinity)
        {
            var line = ChromeLineMetrics.Compute(1854f, 434f, 67f, 2048f, style.FontSize, usedLineHeight);
            return new TextMetrics(text.Length * style.FontSize * .5f, line.Pitch, line.Baseline);
        }

        public FontFaceMetrics GetFontMetrics(ComputedStyle style)
        {
            var line = ChromeLineMetrics.Compute(1854f, 434f, 67f, 2048f, style.FontSize, -1f);
            return new FontFaceMetrics(line.Ascent, line.Descent, 1062f / 2048f * style.FontSize);
        }
    }
}
