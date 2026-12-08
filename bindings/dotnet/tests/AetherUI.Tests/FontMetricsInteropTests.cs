using System.Runtime.InteropServices;
using AetherUI.Core.Native;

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
    }
}
