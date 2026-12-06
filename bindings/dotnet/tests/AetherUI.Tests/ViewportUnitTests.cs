using AetherUI.Core.Native;
using AetherUI.Css;

namespace AetherUI.Tests;

/// <summary>P0-01: native VMIN/VMAX (units 8/9) must reach managed code as real lengths, never as auto.</summary>
internal static class ViewportUnitTests
{
    internal static void Run()
    {
        // Managed resolver.
        Equal(new CssLength(10, CssUnit.ViewportMin).Resolve(0, 16, 16, 1280, 720), 72, "10vmin 1280x720");
        Equal(new CssLength(10, CssUnit.ViewportMax).Resolve(0, 16, 16, 1280, 720), 128, "10vmax 1280x720");
        Equal(new CssLength(10, CssUnit.ViewportMin).Resolve(0, 16, 16, 400, 900), 40, "10vmin 400x900");
        Equal(new CssLength(10, CssUnit.ViewportMax).Resolve(0, 16, 16, 400, 900), 90, "10vmax 400x900");
        Equal(new CssLength(0, CssUnit.ViewportMin).Resolve(0, 16, 16, 400, 900), 0, "0vmin");
        Equal(new CssLength(10, CssUnit.ViewportHeight).Resolve(0, 16, 16, 1280, 720), 72, "10vh unchanged");
        if ((int)CssUnit.ViewportMin != 8 || (int)CssUnit.ViewportMax != 9)
            throw new InvalidOperationException("CssUnit.ViewportMin/Max must mirror native units 8/9.");

        // Native -> managed mapping through a flat-route property (border-radius keeps the raw unit).
        using var document = NativeDomDocument.Parse("<!doctype html><html><body><div id='target'></div></body></html>");
        using var runtime = new StyleRuntimeInterop(1280, 720, 1);
        runtime.Load(document, "", "html,body{display:block;margin:0;padding:0;border:0;}" +
            "#target{display:block;border-top-left-radius:10vmin;border-top-right-radius:10dvmax;width:50vmin;height:100dvh;}");
        var elements = document.EnumerateElementHandles().ToArray();
        var target = Array.FindIndex(elements, e => document.GetAttributes(e).Any(a => a.Key == "id" && a.Value == "target"));
        if (target < 0) throw new InvalidOperationException("viewport target missing");
        var native = runtime.Resolve(new int[elements.Length], 1280, 720, 1).Styles[target];
        // The contextual style runtime computes vmin/vmax to px for every property (radius, backdrop blur,
        // width...), so raw units 8/9 only exist on the flat legacy route; StyleRuntimeBridge maps them
        // defensively (not reachable through the runtime, hence not asserted here).
        var style = AetherUI.Css.StyleRuntimeBridge.ToComputedStyle(native, new AetherUI.Dom.ElementNode("div"));
        var topLeft = style.BorderRadii.TopLeft.Horizontal;
        var topRight = style.BorderRadii.TopRight.Horizontal;
        if (topLeft.IsAuto || topRight.IsAuto) throw new InvalidOperationException("radius must not degrade to auto.");
        Equal(topLeft.Resolve(0, 16, 16, 1280, 720), 72, "radius 10vmin");
        Equal(topRight.Resolve(0, 16, 16, 1280, 720), 128, "radius 10dvmax");
        Equal(style.Width.Resolve(0, 16, 16, 1280, 720), 360, "width 50vmin computed to px");
        Equal(style.Height.Resolve(0, 16, 16, 1280, 720), 720, "height 100dvh computed to px");
    }

    private static void Equal(float actual, float expected, string context)
    {
        if (MathF.Abs(actual - expected) >= .001f || !float.IsFinite(actual))
            throw new InvalidOperationException($"{context}: expected {expected}, actual {actual}");
    }
}
