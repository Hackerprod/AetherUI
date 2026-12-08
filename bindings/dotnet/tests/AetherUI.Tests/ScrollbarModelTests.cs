using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>SCROLL-GUTTER (native ABI 0.47): the host opt-in for Chrome's classic, layout-taking scrollbars.</summary>
internal static class ScrollbarModelTests
{
    internal static void Run()
    {
        // Default host: overlay model, bars take no layout space (every pre-0.47 number is unchanged).
        Equal(ChildWidth(new UiHostOptions(), "::-webkit-scrollbar{width:6px;height:6px}"), 300f, "overlay default: child fills the pane");
        // Opt-in: the 15 px native bar is carved out of the pane, a ::-webkit-scrollbar rule makes it 6 px.
        Equal(ChildWidth(new UiHostOptions { ClassicScrollbars = true }, ""), 285f, "classic: 15 px native bar");
        Equal(ChildWidth(new UiHostOptions { ClassicScrollbars = true }, "::-webkit-scrollbar{width:6px;height:6px}"), 294f, "classic: 6 px custom bar");
        // The thickness is a host number (Windows controls may pass the OS metric); the engine rounds device pixels.
        Equal(ChildWidth(new UiHostOptions { ClassicScrollbars = true, ScrollbarThicknessPx = 17f }, ""), 283f, "classic: host thickness 17");
        // The Windows window host defaults to classic, an explicit choice always wins.
        Require(new UiHostOptions().WithClassicScrollbarsDefault(true).ClassicScrollbars, "window host default is classic");
        Require(!new UiHostOptions { ClassicScrollbars = false }.WithClassicScrollbarsDefault(true).ClassicScrollbars, "explicit overlay wins");
        Require(new UiHostOptions { ClassicScrollbars = true }.WithClassicScrollbarsDefault(false).ClassicScrollbars, "explicit classic wins");
        Require(!new UiHostOptions().ClassicScrollbars, "library default is overlay");
        // Scrollbar geometry: the vertical track is the reserved gutter.
        using var renderer = new Recorder();
        using var host = new UiDocumentHost(new Page(""), new ApproximateTextMeasurer(), renderer, new UiHostOptions { ClassicScrollbars = true });
        host.SetViewport(400, 300, 1); host.Render();
        var pane = host.Document!.GetElementById("p")!;
        var bar = host.GetScrollbarGeometry(pane);
        Require(bar.VerticalVisible && !bar.HorizontalVisible, "vertical track only");
        Equal(bar.VerticalTrack.Width, 15f, "track thickness = gutter");
        Equal(bar.VerticalTrack.X, host.Layout!.FindPrimaryBox(pane)!.PaddingBox.Right - 15f, "track sits at the padding-box right edge");
    }

    private static float ChildWidth(UiHostOptions options, string css)
    {
        using var renderer = new Recorder();
        using var host = new UiDocumentHost(new Page(css), new ApproximateTextMeasurer(), renderer, options);
        host.SetViewport(400, 300, 1); host.Render();
        return host.Layout!.FindPrimaryBox(host.Document!.GetElementById("c")!)!.BorderBox.Width;
    }

    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException("scrollbar model: " + message);
    }
    private static void Equal(float actual, float expected, string message) =>
        Require(MathF.Abs(actual - expected) < .02f, $"{message}: actual {actual}, expected {expected}");

    private sealed class Recorder : IRenderBackend
    {
        public void Resize(int width, int height, float dpi) { }
        public void Render(DisplayList list, ColorRgba clear) { }
        public void Dispose() { }
    }

    private sealed class Page(string css) : UiComponent
    {
        protected override void BuildRenderTree(MarkupWriter w)
        {
            w.WriteLiteral("<style>html,body{margin:0}#p{width:300px;height:100px;overflow:auto}#c{height:300px}" + css + "</style><body><div id='p'><div id='c'></div></div></body>");
        }
    }
}
