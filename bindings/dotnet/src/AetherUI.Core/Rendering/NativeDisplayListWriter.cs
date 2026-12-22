using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Text;
using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Primitives;

namespace AetherUI.Rendering;

/// <summary>Qué hizo <see cref="NativeDisplayListWriter"/> con los comandos que la ruta general del núcleo no pinta.</summary>
public readonly record struct NativeDisplayListWriteReport(
    int Commands, int ScrollOffsets, int ScrollbarChromes, int SkippedBackdropFilters, int ApproximatedTextGradients, int SkippedImages);

/// <summary>
/// Render propio, T6.16: escribe una <see cref="DisplayList"/> gestionada como una lista nativa
/// (aether_display_list_create, ABI 0.55) para pintarla con la ruta general del núcleo, por ejemplo en la
/// superficie con GPU. Es el camino inverso del decodificador de <see cref="RenderingInterop"/>, comando a comando,
/// con tres diferencias, porque la ruta general del núcleo todavía no las pinta:
/// <list type="bullet">
/// <item>el desplazamiento de un contenedor con scroll se resuelve aquí con <paramref name="scrollState"/> y va como una traslación;</item>
/// <item>la barra de scroll va como rellenos redondeados, con los mismos colores que el backend Direct2D;</item>
/// <item>el filtro de fondo (backdrop-filter) dentro de un giro, un sesgo o una escala distinta en cada eje se omite y se cuenta
/// en el informe; en los demás casos se escribe tal cual (el núcleo lo pinta desde T4.9);</item>
/// <item>el texto con degradado se pinta con el color medio de sus paradas (la misma aproximación que declara el modo
/// diagnóstico del núcleo), y se cuenta;</item>
/// <item>una imagen de fondo sin píxeles todavía (<see cref="DrawBackgroundImageCommand.Resource"/> nulo) se omite, y se cuenta.</item>
/// </list>
/// Lo que la lista gestionada no lleva (font-style y decoraciones del texto) sale con su valor por defecto.
/// </summary>
public static class NativeDisplayListWriter
{
    private static readonly ColorRgba ThumbColor = new(.5f, .5f, .5f, .55f);
    private static readonly ColorRgba CornerColor = new(.5f, .5f, .5f, .28f);
    private const int GradientStopSize = 52;
    private const int BackdropFilterSize = 36; // int kind + aether_css_length (28 bytes) + float scalar
    private const int MaxBackdropFilters = 16; // lo que admite la ruta general por filtro

    /// <summary>
    /// Devuelve un aether_display_list_t nuevo, que el llamador destruye con <see cref="Destroy"/>. Si
    /// <paramref name="clearColor"/> no es transparente, la lista empieza con un relleno de todo
    /// <paramref name="viewport"/> en ese color (como el Clear del backend Direct2D).
    /// </summary>
    public static IntPtr Create(DisplayList displayList, RectF viewport, ColorRgba clearColor,
        Func<long, ScrollVisualState>? scrollState, out NativeDisplayListWriteReport report)
    {
        ArgumentNullException.ThrowIfNull(displayList);
        var size = (int)NativeMethods.PaintCommandSize();
        using var writer = new Writer(size, displayList.Count + 4);
        int scrolls = 0, chromes = 0, skipped = 0, textGradients = 0, images = 0;
        // Transformaciones abiertas: si alguna no es una traslación con escala uniforme, el núcleo pinta su contenido en una
        // capa aparte que no ve el fondo, y rechazaría un cuadro con un filtro de fondo dentro.
        var turned = new Stack<bool>();
        if (clearColor.A > 0) writer.Fill(viewport, CornerRadii.Zero, clearColor);
        foreach (var command in displayList.Commands)
        {
            switch (command)
            {
                case FillRoundedRectangleCommand c: writer.Fill(c.Rectangle, c.Radii, c.Color); break;
                case DrawBoxShadowCommand c:
                {
                    var b = writer.Begin(1);
                    Rect(b, NativePaintCommandLayout.ShadowRect, c.BorderBoxRectangle);
                    Radii(b, NativePaintCommandLayout.ShadowRadii, c.Radii);
                    Shadow(b, NativePaintCommandLayout.ShadowOffsetX, c.Shadow);
                    break;
                }
                case FillRoundedRectangleGradientCommand c:
                {
                    var b = writer.Begin(2);
                    Rect(b, NativePaintCommandLayout.GradientRect, c.Rectangle);
                    Radii(b, NativePaintCommandLayout.GradientRadii, c.Radii);
                    Rect(b, NativePaintCommandLayout.GradientCoordinateRect, c.GradientRectangle);
                    writer.Gradient(b, NativePaintCommandLayout.GradientData, c.Gradient);
                    Float(b, NativePaintCommandLayout.GradientOpacity, c.Opacity);
                    break;
                }
                case StrokeRoundedRectangleCommand c:
                {
                    var b = writer.Begin(3);
                    Rect(b, NativePaintCommandLayout.StrokeRect, c.Rectangle);
                    Radii(b, NativePaintCommandLayout.StrokeRadii, c.Radii);
                    Float(b, NativePaintCommandLayout.StrokeWidth, c.StrokeWidth);
                    Color(b, NativePaintCommandLayout.StrokeColor, c.Color);
                    break;
                }
                case DrawTextCommand c:
                {
                    var b = writer.Begin(4);
                    writer.Text(b, c.Text, c.Rectangle, c.FontFamily, c.FontSize, c.FontWeight, c.Alignment);
                    Color(b, NativePaintCommandLayout.TextColor, c.Color);
                    Int(b, NativePaintCommandLayout.TextWrap, c.Wrap ? 1 : 0);
                    Float(b, NativePaintCommandLayout.TextLetterSpacing, c.LetterSpacing);
                    break;
                }
                case DrawTextGradientCommand c:
                {
                    var b = writer.Begin(4);
                    writer.Text(b, c.Text, c.Rectangle, c.FontFamily, c.FontSize, c.FontWeight, c.Alignment);
                    Color(b, NativePaintCommandLayout.TextColor, MeanColor(c.Gradient, c.Opacity));
                    Float(b, NativePaintCommandLayout.TextLetterSpacing, c.LetterSpacing);
                    textGradients++;
                    break;
                }
                case PushClipCommand c:
                {
                    var b = writer.Begin(6);
                    Rect(b, NativePaintCommandLayout.ClipRect, c.Rectangle);
                    Radii(b, NativePaintCommandLayout.ClipRadii, c.Radii);
                    break;
                }
                case PopClipCommand: writer.Begin(7); break;
                case FillBorderSideCommand c:
                {
                    var b = writer.Begin(8);
                    Rect(b, NativePaintCommandLayout.BorderOuterRect, c.OuterRectangle);
                    Radii(b, NativePaintCommandLayout.BorderOuterRadii, c.OuterRadii);
                    Rect(b, NativePaintCommandLayout.BorderInnerRect, c.InnerRectangle);
                    Radii(b, NativePaintCommandLayout.BorderInnerRadii, c.InnerRadii);
                    Int(b, NativePaintCommandLayout.BorderSide, c.Side);
                    Int(b, NativePaintCommandLayout.BorderStyle, c.Style);
                    Color(b, NativePaintCommandLayout.BorderColor, c.Color);
                    break;
                }
                case DrawTextShadowCommand c:
                {
                    var b = writer.Begin(9);
                    writer.Text(b, c.Text, c.Rectangle, c.FontFamily, c.FontSize, c.FontWeight, c.Alignment);
                    Shadow(b, NativePaintCommandLayout.TextShadowOffsetX, c.Shadow);
                    Int(b, NativePaintCommandLayout.TextShadowWrap, c.Wrap ? 1 : 0);
                    Float(b, NativePaintCommandLayout.TextShadowLetterSpacing, c.LetterSpacing);
                    break;
                }
                case DrawBackgroundImageCommand { Resource: null }:
                    images++;
                    break;
                case DrawBackgroundImageCommand c:
                {
                    var b = writer.Begin(10);
                    Writer.Pointer(b, NativePaintCommandLayout.BackgroundImageSource, writer.Utf8(c.Source ?? string.Empty));
                    Rect(b, NativePaintCommandLayout.BackgroundImageRect, c.PaintRectangle);
                    Length(b, NativePaintCommandLayout.BackgroundImagePositionX, c.PositionX);
                    Length(b, NativePaintCommandLayout.BackgroundImagePositionY, c.PositionY);
                    Int(b, NativePaintCommandLayout.BackgroundImageSizeKind, (int)c.SizeKind);
                    Length(b, NativePaintCommandLayout.BackgroundImageSizeX, c.SizeX);
                    Length(b, NativePaintCommandLayout.BackgroundImageSizeY, c.SizeY);
                    Int(b, NativePaintCommandLayout.BackgroundImageRepeatX, (int)c.RepeatX);
                    Int(b, NativePaintCommandLayout.BackgroundImageRepeatY, (int)c.RepeatY);
                    Float(b, NativePaintCommandLayout.BackgroundImageOpacity, c.Opacity);
                    Rect(b, NativePaintCommandLayout.BackgroundImageSourceRect, c.SourceRectangle);
                    Rect(b, NativePaintCommandLayout.BackgroundImageDestinationRect, c.DestinationRectangle);
                    Int(b, NativePaintCommandLayout.BackgroundImageHasResolvedGeometry, c.HasResolvedGeometry ? 1 : 0);
                    break;
                }
                case ApplyBackdropFilterCommand c:
                {
                    var filters = c.Filters ?? [];
                    if (filters.Count == 0) break;
                    if (filters.Count > MaxBackdropFilters || (turned.Count > 0 && turned.Peek()))
                    {
                        skipped++;
                        break;
                    }
                    var b = writer.Begin(11);
                    Rect(b, NativePaintCommandLayout.BackdropRect, c.Rectangle);
                    Radii(b, NativePaintCommandLayout.BackdropRadii, c.Radii);
                    writer.BackdropFilters(b, filters);
                    break;
                }
                case PushTransformCommand c:
                {
                    var b = writer.Begin(12);
                    var m = c.Matrix;
                    turned.Push((turned.Count > 0 && turned.Peek()) || m.M12 != 0 || m.M21 != 0 || m.M11 != m.M22 || !(m.M11 > 0));
                    Float(b, NativePaintCommandLayout.TransformMatrix, m.M11);
                    Float(b, NativePaintCommandLayout.TransformMatrix + 4, m.M12);
                    Float(b, NativePaintCommandLayout.TransformMatrix + 8, m.M21);
                    Float(b, NativePaintCommandLayout.TransformMatrix + 12, m.M22);
                    Float(b, NativePaintCommandLayout.TransformMatrix + 16, m.Dx);
                    Float(b, NativePaintCommandLayout.TransformMatrix + 20, m.Dy);
                    break;
                }
                case PopTransformCommand: turned.TryPop(out _); writer.Begin(13); break;
                case PushScrollOffsetCommand c:
                {
                    // Como el backend Direct2D: traslación por menos el desplazamiento vivo del contenedor.
                    var offset = scrollState?.Invoke(c.ScrollContainerId).Offset ?? default;
                    var b = writer.Begin(12);
                    Float(b, NativePaintCommandLayout.TransformMatrix, 1);
                    Float(b, NativePaintCommandLayout.TransformMatrix + 12, 1);
                    Float(b, NativePaintCommandLayout.TransformMatrix + 16, -offset.X);
                    Float(b, NativePaintCommandLayout.TransformMatrix + 20, -offset.Y);
                    turned.Push(turned.Count > 0 && turned.Peek());
                    scrolls++;
                    break;
                }
                case PopScrollOffsetCommand: turned.TryPop(out _); writer.Begin(13); break;
                case DrawScrollbarChromeCommand c:
                {
                    var chrome = scrollState?.Invoke(c.ScrollContainerId).Chrome ?? default;
                    if (chrome.VerticalVisible) writer.Thumb(chrome.VerticalThumb);
                    if (chrome.HorizontalVisible) writer.Thumb(chrome.HorizontalThumb);
                    if (chrome.VerticalVisible && chrome.HorizontalVisible && !chrome.Corner.IsEmpty)
                        writer.Fill(chrome.Corner, CornerRadii.Zero, CornerColor);
                    chromes++;
                    break;
                }
                default:
                    throw new NotSupportedException($"NativeDisplayListWriter no conoce el comando {command.GetType().Name}.");
            }
        }

        var list = writer.Finish();
        report = new NativeDisplayListWriteReport(writer.Count, scrolls, chromes, skipped, textGradients, images);
        return list;
    }

    /// <summary>Destruye una lista de <see cref="Create"/>.</summary>
    public static void Destroy(IntPtr list)
    {
        if (list != IntPtr.Zero) NativeMethods.DisplayListDestroy(list);
    }

    private sealed class Writer : IDisposable
    {
        private readonly int _size;
        private byte[] _buffer;
        private readonly List<IntPtr> _allocations = [];
        public int Count { get; private set; }

        public Writer(int commandSize, int capacity)
        {
            _size = commandSize;
            _buffer = new byte[commandSize * Math.Max(1, capacity)];
        }

        public Span<byte> Begin(int tag)
        {
            if ((Count + 1) * _size > _buffer.Length) Array.Resize(ref _buffer, _buffer.Length * 2);
            var span = _buffer.AsSpan(Count * _size, _size);
            span.Clear();
            BinaryPrimitives.WriteInt32LittleEndian(span, tag);
            Count++;
            return span;
        }

        public void Fill(RectF rect, CornerRadii radii, ColorRgba color)
        {
            var b = Begin(0);
            Rect(b, NativePaintCommandLayout.FillRect, rect);
            Radii(b, NativePaintCommandLayout.FillRadii, radii);
            Color(b, NativePaintCommandLayout.FillColor, color);
        }

        public void Thumb(RectF thumb)
        {
            if (thumb.IsEmpty) return;
            Fill(thumb, CornerRadii.Uniform(MathF.Min(thumb.Width, thumb.Height) / 2f), ThumbColor);
        }

        public void Text(Span<byte> b, string text, RectF rect, string family, float size, FontWeight weight, TextAlign alignment)
        {
            Pointer(b, NativePaintCommandLayout.TextPointer, Utf8(text ?? string.Empty));
            Rect(b, NativePaintCommandLayout.TextRect, rect);
            var name = Encoding.UTF8.GetBytes(family ?? string.Empty);
            name.AsSpan(0, Math.Min(name.Length, 63)).CopyTo(b.Slice(NativePaintCommandLayout.TextFamily, 64));
            Float(b, NativePaintCommandLayout.TextSize, size);
            Int(b, NativePaintCommandLayout.TextWeight, (int)weight);
            Int(b, NativePaintCommandLayout.TextAlignment, (int)alignment);
        }

        // aether_linear_gradient: direction_x, direction_y, stops*, stop_count. Cada parada (52 bytes): color,
        // position (aether_css_length, sin usar al pintar), offset en 44 y has_position en 48.
        public void Gradient(Span<byte> b, int offset, LinearGradient gradient)
        {
            Float(b, offset, gradient.DirectionX);
            Float(b, offset + 4, gradient.DirectionY);
            var stops = gradient.Stops ?? [];
            var count = stops.Count;
            if (count > 0)
            {
                var memory = Allocate(count * GradientStopSize);
                var bytes = new byte[count * GradientStopSize];
                for (var i = 0; i < count; i++)
                {
                    var stop = bytes.AsSpan(i * GradientStopSize, GradientStopSize);
                    Color(stop, 0, stops[i].Color);
                    Int(stop, 20, (int)CssUnit.Pixels);
                    Float(stop, 44, stops[i].Offset);
                }
                Marshal.Copy(bytes, 0, memory, bytes.Length);
                Pointer(b, offset + 8, memory);
            }
            Int(b, offset + 16, count);
        }

        public void BackdropFilters(Span<byte> b, IReadOnlyList<BackdropFilter> filters)
        {
            var bytes = new byte[filters.Count * BackdropFilterSize];
            for (var i = 0; i < filters.Count; i++)
            {
                var item = bytes.AsSpan(i * BackdropFilterSize, BackdropFilterSize);
                Int(item, 0, (int)filters[i].Kind);
                Length(item, 4, filters[i].LengthAmount);
                Float(item, 32, filters[i].ScalarAmount);
            }
            var memory = Allocate(bytes.Length);
            Marshal.Copy(bytes, 0, memory, bytes.Length);
            Pointer(b, NativePaintCommandLayout.BackdropFilters, memory);
            Int(b, NativePaintCommandLayout.BackdropFilterCount, filters.Count);
        }

        public static void Pointer(Span<byte> b, int offset, IntPtr value) => BinaryPrimitives.WriteInt64LittleEndian(b.Slice(offset), value.ToInt64());

        public IntPtr Utf8(string value)
        {
            var memory = Marshal.StringToCoTaskMemUTF8(value);
            _allocations.Add(memory);
            return memory;
        }

        private IntPtr Allocate(int bytes)
        {
            var memory = Marshal.AllocCoTaskMem(bytes);
            _allocations.Add(memory);
            return memory;
        }

        public IntPtr Finish()
        {
            var handle = GCHandle.Alloc(_buffer, GCHandleType.Pinned);
            try
            {
                var status = NativeMethods.DisplayListCreate(handle.AddrOfPinnedObject(), (nuint)Count, out var list);
                if (status != 0) throw new InvalidOperationException($"aether_display_list_create falló con el estado {status}.");
                return list;
            }
            finally
            {
                handle.Free();
            }
        }

        public void Dispose()
        {
            foreach (var memory in _allocations) Marshal.FreeCoTaskMem(memory);
            _allocations.Clear();
        }
    }

    // Como el modo diagnóstico de la ruta general: media de las paradas ponderada por su alfa.
    private static ColorRgba MeanColor(LinearGradient gradient, float opacity)
    {
        var stops = gradient.Stops ?? [];
        float r = 0, g = 0, bl = 0, a = 0;
        foreach (var stop in stops)
        {
            r += stop.Color.R * stop.Color.A;
            g += stop.Color.G * stop.Color.A;
            bl += stop.Color.B * stop.Color.A;
            a += stop.Color.A;
        }
        if (stops.Count == 0 || a <= 0) return ColorRgba.Transparent;
        static float Unit(float v) => float.IsFinite(v) ? Math.Clamp(v, 0f, 1f) : 0f;
        return new ColorRgba(Unit(r / a), Unit(g / a), Unit(bl / a), Unit(a / stops.Count * Math.Clamp(opacity, 0f, 1f)));
    }

    private static void Float(Span<byte> b, int offset, float value) => BinaryPrimitives.WriteSingleLittleEndian(b.Slice(offset), value);
    private static void Int(Span<byte> b, int offset, int value) => BinaryPrimitives.WriteInt32LittleEndian(b.Slice(offset), value);

    private static void Rect(Span<byte> b, int offset, RectF r)
    {
        Float(b, offset, r.X);
        Float(b, offset + 4, r.Y);
        Float(b, offset + 8, r.Width);
        Float(b, offset + 12, r.Height);
    }

    private static void Color(Span<byte> b, int offset, ColorRgba c)
    {
        Float(b, offset, c.R);
        Float(b, offset + 4, c.G);
        Float(b, offset + 8, c.B);
        Float(b, offset + 12, c.A);
    }

    private static void Radii(Span<byte> b, int offset, CornerRadii r)
    {
        Float(b, offset, r.TopLeftX);
        Float(b, offset + 4, r.TopLeftY);
        Float(b, offset + 8, r.TopRightX);
        Float(b, offset + 12, r.TopRightY);
        Float(b, offset + 16, r.BottomRightX);
        Float(b, offset + 20, r.BottomRightY);
        Float(b, offset + 24, r.BottomLeftX);
        Float(b, offset + 28, r.BottomLeftY);
    }

    private static void Shadow(Span<byte> b, int offset, BoxShadow s)
    {
        Float(b, offset, s.OffsetX);
        Float(b, offset + 4, s.OffsetY);
        Float(b, offset + 8, s.BlurRadius);
        Float(b, offset + 12, s.SpreadRadius);
        Color(b, offset + 16, s.Color);
        Int(b, offset + 32, s.Inset ? 1 : 0);
    }

    private static void Length(Span<byte> b, int offset, CssLength l)
    {
        Float(b, offset, l.Value);
        Int(b, offset + 4, (int)l.Unit);
        Float(b, offset + 8, l.LinearPercent);
        Float(b, offset + 12, l.LinearEm);
        Float(b, offset + 16, l.LinearRem);
        Float(b, offset + 20, l.LinearViewportWidth);
        Float(b, offset + 24, l.LinearViewportHeight);
    }
}
