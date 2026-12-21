using AetherUI.Rendering;
using Vortice.Direct3D;

namespace AetherUI.Windows.Graphics;

/// <summary>A borrowed Win32 window handle. The window must outlive its renderer.</summary>
public readonly record struct WindowsRenderTarget(nint WindowHandle);

/// <summary>
/// Creates the existing Direct2D/DirectWrite backend without an adapter or alternate pipeline.
/// Preserves legacy sizing: creation clamps dimensions to one pixel, nonpositive resize is
/// ignored, and invalid DPI falls back to one. Owner-thread use is required; this module does
/// not add cross-thread guards to the existing Windows implementation.
/// </summary>
public sealed class WindowsDirect2DRenderModule : IRenderModule<WindowsRenderTarget>
{
    private readonly bool _enableFramePacing;
    private readonly DriverType? _forcedDriverType;

    public WindowsDirect2DRenderModule(bool enableFramePacing = false, bool forceWarp = false, bool forceHardware = false)
    {
        _enableFramePacing = enableFramePacing;
        if (forceWarp && forceHardware)
            throw new ArgumentException("Select at most one Direct3D driver.");
        _forcedDriverType = forceWarp ? DriverType.Warp : forceHardware ? DriverType.Hardware : null;
    }

    public string Id => "windows.direct2d";

    public IRenderBackendWithText Create(WindowsRenderTarget target, RenderViewport viewport)
    {
        // Direct2DRenderBackend validates the HWND and owns all partial-allocation cleanup.
        return new Direct2DRenderBackend(target.WindowHandle,
            viewport.PixelWidth, viewport.PixelHeight, 1f, _enableFramePacing, _forcedDriverType);   // DPI-01: the engine scales (style environment); the backend draws 1:1
    }
}
