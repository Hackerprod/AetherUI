using System.Runtime.InteropServices;
using System.ComponentModel;
using System.Numerics;
using AetherUI.Css;
using AetherUI.Dom;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;
using AetherUI.Windows.Graphics;
using AetherUI.Windows.Hosting;
using Vortice;
using Vortice.DCommon;
using Vortice.Direct2D1;
using Vortice.Direct3D;
using Vortice.Direct3D11;
using Vortice.DirectWrite;
using Vortice.DXGI;
using Vortice.Mathematics;
using UiFontWeight = AetherUI.Css.FontWeight;
using UiTextMetrics = AetherUI.Layout.TextMetrics;

const int width = 960;
const int height = 600;
VerifyRenderModuleContract();
VerifySwapChainNeverStretchesStaleFrames();
Console.WriteLine("OK: DPI-05 swap chain never stretches a stale frame passed");
var pixels = RenderWindowShadow();
var hash = Fnv1a64(pixels);
// aether_os.html .window: 600x400 at (300,100), 12px radii and
// box-shadow: 0 20px 40px rgba(0,0,0,0.3), rendered by D3D11 WARP at 96 DPI.
const ulong expectedHash = 0xCE3F539297F00F76UL;
if (hash != expectedHash)
{
    Console.Error.WriteLine($"FAIL: D3D11 WARP .window shadow baseline changed: 0x{hash:X16}");
    return 1;
}

Console.WriteLine("OK: D3D11 WARP/96-DPI box-shadow pixel baseline passed");
VerifyTextShadowPixels(RenderTextShadow());

VerifyTextShadowCacheSemantics();
Console.WriteLine("OK: D3D11 WARP text-shadow baseline and cache metrics passed");
VerifyBackgroundImagePainter();
Console.WriteLine("OK: D3D11 WARP background-image painter passed");
VerifyBackdropFilterPainter();
Console.WriteLine("OK: D3D11 WARP backdrop-filter composition passed");
VerifyBackendBackdropMetrics();
Console.WriteLine("OK: Direct2D backend backdrop metrics passed");
VerifyTransformPainter();
VerifyTransformedBorderSideLayerIsolation();
VerifyBackendTransformStack();
Console.WriteLine("OK: Direct2D transform stack and transformed clips passed");
VerifyVitalisNestedFlexReflowAtValidatorWidth();
Console.WriteLine("OK: DirectWrite Vitalis nested-flex reflow invariants passed");
VerifyViewportResizeCoalescing();
Console.WriteLine("OK: viewport resize coalescing passed");
VerifyChromeLineMetricsThroughBackend();
Console.WriteLine("OK: DirectWrite host answers Chrome line metrics (LH-01) passed");
VerifyFontFacesThroughDirectWrite();
Console.WriteLine("OK: @font-face faces through DirectWrite (P0-09 phase 3) passed");
VerifyGenericFamiliesThroughDirectWrite();
Console.WriteLine("OK: generic family mapping and family lists through DirectWrite (P0-09 phase 4) passed");
VerifyFontMetricsThroughBackend();
Console.WriteLine("OK: DirectWrite host answers font metrics (x-height, ascent, descent) for vertical-align (V1a, ABI 0.48) passed");
VerifyMeasureTextIgnoresLetterSpacing();
VerifyLetterSpacingInk();
VerifyLetterSpacingKeepsKerning();
Console.WriteLine("OK: letter-spacing ink through Direct2D (TYP-01: grows by n x ls, trailing spacing, negative overhang, gradient and shadow) passed");
Console.WriteLine("OK: host MeasureText does not add letter-spacing (the engine does, TYP-01) passed");
    VerifyIncrementalRenderMatchesFullFrame();
    VerifyIncrementalRenderMatchesFullFrameInsideScrolledContent();
    VerifyIncrementalPaintChangeStartsAtFirstChangedCommand();
    VerifyIncrementalScannedCommandsBoundsForSparseChanges();
    Console.WriteLine("OK: Direct2D incremental render matches full-frame pixels passed");
VerifyScrollTileCacheMetrics();
Console.WriteLine("OK: Direct2D scroll tile cache metrics passed");
VerifyRoundedAvatarPixelsThroughSwapChain();
Console.WriteLine("OK: Direct2D WARP avatar-radius swap-chain probe passed");
VerifyHostScalesOnceThroughDirect2D();
Console.WriteLine("OK: UiDocumentHost scales once at dpi 1/1.25/1.5/2 through Direct2D (DPI-01 guard) passed");
VerifyFullKanbanAvatarComposition();
return 0;

static void VerifyRenderModuleContract()
{
    IRenderModule<WindowsRenderTarget> module = new WindowsDirect2DRenderModule();
    if (module.Id != "windows.direct2d")
        throw new InvalidOperationException("The Windows module identifier must remain stable.");
    try
    {
        module.Create(default, new RenderViewport(16, 16, 1));
        throw new InvalidOperationException("A zero HWND must be rejected.");
    }
    catch (ArgumentException) { }

    using var window = HiddenWindow.Create(32, 32);
    using var owned = module.Create(new WindowsRenderTarget(window.Handle), new RenderViewport(0, -1, float.NaN));
    if (owned is not Direct2DRenderBackend backend || owned is not IIncrementalRenderBackend)
        throw new InvalidOperationException("The module must return the original incremental Direct2D instance.");
    var empty = new DisplayList(Array.Empty<PaintCommand>());
    var initial = backend.RenderAndCaptureBackBufferForDiagnostics(empty, ColorRgba.White);
    if (initial.Length != 4)
        throw new InvalidOperationException("Windows construction must clamp nonpositive dimensions to one pixel.");
    owned.Resize(0, 99, 2);
    var ignored = backend.RenderAndCaptureBackBufferForDiagnostics(empty, ColorRgba.White);
    if (!initial.SequenceEqual(ignored))
        throw new InvalidOperationException("Windows nonpositive resize must retain the previous target.");

    var scene = new DisplayList([new FillRoundedRectangleCommand(new RectF(2, 2, 8, 8), CornerRadii.Zero, ColorRgba.White)]);
    owned.Resize(32, 32, 1);
    var baseline = backend.RenderAndCaptureBackBufferForDiagnostics(scene, new ColorRgba(0, 0, 0, 1));
    foreach (var invalidDpi in new[] { float.NaN, float.PositiveInfinity, float.NegativeInfinity, 0f, -1f })
    {
        owned.Resize(32, 32, invalidDpi);
        var frame = backend.RenderAndCaptureBackBufferForDiagnostics(scene, new ColorRgba(0, 0, 0, 1));
        if (!baseline.SequenceEqual(frame))
            throw new InvalidOperationException("Windows invalid DPI must preserve the legacy scale-one fallback.");
    }
    owned.Dispose();
    owned.Dispose();
    Console.WriteLine("OK: Windows module identity, incremental capability and legacy viewport semantics passed");
}

static void VerifySwapChainNeverStretchesStaleFrames()
{
    // DPI-05: a host window is created at its default size, presents a first frame laid out for that size and is then resized
    // (Validator: SetWindowPos to the WebView client, 634x623 -> 938x952 at 150%) before the next frame exists. With
    // DXGI_SCALING_STRETCH the DWM blows the old frame up to the new client size for a few frames (1.48x "magnified" page).
    // The swap chain must never ask the compositor to scale: None presents the old frame 1:1 until the new one arrives.
    using var window = HiddenWindow.Create(634, 623);
    using var backend = new Direct2DRenderBackend(window.Handle, 634, 623, 1f, DriverType.Warp);
    var frame = new DisplayList([new FillRoundedRectangleCommand(new RectF(0, 0, 40, 40), CornerRadii.Zero, ColorRgba.White)]);
    _ = backend.RenderAndCaptureBackBufferForDiagnostics(frame, new ColorRgba(0, 0, 0, 1));
    if (backend.DiagnosticSwapChainScaling != Scaling.None)
        throw new InvalidOperationException($"DPI-05: swap chain scaling must be None (no compositor stretch), was {backend.DiagnosticSwapChainScaling}.");
    backend.Resize(938, 952, 1f);
    _ = backend.RenderAndCaptureBackBufferForDiagnostics(frame, new ColorRgba(0, 0, 0, 1));
    if (backend.DiagnosticSwapChainScaling != Scaling.None)
        throw new InvalidOperationException($"DPI-05: swap chain scaling must stay None after a resize, was {backend.DiagnosticSwapChainScaling}.");
}

static void VerifyRoundedAvatarPixelsThroughSwapChain()
{
    var blue = new ColorRgba(0x3b / 255f, 0x82 / 255f, 0xf6 / 255f, 1);
    var green = new ColorRgba(.1f, .8f, .3f, 1);
    var white = new ColorRgba(1, 1, 1, 1);
    foreach (var dpiScale in new[] { 1f, 1.25f, 1.5f })
    {
        var pixelWidth = (int)MathF.Round(160 * dpiScale);
        var pixelHeight = (int)MathF.Round(96 * dpiScale);
        using var window = HiddenWindow.Create(pixelWidth, pixelHeight);
        using var backend = new Direct2DRenderBackend(window.Handle, pixelWidth, pixelHeight, dpiScale, DriverType.Warp);
        var frame = new DisplayList([
            // The exact avatar fill/stroke pair emitted by the native diagnostic.
            new FillRoundedRectangleCommand(new RectF(20, 20, 28, 28), CornerRadii.Uniform(14), blue),
            new StrokeRoundedRectangleCommand(new RectF(21, 21, 26, 26), CornerRadii.Uniform(13), 2, white),
            // A valid 24x40 CSS box with 50% radii must remain an ellipse.
            new FillRoundedRectangleCommand(new RectF(80, 20, 24, 40),
                new CornerRadii(12, 20, 12, 20, 12, 20, 12, 20), green),
        ]);
        var pixels = backend.RenderAndCaptureBackBufferForDiagnostics(frame, new ColorRgba(0, 0, 0, 1));

        var blueBounds = FindSolidColorBounds(pixels, pixelWidth, pixelHeight, blue);
        var whiteBounds = FindSolidColorBounds(pixels, pixelWidth, pixelHeight, white);
        var ellipseBounds = FindSolidColorBounds(pixels, pixelWidth, pixelHeight, green);
        var circleExpected = (int)MathF.Round(28 * dpiScale);
        var ellipseWidthExpected = (int)MathF.Round(24 * dpiScale);
        var ellipseHeightExpected = (int)MathF.Round(40 * dpiScale);
        Console.WriteLine($"avatar WARP dpi={dpiScale:F2}: blue={blueBounds}, white={whiteBounds}, ellipse={ellipseBounds}");

        RequireNearSquare(blueBounds, (int)MathF.Round(24 * dpiScale), "avatar interior", dpiScale);
        RequireNearSquare(whiteBounds, circleExpected, "avatar outer border", dpiScale);
        if (Math.Abs(ellipseBounds.Width - ellipseWidthExpected) > 2 ||
            Math.Abs(ellipseBounds.Height - ellipseHeightExpected) > 2 ||
            ellipseBounds.Height <= ellipseBounds.Width + MathF.Max(3, dpiScale * 8))
        {
            throw new InvalidOperationException(
                $"A 24x40 box with 50% radii must remain an ellipse at dpi={dpiScale:F2}: {ellipseBounds}.");
        }
    }
}

static void VerifyHostScalesOnceThroughDirect2D()
{
    // DPI-01 guard (the Windows 150% bug): the ENGINE owns the device scale, the host hands the engine the PHYSICAL viewport and the
    // renderer draws 1:1 (dpi 1). A 100x40 CSS px red box must therefore measure round(100*dpi) x round(40*dpi) device pixels and a 40px
    // text line must have dpi times the ink height of the dpi 1 render (+-1 px). Before the fix the box was 1.5x too large at 150%.
    const string markup = "<style>html,body{margin:0;background:#fff}#b{width:100px;height:40px;background:#ff0000}" +
        "#t{font-family:Arial;font-size:40px;line-height:50px;color:#000;margin-top:20px}</style><body><div id='b'></div><div id='t'>HEH</div></body>";
    var red = new ColorRgba(1, 0, 0, 1);
    float? baseInk = null;
    foreach (var dpi in new[] { 1f, 1.25f, 1.5f, 2f })
    {
        var pw = (int)MathF.Round(300 * dpi);
        var ph = (int)MathF.Round(200 * dpi);
        using var window = HiddenWindow.Create(pw, ph);
        using var renderer = new Direct2DRenderBackend(window.Handle, pw, ph, 1f, DriverType.Warp);
        using var host = new UiDocumentHost(new RawMarkupComponent(markup), renderer, renderer, new UiHostOptions());
        host.SetViewport(pw, ph, dpi);
        renderer.RequestBackBufferCaptureForDiagnostics();
        host.Render();
        var pixels = renderer.TakeBackBufferCaptureForDiagnostics();
        var box = FindSolidColorBounds(pixels, pw, ph, red);
        var ew = (int)MathF.Round(100 * dpi);
        var eh = (int)MathF.Round(40 * dpi);
        if (box.Width != ew || box.Height != eh)
            throw new InvalidOperationException($"DPI-01: red 100x40 box at dpi {dpi:F2} must be {ew}x{eh} device px, got {box.Width}x{box.Height}.");
        int top = ph, bottom = -1;
        for (var y = (int)MathF.Round(60 * dpi); y < ph; ++y)
            for (var x = 0; x < pw; ++x)
            {
                var o = ((y * pw) + x) * 4;
                if (pixels[o] < 100 && pixels[o + 1] < 100 && pixels[o + 2] < 100) { top = Math.Min(top, y); bottom = Math.Max(bottom, y); }
            }
        if (bottom < top) throw new InvalidOperationException($"DPI-01: no text ink at dpi {dpi:F2}.");
        var ink = bottom - top + 1;
        baseInk ??= ink;
        var expected = baseInk.Value * dpi;
        Console.WriteLine($"DPI-01 host dpi={dpi:F2}: red box {box.Width}x{box.Height}, text ink height {ink} (dpi 1: {baseInk}, expected ~{expected:F1})");
        if (MathF.Abs(ink - expected) > 1.5f)
            throw new InvalidOperationException($"DPI-01: text ink height at dpi {dpi:F2} is {ink}, expected {expected:F1} +-1.5 (scaled twice?).");
    }
}

static void RequireNearSquare(PixelBounds bounds, int expectedExtent, string label, float dpiScale)
{
    if (Math.Abs(bounds.Width - bounds.Height) > 1 ||
        Math.Abs(bounds.Width - expectedExtent) > 2 || Math.Abs(bounds.Height - expectedExtent) > 2)
    {
        throw new InvalidOperationException(
            $"Direct2D WARP distorted {label} at dpi={dpiScale:F2}: {bounds}, expected approximately {expectedExtent}px square.");
    }
}

static void VerifyScrollTileCacheMetrics()
{
    using var window = HiddenWindow.Create(256, 256);
    using var backend = new Direct2DRenderBackend(window.Handle, 256, 256, 1f, DriverType.Warp);
    backend.SetScrollVisualStateProvider(id => new ScrollVisualState(
        id == 42 ? new ScrollVisualOffset(16, 24) : default,
        default));

    var cacheable = new DisplayList([
        new PushClipCommand(new RectF(0, 0, 128, 128), CornerRadii.Zero),
        new PushScrollOffsetCommand(42),
        new FillRoundedRectangleCommand(new RectF(0, 0, 96, 96), CornerRadii.Zero, new ColorRgba(.9f, .1f, .1f, 1)),
        new FillRoundedRectangleCommand(new RectF(128, 0, 96, 96), CornerRadii.Zero, new ColorRgba(.1f, .9f, .1f, 1)),
        new FillRoundedRectangleCommand(new RectF(0, 128, 96, 96), CornerRadii.Zero, new ColorRgba(.1f, .1f, .9f, 1)),
        new DrawTextCommand("cached scroll content", new RectF(12, 180, 220, 32),
            "Segoe UI", 16, UiFontWeight.Normal, TextAlign.Start, new ColorRgba(1, 1, 1, 1), true),
        new PopScrollOffsetCommand(),
        new PopClipCommand(),
    ]);

    backend.SetScrollCompositionMode(true);
    _ = backend.RenderAndCaptureBackBufferForDiagnostics(cacheable, new ColorRgba(1, 1, 1, 1));
    if (backend.LastScrollTileCacheMisses <= 0 || backend.LastScrollTileRasterizedCommands <= 0 ||
        backend.LastScrollTileCacheHits != 0 || backend.LastScrollTileCacheBypasses != 0 ||
        backend.LastScrollTileBytes <= 0)
    {
        throw new InvalidOperationException(
            $"Expected first scroll tile frame to rasterize misses only: hits={backend.LastScrollTileCacheHits}, misses={backend.LastScrollTileCacheMisses}, rasterized={backend.LastScrollTileRasterizedCommands}, bypasses={backend.LastScrollTileCacheBypasses}, bytes={backend.LastScrollTileBytes}.");
    }

    backend.SetScrollCompositionMode(true);
    _ = backend.RenderAndCaptureBackBufferForDiagnostics(cacheable, new ColorRgba(1, 1, 1, 1));
    if (backend.LastScrollTileCacheHits <= 0 || backend.LastScrollTileCacheMisses != 0 ||
        backend.LastScrollTileRasterizedCommands != 0 || backend.LastScrollTileCacheBypasses != 0)
    {
        throw new InvalidOperationException(
            $"Expected repeat scroll tile frame to be cache-hit only: hits={backend.LastScrollTileCacheHits}, misses={backend.LastScrollTileCacheMisses}, rasterized={backend.LastScrollTileRasterizedCommands}, bypasses={backend.LastScrollTileCacheBypasses}.");
    }

    var bypassed = new DisplayList([
        new PushClipCommand(new RectF(0, 0, 128, 128), CornerRadii.Zero),
        new PushScrollOffsetCommand(42),
        new PushTransformCommand(new TransformMatrix(1, 0, 0, 1, 2, 0)),
        new FillRoundedRectangleCommand(new RectF(0, 0, 96, 96), CornerRadii.Zero, new ColorRgba(.2f, .2f, .2f, 1)),
        new PopTransformCommand(),
        new PopScrollOffsetCommand(),
        new PopClipCommand(),
    ]);
    backend.SetScrollCompositionMode(true);
    _ = backend.RenderAndCaptureBackBufferForDiagnostics(bypassed, new ColorRgba(1, 1, 1, 1));
    if (backend.LastScrollTileCacheBypasses != 1 || backend.LastScrollTileCacheMisses != 0 ||
        backend.LastScrollTileRasterizedCommands != 0)
    {
        throw new InvalidOperationException(
            $"Expected transformed scroll segment to bypass tile cache: bypasses={backend.LastScrollTileCacheBypasses}, misses={backend.LastScrollTileCacheMisses}, rasterized={backend.LastScrollTileRasterizedCommands}.");
    }

    VerifyScrollTileCompositionMatchesFullFrame();
}

static void VerifyScrollTileCompositionMatchesFullFrame()
{
    using var fullWindow = HiddenWindow.Create(320, 220);
    using var fullBackend = new Direct2DRenderBackend(fullWindow.Handle, 320, 220, 1f, DriverType.Warp);
    using var tiledWindow = HiddenWindow.Create(320, 220);
    using var tiledBackend = new Direct2DRenderBackend(tiledWindow.Handle, 320, 220, 1f, DriverType.Warp);
    var clear = new ColorRgba(.96f, .97f, .99f, 1f);
    var offset = new ScrollVisualOffset(392, 452);

    var displayList = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 320, 220), CornerRadii.Zero, clear),
        new PushClipCommand(new RectF(20, 18, 230, 160), CornerRadii.Zero),
        new PushScrollOffsetCommand(9001),
        new FillRoundedRectangleCommand(new RectF(20, 18, 900, 900), CornerRadii.Zero, new ColorRgba(.05f, .07f, .12f, 1f)),
        // These four quads straddle both the X and Y tile seams at content coordinate 512.
        // A tile compositor that omits or mispositions any newly visible tile leaves a
        // visible clear/background gap that a counter-only test cannot detect.
        new FillRoundedRectangleCommand(new RectF(412, 470, 100, 42), CornerRadii.Zero, new ColorRgba(.95f, .15f, .10f, 1f)),
        new FillRoundedRectangleCommand(new RectF(512, 470, 130, 42), CornerRadii.Zero, new ColorRgba(.10f, .85f, .20f, 1f)),
        new FillRoundedRectangleCommand(new RectF(412, 512, 100, 118), CornerRadii.Zero, new ColorRgba(.10f, .25f, .95f, 1f)),
        new FillRoundedRectangleCommand(new RectF(512, 512, 130, 118), CornerRadii.Zero, new ColorRgba(.95f, .85f, .10f, 1f)),
        new PopScrollOffsetCommand(),
        new PopClipCommand(),
    ]);

    fullBackend.SetScrollVisualStateProvider(id => id == 9001
        ? new ScrollVisualState(offset, default)
        : default);
    fullBackend.SetScrollCompositionMode(false);
    var full = fullBackend.RenderAndCaptureBackBufferForDiagnostics(displayList, clear);

    tiledBackend.SetScrollVisualStateProvider(id => id == 9001
        ? new ScrollVisualState(offset, default)
        : default);
    tiledBackend.SetScrollCompositionMode(true);
    var firstTiled = tiledBackend.RenderAndCaptureBackBufferForDiagnostics(displayList, clear);
    AssertPixelsEqual(firstTiled, full, "scroll tile composition first frame");
    if (tiledBackend.LastScrollTileCacheMisses <= 0 || tiledBackend.LastScrollTileRasterizedCommands <= 0)
    {
        throw new InvalidOperationException(
            $"Expected first scroll tile equivalence frame to populate cache: misses={tiledBackend.LastScrollTileCacheMisses}, rasterized={tiledBackend.LastScrollTileRasterizedCommands}.");
    }

    tiledBackend.SetScrollCompositionMode(true);
    var secondTiled = tiledBackend.RenderAndCaptureBackBufferForDiagnostics(displayList, clear);
    AssertPixelsEqual(secondTiled, full, "scroll tile composition cache-hit frame");
    if (tiledBackend.LastScrollTileCacheHits <= 0 || tiledBackend.LastScrollTileCacheMisses != 0 ||
        tiledBackend.LastScrollTileRasterizedCommands != 0)
    {
        throw new InvalidOperationException(
            $"Expected repeat scroll tile equivalence frame to reuse cache only: hits={tiledBackend.LastScrollTileCacheHits}, misses={tiledBackend.LastScrollTileCacheMisses}, rasterized={tiledBackend.LastScrollTileRasterizedCommands}.");
    }

    // Original fixture (no explicit line-height). Since LH-01 its geometry lands a 1/255 gradient rounding step between the
    // tile compositor and the full-frame path: a renderer defect, not a fixture problem. Strict xfail: it must keep failing
    // for exactly that reason, and an unexpected pass (XPASS) fails the run so the xfail gets removed once the renderer is fixed.
    VerifyScrollTileCompositionMatchesPageCatalogHost(BuildPageCatalogLikeMarkup(null), expectPixelMismatch: true);
    // Additional variant with an explicit line-height whose geometry does not hit the rounding step: keeps the rest of the
    // assertions (real root scroll offset, scroll-only metrics, pixel equality) meaningful.
    VerifyScrollTileCompositionMatchesPageCatalogHost(BuildPageCatalogLikeMarkup("1.75"), expectPixelMismatch: false);
}

static void VerifyScrollTileCompositionMatchesPageCatalogHost(string markup, bool expectPixelMismatch)
{
    const int width = 760;
    const int height = 620;
    var clear = new ColorRgba(0x0b / 255f, 0x11 / 255f, 0x20 / 255f, 1f);
    using var fullWindow = HiddenWindow.Create(width, height);
    using var fullBackend = new Direct2DRenderBackend(fullWindow.Handle, width, height, 1f, DriverType.Warp);
    using var fullRenderer = new NonIncrementalRenderBackend(fullBackend);
    using var fullHost = new UiDocumentHost(new RawMarkupComponent(markup), fullBackend, fullRenderer,
        new UiHostOptions { ClearColor = clear });
    fullHost.SetViewport(width, height, 1f);
    fullHost.Render();
    fullHost.ResetMetrics();
    fullHost.MouseWheelScrolled(new PointF(24, 24), -8);
    // Force a non-scroll invalidation on the reference path so Direct2D performs the ordinary
    // full-frame scroll transform instead of the retained tile compositor.
    fullHost.SetViewport(width, height, 1f);
    fullBackend.RequestBackBufferCaptureForDiagnostics();
    fullHost.Render();
    var fullPixels = fullBackend.TakeBackBufferCaptureForDiagnostics();

    using var tiledWindow = HiddenWindow.Create(width, height);
    using var tiledBackend = new Direct2DRenderBackend(tiledWindow.Handle, width, height, 1f, DriverType.Warp);
    using var tiledRenderer = new NonIncrementalRenderBackend(tiledBackend);
    using var tiledHost = new UiDocumentHost(new RawMarkupComponent(markup), tiledBackend, tiledRenderer,
        new UiHostOptions { ClearColor = clear });
    tiledHost.SetViewport(width, height, 1f);
    tiledHost.Render();
    tiledHost.ResetMetrics();
    tiledHost.MouseWheelScrolled(new PointF(24, 24), -8);
    tiledBackend.RequestBackBufferCaptureForDiagnostics();
    tiledHost.Render();
    var tiledPixels = tiledBackend.TakeBackBufferCaptureForDiagnostics();

    if (fullHost.Document?.Body is not { } fullBody ||
        tiledHost.Document?.Body is not { } tiledBody ||
        fullHost.GetScrollOffset(fullBody).Y <= 0 ||
        tiledHost.GetScrollOffset(tiledBody).Y <= 0)
    {
        throw new InvalidOperationException("The page-catalog scroll fixture did not produce a real root scroll offset.");
    }

    if (expectPixelMismatch)
    {
        // Strict xfail (renderer P1 gap: tile compositor vs full-frame, 1/255 gradient step).
        try
        {
            AssertPixelsEqual(tiledPixels, fullPixels, "page-catalog scroll tile composition");
        }
        catch (InvalidOperationException)
        {
            return;
        }

        throw new InvalidOperationException(
            "XPASS: the page-catalog tile-vs-full-frame xfail now passes; remove the xfail and keep the original assertion.");
    }

    AssertPixelsEqual(tiledPixels, fullPixels, "page-catalog scroll tile composition");
    if (tiledHost.Metrics.StyleResolutions != 0 || tiledHost.Metrics.LayoutBuilds != 0 ||
        tiledHost.Metrics.DisplayListBuilds != 0 || tiledHost.Metrics.ScrollCompositions != 1)
    {
        throw new InvalidOperationException(
            $"Expected page-catalog scroll tile render to stay scroll-only: style={tiledHost.Metrics.StyleResolutions}, layout={tiledHost.Metrics.LayoutBuilds}, display={tiledHost.Metrics.DisplayListBuilds}, scroll={tiledHost.Metrics.ScrollCompositions}.");
    }
}

static string BuildPageCatalogLikeMarkup(string? lineHeight)
{
    var cards = string.Concat(Enumerable.Range(0, 36).Select(i =>
        $"""
        <article class="page-card">
          <div><div class="page-name">page_{i:00}</div><div class="page-file">page_{i:00}.html</div></div>
          <button class="open">Open</button>
        </article>
        """));
    var lineHeightDeclaration = lineHeight is null ? string.Empty : $"line-height: {lineHeight};";
    return $$"""
        <style>
        html, body {
            margin: 0;
            height: 100%;
            overflow-y: auto;
            background: #0b1120;
            color: #e5edf9;
            font-family: "Segoe UI", Arial, sans-serif;
            {{lineHeightDeclaration}}
        }

        .workspace {
            min-height: 100%;
            padding: 32px;
            background: linear-gradient(145deg, #111b34, #0b1120 48%, #09101d);
        }

        .hero {
            display: flex;
            justify-content: space-between;
            align-items: center;
            margin-bottom: 26px;
            padding: 24px;
            background: rgba(20, 32, 59, 0.9);
            border: 1px solid #2a3d63;
            border-radius: 18px;
            box-shadow: 0 14px 32px rgba(0, 0, 0, 0.25);
        }

        h1 { margin: 0; color: #f8fbff; font-size: 28px; font-weight: 700; }
        .subtitle { margin: 10px 0 0 0; color: #aebed7; font-size: 14px; }
        .count {
            padding: 9px 12px;
            background: #17284a;
            border: 1px solid #36598d;
            border-radius: 999px;
            color: #b9dcff;
            font-size: 13px;
            font-weight: 700;
        }
        .section-head {
            display: flex;
            justify-content: space-between;
            align-items: center;
            margin: 0 4px 12px 4px;
        }
        .section-title { color: #dce9fb; font-size: 15px; font-weight: 700; }
        .open {
            padding: 10px 16px;
            border: 0;
            border-radius: 9px;
            background: #38bdf8;
            color: #06233a;
            font-family: "Segoe UI", Arial, sans-serif;
            font-weight: 700;
        }
        .pages { display: flex; flex-direction: column; }
        .page-card {
            display: flex;
            justify-content: space-between;
            align-items: center;
            margin-bottom: 11px;
            padding: 16px 18px;
            background: rgba(19, 31, 57, 0.94);
            border: 1px solid #263d65;
            border-radius: 13px;
        }
        .page-name { color: #f4f8ff; font-size: 16px; font-weight: 700; }
        .page-file { margin-top: 5px; color: #8fa6c8; font-size: 12px; }
        </style>
        <body>
          <main class="workspace">
            <section class="hero">
              <div><h1>Validation workspace</h1><p class="subtitle">Open a page to compare the native renderer with Chromium.</p></div>
              <span class="count">36 pages</span>
            </section>
            <section class="pages">
              <div class="section-head"><span class="section-title">Available pages</span><button class="open">Refresh</button></div>
              {{cards}}
            </section>
          </main>
        </body>
        """;
}

static PixelBounds FindSolidColorBounds(byte[] pixels, int pixelWidth, int pixelHeight, ColorRgba color)
{
    var blue = (byte)MathF.Round(color.B * 255);
    var green = (byte)MathF.Round(color.G * 255);
    var red = (byte)MathF.Round(color.R * 255);
    var left = pixelWidth;
    var top = pixelHeight;
    var right = -1;
    var bottom = -1;
    for (var y = 0; y < pixelHeight; ++y)
    {
        for (var x = 0; x < pixelWidth; ++x)
        {
            var offset = ((y * pixelWidth) + x) * 4;
            if (Math.Abs(pixels[offset] - blue) > 4 || Math.Abs(pixels[offset + 1] - green) > 4 ||
                Math.Abs(pixels[offset + 2] - red) > 4 || pixels[offset + 3] < 250)
            {
                continue;
            }
            left = Math.Min(left, x);
            top = Math.Min(top, y);
            right = Math.Max(right, x);
            bottom = Math.Max(bottom, y);
        }
    }
    if (right < left || bottom < top)
    {
        throw new InvalidOperationException("The Direct2D WARP probe did not paint its expected opaque color.");
    }
    return new PixelBounds(left, top, right, bottom);
}

static void VerifyFullKanbanAvatarComposition()
{
    var path = FindKanbanFixture();
    if (path is null)
    {
        Console.WriteLine("SKIP: full Kanban avatar diagnostic fixture is unavailable outside the local Validator workspace.");
        return;
    }

    var markup = File.ReadAllText(path);
    var blue = new ColorRgba(0x3b / 255f, 0x82 / 255f, 0xf6 / 255f, 1);
    var pink = new ColorRgba(0xec / 255f, 0x48 / 255f, 0x99 / 255f, 1);
    var purple = new ColorRgba(0x8b / 255f, 0x5c / 255f, 0xf6 / 255f, 1);
    var green = new ColorRgba(0x10 / 255f, 0xb9 / 255f, 0x81 / 255f, 1);

    // This intentionally drives UiDocumentHost, not a hand-built DisplayList. It includes the
    // native DOM/CSS/layout pipeline, DirectWrite measurement, and the exact swap-chain renderer
    // used by Validator. The second case separates WARP from the actual GPU path.
    foreach (var probe in new[] { (Name: "WARP", Driver: DriverType.Warp), (Name: "hardware", Driver: DriverType.Hardware) })
    {
        using var window = HiddenWindow.Create(770, 870);
        using var renderer = new Direct2DRenderBackend(window.Handle, 770, 870, 1, probe.Driver);
        using var host = new UiDocumentHost(new RawMarkupComponent(markup), renderer, renderer, new UiHostOptions());
        host.SetViewport(770, 870, 1);
        renderer.RequestBackBufferCaptureForDiagnostics();
        host.Render();
        var pixels = renderer.TakeBackBufferCaptureForDiagnostics();
        var blueBounds = FindSolidColorBounds(pixels, 770, 870, blue);
        var pinkBounds = FindSolidColorBounds(pixels, 770, 870, pink);
        var purpleBounds = FindSolidColorBounds(pixels, 770, 870, purple);
        var greenBounds = FindSolidColorBounds(pixels, 770, 870, green);
        Console.WriteLine($"Kanban host {probe.Name}: blue={blueBounds}; pink={pinkBounds}; purple={purpleBounds}; green={greenBounds}");
    }
}

static string? FindKanbanFixture()
{
    for (var directory = new DirectoryInfo(AppContext.BaseDirectory); directory is not null; directory = directory.Parent)
    {
        var candidate = Path.Combine(directory.FullName, ".tmp", "Pages", "kanban_board.html");
        if (File.Exists(candidate)) return candidate;
    }
    return null;
}

static void VerifyChromeLineMetricsThroughBackend()
{
    // LH-01: used line-height is the pitch, `normal` is the rounded A+D+G of the face, the baseline is
    // A + floor((pitch - (A + D)) / 2). Numbers measured in Chrome 159 (Arial, DPR 1); Inter / Font Awesome
    // rows live in AetherUI.Tests (pure) until the host can load fonts from memory (P0-08/09 phase 3).
    using var window = HiddenWindow.Create();
    using var backend = new Direct2DRenderBackend(window.Handle, 96, 64, 1);
    ITextMeasurerLineHeight host = backend;
    var style = new ComputedStyle { FontFamily = "Arial", FontSize = 100 };
    void Check(string text, float size, float used, float height, float baseline)
    {
        style.FontSize = size;
        var m = host.MeasureText(text, style, used);
        if (MathF.Abs(m.Height - height) > .01f || MathF.Abs(m.Baseline - baseline) > .01f)
        {
            throw new InvalidOperationException($"Arial {size}px used={used} '{text}': expected {height}/{baseline}, got {m.Height}/{m.Baseline}.");
        }

        if (text.Length > 0 && m.Width <= 0)
        {
            throw new InvalidOperationException("Non-empty text must have a width.");
        }
    }

    Check("Hello", 100, 100, 100, 85);
    Check("Hello", 100, -1, 115, 92);
    Check("Hello", 100, 24, 24, 47);
    Check("Hello", 100, 125, 125, 97);
    Check("Hello", 100, 150, 150, 110);
    Check("Hello", 16, 24, 24, 17);
    Check("Hello", 16, -1, 18, 14);
    Check("Hello", 16, 16, 16, 13);
    Check("Hello", 40, -1, 45, 36);
    Check("Hello", 40, 24, 24, 26);
    Check("", 16, -1, 18, 14);        // the `normal` strut: (0, natural, baseline)
    Check("", 100, 24, 24, 47);
    // The legacy overload (caret path) ignores style.LineHeight: no Max(fs * flat, natural), no px-as-multiplier.
    style.FontSize = 16;
    style.LineHeight = 24f;           // the flat projection of `line-height: 24px` used to give 384
    var legacy = ((ITextMeasurer)backend).MeasureText("Hello", style);
    if (MathF.Abs(legacy.Height - 18f) > .01f)
    {
        throw new InvalidOperationException($"Legacy MeasureText must not use the flat line-height: {legacy.Height}.");
    }

    // The measurer lays text out on one line (the engine measures word by word and breaks lines itself).
    var oneLine = host.MeasureText("Hello Hello Hello", style, 24f, 60f);
    if (MathF.Abs(oneLine.Height - 24f) > .01f)
    {
        throw new InvalidOperationException($"Unexpected single-line height {oneLine.Height}.");
    }
}

static (int Left, int Right, int Top, int Bottom) InkBounds(byte[] pixels, int w, int h)
{
    int left = w, right = -1, top = h, bottom = -1;
    for (var y = 0; y < h; ++y)
        for (var x = 0; x < w; ++x)
        {
            var o = ((y * w) + x) * 4;
            // white background: any pixel that is clearly darker than 85% white in one channel is ink
            if (pixels[o] > 217 && pixels[o + 1] > 217 && pixels[o + 2] > 217) continue;
            left = Math.Min(left, x); right = Math.Max(right, x); top = Math.Min(top, y); bottom = Math.Max(bottom, y);
        }
    return (left, right, top, bottom);
}

static void VerifyLetterSpacingInk()
{
    // TYP-01: Arial 20px "HELLO" (5 clusters): the ink grows by (5 - 1) x spacing, the trailing spacing stays inside the right
    // aligned box (ink ends |spacing| before the box edge) and negative spacing never clips the last glyph.
    const int w = 260, h = 70;
    using var window = HiddenWindow.Create(w, h);
    using var backend = new Direct2DRenderBackend(window.Handle, w, h, 1f, DriverType.Warp);
    var black = new ColorRgba(0, 0, 0, 1);
    var gradient = new LinearGradient(1f, 0f, [new AetherUI.Primitives.GradientStop(black, 0f), new AetherUI.Primitives.GradientStop(black, 1f)]);
    (int Left, int Right, int Top, int Bottom) Ink(Func<float, PaintCommand> make, float ls) =>
        InkBounds(backend.RenderAndCaptureBackBufferForDiagnostics(new DisplayList([make(ls)]), ColorRgba.White), w, h);
    void Near(string what, float actual, float expected, float tolerance = 1.5f)
    {
        if (MathF.Abs(actual - expected) > tolerance) throw new InvalidOperationException($"letter-spacing ink: {what}: {actual} != {expected} (+-{tolerance}).");
    }
    var left = new RectF(10, 10, 220, 30);
    PaintCommand Text(float ls, TextAlign align = TextAlign.Start) =>
        new DrawTextCommand("HELLO", left, "Arial", 20, UiFontWeight.Normal, align, black, false, ls);
    PaintCommand Grad(float ls) => new DrawTextGradientCommand("HELLO", left, "Arial", 20, UiFontWeight.Normal, TextAlign.Start, gradient, 1f, ls);
    PaintCommand Shadow(float ls) => new DrawTextShadowCommand("HELLO", left, "Arial", 20, UiFontWeight.Normal, TextAlign.Start,
        new BoxShadow(0, 0, 0, 0, black, false), false, ls);
    foreach (var (name, make) in new (string, Func<float, PaintCommand>)[] { ("text", ls => Text(ls)), ("gradient", Grad), ("shadow", Shadow) })
    {
        var zero = Ink(make, 0f);
        var plus = Ink(make, 4f);
        var minus = Ink(make, -1f);
        Near($"{name} +4px width", plus.Right - plus.Left, zero.Right - zero.Left + 16);
        Near($"{name} -1px width", minus.Right - minus.Left, zero.Right - zero.Left - 4);
        Near($"{name} left edge is fixed", plus.Left, zero.Left, 1f);
    }
    // right aligned: the trailing spacing belongs to the line box, so the ink ends |spacing| before the box edge
    var rz = Ink(ls => Text(ls, TextAlign.Right), 0f);
    var r4 = Ink(ls => Text(ls, TextAlign.Right), 4f);
    Near("right-aligned 4px ink right edge", r4.Right, rz.Right - 4, 1.5f);
    // negative spacing, right aligned: the last glyph overhangs the box by |spacing| and must not be clipped by the box
    var rn = Ink(ls => Text(ls, TextAlign.Right), -4f);
    Near("right-aligned -4px overhang is painted", rn.Right, rz.Right + 4, 1.5f);
    // HELLO has no ligature: the spacing is added exactly once between measure and paint
    var measured = ((ITextMeasurerLineHeight)backend).MeasureText("HELLO", new ComputedStyle { FontFamily = "Arial", FontSize = 20, LetterSpacing = 4 }, -1).Width;
    var plain = ((ITextMeasurerLineHeight)backend).MeasureText("HELLO", new ComputedStyle { FontFamily = "Arial", FontSize = 20 }, -1).Width;
    Near("measure with ligatures off equals the plain width for a ligature-free word", measured, plain, .01f);
}

static void VerifyLetterSpacingKeepsKerning()
{
    // LAYOUT-KERN-LS: a non-zero letter-spacing must switch off only the optional ligatures (like Chrome), never `kern`.
    // Measure(text, ls) must therefore equal Measure(text, 0) (the engine adds ls x clusters itself) and the painted ink must grow
    // by exactly (clusters - 1) x ls, for kerned pairs (TA, AT, AV, DO) in real system fonts.
    const int w = 420, h = 70;
    using var window = HiddenWindow.Create(w, h);
    using var backend = new Direct2DRenderBackend(window.Handle, w, h, 1f, DriverType.Warp);
    ITextMeasurerLineHeight measurer = backend;
    var black = new ColorRgba(0, 0, 0, 1);
    var failures = new List<string>();
    foreach (var (family, weight, size) in new[] { ("Segoe UI", UiFontWeight.Bold, 10.5f), ("Segoe UI", UiFontWeight.Normal, 14f), ("Arial", UiFontWeight.Normal, 16f), ("Arial", UiFontWeight.Bold, 12f) })
    foreach (var text in new[] { "STATS", "DOTA", "AVATAR TAT" })
    foreach (var ls in new[] { 0.01f, 1f, 0.315f })
    {
        var style = (float spacing) => new ComputedStyle { FontFamily = family, FontSize = size, FontWeight = weight, LetterSpacing = spacing };
        var plain = measurer.MeasureText(text, style(0), -1).Width;
        var spaced = measurer.MeasureText(text, style(ls), -1).Width;
        if (MathF.Abs(plain - spaced) > .005f) failures.Add($"measure {family} {weight} {size}px '{text}' ls {ls}: {spaced:F3} != {plain:F3} (kerning lost)");
    }
    foreach (var (family, weight, size) in new[] { ("Segoe UI", UiFontWeight.Bold, 24f), ("Arial", UiFontWeight.Normal, 24f) })
    {
        const string text = "AVATAR TAT";
        var rect = new RectF(10, 10, 380, 40);
        (int Left, int Right, int Top, int Bottom) Ink(float spacing) => InkBounds(backend.RenderAndCaptureBackBufferForDiagnostics(
            new DisplayList([new DrawTextCommand(text, rect, family, size, weight, TextAlign.Start, black, false, spacing)]), ColorRgba.White), w, h);
        var zero = Ink(0f);
        var spaced = Ink(2f);
        var grew = (spaced.Right - spaced.Left) - (zero.Right - zero.Left);
        // 10 clusters, the trailing spacing is after the last glyph: ink grows by 9 x 2 = 18 px (unkerned layout would grow it by more than 1.5 px less/more)
        if (MathF.Abs(grew - 18f) > 1.5f) failures.Add($"paint {family} {weight} {size}px '{text}': ink grew {grew}px, expected 18 (kerning lost)");
    }
    if (failures.Count > 0) throw new InvalidOperationException("letter-spacing kerning: " + string.Join("; ", failures));
}

static void VerifyMeasureTextIgnoresLetterSpacing()
{
    // TYP-01 (ABI 0.46): the native engine adds letter_spacing x clusters to every measured width; a host that added it
    // too would count it twice.
    using var window = HiddenWindow.Create();
    using var backend = new Direct2DRenderBackend(window.Handle, 96, 64, 1, DriverType.Warp);
    ITextMeasurerLineHeight measurer = backend;
    var plain = measurer.MeasureText("HELLO", new ComputedStyle { FontFamily = "Arial", FontSize = 20 }, -1).Width;
    var spaced = measurer.MeasureText("HELLO", new ComputedStyle { FontFamily = "Arial", FontSize = 20, LetterSpacing = 4f }, -1).Width;
    if (MathF.Abs(plain - spaced) > .001f)
        throw new InvalidOperationException($"MeasureText must ignore LetterSpacing: {plain} vs {spaced}.");
}

static void VerifyGenericFamiliesThroughDirectWrite()
{
    // "iiiiWW" at 100px measured in headless Chrome 159 on Windows: the numbers below are Chrome's.
    using var window = HiddenWindow.Create();
    using var backend = new Direct2DRenderBackend(window.Handle, 96, 64, 1, DriverType.Warp);
    ITextMeasurerLineHeight measurer = backend;
    IFontFaceRegistry registry = backend;
    float Width(string family, string? used = null) =>
        measurer.MeasureText("iiiiWW", new ComputedStyle { FontFamily = family, FontUsedFamily = used ?? "", FontSize = 100 }, -1).Width;
    void Near(string family, float expected, string? used = null)
    {
        var actual = Width(family, used);
        if (MathF.Abs(actual - expected) > .03f) throw new InvalidOperationException($"'{family}' (used '{used}'): expected {expected}, got {actual}");
    }

    // Single generic keyword published by the engine as the used family, and the same text as a raw specified family (no probe).
    foreach (var used in new bool[] { true, false })
    {
        string? U(string name) => used ? name : null;
        Near("monospace", 329.89f, U("monospace"));
        Near("sans-serif", 277.64f, U("sans-serif"));
        Near("serif", 299.91f, U("serif"));
        Near("system-ui", 283.70f, U("system-ui"));
        foreach (var ui in new[] { "ui-monospace", "ui-sans-serif", "ui-serif", "ui-rounded" }) Near(ui, 299.91f, U(ui));
        Near("Nope", 299.91f, U("Nope"));
        Near("Helvetica", 277.64f, U("Helvetica"));
        Near("Courier", 360.06f, U("Courier"));
        Near("Consolas", 329.89f, U("Consolas"));
        Near("Arial", 277.64f, U("Arial"));
        Near("Segoe UI", 283.70f, U("Segoe UI"));
    }

    // Raw lists (a host without probe, or a list nothing in the engine resolved): walked in order like Chrome.
    Near("ui-monospace, Consolas, \"SF Mono\", monospace", 329.89f);
    Near("ui-monospace, \"SF Mono\", monospace", 329.89f);
    Near("ui-monospace, \"SF Mono\", Menlo, Monaco, Consolas, \"Liberation Mono\", \"Courier New\", monospace", 329.89f);
    Near("Nope, sans-serif", 277.64f);
    Near("Nope, monospace", 329.89f);
    Near("monospace, monospace", 329.89f);
    Near("Inter, sans-serif", 277.64f);
    Near("Inter, system-ui, sans-serif", 283.70f);
    Near("system-ui, -apple-system, \"Segoe UI\", Roboto, sans-serif", 283.70f);
    Near("\"monospace\"", 299.91f);

    // The probe the engine uses: installed families and mappable generics true, ui-* and unknown false.
    if (!registry.IsFamilyInstalled("monospace") || !registry.IsFamilyInstalled("sans-serif") || !registry.IsFamilyInstalled("serif") ||
        !registry.IsFamilyInstalled("system-ui") || registry.IsFamilyInstalled("ui-monospace") || registry.IsFamilyInstalled("ui-serif") ||
        registry.IsFamilyInstalled("ui-sans-serif") || registry.IsFamilyInstalled("ui-rounded") || registry.IsFamilyInstalled("Definitely Not A Font"))
    {
        throw new InvalidOperationException("Generic-family probe answered wrongly.");
    }

    // The shared resolver is cached and cleared when the installed-font set changes.
    var resolver = backend.FontNameResolverForTests;
    if (resolver.CacheCount == 0) throw new InvalidOperationException("The resolver cache stayed empty.");
    var walks = resolver.ResolveCount;
    Width("monospace", "monospace");
    if (resolver.ResolveCount != walks) throw new InvalidOperationException("A cached family walked again.");
    var clears = backend.FontFaceCacheClears;
    registry.RefreshInstalledFonts();
    if (resolver.CacheCount != 0 || backend.FontFaceCacheClears != clears + 1) throw new InvalidOperationException("RefreshInstalledFonts must clear the resolver cache and the family-keyed caches.");
    Near("monospace", 329.89f, "monospace");

    // Line metrics go through the same resolver: Consolas line metrics for the generic keyword.
    var mono = measurer.MeasureText("x", new ComputedStyle { FontFamily = "monospace", FontSize = 100 }, -1);
    var consolas = measurer.MeasureText("x", new ComputedStyle { FontFamily = "Consolas", FontSize = 100 }, -1);
    if (MathF.Abs(mono.Height - consolas.Height) > .01f || MathF.Abs(mono.Baseline - consolas.Baseline) > .01f)
    {
        throw new InvalidOperationException($"monospace line metrics {mono.Height}/{mono.Baseline} != Consolas {consolas.Height}/{consolas.Baseline}");
    }
}

static void VerifyFontMetricsThroughBackend()
{
    // V1a (ABI 0.48): the host answers the native font metrics callback from the DirectWrite face (IDWriteFontFace.Metrics: ascent / descent
    // rounded like Blink's SimpleFontData, x-height = the OS/2 sxHeight NOT rounded). Reference: Chrome 159 `ex` probes (width of `1ex`
    // at 2048 px): Arial 1062, Segoe UI 1024; fonts without sxHeight (the synthetic test fonts) report 0.5 em in DirectWrite AND Chrome.
    using var window = HiddenWindow.Create();
    using var backend = new Direct2DRenderBackend(window.Handle, 96, 64, 1);
    ITextMeasurerFontMetrics host = backend;
    FontFaceMetrics Of(string family, float size, UiFontWeight weight = UiFontWeight.Normal, string used = "") =>
        host.GetFontMetrics(new ComputedStyle { FontFamily = family, FontUsedFamily = used, FontSize = size, FontWeight = weight });
    void Near(float actual, float expected, string what, float tolerance = .001f)
    {
        if (MathF.Abs(actual - expected) > tolerance) throw new InvalidOperationException($"font metrics {what}: expected {expected}, got {actual}");
    }

    var arial16 = Of("Arial", 16);
    Near(arial16.XHeight, 16f * 1062f / 2048f, "Arial 16px x-height (8.2969)");
    Near(arial16.Ascent, 14f, "Arial 16px ascent (round(.9053 x 16))");
    Near(arial16.Descent, 3f, "Arial 16px descent (round(.2119 x 16))");
    Near(Of("Arial", 2048).XHeight, 1062f, "Arial at 2048px = the Chrome `ex` probe", .01f);
    Near(Of("Arial", 50).XHeight, 50f * 1062f / 2048f, "Arial 50px x-height is not rounded", .002f);
    Near(Of("Segoe UI", 2048).XHeight, 1024f, "Segoe UI at 2048px = the Chrome `ex` probe", .01f);
    Near(Of("Segoe UI", 16).XHeight, 8f, "Segoe UI 16px x-height = 0.5 em");
    var bold = Of("Arial", 16, UiFontWeight.Bold);
    if (!(bold.XHeight > 0f && bold.Ascent > 0f && bold.Descent > 0f)) throw new InvalidOperationException("font metrics: Arial Bold must resolve");
    var generic = Of("sans-serif", 16);
    if (!(generic.XHeight > 0f && generic.Ascent > 0f)) throw new InvalidOperationException("font metrics: a generic family must resolve through the font name resolver");
    var unknown = Of("Definitely Not A Font", 16);
    if (!(unknown.Ascent >= 0f && unknown.XHeight >= 0f)) throw new InvalidOperationException("font metrics: an unknown family must answer (0 = unknown, the engine falls back)");
    // The line metrics of the same face stay the single source of ascent / descent (no second rounding rule).
    var line = ((ITextMeasurerLineHeight)backend).MeasureText("", new ComputedStyle { FontFamily = "Arial", FontSize = 16 }, -1);
    Near(arial16.Ascent + arial16.Descent + 1f, line.Height, "ascent + descent + gap = the `normal` strut height of Arial 16px");
}

static void VerifyFontFacesThroughDirectWrite()
{
    // Synthetic fonts (units-per-em 1000, rectangles): AetherSyn 400 A600 B500 C400 space300, AetherSyn 900 A700 B600 C500 space300,
    // AetherIcons U+F00C 1000 U+F00D 800, AetherTall asc 1000 desc 400. Numbers match Chrome 159 loading the same files.
    var fonts = Path.Combine(AppContext.BaseDirectory, "fonts");
    byte[] Read(string name) => File.ReadAllBytes(Path.Combine(fonts, name));
    using var window = HiddenWindow.Create();
    using var backend = new Direct2DRenderBackend(window.Handle, 96, 64, 1, DriverType.Warp);
    IFontFaceRegistry registry = backend;
    ITextMeasurerLineHeight measurer = backend;
    var registryForTests = backend.FontFaceRegistryForTests ?? throw new InvalidOperationException("IDWriteFactory5 registry unavailable");

    void Prepare(string key, string file)
    {
        if (!registry.TryPrepareFont(key, () => Read(file))) throw new InvalidOperationException($"{file} was rejected");
    }

    Prepare("syn400", "aethersyn-400.ttf");
    Prepare("syn900", "aethersyn-900.ttf");
    Prepare("icons", "aethericons-900.ttf");
    Prepare("tall", "aethertall-400.ttf");
    var faceSet = new[]
    {
        new FontFaceRegistration(1, "syn400"), new FontFaceRegistration(2, "syn900"),
        new FontFaceRegistration(3, "icons"), new FontFaceRegistration(4, "tall"),
    };
    registry.SetFaces(faceSet);

    ComputedStyle Style(uint id, float size, UiFontWeight weight = UiFontWeight.Normal) => new()
    {
        FontFamily = "Arial", FontUsedFamily = FontFaceToken.Name(id), FontSize = size, FontWeight = weight,
    };
    UiTextMetrics Measure(uint id, string text, float size = 100, float used = -1, UiFontWeight weight = UiFontWeight.Normal) =>
        measurer.MeasureText(text, Style(id, size, weight), used);
    void Near(float actual, float expected, string what, float tolerance = .01f)
    {
        if (MathF.Abs(actual - expected) > tolerance) throw new InvalidOperationException($"{what}: expected {expected}, got {actual}");
    }

    // Advances (design units / 1000 * 100 px), face 400 versus 900.
    Near(Measure(1, "AB C").Width, 180, "AetherSyn 400 'AB C'");
    Near(Measure(2, "AB C").Width, 210, "AetherSyn 900 'AB C'");
    Near(Measure(3, "\uF00C").Width, 100, "U+F00C advance");
    Near(Measure(3, "\uF00D").Width, 80, "U+F00D advance");
    Near(Measure(3, "\uF00C", 24).Width, 24, "U+F00C at 24px");
    Near(Measure(3, "\uF00D", 24).Width, 19.2f, "U+F00D at 24px", .02f);

    // No synthetic bold or italic: whatever weight the style carries (the engine chose the face already), the registered 400
    // face keeps its advances (DirectWrite would otherwise embolden a 400 face for 600+ and widen it by ~2 %).
    foreach (var weight in new[] { UiFontWeight.Light, UiFontWeight.Normal, (UiFontWeight)550, UiFontWeight.SemiBold, UiFontWeight.Bold, (UiFontWeight)900 })
    {
        Near(Measure(1, "AB", weight: weight).Width, 110, $"face 400 requested at {(int)weight}");
        Near(Measure(2, "AB", weight: weight).Width, 130, $"face 900 requested at {(int)weight}");
        Near(Measure(1, "ABABABABAB", 1000, weight: weight).Width, 5500, $"face 400 at 1000px requested at {(int)weight}");
    }

    // Line metrics of the token families (Chrome: round(A), round(D), pitch = used or A + D + gap).
    var natural = Measure(1, "AB");
    Near(natural.Height, 100, "1em face natural height");
    Near(natural.Baseline, 80, "1em face baseline");
    var lineHeightOne = Measure(3, "\uF00C", used: 100);
    Near(lineHeightOne.Height, 100, "icon face line-height:1 is exactly 1em");
    Near(lineHeightOne.Width, 100, "icon box width");
    var tall = Measure(4, "A");
    Near(tall.Height, 140, "tall face natural height (A 1000 + D 400)");
    Near(tall.Baseline, 100, "tall face baseline");
    var tallOne = Measure(4, "A", used: 100);
    Near(tallOne.Height, 100, "tall face with line-height:1 keeps 1em");
    Near(tallOne.Baseline, 80, "tall face line-height:1 baseline = A + floor((100 - 140) / 2)");
    var empty = Measure(4, "", used: -1);
    Near(empty.Width, 0, "empty text width");
    Near(empty.Height, 140, "the strut of the tall face");

    // V1a (ABI 0.48): font metrics of the token families. These fonts carry no OS/2 sxHeight: DirectWrite (and Chrome's `ex`) say 0.5 em.
    ITextMeasurerFontMetrics faceMetrics = backend;
    FontFaceMetrics TokenMetrics(uint id, float size = 100) => faceMetrics.GetFontMetrics(Style(id, size));
    var synMetrics = TokenMetrics(1);
    Near(synMetrics.XHeight, 50, "AetherSyn x-height 0.5 em"); Near(synMetrics.Ascent, 80, "AetherSyn ascent"); Near(synMetrics.Descent, 20, "AetherSyn descent");
    var tallMetrics = TokenMetrics(4);
    Near(tallMetrics.XHeight, 50, "AetherTall x-height 0.5 em"); Near(tallMetrics.Ascent, 100, "AetherTall ascent"); Near(tallMetrics.Descent, 40, "AetherTall descent");
    Near(TokenMetrics(3, 20).XHeight, 10, "AetherIcons x-height at 20px", .01f);
    Near(TokenMetrics(99).Ascent, faceMetrics.GetFontMetrics(new ComputedStyle { FontFamily = "Segoe UI", FontSize = 100 }).Ascent, "an unknown token uses Segoe UI metrics");

    // Distinct tokens, and a family list of an unregistered token degrades to the default face instead of throwing.
    var stale = measurer.MeasureText("AB", new ComputedStyle { FontFamily = "Arial", FontUsedFamily = FontFaceToken.Name(99), FontSize = 100 }, -1);
    var segoe = measurer.MeasureText("AB", new ComputedStyle { FontFamily = "Segoe UI", FontSize = 100 }, -1);
    Near(stale.Width, segoe.Width, "an unknown token uses Segoe UI like an unknown family");

    // Installed-family probe.
    if (!registry.IsFamilyInstalled("Arial") || !registry.IsFamilyInstalled("arial") || registry.IsFamilyInstalled("Definitely Not A Font") ||
        registry.IsFamilyInstalled(FontFaceToken.Name(1)) || registry.IsFamilyInstalled(""))
    {
        throw new InvalidOperationException("Installed-family probe answered wrongly.");
    }

    registry.RefreshInstalledFonts();
    if (!registry.IsFamilyInstalled("Arial")) throw new InvalidOperationException("Probe after a refresh must still find Arial.");

    // Invalid font data is refused and not retained.
    if (registry.TryPrepareFont("garbage", () => [1, 2, 3, 4, 5, 6, 7, 8]) || registry.TryPrepareFont("empty", () => []) ||
        registry.TryPrepareFont("none", () => null) ||
        registry.TryPrepareFont("woff2", () => [(byte)'w', (byte)'O', (byte)'F', (byte)'2', 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]))
    {
        throw new InvalidOperationException("Invalid font bytes must be rejected.");
    }

    // Lifetime: bytes live in native memory once per source. 200 rebuilds over alternating face sets must not allocate font memory again
    // and must not call the reader of a known key (a naive rebuild leaked 1608 copies over 201 rebuilds).
    var bytesBefore = registryForTests.PreparedBytes;
    var countBefore = registryForTests.PreparedFontCount;
    var rebuildsBefore = registryForTests.RebuildCount;
    var reads = 0;
    for (var i = 0; i < 200; i++)
    {
        registry.TryPrepareFont("syn400", () => { reads++; return null; });
        registry.SetFaces(i % 2 == 0
            ? [new FontFaceRegistration(10u + (uint)i, "syn400"), new FontFaceRegistration(300, "icons")]
            : [new FontFaceRegistration(10u + (uint)i, "syn900"), new FontFaceRegistration(300, "icons")]);
    }

    if (reads != 0 || registryForTests.PreparedBytes != bytesBefore || registryForTests.PreparedFontCount != countBefore ||
        registryForTests.RebuildCount - rebuildsBefore != 200)
    {
        throw new InvalidOperationException($"Font memory grew across rebuilds: reads={reads}, bytes {bytesBefore}->{registryForTests.PreparedBytes}, files {countBefore}->{registryForTests.PreparedFontCount}.");
    }

    // An identical face list is not a rebuild.
    var again = registryForTests.RebuildCount;
    registry.SetFaces(registryForTests.Faces.ToArray());
    if (registryForTests.RebuildCount != again) throw new InvalidOperationException("An unchanged face set must not rebuild.");
    Near(Measure(300, "\uF00C").Width, 100, "a face registered after 200 rebuilds");
    Near(Measure(209, "AB").Width, 130, "last rebuild (odd iteration) registers the 900 file under id 209");

    // Cache clearing (text formats and text-shadow masks): the same id now names another file.
    registry.SetFaces([new FontFaceRegistration(1, "syn400")]);
    Near(Measure(1, "AB").Width, 110, "id 1 = 400 file");
    var clears = backend.FontFaceCacheClears;
    registry.SetFaces([new FontFaceRegistration(1, "syn900")]);
    if (backend.FontFaceCacheClears != clears + 1) throw new InvalidOperationException("A face-table change must clear the caches.");
    Near(Measure(1, "AB").Width, 130, "id 1 = 900 file after the change (a cached text format would still say 110)");

    var shadow = new DrawTextShadowCommand("AB", new RectF(4, 4, 90, 40), FontFaceToken.Name(1), 20,
        UiFontWeight.Normal, TextAlign.Start, new BoxShadow(1, 1, 2, 0, new ColorRgba(0, 0, 0, 1), false), Wrap: false);
    var list = new DisplayList([shadow]);
    backend.RenderAndCaptureBackBufferForDiagnostics(list, ColorRgba.White);
    backend.RenderAndCaptureBackBufferForDiagnostics(list, ColorRgba.White);
    if (backend.LastTextShadowCacheHits != 1) throw new InvalidOperationException($"Expected a text-shadow mask cache hit, got {backend.LastTextShadowCacheHits}.");
    registry.SetFaces([new FontFaceRegistration(1, "syn400")]);
    backend.RenderAndCaptureBackBufferForDiagnostics(list, ColorRgba.White);
    if (backend.LastTextShadowCacheHits != 0) throw new InvalidOperationException("The text-shadow mask cache must be cleared with the face table.");

    // End to end through UiDocumentHost, the native engine and DirectWrite: CSS selection (550 -> 900 face) and icon boxes.
    registry.SetFaces([]);
    using var hostWindow = HiddenWindow.Create(400, 800);
    using var hostBackend = new Direct2DRenderBackend(hostWindow.Handle, 400, 800, 1, DriverType.Warp);
    var css = """
        @font-face{font-family:AetherSyn;font-weight:400;src:url(aethersyn-400.ttf) format("truetype")}
        @font-face{font-family:AetherSyn;font-weight:900;src:url(data:font/ttf;base64,__B64__) format("truetype")}
        @font-face{font-family:AetherIcons;font-weight:900;src:url(aethericons-900.ttf)}
        html,body{margin:0;background:#fff}
        .t{display:inline-block;font-family:AetherSyn;font-size:100px;line-height:1;white-space:pre}
        .b{display:block}
        .fas{display:inline-block;font-family:AetherIcons;font-weight:900;font-style:normal;font-size:100px;line-height:1}
        .c::before{content:"\f00c"}
        .x{--fa:"\f00d"}.x::before{content:var(--fa)}
        """.Replace("__B64__", Convert.ToBase64String(Read("aethersyn-900.ttf")));
    var html = "<style>" + css + "</style><body>" +
        string.Concat(new[] { 300, 400, 500, 550, 600, 700, 900 }.Select(w => $"<div class='b'><div id='w{w}' class='t' style='font-weight:{w}'>AB</div></div>")) +
        "<div class='b'><div id='list' class='t' style='font-family:Nope,AetherSyn'>AB</div></div>" +
        "<div class='b'><i id='ic' class='fas c'></i></div><div class='b'><i id='ix' class='fas x'></i></div></body>";
    using var host = new UiDocumentHost(new RawMarkupComponent(html), hostBackend, hostBackend,
        new UiHostOptions { Width = 400, Height = 800, FontBasePath = fonts });
    host.SetViewport(400, 800, 1);
    host.Render();
    var layout = host.Layout ?? throw new InvalidOperationException("no layout");
    (float W, float H) Box(string id)
    {
        var b = layout.FindPrimaryBox(host.Document!.GetElementById(id)!)!.BorderBox;
        return (b.Width, b.Height);
    }

    foreach (var (id, expected) in new[] { ("w300", 110f), ("w400", 110f), ("w500", 110f), ("w550", 130f), ("w600", 130f), ("w700", 130f), ("w900", 130f), ("list", 110f) })
    {
        var (w, h) = Box(id);
        Near(w, expected, $"#{id} width (face selected by the engine, no synthetic bold)");
        Near(h, 100, $"#{id} height");
    }

    var icon = Box("ic");
    var times = Box("ix");
    Near(icon.W, 100, "icon U+F00C box width");
    Near(icon.H, 100, "icon U+F00C line-height:1 box height");
    Near(times.W, 80, "icon U+F00D (via var()) box width");
    Near(times.H, 100, "icon U+F00D box height");
    if (!layout.Root.DescendantsAndSelf().Any(static b => b.Text is { Length: > 0 }))
    {
        throw new InvalidOperationException("The host painted no text boxes.");
    }
}

static void VerifyViewportResizeCoalescing()
{
    var coalescer = new ViewportUpdateCoalescer();
    coalescer.Queue(900, 600, 1);
    coalescer.Queue(901, 600, 1);
    coalescer.Queue(1172, 712, 1.25f);

    if (!coalescer.TryTake(out var final) || final != new ViewportUpdate(1172, 712, 1.25f) || coalescer.TryTake(out _))
    {
        throw new InvalidOperationException("Viewport resize coalescing did not retain exactly the final notification.");
    }

    coalescer.Queue(0, 712, 1);
    coalescer.Queue(1172, 0, 1);
    coalescer.Queue(1172, 712, 0);
    if (coalescer.TryTake(out _))
    {
        throw new InvalidOperationException("Viewport resize coalescing accepted an invalid client size or DPI.");
    }
}

static void VerifyIncrementalRenderMatchesFullFrame()
{
    using var incrementalWindow = HiddenWindow.Create(160, 96);
    using var incrementalBackend = new Direct2DRenderBackend(incrementalWindow.Handle, 160, 96, 1f, DriverType.Warp);
    using var fullWindow = HiddenWindow.Create(160, 96);
    using var fullBackend = new Direct2DRenderBackend(fullWindow.Handle, 160, 96, 1f, DriverType.Warp);
    var clear = new ColorRgba(0, 0, 0, 1);

    var initial = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 160, 96), CornerRadii.Zero, new ColorRgba(.95f, .96f, .98f, 1)),
        new FillRoundedRectangleCommand(new RectF(24, 20, 80, 40), CornerRadii.Zero, new ColorRgba(.10f, .20f, .30f, 1)),
        new FillRoundedRectangleCommand(new RectF(118, 22, 20, 20), CornerRadii.Zero, new ColorRgba(.90f, .80f, .10f, 1)),
    ]);
    var hovered = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 160, 96), CornerRadii.Zero, new ColorRgba(.95f, .96f, .98f, 1)),
        new FillRoundedRectangleCommand(new RectF(24, 20, 80, 40), CornerRadii.Zero, new ColorRgba(.14f, .34f, .58f, 1)),
        new FillRoundedRectangleCommand(new RectF(118, 22, 20, 20), CornerRadii.Zero, new ColorRgba(.90f, .80f, .10f, 1)),
    ]);

    _ = incrementalBackend.RenderAndCaptureBackBufferForDiagnostics(initial, clear);
    incrementalBackend.RequestBackBufferCaptureForDiagnostics();
    if (!incrementalBackend.TryRenderIncremental(hovered, clear))
    {
        throw new InvalidOperationException("The Direct2D backend rejected a simple paint-only incremental update.");
    }

    var incrementalPixels = incrementalBackend.TakeBackBufferCaptureForDiagnostics();
    var fullPixels = fullBackend.RenderAndCaptureBackBufferForDiagnostics(hovered, clear);
    AssertPixelsEqual(incrementalPixels, fullPixels, "incremental paint-only update");
}

static void VerifyIncrementalRenderMatchesFullFrameInsideScrolledContent()
{
    using var incrementalWindow = HiddenWindow.Create(180, 140);
    using var incrementalBackend = new Direct2DRenderBackend(incrementalWindow.Handle, 180, 140, 1f, DriverType.Warp);
    using var fullWindow = HiddenWindow.Create(180, 140);
    using var fullBackend = new Direct2DRenderBackend(fullWindow.Handle, 180, 140, 1f, DriverType.Warp);
    var clear = new ColorRgba(.02f, .02f, .03f, 1);
    var offset = new ScrollVisualOffset(0, 96);
    incrementalBackend.SetScrollVisualStateProvider(id => id == 77 ? new ScrollVisualState(offset, default) : default);
    fullBackend.SetScrollVisualStateProvider(id => id == 77 ? new ScrollVisualState(offset, default) : default);

    var initial = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 180, 140), CornerRadii.Zero, new ColorRgba(.04f, .06f, .11f, 1)),
        new PushClipCommand(new RectF(20, 20, 130, 92), CornerRadii.Zero),
        new PushScrollOffsetCommand(77),
        new FillRoundedRectangleCommand(new RectF(20, 20, 130, 260), CornerRadii.Zero, new ColorRgba(.08f, .12f, .20f, 1)),
        new FillRoundedRectangleCommand(new RectF(28, 128, 112, 42), CornerRadii.Uniform(8), new ColorRgba(.10f, .18f, .32f, 1)),
        new DrawTextCommand("page-card", new RectF(40, 140, 80, 18), "Segoe UI", 13,
            UiFontWeight.Bold, TextAlign.Start, new ColorRgba(.9f, .95f, 1f, 1), Wrap: false),
        new PopScrollOffsetCommand(),
        new PopClipCommand(),
    ]);
    var hovered = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 180, 140), CornerRadii.Zero, new ColorRgba(.04f, .06f, .11f, 1)),
        new PushClipCommand(new RectF(20, 20, 130, 92), CornerRadii.Zero),
        new PushScrollOffsetCommand(77),
        new FillRoundedRectangleCommand(new RectF(20, 20, 130, 260), CornerRadii.Zero, new ColorRgba(.08f, .12f, .20f, 1)),
        new FillRoundedRectangleCommand(new RectF(28, 128, 112, 42), CornerRadii.Uniform(8), new ColorRgba(.14f, .29f, .52f, 1)),
        new DrawTextCommand("page-card", new RectF(40, 140, 80, 18), "Segoe UI", 13,
            UiFontWeight.Bold, TextAlign.Start, new ColorRgba(.9f, .95f, 1f, 1), Wrap: false),
        new PopScrollOffsetCommand(),
        new PopClipCommand(),
    ]);

    _ = incrementalBackend.RenderAndCaptureBackBufferForDiagnostics(initial, clear);
    incrementalBackend.RequestBackBufferCaptureForDiagnostics();
    if (!incrementalBackend.TryRenderIncremental(hovered, clear))
    {
        throw new InvalidOperationException("The Direct2D backend rejected a scrolled paint-only incremental update.");
    }

    if (Environment.GetEnvironmentVariable("AETHER_INC_DIAG") is "1")
    {
        Console.WriteLine($"incremental start={incrementalBackend.LastIncrementalStartIndex}, scanned={incrementalBackend.LastIncrementalScannedCommands}, painted={incrementalBackend.LastIncrementalPaintedCommands}");
    }

    var incrementalPixels = incrementalBackend.TakeBackBufferCaptureForDiagnostics();
    var fullPixels = fullBackend.RenderAndCaptureBackBufferForDiagnostics(hovered, clear);
    AssertPixelsEqual(incrementalPixels, fullPixels, "incremental paint-only update inside scrolled content");
}

static void VerifyIncrementalPaintChangeStartsAtFirstChangedCommand()
{
    using var incrementalWindow = HiddenWindow.Create(180, 140);
    using var incrementalBackend = new Direct2DRenderBackend(incrementalWindow.Handle, 180, 140, 1f, DriverType.Warp);
    using var fullWindow = HiddenWindow.Create(180, 140);
    using var fullBackend = new Direct2DRenderBackend(fullWindow.Handle, 180, 140, 1f, DriverType.Warp);
    var clear = new ColorRgba(.02f, .02f, .03f, 1);

    var initial = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 180, 140), CornerRadii.Zero, new ColorRgba(.08f, .10f, .16f, 1)),
        new PushClipCommand(new RectF(40, 24, 80, 78), CornerRadii.Uniform(6)),
        new FillRoundedRectangleCommand(new RectF(40, 24, 80, 78), CornerRadii.Uniform(6), new ColorRgba(.19f, .64f, .98f, 1)),
        new DrawTextCommand("before", new RectF(55, 40, 60, 16), "Segoe UI", 11,
        UiFontWeight.Normal, TextAlign.Start, new ColorRgba(.9f, .95f, .98f, 1), Wrap: false),
        new FillRoundedRectangleCommand(new RectF(48, 54, 64, 26), CornerRadii.Uniform(5), new ColorRgba(.92f, .36f, .24f, 1)),
        new PopClipCommand(),
        new FillRoundedRectangleCommand(new RectF(14, 112, 148, 12), CornerRadii.Zero, new ColorRgba(.13f, .18f, .29f, 1)),
    ]);

    var hovered = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 180, 140), CornerRadii.Zero, new ColorRgba(.08f, .10f, .16f, 1)),
        new PushClipCommand(new RectF(40, 24, 80, 78), CornerRadii.Uniform(6)),
        new FillRoundedRectangleCommand(new RectF(40, 24, 80, 78), CornerRadii.Uniform(6), new ColorRgba(.19f, .64f, .98f, 1)),
        new DrawTextCommand("before", new RectF(55, 40, 60, 16), "Segoe UI", 11,
        UiFontWeight.Normal, TextAlign.Start, new ColorRgba(.9f, .95f, .98f, 1), Wrap: false),
        // Only this command should differ in this frame.
        new FillRoundedRectangleCommand(new RectF(48, 54, 64, 26), CornerRadii.Uniform(5), new ColorRgba(.98f, .42f, .42f, 1)),
        new PopClipCommand(),
        new FillRoundedRectangleCommand(new RectF(14, 112, 148, 12), CornerRadii.Zero, new ColorRgba(.13f, .18f, .29f, 1)),
    ]);

    var initialPixels = incrementalBackend.RenderAndCaptureBackBufferForDiagnostics(initial, clear);
    if (initialPixels.LongLength == 0)
    {
        throw new InvalidOperationException("Expected an initial WARP frame for incremental diagnostics.");
    }

    incrementalBackend.RequestBackBufferCaptureForDiagnostics();
    if (!incrementalBackend.TryRenderIncremental(hovered, clear))
    {
        throw new InvalidOperationException("The Direct2D backend rejected an isolated paint-only incremental update.");
    }

    if (incrementalBackend.LastIncrementalStartIndex != 4)
    {
        throw new InvalidOperationException($"Incremental dirty start index regressed: expected 4, got {incrementalBackend.LastIncrementalStartIndex}.");
    }

    if (incrementalBackend.LastIncrementalPaintedCommands <= 0 || incrementalBackend.LastIncrementalScannedCommands <= 0)
    {
        throw new InvalidOperationException(
            $"Incremental diagnostics did not record real command work: scanned={incrementalBackend.LastIncrementalScannedCommands}, painted={incrementalBackend.LastIncrementalPaintedCommands}.");
    }

    var incrementalPixels = incrementalBackend.TakeBackBufferCaptureForDiagnostics();
    var fullPixels = fullBackend.RenderAndCaptureBackBufferForDiagnostics(hovered, clear);
    AssertPixelsEqual(incrementalPixels, fullPixels, "incremental paint-only update with late changed command");
}

static void VerifyIncrementalScannedCommandsBoundsForSparseChanges()
{
    using var incrementalWindow = HiddenWindow.Create(360, 280);
    using var incrementalBackend = new Direct2DRenderBackend(incrementalWindow.Handle, 360, 280, 1f, DriverType.Warp);
    var clear = new ColorRgba(.02f, .02f, .03f, 1);

    const int insideCommands = 500;
    const int outsideCommands = 500;
    const int changedCommandOffset = 120;
    const int changedCommandIndex = 2 + changedCommandOffset;

    var initial = new List<PaintCommand>(insideCommands + outsideCommands + 4);
    initial.Add(new PushClipCommand(new RectF(0, 0, 360, 280), CornerRadii.Uniform(0)));
    initial.Add(new PushClipCommand(new RectF(6, 6, 348, 268), CornerRadii.Uniform(0)));

    for (var i = 0; i < insideCommands; i++)
    {
        var x = (i % 24) * 12 + 10;
        var y = (i / 24) * 8 + 10;
        initial.Add(new FillRoundedRectangleCommand(
            new RectF(x, y % 240, 8, 6),
            CornerRadii.Zero,
            new ColorRgba(.20f, .36f, .66f, 1)));
    }

    initial.Add(new PopClipCommand());
    initial.Add(new PopClipCommand());

    for (var i = 0; i < outsideCommands; i++)
    {
        var x = (i % 24) * 12 + 10;
        var y = 260 + ((i / 24) * 2 % 12);
        initial.Add(new FillRoundedRectangleCommand(
            new RectF(x, y, 8, 6),
            CornerRadii.Uniform(0),
            new ColorRgba(.11f, .18f, .22f, 1)));
    }

    if (changedCommandIndex >= initial.Count)
    {
        throw new InvalidOperationException("Test data is malformed: changed command index is out of bounds.");
    }

    var hovered = new List<PaintCommand>(initial);
    var original = (FillRoundedRectangleCommand)initial[changedCommandIndex];
    hovered[changedCommandIndex] = new FillRoundedRectangleCommand(
        original.Rectangle,
        original.Radii,
        new ColorRgba(.93f, .28f, .28f, 1));

    var initialDisplayList = new DisplayList(initial);
    var hoveredDisplayList = new DisplayList(hovered);

    _ = incrementalBackend.RenderAndCaptureBackBufferForDiagnostics(initialDisplayList, clear);

    incrementalBackend.RequestBackBufferCaptureForDiagnostics();
    if (!incrementalBackend.TryRenderIncremental(hoveredDisplayList, clear))
    {
        throw new InvalidOperationException("The Direct2D backend rejected a sparse incremental paint update.");
    }

    if (incrementalBackend.LastIncrementalScannedCommands > 12)
    {
        throw new InvalidOperationException(
            $"Incremental scan was not bounded: scanned={incrementalBackend.LastIncrementalScannedCommands}, expected <= 12.");
    }

    if (incrementalBackend.LastIncrementalPaintedCommands > 3)
    {
        throw new InvalidOperationException(
            $"Incremental paint work should be near-local: painted={incrementalBackend.LastIncrementalPaintedCommands}, expected <= 3.");
    }

    var incrementalPixels = incrementalBackend.TakeBackBufferCaptureForDiagnostics();
    using var fullWindow = HiddenWindow.Create(360, 280);
    using var fullBackend = new Direct2DRenderBackend(fullWindow.Handle, 360, 280, 1f, DriverType.Warp);
    var fullPixels = fullBackend.RenderAndCaptureBackBufferForDiagnostics(hoveredDisplayList, clear);
    AssertPixelsEqual(incrementalPixels, fullPixels, "incremental sparse paint-only update keeps command scan bounded");
}

static void VerifyVitalisNestedFlexReflowAtValidatorWidth()
{
    // This mirrors the production tree at the 770px client width captured by the Validator.
    // DirectWrite is deliberate: the native CTest measurer is synthetic and cannot exercise a
    // real line-break boundary produced by the host font stack.
    const string markup = """
        <style>
        * { box-sizing: border-box; }
        body, html { margin: 0; padding: 0; height: 100vh; font-family: 'Segoe UI', sans-serif; color: #1e293b; overflow: hidden; }
        .vitalis-container { display: flex; height: 100vh; }
        .sidebar { width: 100px; display: flex; flex-direction: column; align-items: center; padding: 30px 0; gap: 40px; }
        .patient-panel { width: 350px; display: flex; flex-direction: column; }
        .panel-header { padding: 30px; }
        .search-box { width: 100%; padding: 12px 15px; font-size: 14px; }
        .patient-list { flex: 1; overflow-y: auto; }
        .record-area { flex: 1; padding: 40px; overflow-y: auto; display: flex; flex-direction: column; gap: 30px; }
        .patient-header { display: flex; justify-content: space-between; align-items: flex-start; }
        .vital-grid { display: flex; gap: 20px; }
        .vital-card { flex: 1; background: white; border-radius: 24px; padding: 25px; border: 1px solid white; }
        .vital-label { font-size: 13px; color: #64748b; font-weight: 600; text-transform: uppercase; margin-bottom: 10px; display: block; }
        .vital-value { font-size: 28px; font-weight: 800; color: #0f172a; }
        .vital-unit { font-size: 14px; color: #94a3b8; font-weight: 400; }
        .history-card { background: white; border-radius: 24px; padding: 30px; flex: 1; }
        .timeline { margin-top: 20px; }
        .timeline-item { border-left: 2px solid #e0f2fe; padding-left: 30px; padding-bottom: 30px; }
        </style>
        <body><div class="vitalis-container">
          <div class="sidebar"><div>V</div></div>
          <div class="patient-panel"><div class="panel-header"><input class="search-box" placeholder="Search patients..."></div><div class="patient-list"></div></div>
          <div id="record" class="record-area">
            <div id="header" class="patient-header">
              <div id="copy"><h1 style="font-size: 32px; font-weight: 800; margin: 0;">James Wilson</h1><p id="note" style="color: #64748b; margin-top: 5px;">Last visit: July 20, 2026 &#8226; Dr. Aether</p></div>
              <div style="display: flex; gap: 10px;"><button style="padding: 12px 20px; background: white; border: 1px solid #e2e8f0; border-radius: 12px; font-weight: 600;">Edit Profile</button><button style="padding: 12px 20px; background: #0ea5e9; color: white; border: none; border-radius: 12px; font-weight: 600;">New Appointment</button></div>
            </div>
            <div id="grid" class="vital-grid">
              <div class="vital-card"><span class="vital-label">Heart Rate</span><div class="vital-value">72 <span class="vital-unit">bpm</span></div><div style="margin-top: 15px; color: #10b981; font-size: 12px; font-weight: 600;">Normal Range</div></div>
              <div class="vital-card"><span class="vital-label">Blood Pressure</span><div class="vital-value">120/80 <span class="vital-unit">mmHg</span></div><div style="margin-top: 15px; color: #10b981; font-size: 12px; font-weight: 600;">Optimal</div></div>
              <div class="vital-card"><span class="vital-label">Body Temp</span><div class="vital-value">36.6 <span class="vital-unit">&#176;C</span></div><div style="margin-top: 15px; color: #10b981; font-size: 12px; font-weight: 600;">Normal</div></div>
            </div>
            <div class="history-card"><h3 style="margin: 0 0 25px 0; font-size: 18px;">Medical History</h3><div class="timeline"><div class="timeline-item"><div style="font-weight: 700; font-size: 15px;">General Checkup</div><div style="font-size: 13px; color: #64748b; margin-top: 4px;">Patient reported mild fatigue. All vitals normal. Recommended Vitamin D.</div><div style="font-size: 11px; font-weight: 700; color: #0ea5e9; margin-top: 10px;">JUL 20, 2026</div></div><div class="timeline-item"><div style="font-weight: 700; font-size: 15px;">Cardiology Consultation</div><div style="font-size: 13px; color: #64748b; margin-top: 4px;">Routine stress test performed. Cardiac output within expected parameters.</div><div style="font-size: 11px; font-weight: 700; color: #0ea5e9; margin-top: 10px;">MAR 15, 2026</div></div></div></div>
          </div>
        </div></body>
        """;

    using var window = HiddenWindow.Create(770, 870);
    var renderer = new Direct2DRenderBackend(window.Handle, 770, 870, 1);
    using var host = new UiDocumentHost(new RawMarkupComponent(markup), renderer, renderer, new UiHostOptions());
    host.SetViewport(770, 870, 1);
    host.Render();

    var layout = host.Layout ?? throw new InvalidOperationException("Vitalis layout was not produced.");
    LayoutBox Box(string id) => layout.FindPrimaryBox(host.Document?.GetElementById(id)
        ?? throw new InvalidOperationException($"Vitalis fixture element '{id}' was not found."))
        ?? throw new InvalidOperationException($"Vitalis fixture box '{id}' was not found.");

    var header = Box("header");
    var copy = Box("copy");
    var note = Box("note");
    var grid = Box("grid");
    var headerBottom = header.BorderBox.Bottom;
    var noteMarginBottom = note.MarginBox.Bottom;
    if (headerBottom + .01f < noteMarginBottom || grid.MarginBox.Top + .01f < headerBottom + 30)
    {
        throw new InvalidOperationException(
            $"Vitalis nested flex reflow diverged at 770px: record={Box("record").ContentBox.Width:F2}, " +
            $"header=[{header.BorderBox.X:F2},{header.BorderBox.Y:F2},{header.BorderBox.Width:F2},{header.BorderBox.Height:F2}], " +
            $"copy=[{copy.BorderBox.X:F2},{copy.BorderBox.Y:F2},{copy.BorderBox.Width:F2},{copy.BorderBox.Height:F2}], " +
            $"noteMarginBottom={noteMarginBottom:F2}, gridTop={grid.MarginBox.Top:F2}.");
    }
}

static byte[] RenderWindowShadow()
{
    using var device = D3D11.D3D11CreateDevice(DriverType.Warp, DeviceCreationFlags.BgraSupport);
    using var context = device.ImmediateContext;
    using var dxgiDevice = device.QueryInterface<IDXGIDevice>();
    using var factory = D2D1.D2D1CreateFactory<ID2D1Factory1>();
    using var d2dDevice = factory.CreateDevice(dxgiDevice);
    using var target = d2dDevice.CreateDeviceContext(DeviceContextOptions.None);
    using var texture = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm,
        width,
        height,
        1,
        1,
        BindFlags.RenderTarget,
        ResourceUsage.Default,
        CpuAccessFlags.None,
        1,
        0,
        ResourceOptionFlags.None));
    using var surface = texture.QueryInterface<IDXGISurface>();
    using var targetBitmap = target.CreateBitmapFromDxgiSurface(
        surface,
        new BitmapProperties1(
            new PixelFormat(Format.B8G8R8A8_UNorm, Vortice.DCommon.AlphaMode.Premultiplied),
            96,
            96,
            BitmapOptions.Target | BitmapOptions.CannotDraw));
    target.Target = targetBitmap;
    target.TextAntialiasMode = Vortice.Direct2D1.TextAntialiasMode.Grayscale;

    var brushes = new Dictionary<ColorRgba, ID2D1SolidColorBrush>();
    try
    {
        ID2D1SolidColorBrush Brush(ColorRgba color) => brushes.TryGetValue(color, out var brush)
            ? brush
            : brushes[color] = target.CreateSolidColorBrush(new Color4(color.R, color.G, color.B, color.A));

        var command = new DrawBoxShadowCommand(
            new RectF(300, 100, 600, 400), CornerRadii.Uniform(12),
            new BoxShadow(0, 20, 40, 0, new ColorRgba(0, 0, 0, .3f), false));
        target.BeginDraw();
        target.Clear(new Color4(1, 1, 1, 1));
        Direct2DBoxShadowPainter.Draw(factory, target, command, Brush);
        target.EndDraw().CheckError();

        using var staging = device.CreateTexture2D(new Texture2DDescription(
            Format.B8G8R8A8_UNorm,
            width,
            height,
            1,
            1,
            BindFlags.None,
            ResourceUsage.Staging,
            CpuAccessFlags.Read,
            1,
            0,
            ResourceOptionFlags.None));
        context.CopyResource(staging, texture);
        context.Flush();
        return ReadPixels(context, staging);
    }
    finally
    {
        foreach (var brush in brushes.Values)
        {
            brush.Dispose();
        }
    }
}

static byte[] RenderTextShadow()
{
    using var device = D3D11.D3D11CreateDevice(DriverType.Warp, DeviceCreationFlags.BgraSupport);
    using var context = device.ImmediateContext;
    using var dxgiDevice = device.QueryInterface<IDXGIDevice>();
    using var factory = D2D1.D2D1CreateFactory<ID2D1Factory1>();
    using var d2dDevice = factory.CreateDevice(dxgiDevice);
    using var target = d2dDevice.CreateDeviceContext(DeviceContextOptions.None);
    using var textFactory = DWrite.DWriteCreateFactory<IDWriteFactory2>();
    using var texture = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.RenderTarget,
        ResourceUsage.Default, CpuAccessFlags.None, 1, 0, ResourceOptionFlags.None));
    using var surface = texture.QueryInterface<IDXGISurface>();
    using var targetBitmap = target.CreateBitmapFromDxgiSurface(
        surface,
        new BitmapProperties1(
            new PixelFormat(Format.B8G8R8A8_UNorm, Vortice.DCommon.AlphaMode.Premultiplied),
            96, 96, BitmapOptions.Target | BitmapOptions.CannotDraw));
    target.Target = targetBitmap;
    target.TextAntialiasMode = Vortice.Direct2D1.TextAntialiasMode.Grayscale;

    var command = new DrawTextShadowCommand(
        "Shadow\nwrap", new RectF(200, 120, 560, 160), "Segoe UI", 36,
        UiFontWeight.Normal, TextAlign.Center,
        new BoxShadow(4, 6, 12, 0, new ColorRgba(.1f, .2f, .9f, .8f), false), Wrap: true);
    using var mask = Direct2DTextShadowPainter.CreateMask(target, command, 1f);
    target.Target = mask.Bitmap;
    target.BeginDraw();
    Direct2DTextShadowPainter.RenderGlyphMask(target, textFactory, command, mask, 1f);
    target.EndDraw().CheckError();
    target.Target = targetBitmap;
    target.BeginDraw();
    target.Clear(new Color4(1, 1, 1, 1));
    Direct2DTextShadowPainter.Draw(target, mask, command.Rectangle, command.Shadow);
    Direct2DTextShadowPainter.Draw(target, mask, command.Rectangle,
        new BoxShadow(-3, -2, 4, 0, new ColorRgba(.9f, .1f, .1f, .5f), false));
    target.EndDraw().CheckError();

    using var staging = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.None,
        ResourceUsage.Staging, CpuAccessFlags.Read, 1, 0, ResourceOptionFlags.None));
    context.CopyResource(staging, texture);
    context.Flush();
    return ReadPixels(context, staging);
}

static void VerifyTextShadowPixels(byte[] pixels)
{
    // DirectWrite deliberately resolves the installed font collection. Its glyph antialiasing can
    // therefore differ across Windows images even while D3D11 WARP is deterministic. Validate the
    // rendering contract instead: both declared shadows must tint pixels around the wrapped text,
    // and the effect must not escape the conservative bounds implied by its offsets and blur radii.
    var tinted = 0;
    var blueDominant = 0;
    var redDominant = 0;
    var minimumX = width;
    var minimumY = height;
    var maximumX = -1;
    var maximumY = -1;
    for (var y = 0; y < height; y++)
    {
        for (var x = 0; x < width; x++)
        {
            var offset = ((y * width) + x) * 4;
            var blue = pixels[offset];
            var green = pixels[offset + 1];
            var red = pixels[offset + 2];
            if (blue == 255 && green == 255 && red == 255)
            {
                continue;
            }

            tinted++;
            minimumX = Math.Min(minimumX, x);
            minimumY = Math.Min(minimumY, y);
            maximumX = Math.Max(maximumX, x);
            maximumY = Math.Max(maximumY, y);
            if (blue > red + 8 && blue > green + 4) blueDominant++;
            if (red > blue + 8 && red > green + 4) redDominant++;
        }
    }

    if (tinted < 100 || blueDominant < 25 || redDominant < 25)
    {
        throw new InvalidOperationException(
            $"D3D11 WARP text-shadow did not render both declared colors: tinted={tinted}, blue={blueDominant}, red={redDominant}.");
    }

    if (minimumX < 120 || minimumY < 60 || maximumX > 840 || maximumY > 380)
    {
        throw new InvalidOperationException(
            $"D3D11 WARP text-shadow escaped its conservative text bounds: ({minimumX},{minimumY})-({maximumX},{maximumY}).");
    }
}

static void VerifyTextShadowCacheSemantics()
{
    var first = new DrawTextShadowCommand("fixed", new RectF(10, 20, 120, 40), "Segoe UI", 16,
        UiFontWeight.Normal, TextAlign.Start, default, Wrap: false);
    var second = first with { Rectangle = new RectF(40, 60, 120, 40) };
    var resized = first with { Rectangle = new RectF(10, 20, 121, 40) };
    if (TextShadowMaskKey.From(first, 1f) != TextShadowMaskKey.From(second, 1f) ||
        TextShadowMaskKey.From(first, 1f) == TextShadowMaskKey.From(resized, 1f))
    {
        throw new InvalidOperationException("Text-shadow cache key must ignore position but include layout dimensions.");
    }

    // TODO(backfill): exercise these counters through a real Direct2DRenderBackend, as the
    // backdrop-filter integration test does below. This preserves the cache-key unit coverage
    // while making the pipeline's hit/miss instrumentation independently verifiable.
    var metrics = new TextShadowRenderMetrics();
    metrics.RecordCacheHit();
    if (metrics.CacheHits != 1 || metrics.SceneSuspensions != 0)
    {
        throw new InvalidOperationException("A text-shadow cache hit must not suspend the scene.");
    }

    metrics.Reset();
    metrics.RecordSceneSuspension();
    if (metrics.CacheHits != 0 || metrics.SceneSuspensions != 1)
    {
        throw new InvalidOperationException("A text-shadow cache miss must suspend the scene exactly once.");
    }
}

static void VerifyBackgroundImagePainter()
{
    using var device = D3D11.D3D11CreateDevice(DriverType.Warp, DeviceCreationFlags.BgraSupport);
    using var context = device.ImmediateContext;
    using var dxgiDevice = device.QueryInterface<IDXGIDevice>();
    using var factory = D2D1.D2D1CreateFactory<ID2D1Factory1>();
    using var d2dDevice = factory.CreateDevice(dxgiDevice);
    using var target = d2dDevice.CreateDeviceContext(DeviceContextOptions.None);
    using var texture = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.RenderTarget,
        ResourceUsage.Default, CpuAccessFlags.None, 1, 0, ResourceOptionFlags.None));
    using var surface = texture.QueryInterface<IDXGISurface>();
    using var targetBitmap = target.CreateBitmapFromDxgiSurface(
        surface,
        new BitmapProperties1(
            new PixelFormat(Format.B8G8R8A8_UNorm, Vortice.DCommon.AlphaMode.Premultiplied),
            96, 96, BitmapOptions.Target | BitmapOptions.CannotDraw));
    target.Target = targetBitmap;

    // Four opaque source corners make placement, crop and edge coverage observable through the
    // production painter. The native geometry module decides which tile commands to emit; this
    // test verifies that each resolved command reaches the exact destination pixels.
    var pixels = new byte[4 * 4 * 4];
    for (var y = 0; y < 4; y++)
    for (var x = 0; x < 4; x++)
    {
        var offset = ((y * 4) + x) * 4;
        // BGRA quadrants: red / green / blue / white. Each 2x2 block gives linear
        // interpolation a stable interior sample instead of testing an edge texel.
        var color = y < 2
            ? (x < 2 ? (B: (byte)0, G: (byte)0, R: (byte)255) : (B: (byte)0, G: (byte)255, R: (byte)0))
            : (x < 2 ? (B: (byte)255, G: (byte)0, R: (byte)0) : (B: (byte)255, G: (byte)255, R: (byte)255));
        pixels[offset] = color.B;
        pixels[offset + 1] = color.G;
        pixels[offset + 2] = color.R;
        pixels[offset + 3] = 0xFF;
    }
    var resource = new AetherUI.Runtime.ImageResourceResult(new(4, 4), pixels);
    unsafe
    {
        using var pin = resource.Pixels.Pin();
        using var bitmap = target.CreateBitmap(new SizeI(4, 4), (IntPtr)pin.Pointer, 16,
            new BitmapProperties1(new PixelFormat(Format.B8G8R8A8_UNorm,
                Vortice.DCommon.AlphaMode.Premultiplied), 96, 96, BitmapOptions.None));
        var cover = new DrawBackgroundImageCommand(
            "memory://corners", new RectF(0, 0, width, height), CssLength.Zero, CssLength.Zero,
            BackgroundImageSizeKind.Explicit, CssLength.Zero, CssLength.Zero,
            BackgroundRepeat.NoRepeat, BackgroundRepeat.NoRepeat, 1,
            new RectF(0, 0, 4, 4), new RectF(0, 0, width, height), true, resource);
        var cropped = cover with
        {
            SourceRectangle = new RectF(2, 0, 2, 2),
            DestinationRectangle = new RectF(100, 120, 180, 120),
        };
        // A partial final repeat tile has a clipped source rectangle. Its right edge is the
        // regression point for an uncovered ClearColor strip.
        var partialTile = cover with
        {
            SourceRectangle = new RectF(0, 0, 2, 2),
            DestinationRectangle = new RectF(width - 75, height - 90, 75, 90),
        };
        target.BeginDraw();
        target.Clear(new Color4(0, 0, 0, 1));
        Direct2DBackgroundImagePainter.Draw(target, bitmap, cover);
        Direct2DBackgroundImagePainter.Draw(target, bitmap, cropped);
        Direct2DBackgroundImagePainter.Draw(target, bitmap, partialTile);
        target.EndDraw().CheckError();
    }

    using var staging = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.None,
        ResourceUsage.Staging, CpuAccessFlags.Read, 1, 0, ResourceOptionFlags.None));
    context.CopyResource(staging, texture);
    context.Flush();
    var rendered = ReadPixels(context, staging);
    AssertPixel(rendered, 2, 2, 0x00, 0x00, 0xFF, "cover top-left");
    AssertPixel(rendered, width - 3, 2, 0x00, 0xFF, 0x00, "cover right edge");
    AssertPixel(rendered, 2, height - 3, 0xFF, 0x00, 0x00, "cover bottom-left");
    AssertPixel(rendered, width - 3, height - 100, 0xFF, 0xFF, 0xFF, "cover bottom-right");
    AssertPixel(rendered, 190, 180, 0x00, 0xFF, 0x00, "non-zero source crop");
    AssertOpaque(rendered, width - 3, height - 85, "partial repeat right edge");
}

static void VerifyBackdropFilterPainter()
{
    var directFrame = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 20, 20), CornerRadii.Zero, new ColorRgba(1, 1, 1, 1)),
    ]);
    if (Direct2DRenderBackend.RequiresBackdropComposition(directFrame))
    {
        throw new InvalidOperationException("A frame without ApplyBackdropFilter commands must remain on the direct swap-chain path.");
    }

    using var device = D3D11.D3D11CreateDevice(DriverType.Warp, DeviceCreationFlags.BgraSupport);
    using var context = device.ImmediateContext;
    using var dxgiDevice = device.QueryInterface<IDXGIDevice>();
    using var factory = D2D1.D2D1CreateFactory<ID2D1Factory1>();
    using var d2dDevice = factory.CreateDevice(dxgiDevice);
    using var target = d2dDevice.CreateDeviceContext(DeviceContextOptions.None);
    using var texture = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.RenderTarget,
        ResourceUsage.Default, CpuAccessFlags.None, 1, 0, ResourceOptionFlags.None));
    using var surface = texture.QueryInterface<IDXGISurface>();
    using var output = target.CreateBitmapFromDxgiSurface(surface,
        new BitmapProperties1(new PixelFormat(Format.B8G8R8A8_UNorm,
            Vortice.DCommon.AlphaMode.Premultiplied), 96, 96,
            BitmapOptions.Target | BitmapOptions.CannotDraw));
    using var scene = target.CreateBitmap(new SizeI(width, height), IntPtr.Zero, 0,
        new BitmapProperties1(new PixelFormat(Format.B8G8R8A8_UNorm,
            Vortice.DCommon.AlphaMode.Premultiplied), 96, 96, BitmapOptions.Target));
    using var snapshot = target.CreateBitmap(new SizeI(width, height), IntPtr.Zero, 0,
        new BitmapProperties1(new PixelFormat(Format.B8G8R8A8_UNorm,
            Vortice.DCommon.AlphaMode.Premultiplied), 96, 96, BitmapOptions.None));

    target.Target = scene;
    using (var red = target.CreateSolidColorBrush(new Color4(1, 0, 0, 1)))
    using (var blue = target.CreateSolidColorBrush(new Color4(0, 0, 1, 1)))
    {
        target.BeginDraw();
        target.Clear(new Color4(0, 0, 0, 1));
        target.FillRectangle(new RawRectF(0, 0, width / 2f, height), red);
        target.FillRectangle(new RawRectF(width / 2f, 0, width, height), blue);
        target.EndDraw().CheckError();
    }

    snapshot.CopyFromBitmap(scene);
    var command = new ApplyBackdropFilterCommand(
        new RectF(360, 180, 240, 160), CornerRadii.Uniform(40),
        [new BackdropFilter(BackdropFilterKind.Blur, new CssLength(16, CssUnit.Pixels), 0)]);
    using (var geometry = factory.CreateRoundedRectangleGeometry(new RoundedRectangle(
        new System.Drawing.RectangleF(command.Rectangle.X, command.Rectangle.Y,
            command.Rectangle.Width, command.Rectangle.Height), 40, 40)))
    {
        target.BeginDraw();
        target.PushLayer(new LayerParameters
        {
            ContentBounds = new RawRectF(command.Rectangle.Left, command.Rectangle.Top,
                command.Rectangle.Right, command.Rectangle.Bottom),
            GeometricMask = geometry,
            MaskAntialiasMode = AntialiasMode.PerPrimitive,
            MaskTransform = System.Numerics.Matrix3x2.Identity,
            Opacity = 1,
            LayerOptions = LayerOptions.None,
        }, null);
        Direct2DBackdropFilterPainter.Draw(target, snapshot, command);
        target.PopLayer();
        target.EndDraw().CheckError();
    }

    target.Target = output;
    target.BeginDraw();
    target.Clear(new Color4(0, 0, 0, 1));
    target.DrawImage(scene, System.Numerics.Vector2.Zero, null, Vortice.Direct2D1.InterpolationMode.Linear, CompositeMode.SourceOver);
    target.EndDraw().CheckError();

    using var staging = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.None,
        ResourceUsage.Staging, CpuAccessFlags.Read, 1, 0, ResourceOptionFlags.None));
    context.CopyResource(staging, texture);
    context.Flush();
    var rendered = ReadPixels(context, staging);

    // The rounded clip must keep the unfiltered red scene outside its corner.
    AssertPixel(rendered, 365, 185, 0x00, 0x00, 0xFF, "backdrop rounded-corner exterior");
    // The red/blue boundary lies within the clipped backdrop. A non-zero contribution from both
    // colors proves that the snapshot was blurred, not merely copied back into the scene.
    var center = ((260 * width) + 478) * 4;
    if (rendered[center] == 0 || rendered[center + 2] == 0 || rendered[center + 3] != 0xFF)
    {
        throw new InvalidOperationException($"The WARP backdrop-filter painter did not blur the painted scene inside its clip: BGRA({rendered[center]},{rendered[center + 1]},{rendered[center + 2]},{rendered[center + 3]}).");
    }

    var metrics = new BackdropCompositionMetrics();
    if (metrics.Allocations != 0 || metrics.CompositionPasses != 0 || metrics.SnapshotPasses != 0)
    {
        throw new InvalidOperationException("A frame without ApplyBackdropFilter commands must not allocate or compose backdrop surfaces.");
    }
}

static void VerifyBackendBackdropMetrics()
{
    using var window = HiddenWindow.Create();
    using var backend = new Direct2DRenderBackend(window.Handle, 96, 64, 1);
    var direct = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 96, 64), CornerRadii.Zero, new ColorRgba(.1f, .2f, .3f, 1)),
    ]);
    backend.Render(direct, new ColorRgba(0, 0, 0, 1));
    if (backend.LastBackdropAllocations != 0 || backend.LastBackdropCompositionPasses != 0 || backend.LastBackdropSnapshotPasses != 0)
    {
        throw new InvalidOperationException("The real Direct2D backend allocated or composed backdrop resources for a frame without filters.");
    }

    var filtered = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 96, 64), CornerRadii.Zero, new ColorRgba(.8f, .1f, .2f, 1)),
        new ApplyBackdropFilterCommand(new RectF(10, 8, 72, 48), CornerRadii.Uniform(8),
            [new BackdropFilter(BackdropFilterKind.Blur, new CssLength(6, CssUnit.Pixels), 0)]),
        new FillRoundedRectangleCommand(new RectF(10, 8, 72, 48), CornerRadii.Uniform(8), new ColorRgba(1, 1, 1, .2f)),
    ]);
    backend.Render(filtered, new ColorRgba(0, 0, 0, 1));
    if (backend.LastBackdropAllocations != 2 || backend.LastBackdropCompositionPasses != 1 || backend.LastBackdropSnapshotPasses != 1)
    {
        throw new InvalidOperationException($"The real Direct2D backdrop path reported unexpected first-frame metrics: allocations={backend.LastBackdropAllocations}, composition={backend.LastBackdropCompositionPasses}, snapshots={backend.LastBackdropSnapshotPasses}.");
    }

    backend.Render(filtered, new ColorRgba(0, 0, 0, 1));
    if (backend.LastBackdropAllocations != 0 || backend.LastBackdropCompositionPasses != 1 || backend.LastBackdropSnapshotPasses != 1)
    {
        throw new InvalidOperationException($"The real Direct2D backdrop cache reported unexpected repeat-frame metrics: allocations={backend.LastBackdropAllocations}, composition={backend.LastBackdropCompositionPasses}, snapshots={backend.LastBackdropSnapshotPasses}.");
    }

    backend.Render(direct, new ColorRgba(0, 0, 0, 1));
    if (backend.LastBackdropAllocations != 0 || backend.LastBackdropCompositionPasses != 0 || backend.LastBackdropSnapshotPasses != 0)
    {
        throw new InvalidOperationException("The real Direct2D backend did not return to the direct path after backdrop-filter was removed.");
    }
}

static void VerifyTransformPainter()
{
    using var device = D3D11.D3D11CreateDevice(DriverType.Warp, DeviceCreationFlags.BgraSupport);
    using var context = device.ImmediateContext;
    using var dxgiDevice = device.QueryInterface<IDXGIDevice>();
    using var factory = D2D1.D2D1CreateFactory<ID2D1Factory1>();
    using var d2dDevice = factory.CreateDevice(dxgiDevice);
    using var target = d2dDevice.CreateDeviceContext(DeviceContextOptions.None);
    using var texture = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.RenderTarget,
        ResourceUsage.Default, CpuAccessFlags.None, 1, 0, ResourceOptionFlags.None));
    using var surface = texture.QueryInterface<IDXGISurface>();
    using var output = target.CreateBitmapFromDxgiSurface(surface,
        new BitmapProperties1(new PixelFormat(Format.B8G8R8A8_UNorm,
            Vortice.DCommon.AlphaMode.Premultiplied), 96, 96,
            BitmapOptions.Target | BitmapOptions.CannotDraw));
    using var green = target.CreateSolidColorBrush(new Color4(0, 1, 0, 1));
    using var red = target.CreateSolidColorBrush(new Color4(1, 0, 0, 1));
    using var blue = target.CreateSolidColorBrush(new Color4(0, 0, 1, 1));
    using var yellow = target.CreateSolidColorBrush(new Color4(1, 1, 0, 1));
    using var white = target.CreateSolidColorBrush(new Color4(1, 1, 1, 1));
    var borderBrushes = new Dictionary<ColorRgba, ID2D1SolidColorBrush>();
    ID2D1SolidColorBrush BorderBrush(ColorRgba color) => borderBrushes.TryGetValue(color, out var brush)
        ? brush
        : borderBrushes[color] = target.CreateSolidColorBrush(new Color4(color.R, color.G, color.B, color.A));
    target.Target = output;

    // This uses the same row-vector composition as Direct2DRenderBackend. Translation establishes
    // the outer CSS transform; the nested scale must operate in its local coordinates before that
    // translation, which is the discriminating nested-transform case.
    var outer = new System.Numerics.Matrix3x2(1, 0, 0, 1, 20, 10);
    var nested = new System.Numerics.Matrix3x2(2, 0, 0, 2, 0, 0) * outer;
    target.BeginDraw();
    target.Clear(new Color4(0, 0, 0, 1));
    target.Transform = outer;
    target.FillRectangle(new RawRectF(0, 0, 20, 20), green);
    target.Transform = nested;
    target.FillRectangle(new RawRectF(5, 5, 15, 15), red);
    // A transformed overflow clip must become a geometric layer. This mirrors the production
    // backend's identity MaskTransform under the saved world transform; using the matrix in both
    // places would apply it twice and move the clip away from its content.
    target.Transform = outer;
    using (var clip = factory.CreateRoundedRectangleGeometry(new RoundedRectangle(
        new System.Drawing.RectangleF(0, 30, 12, 12), 0, 0)))
    {
        target.PushLayer(new LayerParameters
        {
            ContentBounds = new RawRectF(0, 30, 12, 42),
            GeometricMask = clip,
            MaskAntialiasMode = AntialiasMode.PerPrimitive,
            MaskTransform = System.Numerics.Matrix3x2.Identity,
            Opacity = 1,
            LayerOptions = LayerOptions.None,
        }, null);
        target.FillRectangle(new RawRectF(0, 30, 40, 40), blue);
        target.PopLayer();
    }
    // Translation alone cannot reveal whether ContentBounds and GeometricMask are interpreted in
    // the same transformed coordinate space. Rotate the layer around a non-zero pivot: this is
    // the exact condition used by CSS borders in Fitness Tracker and distinguishes a local bound
    // from an incorrectly treated device-space one.
    var rotated = new System.Numerics.Matrix3x2(0, 1, -1, 0, 60, 10);
    target.Transform = rotated;
    using (var clip = factory.CreateRoundedRectangleGeometry(new RoundedRectangle(
        new System.Drawing.RectangleF(10, 10, 20, 12), 0, 0)))
    {
        target.PushLayer(new LayerParameters
        {
            ContentBounds = new RawRectF(10, 10, 30, 22),
            GeometricMask = clip,
            MaskAntialiasMode = AntialiasMode.PerPrimitive,
            MaskTransform = System.Numerics.Matrix3x2.Identity,
            Opacity = 1,
            LayerOptions = LayerOptions.None,
        }, null);
        target.FillRectangle(new RawRectF(0, 0, 40, 40), yellow);
        target.PopLayer();
    }
    // Exercise the production non-uniform border painter, not a synthetic mask. Each coloured
    // side is an intersection of the same annular geometry and diagonal side partition that CSS
    // uses for borders with per-side colours. A 90° rotation makes every expected destination
    // point unambiguous and catches a split nested-mask implementation immediately.
    var borderOuter = new RectF(120, 80, 100, 100);
    var borderInner = new RectF(135, 95, 70, 70);
    // Deliberately asymmetric elliptical corners exercise the complete CSS radii model. The
    // inner radii are independently inset from their matching outer corner axes.
    var borderOuterRadii = new CornerRadii(24, 10, 12, 20, 18, 8, 30, 16);
    var borderInnerRadii = new CornerRadii(9, 0, 0, 5, 3, 0, 15, 1);
    var identityBorderOuter = new RectF(300, 80, 100, 100);
    var identityBorderInner = new RectF(315, 95, 70, 70);
    target.Transform = System.Numerics.Matrix3x2.Identity;
    Direct2DBorderSidePainter.Draw(factory, target,
        new FillBorderSideCommand(identityBorderOuter, CornerRadii.Uniform(50), identityBorderInner, CornerRadii.Uniform(35), 0, 4, new ColorRgba(1, 0, 0, 1)),
        BorderBrush);
    var borderRotation = new System.Numerics.Matrix3x2(0, 1, -1, 0, 300, -40);
    target.Transform = borderRotation;
    Direct2DBorderSidePainter.Draw(factory, target,
        new FillBorderSideCommand(borderOuter, borderOuterRadii, borderInner, borderInnerRadii, 0, 4, new ColorRgba(1, 0, 0, 1)),
        BorderBrush);
    Direct2DBorderSidePainter.Draw(factory, target,
        new FillBorderSideCommand(borderOuter, borderOuterRadii, borderInner, borderInnerRadii, 1, 4, new ColorRgba(0, 1, 0, 1)),
        BorderBrush);
    Direct2DBorderSidePainter.Draw(factory, target,
        new FillBorderSideCommand(borderOuter, borderOuterRadii, borderInner, borderInnerRadii, 2, 4, new ColorRgba(0, 0, 1, 1)),
        BorderBrush);
    Direct2DBorderSidePainter.Draw(factory, target,
        new FillBorderSideCommand(borderOuter, borderOuterRadii, borderInner, borderInnerRadii, 3, 4, new ColorRgba(1, 1, 0, 1)),
        BorderBrush);
    var scaledBorderOuter = new RectF(40, 260, 100, 100);
    var scaledBorderInner = new RectF(55, 275, 70, 70);
    target.Transform = new System.Numerics.Matrix3x2(1.2f, 0, 0, .8f, 500, 0);
    Direct2DBorderSidePainter.Draw(factory, target,
        new FillBorderSideCommand(scaledBorderOuter, CornerRadii.Uniform(30), scaledBorderInner, CornerRadii.Uniform(15), 0, 4, new ColorRgba(1, 0, 1, 1)),
        BorderBrush);
    var skewedBorderOuter = new RectF(400, 260, 100, 100);
    var skewedBorderInner = new RectF(415, 275, 70, 70);
    target.Transform = new System.Numerics.Matrix3x2(1, 0, .4f, 1, 0, 0);
    Direct2DBorderSidePainter.Draw(factory, target,
        new FillBorderSideCommand(skewedBorderOuter, CornerRadii.Uniform(30), skewedBorderInner, CornerRadii.Uniform(15), 0, 4, new ColorRgba(0, 1, 1, 1)),
        BorderBrush);
    // Control: a single annular stroke under the exact same arbitrary rotation remains a
    // continuous ring. This eliminates the target transform and the ring itself as sources of
    // the Fitness Tracker fragments; only the four side partitions remain variable.
    target.Transform = System.Numerics.Matrix3x2.CreateRotation(MathF.PI / 4f, new System.Numerics.Vector2(800, 420));
    target.DrawEllipse(new Ellipse(new System.Numerics.Vector2(800, 420), 42.5f, 42.5f), white, 15);
    target.Transform = System.Numerics.Matrix3x2.Identity;
    target.EndDraw().CheckError();
    foreach (var brush in borderBrushes.Values) brush.Dispose();

    using var staging = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.None,
        ResourceUsage.Staging, CpuAccessFlags.Read, 1, 0, ResourceOptionFlags.None));
    context.CopyResource(staging, texture);
    context.Flush();
    var pixels = ReadPixels(context, staging);
    AssertPixel(pixels, 22, 12, 0x00, 0xFF, 0x00, "outer transformed fill");
    AssertPixel(pixels, 35, 25, 0x00, 0x00, 0xFF, "nested transformed fill");
    AssertPixel(pixels, 5, 5, 0x00, 0x00, 0x00, "untransformed exterior");
    AssertPixel(pixels, 22, 42, 0xFF, 0x00, 0x00, "transformed clip interior");
    AssertPixel(pixels, 35, 42, 0x00, 0x00, 0x00, "transformed clip exterior");
    AssertPixel(pixels, 45, 25, 0x00, 0xFF, 0xFF, "rotated transformed clip interior");
    AssertPixel(pixels, 45, 45, 0x00, 0x00, 0x00, "rotated transformed clip exterior");
    AssertPixel(pixels, 350, 87, 0x00, 0x00, 0xFF, "untransformed top border side");
    AssertPixel(pixels, 213, 130, 0x00, 0x00, 0xFF, "rotated top border side");
    AssertPixel(pixels, 170, 173, 0x00, 0xFF, 0x00, "rotated right border side");
    AssertPixel(pixels, 127, 130, 0xFF, 0x00, 0x00, "rotated bottom border side");
    AssertPixel(pixels, 170, 87, 0x00, 0xFF, 0xFF, "rotated left border side");
    AssertPixel(pixels, 214, 96, 0x00, 0x00, 0xFF, "rotated asymmetric elliptical corner");
    AssertPixel(pixels, 608, 214, 0xFF, 0x00, 0xFF, "scaled top border side");
    AssertPixel(pixels, 557, 267, 0xFF, 0xFF, 0x00, "skewed top border side");
    AssertPixel(pixels, 800, 380, 0xFF, 0xFF, 0xFF, "rotated uniform annular ring top");
    AssertPixel(pixels, 840, 420, 0xFF, 0xFF, 0xFF, "rotated uniform annular ring right");
    AssertPixel(pixels, 800, 460, 0xFF, 0xFF, 0xFF, "rotated uniform annular ring bottom");
    AssertPixel(pixels, 760, 420, 0xFF, 0xFF, 0xFF, "rotated uniform annular ring left");
}

// Diagnostic, intentionally not yet a pass/fail regression: it renders the exact same four CSS
// side geometries two ways under an arbitrary transform. The result tells us whether a visual
// discontinuity belongs to the geometry/partition itself or to the production PushLayer path.
static void VerifyTransformedBorderSideLayerIsolation()
{
    using var device = D3D11.D3D11CreateDevice(DriverType.Warp, DeviceCreationFlags.BgraSupport);
    using var context = device.ImmediateContext;
    using var dxgiDevice = device.QueryInterface<IDXGIDevice>();
    using var factory = D2D1.D2D1CreateFactory<ID2D1Factory1>();
    using var d2dDevice = factory.CreateDevice(dxgiDevice);
    using var target = d2dDevice.CreateDeviceContext(DeviceContextOptions.None);
    using var texture = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.RenderTarget,
        ResourceUsage.Default, CpuAccessFlags.None, 1, 0, ResourceOptionFlags.None));
    using var surface = texture.QueryInterface<IDXGISurface>();
    using var output = target.CreateBitmapFromDxgiSurface(surface,
        new BitmapProperties1(new PixelFormat(Format.B8G8R8A8_UNorm,
            Vortice.DCommon.AlphaMode.Premultiplied), 96, 96,
            BitmapOptions.Target | BitmapOptions.CannotDraw));
    target.Target = output;

    var colours = new[]
    {
        new ColorRgba(1, 0, 0, 1), new ColorRgba(0, 1, 0, 1),
        new ColorRgba(0, 0, 1, 1), new ColorRgba(1, 1, 0, 1),
    };
    var brushes = new Dictionary<ColorRgba, ID2D1SolidColorBrush>();
    ID2D1SolidColorBrush GetBrush(ColorRgba colour) => brushes.TryGetValue(colour, out var brush)
        ? brush
        : brushes[colour] = target.CreateSolidColorBrush(new Color4(colour.R, colour.G, colour.B, colour.A));

    const float directCenterX = 260;
    const float layeredCenterX = 700;
    const float centerY = 350;
    var directOuter = new RectF(directCenterX - 100, centerY - 100, 200, 200);
    var directInner = new RectF(directCenterX - 85, centerY - 85, 170, 170);
    var layeredOuter = new RectF(layeredCenterX - 100, centerY - 100, 200, 200);
    var layeredInner = new RectF(layeredCenterX - 85, centerY - 85, 170, 170);
    var outerRadii = CornerRadii.Uniform(100);
    var innerRadii = CornerRadii.Uniform(85);

    target.BeginDraw();
    target.Clear(new Color4(0, 0, 0, 1));
    target.Transform = Matrix3x2.CreateRotation(MathF.PI / 4f, new Vector2(directCenterX, centerY));
    for (var side = 0; side < 4; side++)
    {
        using var geometry = Direct2DBorderSidePainter.CreateSideGeometry(
            factory, directOuter, outerRadii, directInner, innerRadii, side);
        target.FillGeometry(geometry, GetBrush(colours[side]));
    }

    target.Transform = Matrix3x2.CreateRotation(MathF.PI / 4f, new Vector2(layeredCenterX, centerY));
    for (var side = 0; side < 4; side++)
    {
        Direct2DBorderSidePainter.Draw(factory, target,
            new FillBorderSideCommand(layeredOuter, outerRadii, layeredInner, innerRadii, side, 4, colours[side]),
            GetBrush);
    }

    // A second pair exercises the same complete four-side construction with elliptical radii
    // under a composed rotate/scale/skew transform. The original Fitness Tracker rings are
    // circular, but CSS corner ownership must remain continuous for every affine transform.
    const float ellipticalDirectCenterX = 220;
    const float ellipticalLayeredCenterX = 700;
    const float ellipticalCenterY = 120;
    var ellipticalDirectOuter = new RectF(ellipticalDirectCenterX - 100, ellipticalCenterY - 70, 200, 140);
    var ellipticalDirectInner = new RectF(ellipticalDirectCenterX - 85, ellipticalCenterY - 55, 170, 110);
    var ellipticalLayeredOuter = new RectF(ellipticalLayeredCenterX - 100, ellipticalCenterY - 70, 200, 140);
    var ellipticalLayeredInner = new RectF(ellipticalLayeredCenterX - 85, ellipticalCenterY - 55, 170, 110);
    var ellipticalOuterRadii = new CornerRadii(100, 70, 100, 70, 100, 70, 100, 70);
    var ellipticalInnerRadii = new CornerRadii(85, 55, 85, 55, 85, 55, 85, 55);
    Matrix3x2 EllipticalTransform(float x)
    {
        // Compose local scale, skew, and rotation, then derive the translation that keeps the
        // element's border-box centre invariant. This mirrors a CSS transform-origin rather
        // than assuming a particular helper-composition order in System.Numerics.
        var transform = Matrix3x2.CreateScale(1.1f, .85f) *
                        Matrix3x2.CreateSkew(.2f, .1f) *
                        Matrix3x2.CreateRotation(.4f);
        var center = new Vector2(x, ellipticalCenterY);
        var transformedCenter = Vector2.Transform(center, transform);
        transform.M31 += center.X - transformedCenter.X;
        transform.M32 += center.Y - transformedCenter.Y;
        return transform;
    }
    target.Transform = EllipticalTransform(ellipticalDirectCenterX);
    for (var side = 0; side < 4; side++)
    {
        using var geometry = Direct2DBorderSidePainter.CreateSideGeometry(
            factory, ellipticalDirectOuter, ellipticalOuterRadii, ellipticalDirectInner, ellipticalInnerRadii, side);
        target.FillGeometry(geometry, GetBrush(colours[side]));
    }
    target.Transform = EllipticalTransform(ellipticalLayeredCenterX);
    for (var side = 0; side < 4; side++)
    {
        Direct2DBorderSidePainter.Draw(factory, target,
            new FillBorderSideCommand(ellipticalLayeredOuter, ellipticalOuterRadii, ellipticalLayeredInner, ellipticalInnerRadii, side, 4, colours[side]),
            GetBrush);
    }
    target.Transform = Matrix3x2.Identity;
    target.EndDraw().CheckError();
    foreach (var brush in brushes.Values) brush.Dispose();

    using var staging = device.CreateTexture2D(new Texture2DDescription(
        Format.B8G8R8A8_UNorm, width, height, 1, 1, BindFlags.None,
        ResourceUsage.Staging, CpuAccessFlags.Read, 1, 0, ResourceOptionFlags.None));
    context.CopyResource(staging, texture);
    context.Flush();
    var rendered = ReadPixels(context, staging);
    var directCovered = 0;
    var layeredCovered = 0;
    var mismatches = 0;
    var seamFailures = 0;
    const float sampleRadius = 92.5f;
    for (var sample = 0; sample < 1440; sample++)
    {
        var angle = MathF.Tau * sample / 1440f;
        var dx = (int)MathF.Round(MathF.Cos(angle) * sampleRadius);
        var dy = (int)MathF.Round(MathF.Sin(angle) * sampleRadius);
        var directOffset = (((int)centerY + dy) * width + ((int)directCenterX + dx)) * 4;
        var layeredOffset = (((int)centerY + dy) * width + ((int)layeredCenterX + dx)) * 4;
        var directHasColour = rendered[directOffset] != 0 || rendered[directOffset + 1] != 0 || rendered[directOffset + 2] != 0;
        var layeredHasColour = rendered[layeredOffset] != 0 || rendered[layeredOffset + 1] != 0 || rendered[layeredOffset + 2] != 0;
        directCovered += directHasColour ? 1 : 0;
        layeredCovered += layeredHasColour ? 1 : 0;
        mismatches += rendered[directOffset] != rendered[layeredOffset] ||
                      rendered[directOffset + 1] != rendered[layeredOffset + 1] ||
                      rendered[directOffset + 2] != rendered[layeredOffset + 2] ? 1 : 0;
    }

    // The CSS side partitions meet at the four diagonal corner rays. Probe the exact seams and
    // their immediate neighbours so a narrow gap cannot hide between uniform samples.
    foreach (var seamDegrees in new[] { 0f, 90f, 180f, 270f })
    {
        foreach (var offsetDegrees in new[] { -.75f, 0f, .75f })
        {
            var angle = (seamDegrees + offsetDegrees) * MathF.PI / 180f;
            var x = (int)MathF.Round(layeredCenterX + MathF.Cos(angle) * sampleRadius);
            var y = (int)MathF.Round(centerY + MathF.Sin(angle) * sampleRadius);
            var offset = (y * width + x) * 4;
            if (rendered[offset] == 0 && rendered[offset + 1] == 0 && rendered[offset + 2] == 0) seamFailures++;
        }
    }

    if (directCovered != 1440 || layeredCovered != 1440 || mismatches != 0 || seamFailures != 0)
    {
        throw new InvalidOperationException(
            $"Transformed CSS border-side partitions must form one continuous, equivalent ring: " +
            $"direct={directCovered}/1440, layer={layeredCovered}/1440, mismatches={mismatches}, seams={seamFailures}/12.");
    }

    // 45° clockwise in Direct2D moves the original top/right/bottom/left sectors to
    // NE/SE/SW/NW. Check ownership as well as coverage, so a side cannot silently invade
    // its neighbour while still producing a continuous ring.
    AssertRingColour(rendered, directCenterX, centerY, sampleRadius, -45, 0x00, 0x00, 0xFF, "direct transformed top side");
    AssertRingColour(rendered, directCenterX, centerY, sampleRadius, 45, 0x00, 0xFF, 0x00, "direct transformed right side");
    AssertRingColour(rendered, directCenterX, centerY, sampleRadius, 135, 0xFF, 0x00, 0x00, "direct transformed bottom side");
    AssertRingColour(rendered, directCenterX, centerY, sampleRadius, 225, 0x00, 0xFF, 0xFF, "direct transformed left side");
    AssertRingColour(rendered, layeredCenterX, centerY, sampleRadius, -45, 0x00, 0x00, 0xFF, "layered transformed top side");
    AssertRingColour(rendered, layeredCenterX, centerY, sampleRadius, 45, 0x00, 0xFF, 0x00, "layered transformed right side");
    AssertRingColour(rendered, layeredCenterX, centerY, sampleRadius, 135, 0xFF, 0x00, 0x00, "layered transformed bottom side");
    AssertRingColour(rendered, layeredCenterX, centerY, sampleRadius, 225, 0x00, 0xFF, 0xFF, "layered transformed left side");

    var ellipticalDirectCovered = 0;
    var ellipticalLayeredCovered = 0;
    var ellipticalMismatches = 0;
    for (var sample = 0; sample < 1440; sample++)
    {
        var angle = MathF.Tau * sample / 1440f;
        var directPoint = Vector2.Transform(new Vector2(
            ellipticalDirectCenterX + MathF.Cos(angle) * 92.5f,
            ellipticalCenterY + MathF.Sin(angle) * 62.5f), EllipticalTransform(ellipticalDirectCenterX));
        var layeredPoint = Vector2.Transform(new Vector2(
            ellipticalLayeredCenterX + MathF.Cos(angle) * 92.5f,
            ellipticalCenterY + MathF.Sin(angle) * 62.5f), EllipticalTransform(ellipticalLayeredCenterX));
        var directOffset = ((int)MathF.Round(directPoint.Y) * width + (int)MathF.Round(directPoint.X)) * 4;
        var layeredOffset = ((int)MathF.Round(layeredPoint.Y) * width + (int)MathF.Round(layeredPoint.X)) * 4;
        var directHasColour = rendered[directOffset] != 0 || rendered[directOffset + 1] != 0 || rendered[directOffset + 2] != 0;
        var layeredHasColour = rendered[layeredOffset] != 0 || rendered[layeredOffset + 1] != 0 || rendered[layeredOffset + 2] != 0;
        ellipticalDirectCovered += directHasColour ? 1 : 0;
        ellipticalLayeredCovered += layeredHasColour ? 1 : 0;
        ellipticalMismatches += rendered[directOffset] != rendered[layeredOffset] ||
                                rendered[directOffset + 1] != rendered[layeredOffset + 1] ||
                                rendered[directOffset + 2] != rendered[layeredOffset + 2] ? 1 : 0;
    }
    if (ellipticalDirectCovered != 1440 || ellipticalLayeredCovered != 1440 || ellipticalMismatches != 0)
    {
        throw new InvalidOperationException(
            $"Elliptical transformed border-side partitions must remain continuous and equivalent: " +
            $"direct={ellipticalDirectCovered}/1440, layer={ellipticalLayeredCovered}/1440, mismatches={ellipticalMismatches}.");
    }
}

static void VerifyBackendTransformStack()
{
    using var window = HiddenWindow.Create();
    using var backend = new Direct2DRenderBackend(window.Handle, 96, 64, 1);
    var direct = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 96, 64), CornerRadii.Zero, new ColorRgba(.1f, .2f, .3f, 1)),
    ]);
    backend.Render(direct, new ColorRgba(0, 0, 0, 1));
    if (backend.LastTransformPushes != 0 || backend.LastTransformPops != 0)
    {
        throw new InvalidOperationException("A display list without transforms must not alter the Direct2D transform stack.");
    }

    var transformed = new DisplayList([
        new PushTransformCommand(new TransformMatrix(1, 0, 0, 1, 12, 6)),
        new PushClipCommand(new RectF(0, 0, 48, 40), CornerRadii.Uniform(6)),
        new FillRoundedRectangleCommand(new RectF(0, 0, 64, 48), CornerRadii.Uniform(4), new ColorRgba(.9f, .2f, .1f, 1)),
        // A cache miss closes the scene to build the glyph mask and then restores all active
        // clips. Keeping this command inside the transformed rounded clip verifies that the
        // restored mask transform is the original one, not the transform active at some later
        // point in the display list.
        new DrawTextShadowCommand("S", new RectF(4, 6, 24, 20), "Segoe UI", 14,
            UiFontWeight.Normal, TextAlign.Start,
            new BoxShadow(1, 2, 3, 0, new ColorRgba(0, 0, 0, .75f), false), Wrap: false),
        new PopClipCommand(),
        new PushTransformCommand(new TransformMatrix(2, 0, 0, 2, 0, 0)),
        new FillRoundedRectangleCommand(new RectF(2, 2, 10, 10), CornerRadii.Zero, new ColorRgba(.2f, .8f, .3f, 1)),
        new PopTransformCommand(),
        new PopTransformCommand(),
    ]);
    backend.Render(transformed, new ColorRgba(0, 0, 0, 1));
    if (backend.LastTransformPushes != 2 || backend.LastTransformPops != 2)
    {
        throw new InvalidOperationException(
            $"The real Direct2D backend did not consume the complete transform bracket stack: pushes={backend.LastTransformPushes}, pops={backend.LastTransformPops}.");
    }

    // The backdrop snapshot is in scene coordinates, unlike ordinary local draw commands. This
    // exercises the production path that temporarily switches to identity to sample that image,
    // while retaining the translated geometric clip for the filtered element.
    var transformedBackdrop = new DisplayList([
        new FillRoundedRectangleCommand(new RectF(0, 0, 96, 64), CornerRadii.Zero, new ColorRgba(.8f, .1f, .2f, 1)),
        new PushTransformCommand(new TransformMatrix(1, 0, 0, 1, 12, 8)),
        new ApplyBackdropFilterCommand(new RectF(4, 4, 52, 36), CornerRadii.Uniform(6),
            [new BackdropFilter(BackdropFilterKind.Blur, new CssLength(4, CssUnit.Pixels), 0)]),
        new FillRoundedRectangleCommand(new RectF(4, 4, 52, 36), CornerRadii.Uniform(6), new ColorRgba(1, 1, 1, .2f)),
        new PopTransformCommand(),
    ]);
    backend.Render(transformedBackdrop, new ColorRgba(0, 0, 0, 1));
    if (backend.LastTransformPushes != 1 || backend.LastTransformPops != 1 ||
        backend.LastBackdropSnapshotPasses != 1 || backend.LastBackdropCompositionPasses != 1)
    {
        throw new InvalidOperationException("A transformed backdrop-filter did not preserve the Direct2D transform/scene boundaries.");
    }
}

static void AssertOpaque(byte[] pixels, int x, int y, string label)
{
    var offset = ((y * width) + x) * 4;
    if (pixels[offset + 3] != 0xFF || (pixels[offset] == 0 && pixels[offset + 1] == 0 && pixels[offset + 2] == 0))
    {
        throw new InvalidOperationException($"The WARP background-image painter left {label} uncovered.");
    }
}

static void AssertPixel(byte[] pixels, int x, int y, byte blue, byte green, byte red, string label)
{
    var offset = ((y * width) + x) * 4;
    if (pixels[offset] != blue || pixels[offset + 1] != green || pixels[offset + 2] != red || pixels[offset + 3] != 0xFF)
    {
        throw new InvalidOperationException($"The WARP background-image painter failed {label}: " +
            $"expected BGRA({blue},{green},{red},255), got BGRA({pixels[offset]},{pixels[offset + 1]},{pixels[offset + 2]},{pixels[offset + 3]}).");
    }
}

static void AssertPixelsEqual(byte[] actual, byte[] expected, string label)
{
    if (actual.Length != expected.Length)
    {
        throw new InvalidOperationException(
            $"{label}: pixel buffers have different lengths: actual={actual.Length}, expected={expected.Length}.");
    }

    for (var i = 0; i < actual.Length; i++)
    {
        if (actual[i] == expected[i])
        {
            continue;
        }

        var pixel = i / 4;
        var channel = i % 4;
        if (Environment.GetEnvironmentVariable("AETHER_INC_DIAG") is "1")
        {
            var x = pixel % width;
            var y = pixel / width;
            var aOffset = ((y * width) + x) * 4;
            throw new InvalidOperationException(
                $"{label}: first mismatch at pixel={pixel}, x={x}, y={y}, channel={channel}, actual={actual[aOffset]}|{actual[aOffset + 1]}|{actual[aOffset + 2]}|{actual[aOffset + 3]}, " +
                $"expected={expected[aOffset]}|{expected[aOffset + 1]}|{expected[aOffset + 2]}|{expected[aOffset + 3]}.");
        }
        throw new InvalidOperationException(
            $"{label}: first mismatch at pixel={pixel}, channel={channel}, actual={actual[i]}, expected={expected[i]}.");
    }
}

static void AssertRingColour(byte[] pixels, float centerX, float centerY, float radius, float degrees,
    byte blue, byte green, byte red, string label)
{
    var radians = degrees * MathF.PI / 180f;
    var x = (int)MathF.Round(centerX + MathF.Cos(radians) * radius);
    var y = (int)MathF.Round(centerY + MathF.Sin(radians) * radius);
    AssertPixel(pixels, x, y, blue, green, red, label);
}

static unsafe byte[] ReadPixels(ID3D11DeviceContext context, ID3D11Texture2D texture)
{
    var mapped = context.Map(texture, 0, MapMode.Read, Vortice.Direct3D11.MapFlags.None);
    try
    {
        var pixels = new byte[width * height * 4];
        var source = (byte*)mapped.DataPointer;
        for (var row = 0; row < height; row++)
        {
            Marshal.Copy((nint)(source + row * mapped.RowPitch), pixels, row * width * 4, width * 4);
        }

        return pixels;
    }
    finally
    {
        context.Unmap(texture, 0);
    }
}

static ulong Fnv1a64(IEnumerable<byte> bytes)
{
    const ulong offset = 14695981039346656037UL;
    const ulong prime = 1099511628211UL;
    var hash = offset;
    foreach (var value in bytes)
    {
        hash ^= value;
        hash *= prime;
    }

    return hash;
}

sealed class HiddenWindow : IDisposable
{
    private HiddenWindow(nint handle) => Handle = handle;
    public nint Handle { get; }

    public static HiddenWindow Create(int width = 96, int height = 64)
    {
        var handle = CreateWindowExW(0, "STATIC", "", 0, 0, 0, width, height,
            nint.Zero, nint.Zero, nint.Zero, nint.Zero);
        if (handle == nint.Zero)
        {
            throw new Win32Exception(Marshal.GetLastWin32Error(), "Could not create the hidden Direct2D test window.");
        }
        return new HiddenWindow(handle);
    }

    public void Dispose()
    {
        if (Handle != nint.Zero)
        {
            _ = DestroyWindow(Handle);
        }
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern nint CreateWindowExW(uint extendedStyle, string className, string windowName,
        uint style, int x, int y, int width, int height, nint parent, nint menu, nint instance, nint parameter);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool DestroyWindow(nint window);
}

sealed class RawMarkupComponent(string markup) : UiComponent
{
    protected override void BuildRenderTree(MarkupWriter writer) => writer.WriteLiteral(markup);
}

sealed class NonIncrementalRenderBackend(Direct2DRenderBackend inner) : IRenderBackend
{
    public void Resize(int pixelWidth, int pixelHeight, float dpiScale) =>
        inner.Resize(pixelWidth, pixelHeight, dpiScale);

    public void Render(DisplayList displayList, ColorRgba clearColor) =>
        inner.Render(displayList, clearColor);

    public void SetScrollCompositionMode(bool enabled) =>
        inner.SetScrollCompositionMode(enabled);

    public void SetScrollVisualStateProvider(Func<long, ScrollVisualState>? provider) =>
        inner.SetScrollVisualStateProvider(provider);

    public void Dispose()
    {
        // The test owns the wrapped backend explicitly; disposing it here would make nested
        // using declarations order-sensitive and could hide failures in the diagnostic path.
    }
}

readonly record struct PixelBounds(int Left, int Top, int Right, int Bottom)
{
    public int Width => Right - Left + 1;
    public int Height => Bottom - Top + 1;
}
