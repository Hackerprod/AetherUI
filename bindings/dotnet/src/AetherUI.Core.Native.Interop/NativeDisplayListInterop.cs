using System.Runtime.InteropServices;

namespace AetherUI.Core.Native;

public sealed class NativeDisplayListInterop : IDisposable
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate NativeTextMetrics MeasureDelegate(IntPtr text, IntPtr style, float maxWidth, IntPtr userData);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ImageDimensionsDelegate(IntPtr source, out NativeImageSize size, IntPtr userData);
    [StructLayout(LayoutKind.Sequential)] private readonly record struct NativeImageSize(float Width, float Height);

    private readonly Func<string, NativeComputedStyle, float, NativeTextMetrics> _measure;
    private readonly MeasureDelegate _measureDelegate;
    private readonly Func<string, (float Width, float Height)?>? _imageDimensions;
    private readonly ImageDimensionsDelegate? _imageDimensionsDelegate;
    private readonly GCHandle _self;
    private readonly int _commandSize;
    private IntPtr _builder;
    // TEXT-EDIT P1: aether_font_metrics_fn of the edit view (the caret is as tall as ascent + descent).
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FontMetricsDelegate(IntPtr style, IntPtr output, IntPtr userData);
    private Func<NativeComputedStyle, NativeFontMetrics?>? _fontMetrics;
    private readonly FontMetricsDelegate _fontMetricsDelegate;

    public NativeDisplayListInterop(Func<string, NativeComputedStyle, float, NativeTextMetrics> measure,
        Func<string, (float Width, float Height)?>? imageDimensions = null)
    {
        _commandSize = NativeAbiContract.EnsureCompatible();
        _measure = measure ?? throw new ArgumentNullException(nameof(measure));
        _measureDelegate = Measure;
        _imageDimensions = imageDimensions;
        _imageDimensionsDelegate = imageDimensions is null ? null : ImageDimensions;
        _fontMetricsDelegate = FontMetricsCallback;
        _self = GCHandle.Alloc(this);
        Throw(NativeMethods.DisplayListBuilderCreate(Marshal.GetFunctionPointerForDelegate(_measureDelegate),
            GCHandle.ToIntPtr(_self), out _builder));
        if (_imageDimensionsDelegate is not null)
            NativeMethods.DisplayListBuilderSetImageDimensionsCallback(_builder,
                Marshal.GetFunctionPointerForDelegate(_imageDimensionsDelegate), GCHandle.ToIntPtr(_self));
    }

    public IReadOnlyList<NativePaintCommand> Build(NativeLayoutResult layout, NativeStyleMap currentStyles, IntPtr focusedElement)
    {
        ObjectDisposedException.ThrowIf(_builder == IntPtr.Zero, this);
        ArgumentNullException.ThrowIfNull(currentStyles);
        Throw(NativeMethods.DisplayListBuildWithStyles(_builder, layout.Handle, currentStyles.Handle, focusedElement, out var list));
        return ReadList(list);
    }

    public IReadOnlyList<NativePaintCommand> BuildNode(
        NativeLayoutResult layout,
        NativeStyleMap currentStyles,
        IntPtr element,
        IntPtr focusedElement)
    {
        ObjectDisposedException.ThrowIf(_builder == IntPtr.Zero, this);
        ArgumentNullException.ThrowIfNull(currentStyles);
        Throw(NativeMethods.DisplayListBuildNodeWithStyles(_builder, layout.Handle, currentStyles.Handle,
            element, focusedElement, out var list));
        return ReadList(list);
    }

    /// <summary>
    /// Attaches the CSS transition runtime so the builder consumes per-element opacity/transform
    /// overrides while transitions are active. Called once after builder creation; a null runtime
    /// restores the byte-identical no-override path.
    /// </summary>
    public void SetTransitionRuntime(IntPtr runtime)
    {
        ObjectDisposedException.ThrowIf(_builder == IntPtr.Zero, this);
        NativeMethods.DisplayListBuilderSetTransitionRuntime(_builder, runtime);
    }

    /// <summary>Optional provider of the primary font's ascent / descent for the caret height (Blink: the text fragment is ascent + descent tall). Null = the measurer strut is used.</summary>
    public void SetFontMetricsProvider(Func<NativeComputedStyle, NativeFontMetrics?>? provider) => _fontMetrics = provider;

    private static int FontMetricsCallback(IntPtr style, IntPtr output, IntPtr userData)
    {
        const int invalidArgument = -6;
        try
        {
            var self = (NativeDisplayListInterop)GCHandle.FromIntPtr(userData).Target!;
            var provider = self._fontMetrics;
            if (provider is null || output == IntPtr.Zero) return invalidArgument;
            var current = Marshal.PtrToStructure<NativeFontMetrics>(output);
            if (current.Size < (uint)Marshal.SizeOf<NativeFontMetrics>()) return invalidArgument;
            var answer = provider(StyleRuntimeInterop.ReadStylePointer(style));
            if (answer is null) return invalidArgument;
            Marshal.StructureToPtr(current with { Ascent = answer.Value.Ascent, Descent = answer.Value.Descent, XHeight = answer.Value.XHeight }, output, false);
            return 0;
        }
        catch { return invalidArgument; }
    }

    private const uint ViewCaretVisible = 1;

    private unsafe NativeTextEditView MakeView(char* value, int length, int anchor, int focus, float scrollX, bool caretVisible) => new()
    {
        Size = (uint)sizeof(NativeTextEditView),
        Flags = caretVisible ? ViewCaretVisible : 0,
        Value = (IntPtr)value,
        ValueLength = (nuint)length,
        Anchor = anchor,
        Focus = focus,
        ScrollX = scrollX,
        FontMetrics = _fontMetrics is null ? IntPtr.Zero : Marshal.GetFunctionPointerForDelegate(_fontMetricsDelegate),
        FontMetricsUserData = _fontMetrics is null ? IntPtr.Zero : GCHandle.ToIntPtr(_self),
    };

    /// <summary>
    /// TEXT-EDIT P1 (ABI 0.50): the host's snapshot of the focused text control for the next builds (caret, horizontal scroll). The engine copies
    /// <paramref name="value"/>. Offsets are UTF-16 units. <see cref="ClearTextEditView"/> restores the historic end-of-text caret.
    /// </summary>
    public unsafe void SetTextEditView(IntPtr element, string value, int anchor, int focus, float scrollX, bool caretVisible)
    {
        ObjectDisposedException.ThrowIf(_builder == IntPtr.Zero, this);
        fixed (char* pointer = value)
        {
            var view = MakeView(pointer, value.Length, anchor, focus, scrollX, caretVisible);
            Throw(NativeMethods.DisplayListBuilderSetTextEditView(_builder, element, in view));
        }
    }

    public void ClearTextEditView()
    {
        ObjectDisposedException.ThrowIf(_builder == IntPtr.Zero, this);
        Throw(NativeMethods.DisplayListBuilderClearTextEditView(_builder, IntPtr.Zero, IntPtr.Zero));
    }

    /// <summary>Caret offset (UTF-16 units) for a click at <paramref name="x"/> (layout space: the point minus the ancestors' scroll offsets).</summary>
    public unsafe int TextEditOffsetAtPoint(NativeLayoutResult layout, NativeStyleMap styles, IntPtr element, string value, int anchor, int focus, float scrollX, float x)
    {
        ObjectDisposedException.ThrowIf(_builder == IntPtr.Zero, this);
        fixed (char* pointer = value)
        {
            var view = MakeView(pointer, value.Length, anchor, focus, scrollX, false);
            Throw(NativeMethods.DisplayListBuilderTextEditOffsetAtPoint(_builder, layout.Handle, styles.Handle, element, in view, x, out var offset));
            return offset;
        }
    }

    /// <summary>The caret rectangle of <paramref name="offset"/> as painted, in layout space.</summary>
    public unsafe NativeRect TextEditCaretRect(NativeLayoutResult layout, NativeStyleMap styles, IntPtr element, string value, int anchor, int focus, float scrollX, int offset)
    {
        ObjectDisposedException.ThrowIf(_builder == IntPtr.Zero, this);
        fixed (char* pointer = value)
        {
            var view = MakeView(pointer, value.Length, anchor, focus, scrollX, false);
            Throw(NativeMethods.DisplayListBuilderTextEditCaretRect(_builder, layout.Handle, styles.Handle, element, in view, offset, out var rect));
            return rect;
        }
    }

    /// <summary>The scroll offset that keeps the caret of <paramref name="offset"/> visible, starting from <paramref name="scrollX"/>.</summary>
    public unsafe float TextEditReveal(NativeLayoutResult layout, NativeStyleMap styles, IntPtr element, string value, int anchor, int focus, float scrollX, int offset)
    {
        ObjectDisposedException.ThrowIf(_builder == IntPtr.Zero, this);
        fixed (char* pointer = value)
        {
            var view = MakeView(pointer, value.Length, anchor, focus, scrollX, false);
            Throw(NativeMethods.DisplayListBuilderTextEditReveal(_builder, layout.Handle, styles.Handle, element, in view, offset, out var scroll));
            return scroll;
        }
    }

    private IReadOnlyList<NativePaintCommand> ReadList(IntPtr list)
    {
        try
        {
            var commands = new List<NativePaintCommand>(NativeMethods.DisplayListGetCount(list));
            for (var index = 0; index < NativeMethods.DisplayListGetCount(list); index++)
            {
                commands.Add(ReadCommand(list, index, _commandSize));
            }
            return commands;
        }
        finally { NativeMethods.DisplayListDestroy(list); }
    }

    public void Dispose()
    {
        if (_builder != IntPtr.Zero) NativeMethods.DisplayListBuilderDestroy(_builder);
        _builder = IntPtr.Zero;
        if (_self.IsAllocated) _self.Free();
        GC.SuppressFinalize(this);
    }

    private static NativeTextMetrics Measure(IntPtr text, IntPtr style, float maxWidth, IntPtr userData)
    {
        try
        {
            var self = (NativeDisplayListInterop)GCHandle.FromIntPtr(userData).Target!;
            return self._measure(Marshal.PtrToStringUTF8(text) ?? string.Empty,
                StyleRuntimeInterop.ReadStylePointer(style), maxWidth);
        }
        catch { return default; }
    }

    private static int ImageDimensions(IntPtr source, out NativeImageSize size, IntPtr userData)
    {
        size = default;
        try
        {
            var self = (NativeDisplayListInterop)GCHandle.FromIntPtr(userData).Target!;
            var dimensions = self._imageDimensions?.Invoke(Marshal.PtrToStringUTF8(source) ?? string.Empty);
            if (dimensions is not { } value || value.Width <= 0 || value.Height <= 0) return 0;
            size = new(value.Width, value.Height);
            return 1;
        }
        catch { return 0; }
    }

    private static NativePaintCommand ReadCommand(IntPtr list, int index, int commandSize)
    {
        var memory = Marshal.AllocHGlobal(commandSize);
        try
        {
            Marshal.Copy(new byte[commandSize], 0, memory, commandSize);
            Throw(NativeMethods.DisplayListGetCommand(list, index, memory));
            var bytes = new byte[commandSize];
            Marshal.Copy(memory, bytes, 0, commandSize);
            var tag = BitConverter.ToInt32(bytes, NativePaintCommandLayout.Tag);
            var text = tag is 4 or 5 or 9 ? Marshal.PtrToStringUTF8(Pointer(bytes, NativePaintCommandLayout.TextPointer)) : null;
            var imageSource = tag == 10
                ? Marshal.PtrToStringUTF8(Pointer(bytes, NativePaintCommandLayout.BackgroundImageSource))
                : null;
            var gradient = tag switch
            {
                2 => CopyGradient(bytes, NativePaintCommandLayout.GradientData),
                5 => CopyGradient(bytes, NativePaintCommandLayout.TextGradientData),
                _ => null,
            };
            var backdropFilters = tag == 11 ? CopyBackdropFilters(bytes) : null;
            return new NativePaintCommand(tag, bytes, text, gradient, imageSource, backdropFilters);
        }
        finally
        {
            NativeMethods.PaintCommandFree(memory);
            Marshal.FreeHGlobal(memory);
        }
    }

    private static void Throw(int status)
    {
        if (status != 0) throw new InvalidOperationException($"Native AetherUI call failed with status {status}.");
    }

    private static IntPtr Pointer(byte[] bytes, int offset) => IntPtr.Size == 8
        ? new IntPtr(BitConverter.ToInt64(bytes, offset))
        : new IntPtr(BitConverter.ToInt32(bytes, offset));

    private static NativeGradient CopyGradient(byte[] bytes, int offset)
    {
        var directionX = BitConverter.ToSingle(bytes, offset);
        var directionY = BitConverter.ToSingle(bytes, offset + 4);
        var stopsPointer = Pointer(bytes, offset + 8);
        var count = BitConverter.ToInt32(bytes, offset + 16);
        if (count < 0 || count > 4096)
            throw new InvalidOperationException($"Native paint gradient stop count {count} exceeds the ABI safety limit.");
        var stops = new NativeGradientStop[Math.Max(0, count)];
        for (var index = 0; index < stops.Length; index++)
        {
            var raw = new byte[52];
            Marshal.Copy(stopsPointer + index * 52, raw, 0, raw.Length);
            stops[index] = new NativeGradientStop(
                new NativeColor(BitConverter.ToSingle(raw, 0), BitConverter.ToSingle(raw, 4),
                    BitConverter.ToSingle(raw, 8), BitConverter.ToSingle(raw, 12)),
                default, false, BitConverter.ToSingle(raw, 44));
        }
        return new NativeGradient(directionX, directionY, stops);
    }

    private static NativeBackdropFilter[] CopyBackdropFilters(byte[] bytes)
    {
        var items = Pointer(bytes, NativePaintCommandLayout.BackdropFilters);
        var count = Math.Max(0, BitConverter.ToInt32(bytes, NativePaintCommandLayout.BackdropFilterCount));
        if (items == IntPtr.Zero || count == 0) return [];
        const int itemSize = 36; // int kind + aether_css_length (28 bytes) + float scalar
        var result = new NativeBackdropFilter[count];
        for (var index = 0; index < count; index++)
        {
            var raw = new byte[itemSize];
            Marshal.Copy(items + index * itemSize, raw, 0, raw.Length);
            result[index] = new(
                BitConverter.ToInt32(raw, 0),
                new NativeLength(BitConverter.ToSingle(raw, 4), BitConverter.ToInt32(raw, 8),
                    BitConverter.ToSingle(raw, 12), BitConverter.ToSingle(raw, 16), BitConverter.ToSingle(raw, 20),
                    BitConverter.ToSingle(raw, 24), BitConverter.ToSingle(raw, 28)),
                BitConverter.ToSingle(raw, 32));
        }
        return result;
    }
}

/// <summary>Raw ABI command copy. RenderingInterop decodes it into the existing managed paint records.</summary>
public sealed record NativePaintCommand(int Tag, byte[] Bytes, string? Text, NativeGradient? Gradient, string? ImageSource,
    IReadOnlyList<NativeBackdropFilter>? BackdropFilters);
