using System.ComponentModel;
using System.Runtime.InteropServices;

namespace AetherUI.Validator.VisCapture;

/// <summary>Invisible popup window used only as the swap-chain owner. No client-size or DPI assertion:
/// the render target size and DPI scale are passed explicitly, so the capture does not depend on the monitor.</summary>
internal sealed class HiddenWindow : IDisposable
{
    public nint Handle { get; private set; }

    /// <summary>Best effort: fails with ACCESS_DENIED when the process already has an awareness (manifest, parent).</summary>
    public static bool TryConfigureDpi() => SetProcessDpiAwarenessContext(new nint(-4));

    public HiddenWindow(int width, int height)
    {
        // WS_POPUP, never shown.
        Handle = CreateWindowExW(0, "STATIC", "", 0x80000000, 0, 0, width, height, 0, 0, 0, 0);
        if (Handle == 0) throw new Win32Exception(Marshal.GetLastWin32Error(), "Hidden window creation failed");
    }

    public void Dispose()
    {
        if (Handle == 0) return;
        var h = Handle; Handle = 0;
        DestroyWindow(h);
    }

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetProcessDpiAwarenessContext(nint value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern nint CreateWindowExW(uint ex, string cls, string title, uint style, int x, int y, int w, int h, nint parent, nint menu, nint instance, nint parameter);
    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool DestroyWindow(nint window);
}
