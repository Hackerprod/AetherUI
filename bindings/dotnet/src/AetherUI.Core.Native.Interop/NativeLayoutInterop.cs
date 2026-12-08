using System.Runtime.InteropServices;

namespace AetherUI.Core.Native;

public readonly record struct NativeLayoutBox(
    IntPtr Handle,
    int Kind,
    IntPtr Element,
    string? Text,
    NativeRect MarginBox,
    NativeRect BorderBox,
    NativeRect PaddingBox,
    NativeRect ContentBox,
    bool IsAtomicControl,
    NativeScrollMetrics ScrollMetrics,
    NativeScrollbarGeometry ScrollbarGeometry,
    int ChildCount);

public enum NativeInputHitPart
{
    None = 0, Content = 1, HorizontalThumb = 2, VerticalThumb = 3,
    HorizontalTrack = 4, VerticalTrack = 5, ScrollbarCorner = 6,
}

public readonly record struct NativeInputHit(NativeInputHitPart Part, IntPtr Owner);

public sealed class NativeLayoutInterop : IDisposable
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FontMetricsDelegate(IntPtr style, IntPtr output, IntPtr userData);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate NativeTextMetrics MeasureDelegate(IntPtr text, IntPtr style, float maxWidth, IntPtr userData);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate NativeTextMetrics ContextualMeasureDelegate(
        IntPtr text, IntPtr style, float usedLineHeight, float maxWidth, IntPtr userData);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate NativeScrollOffset ScrollDelegate(IntPtr element, IntPtr userData);

    private readonly Func<string, NativeComputedStyle, float, NativeTextMetrics> _measure;
    private readonly MeasureDelegate _measureDelegate;
    private readonly ScrollDelegate _scrollDelegate;
    private readonly GCHandle _self;
    private readonly ContextualMeasureDelegate? _contextualDelegate;
    private readonly Func<string, NativeComputedStyle, float, float, NativeTextMetrics>? _contextual;
    private FontMetricsDelegate? _fontMetricsDelegate;
    private Func<NativeComputedStyle, NativeFontMetrics?>? _fontMetrics;
    private Func<IntPtr, NativeScrollOffset>? _scroll;
    private IntPtr _engine;

    public NativeLayoutInterop(Func<string, NativeComputedStyle, float, NativeTextMetrics> measure)
    {
        NativeAbiContract.EnsureCompatible();
        _measure = measure ?? throw new ArgumentNullException(nameof(measure));
        _measureDelegate = Measure;
        _scrollDelegate = Scroll;
        _self = GCHandle.Alloc(this);
        Throw(NativeMethods.LayoutCreate(Marshal.GetFunctionPointerForDelegate(_measureDelegate),
            GCHandle.ToIntPtr(_self), out _engine));
    }

    /// <summary>
    /// Opts into the contextual measurer (native ABI 0.41): the host receives the used line-height in CSS px,
    /// or a negative value for <c>line-height: normal</c>, and the engine's inline strut for a `normal` parent
    /// is measured by the host too. The legacy <paramref name="measure"/> stays registered for engine creation.
    /// </summary>
    public NativeLayoutInterop(Func<string, NativeComputedStyle, float, NativeTextMetrics> measure,
        Func<string, NativeComputedStyle, float, float, NativeTextMetrics> contextual) : this(measure)
    {
        _contextual = contextual ?? throw new ArgumentNullException(nameof(contextual));
        _contextualDelegate = ContextualMeasure;
        NativeMethods.LayoutSetContextualTextMeasurer(_engine,
            Marshal.GetFunctionPointerForDelegate(_contextualDelegate), GCHandle.ToIntPtr(_self));
        NativeMethods.LayoutSetTextMeasureOptions(_engine, TextMeasureNormalLineHeightNegative);
    }

    /// <summary>
    /// Opts into the inline box fragments (native ABI 0.49, AETHER_TEXT_MEASURE_INLINE_FRAGMENTS): the layout result then keeps one rectangle per
    /// line for every non-atomic inline element (<see cref="NativeLayoutResult.GetInlineFragments"/>). It needs the contextual measurer
    /// (the Chrome line model) and asks the font metrics callback for the font of every inline element, also without `vertical-align`.
    /// </summary>
    public void SetInlineFragments(bool enabled)
    {
        ObjectDisposedException.ThrowIf(_engine == IntPtr.Zero, this);
        if (_contextual is null) throw new InvalidOperationException("Inline fragments need the contextual text measurer (Chrome line model).");
        NativeMethods.LayoutSetTextMeasureOptions(_engine, TextMeasureNormalLineHeightNegative | (enabled ? TextMeasureInlineFragments : 0u));
    }

    /// <summary>
    /// Opts into Chrome's classic, layout-taking scrollbars (native ABI 0.47, AETHER_CAPABILITY_SCROLLBAR_MODEL): bars
    /// take space from the scroll container, <c>::-webkit-scrollbar</c> thickness applies. The default stays overlay
    /// (bars take no space), so hosts that do not call this keep every existing number. <paramref name="autoPx"/> is the
    /// native bar thickness in CSS px (Chrome headless / Fluent theme: 15); the engine scales it by the document DPI
    /// and rounds to whole device pixels.
    /// </summary>
    public void SetScrollbarModel(bool classic, float autoPx = DefaultScrollbarPx)
    {
        ObjectDisposedException.ThrowIf(_engine == IntPtr.Zero, this);
        var model = new NativeScrollbarModel((uint)Marshal.SizeOf<NativeScrollbarModel>(), classic ? 1 : 0, autoPx, 0);
        Throw(NativeMethods.LayoutSetScrollbarModel(_engine, in model));
    }

    /// <summary>
    /// Registers the font metrics callback (native ABI 0.48, AETHER_CAPABILITY_FONT_METRICS): ascent / descent (whole CSS px, no
    /// leading) and x-height of the font a style resolves to, used by <c>vertical-align: middle | text-top | text-bottom</c>. Returning
    /// <c>null</c> (or throwing) tells the engine the metrics are unknown (it then derives them from the line strut, x-height 0.56 x ascent).
    /// Pass <c>null</c> to clear. Must not be called while a layout is in progress.
    /// </summary>
    public void SetFontMetrics(Func<NativeComputedStyle, NativeFontMetrics?>? provider)
    {
        ObjectDisposedException.ThrowIf(_engine == IntPtr.Zero, this);
        _fontMetrics = provider;
        _fontMetricsDelegate = provider is null ? null : FontMetricsCallback;
        Throw(NativeMethods.LayoutSetFontMetrics(_engine,
            _fontMetricsDelegate is null ? IntPtr.Zero : Marshal.GetFunctionPointerForDelegate(_fontMetricsDelegate),
            provider is null ? IntPtr.Zero : GCHandle.ToIntPtr(_self)));
    }

    private const int StatusOk = 0, StatusInvalidArgument = -6;

    private static int FontMetricsCallback(IntPtr style, IntPtr output, IntPtr userData)
    {
        try
        {
            var self = (NativeLayoutInterop)GCHandle.FromIntPtr(userData).Target!;
            var provider = self._fontMetrics;
            if (provider is null || output == IntPtr.Zero) return StatusInvalidArgument;
            var current = Marshal.PtrToStructure<NativeFontMetrics>(output);
            if (current.Size < (uint)Marshal.SizeOf<NativeFontMetrics>()) return StatusInvalidArgument;
            var answer = provider(StyleRuntimeInterop.ReadStylePointer(style));
            if (answer is null) return StatusInvalidArgument;
            Marshal.StructureToPtr(current with { Ascent = answer.Value.Ascent, Descent = answer.Value.Descent, XHeight = answer.Value.XHeight }, output, false);
            return StatusOk;
        }
        catch
        {
            return StatusInvalidArgument;
        }
    }

    /// <summary>Native scrollbar thickness in CSS px used by Chrome headless (Fluent track constant 15, ui/native_theme/native_theme_fluent.h:35).</summary>
    public const float DefaultScrollbarPx = 15f;

    /// <summary>Mirror of AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE (aether_contextual_layout.h).</summary>
    internal const uint TextMeasureNormalLineHeightNegative = 1u;
    /// <summary>AETHER_TEXT_MEASURE_INLINE_FRAGMENTS (ABI 0.49): the result keeps the per-line rectangles of non-atomic inline elements.</summary>
    internal const uint TextMeasureInlineFragments = 2u;

    private static NativeTextMetrics ContextualMeasure(IntPtr text, IntPtr style, float used, float maxWidth, IntPtr userData)
    {
        try
        {
            var self = (NativeLayoutInterop)GCHandle.FromIntPtr(userData).Target!;
            return self._contextual!(Marshal.PtrToStringUTF8(text) ?? string.Empty,
                StyleRuntimeInterop.ReadStylePointer(style), used, maxWidth);
        }
        catch
        {
            return default;
        }
    }

    /// <summary>Prepares owned context scratch for the next layout. Call again after a DOM change.</summary>
    public bool PrepareTransitionContext(TransitionRuntimeInterop? runtime, NativeStyleMap currentStyles,
        NativeLayoutResult? previousLayout)
    {
        ObjectDisposedException.ThrowIf(_engine == IntPtr.Zero, this);
        ArgumentNullException.ThrowIfNull(currentStyles);
        Throw(NativeMethods.LayoutPrepareTransitionContext(_engine, runtime?.Handle ?? IntPtr.Zero,
            currentStyles.Handle, previousLayout?.Handle ?? IntPtr.Zero, out var changed));
        return changed != 0;
    }

    public NativeLayoutResult Layout(NativeDomDocument document, NativeStyleMap styles,
        float width, float height, Func<IntPtr, NativeScrollOffset> scroll)
    {
        ObjectDisposedException.ThrowIf(_engine == IntPtr.Zero, this);
        _scroll = scroll ?? throw new ArgumentNullException(nameof(scroll));
        Throw(NativeMethods.LayoutLayout(_engine, document.Handle, styles.Handle, width, height,
            Marshal.GetFunctionPointerForDelegate(_scrollDelegate), GCHandle.ToIntPtr(_self), out var result));
        return new NativeLayoutResult(result);
    }

    /// <summary>Queries logical input coordinates using the native clips and input policy.
    /// Coordinates have no implicit viewport rejection or clamping and may find an outside box.
    /// An owner's ordinary content contribution is its BorderBox, excluding margins.</summary>
    public IntPtr HitTest(NativeLayoutResult result, NativeStyleMap? currentStyles,
        float x, float y, Func<IntPtr, NativeScrollOffset> scroll)
    {
        ArgumentNullException.ThrowIfNull(result);
        ObjectDisposedException.ThrowIf(_engine == IntPtr.Zero, this);
        var previous = _scroll;
        _scroll = scroll ?? throw new ArgumentNullException(nameof(scroll));
        try
        {
            var scrollCallback = Marshal.GetFunctionPointerForDelegate(_scrollDelegate);
            var scrollData = GCHandle.ToIntPtr(_self);
            return currentStyles is null
                ? NativeMethods.LayoutResultHitTestWithScrollOffsets(result.Handle, x, y, scrollCallback, scrollData)
                : NativeMethods.LayoutResultHitTestWithStylesAndScrollOffsets(
                    result.Handle, currentStyles.Handle, x, y, scrollCallback, scrollData);
        }
        finally
        {
            _scroll = previous;
        }
    }

    /// <summary>Queries logical input coordinates using the native clips and input policy.
    /// Coordinates have no implicit viewport rejection or clamping and may find an outside box.
    /// An owner's ordinary content contribution is its BorderBox, excluding margins.</summary>
    public NativeInputHit HitTestInput(NativeLayoutResult result, NativeStyleMap? currentStyles,
        float x, float y, Func<IntPtr, NativeScrollOffset> scroll)
    {
        ArgumentNullException.ThrowIfNull(result);
        ObjectDisposedException.ThrowIf(_engine == IntPtr.Zero, this);
        var previous = _scroll;
        _scroll = scroll ?? throw new ArgumentNullException(nameof(scroll));
        try
        {
            Throw(NativeMethods.LayoutResultHitTestInput(result.Handle, currentStyles?.Handle ?? IntPtr.Zero,
                x, y, Marshal.GetFunctionPointerForDelegate(_scrollDelegate), GCHandle.ToIntPtr(_self),
                out var part, out var owner));
            return new NativeInputHit(part, owner);
        }
        finally { _scroll = previous; }
    }

    public NativeScrollbarGeometry GetScrollbarGeometryAtOffset(IntPtr box, NativeScrollOffset offset) =>
        NativeMethods.LayoutBoxGetScrollbarGeometryAtOffset(box, offset);

    public void Dispose()
    {
        if (_engine != IntPtr.Zero) NativeMethods.LayoutDestroy(_engine);
        _engine = IntPtr.Zero;
        if (_self.IsAllocated) _self.Free();
        GC.SuppressFinalize(this);
    }

    private static NativeTextMetrics Measure(IntPtr text, IntPtr style, float maxWidth, IntPtr userData)
    {
        try
        {
            var self = (NativeLayoutInterop)GCHandle.FromIntPtr(userData).Target!;
            return self._measure(Marshal.PtrToStringUTF8(text) ?? string.Empty,
                StyleRuntimeInterop.ReadStylePointer(style), maxWidth);
        }
        catch { return default; }
    }

    private static NativeScrollOffset Scroll(IntPtr element, IntPtr userData)
    {
        try { return ((NativeLayoutInterop)GCHandle.FromIntPtr(userData).Target!)._scroll?.Invoke(element) ?? default; }
        catch { return default; }
    }

    private static void Throw(int status)
    {
        if (status != 0) throw new InvalidOperationException($"Native AetherUI call failed with status {status}.");
    }
}

public sealed class NativeLayoutResult : IDisposable
{
    private IntPtr _handle;

    internal NativeLayoutResult(IntPtr handle) => _handle = handle;

    public NativeLayoutBox Root => Read(NativeMethods.LayoutResultGetRoot(Handle));
    public int PaintOrderCount => NativeMethods.LayoutResultGetPaintOrderCount(Handle);
    public int ViewportOverflowX => NativeMethods.LayoutResultGetViewportOverflowX(Handle);
    public int ViewportOverflowY => NativeMethods.LayoutResultGetViewportOverflowY(Handle);
    public NativeLayoutBox GetPaintOrderBox(int index) => Read(NativeMethods.LayoutResultGetPaintOrderBox(Handle, index));
    public NativeLayoutBox GetChild(NativeLayoutBox box, int index) => Read(NativeMethods.LayoutBoxGetChild(box.Handle, index));

    /// <summary>Inline box fragments of a non-atomic inline element (ABI 0.49): one per line, resolved against the current
    /// position of the layout. Empty when the host did not opt into the Chrome line model, the element has no content on a
    /// line, or it contains a block.</summary>
    public NativeInlineFragment[] GetInlineFragments(IntPtr nativeElement)
    {
        if (nativeElement == IntPtr.Zero) return [];
        var count = NativeMethods.LayoutResultGetInlineFragmentCount(Handle, nativeElement);
        if (count <= 0) return [];
        var result = new NativeInlineFragment[count];
        for (var index = 0; index < count; index++)
        {
            var fragment = new NativeInlineFragment { Size = (uint)Marshal.SizeOf<NativeInlineFragment>() };
            if (NativeMethods.LayoutResultGetInlineFragment(Handle, nativeElement, index, ref fragment) != 0) return [];
            result[index] = fragment;
        }
        return result;
    }

    public void Dispose()
    {
        var handle = Interlocked.Exchange(ref _handle, IntPtr.Zero);
        if (handle != IntPtr.Zero) NativeMethods.LayoutResultDestroy(handle);
        GC.SuppressFinalize(this);
    }

    internal IntPtr Handle => _handle != IntPtr.Zero ? _handle : throw new ObjectDisposedException(nameof(NativeLayoutResult));

    private static NativeLayoutBox Read(IntPtr box) => new(
        box,
        NativeMethods.LayoutBoxGetKind(box),
        NativeMethods.LayoutBoxGetElement(box),
        NativeStrings.MarshalToStringAndFree(NativeMethods.LayoutBoxGetText(box)),
        NativeMethods.LayoutBoxGetMarginBox(box),
        NativeMethods.LayoutBoxGetBorderBox(box),
        NativeMethods.LayoutBoxGetPaddingBox(box),
        NativeMethods.LayoutBoxGetContentBox(box),
        NativeMethods.LayoutBoxIsAtomic(box) != 0,
        NativeMethods.LayoutBoxGetScrollMetrics(box),
        NativeMethods.LayoutBoxGetScrollbarGeometry(box),
        NativeMethods.LayoutBoxGetChildCount(box));
}
