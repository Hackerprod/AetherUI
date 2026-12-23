using System.Runtime.InteropServices;
using System.Text;

namespace AetherUI.Core.Native;

// Render propio, T6.16: los tres objetos nativos que usa el módulo de Windows
// con GPU (AetherUI.Windows.Graphics.WindowsNativeGpuRenderModule). Son
// experimentales y siguen la ABI 0.54/0.55: host de texto propio (mide y pinta
// con las mismas fuentes), almacén de imágenes y superficie con GPU.
// Hilo propietario: crear, usar y liberar en el mismo hilo.

/// <summary>aether_gpu_surface_report_t (ABI 0.54): size, path, gpu_refusal, gpu_refused_index, gpu_frames, cpu_frames, render.</summary>
[StructLayout(LayoutKind.Sequential)]
internal struct NativeGpuSurfaceReportRaw
{
    public uint Size;
    public uint Path;
    public uint GpuRefusal;
    public int GpuRefusedIndex;
    public ulong GpuFrames;
    public ulong CpuFrames;
    public IntPtr Render;
}

/// <summary>aether_surface_render_report_t (aether_text_host.h), sin la lista de incidencias.</summary>
[StructLayout(LayoutKind.Sequential)]
internal struct NativeSurfaceRenderReportRaw
{
    public uint Size;
    public uint Commands;
    public uint TextCommands;
    public uint Glyphs;
    public uint MissingGlyphs;
    public uint Degraded;
    public uint Dropped;
    public uint Retries;
    public int FirstIssueIndex;
    public int FirstIssueTag;
    public uint FirstIssueReason;
    public uint IssueCount;
    public uint IssueCapacity;
    public IntPtr Issues;
    public ulong RasterWork;
}

/// <summary>Camino que pintó un cuadro de <see cref="NativeGpuSurface"/>.</summary>
public enum NativeGpuSurfacePath : uint { None = 0, Gpu = 1, Cpu = 2 }

/// <summary>Por qué un cuadro cayó a la CPU.</summary>
public enum NativeGpuRefusal : uint { None = 0, Unsupported = 1, Device = 2, Limit = 3 }

/// <summary>
/// Informe del último cuadro: el camino, el motivo si fue la CPU y el comando que la GPU no sabe pintar. En modo
/// aproximado, también los comandos aproximados y omitidos, y el primero de ellos con su motivo
/// (aether_surface_render_reason_t; -1 y 0 si no hubo ninguno).
/// </summary>
public readonly record struct NativeGpuSurfaceReport(
    NativeGpuSurfacePath Path, NativeGpuRefusal Refusal, int RefusedCommand, ulong GpuFrames, ulong CpuFrames,
    uint Approximated = 0, uint Omitted = 0, int FirstIssueCommand = -1, uint FirstIssueReason = 0);

/// <summary>Opciones de creación de <see cref="NativeGpuSurface"/> (bits de AETHER_GPU_SURFACE_*).</summary>
[Flags]
public enum NativeGpuSurfaceOptions : uint { None = 0, VSync = 1, CpuOnly = 2, Warp = 4 }

/// <summary>Host de texto propio del núcleo: TrueType con contornos glyf, sin DirectWrite.</summary>
public sealed class NativeTextHost : IDisposable
{
    private IntPtr _handle;

    public NativeTextHost()
    {
        Throw(NativeMethods.TextHostCreate(out _handle), "aether_text_host_create");
    }

    public IntPtr Handle
    {
        get
        {
            ObjectDisposedException.ThrowIf(_handle == IntPtr.Zero, this);
            return _handle;
        }
    }

    /// <summary>Registra una cara TrueType (los bytes se copian). La primera familia registrada es la de reserva.</summary>
    public unsafe void AddFont(string family, int weight, ReadOnlySpan<byte> bytes)
    {
        ArgumentException.ThrowIfNullOrEmpty(family);
        fixed (byte* data = bytes)
            Throw(NativeMethods.TextHostAddFont(Handle, family, weight, data, (nuint)bytes.Length), "aether_text_host_add_font");
    }

    /// <summary>
    /// Familias de reserva, en orden, para los caracteres que la fuente pedida no tiene (después de las de la lista
    /// CSS y antes de cualquier otra cara registrada). Para un emoji se prefiere una cara con capas en color. Vacío:
    /// sin reserva explícita.
    /// </summary>
    public unsafe void SetFallbackFamilies(IReadOnlyList<string> families)
    {
        ArgumentNullException.ThrowIfNull(families);
        var names = new IntPtr[families.Count];
        try
        {
            for (var i = 0; i < names.Length; i++)
            {
                ArgumentException.ThrowIfNullOrEmpty(families[i]);
                names[i] = Marshal.StringToCoTaskMemUTF8(families[i]);
            }
            fixed (IntPtr* data = names)
                Throw(NativeMethods.TextHostSetFallbackFamilies(Handle, names.Length > 0 ? data : null, (nuint)names.Length),
                    "aether_text_host_set_fallback_families");
        }
        finally
        {
            foreach (var name in names)
                if (name != IntPtr.Zero) Marshal.FreeCoTaskMem(name);
        }
    }

    /// <summary>Hace que <paramref name="alias"/> (por ejemplo "sans-serif") resuelva a una familia ya registrada.</summary>
    public void AddAlias(string alias, string family) =>
        Throw(NativeMethods.TextHostAddAlias(Handle, alias, family), "aether_text_host_add_alias");

    /// <summary>
    /// Mide una línea con la regla de línea del host. <paramref name="usedLineHeight"/> es el line-height
    /// usado en px, o negativo para <c>normal</c>; <paramref name="maxWidth"/> 0 o infinito para sin límite.
    /// </summary>
    public unsafe NativeTextMetrics Measure(string text, in NativeTextStyle style, float usedLineHeight, float maxWidth)
    {
        var raw = style.ToRaw();
        var limit = float.IsFinite(maxWidth) && maxWidth > 0 ? maxWidth : 0f;
        return NativeMethods.TextHostMeasureContextual(text ?? string.Empty, (IntPtr)(&raw), usedLineHeight, limit, Handle);
    }

    /// <summary>Medida heredada: line-height como multiplicador del tamaño (como aether_text_measurer_fn).</summary>
    public unsafe NativeTextMetrics MeasureLegacy(string text, in NativeTextStyle style, float maxWidth)
    {
        var raw = style.ToRaw();
        var limit = float.IsFinite(maxWidth) && maxWidth > 0 ? maxWidth : 0f;
        return NativeMethods.TextHostMeasure(text ?? string.Empty, (IntPtr)(&raw), limit, Handle);
    }

    /// <summary>Métricas de la cara que resuelve el estilo, o null si no hay ninguna registrada.</summary>
    public unsafe NativeFontMetrics? FontMetrics(in NativeTextStyle style)
    {
        var raw = style.ToRaw();
        var metrics = new NativeFontMetrics((uint)sizeof(NativeFontMetrics), 0, 0, 0);
        return NativeMethods.TextHostFontMetrics((IntPtr)(&raw), ref metrics, Handle) == 0 ? metrics : null;
    }

    public void Dispose()
    {
        if (_handle != IntPtr.Zero) _ = NativeMethods.TextHostDestroy(_handle);
        _handle = IntPtr.Zero;
    }

    internal static void Throw(int status, string call)
    {
        if (status != 0) throw new InvalidOperationException($"{call} falló con el estado {status}.");
    }
}

/// <summary>Los campos de estilo que lee el host de texto propio para medir.</summary>
public readonly record struct NativeTextStyle(
    string FontFamily, string FontUsedFamily, float FontSize, int FontWeight, float LineHeight, float LetterSpacing)
{
    internal unsafe StyleRuntimeInterop.ComputedStyleRaw ToRaw()
    {
        var raw = default(StyleRuntimeInterop.ComputedStyleRaw);
        CopyName(FontFamily, raw.FontFamily);
        CopyName(FontUsedFamily, raw.FontUsedFamily);
        raw.FontSize = FontSize;
        raw.FontWeight = FontWeight;
        raw.LineHeight = LineHeight;
        raw.LetterSpacing = LetterSpacing;
        return raw;
    }

    private static unsafe void CopyName(string? value, byte* destination)
    {
        if (string.IsNullOrEmpty(value)) return;
        var bytes = Encoding.UTF8.GetBytes(value);
        var count = Math.Min(bytes.Length, 63);
        for (var i = 0; i < count; i++) destination[i] = bytes[i];
        destination[count] = 0;
    }
}

/// <summary>Almacén de imágenes ya decodificadas (BGRA8 premultiplicado) por clave de fuente.</summary>
public sealed class NativeImageStore : IDisposable
{
    private IntPtr _handle;

    public NativeImageStore()
    {
        NativeTextHost.Throw(NativeMethods.ImageStoreCreate(out _handle), "aether_image_store_create");
    }

    public IntPtr Handle
    {
        get
        {
            ObjectDisposedException.ThrowIf(_handle == IntPtr.Zero, this);
            return _handle;
        }
    }

    /// <summary>Guarda o sustituye los píxeles de <paramref name="source"/>. False si el núcleo los rechaza.</summary>
    public unsafe bool AddPixels(string source, int width, int height, ReadOnlySpan<byte> bgraPremultiplied)
    {
        if (string.IsNullOrEmpty(source) || width <= 0 || height <= 0 || bgraPremultiplied.Length < (long)width * height * 4) return false;
        fixed (byte* pixels = bgraPremultiplied)
            return NativeMethods.ImageStoreAddPixels(Handle, source, width, height, pixels, (nuint)(width * 4)) == 0;
    }

    public bool Remove(string source) => NativeMethods.ImageStoreRemove(Handle, source) == 0;

    public void Dispose()
    {
        if (_handle != IntPtr.Zero) _ = NativeMethods.ImageStoreDestroy(_handle);
        _handle = IntPtr.Zero;
    }
}

/// <summary>
/// Superficie con GPU del núcleo (aether_gpu_surface_*, ABI 0.54): pinta una lista de la ruta general en una
/// ventana por Direct3D 11 y, en un cuadro que la GPU no sabe pintar, por la CPU. Solo en Windows con el núcleo
/// compilado con el backend; si no, el constructor lanza <see cref="PlatformNotSupportedException"/>.
/// </summary>
public sealed class NativeGpuSurface : IDisposable
{
    private const int StatusUnsupported = -10;
    private IntPtr _handle;

    public NativeGpuSurface(IntPtr nativeWindow, int cssWidth, int cssHeight, uint scaleQuarters, NativeGpuSurfaceOptions options)
    {
        if (NativeMethods.GpuSurfaceReportSize() != (nuint)Marshal.SizeOf<NativeGpuSurfaceReportRaw>())
            throw new InvalidOperationException("aether_gpu_surface_report_t no tiene el tamaño que espera el binding.");
        var status = NativeMethods.GpuSurfaceCreate(nativeWindow, cssWidth, cssHeight, scaleQuarters, (uint)options, out _handle);
        if (status == StatusUnsupported)
            throw new PlatformNotSupportedException("El núcleo cargado no tiene la superficie con GPU (Direct3D 11).");
        NativeTextHost.Throw(status, "aether_gpu_surface_create");
    }

    public IntPtr Handle
    {
        get
        {
            ObjectDisposedException.ThrowIf(_handle == IntPtr.Zero, this);
            return _handle;
        }
    }

    /// <summary>Cambia el tamaño en px CSS (con la escala de la creación). 0 suspende el pintado.</summary>
    public void Resize(int cssWidth, int cssHeight) =>
        NativeTextHost.Throw(NativeMethods.GpuSurfaceResize(Handle, cssWidth, cssHeight), "aether_gpu_surface_resize");

    /// <summary>
    /// Pinta y presenta <paramref name="list"/> (un aether_display_list_t). Devuelve el estado de la ABI
    /// (0 si pintó) y el informe del cuadro.
    /// </summary>
    public int Render(IntPtr list, NativeTextHost? textHost, NativeImageStore? images, out NativeGpuSurfaceReport report) =>
        Render(list, textHost, images, approximate: false, out report);

    /// <summary>
    /// Como <see cref="Render(IntPtr, NativeTextHost?, NativeImageStore?, out NativeGpuSurfaceReport)"/>. Con
    /// <paramref name="approximate"/> (AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE), un comando que no se puede
    /// pintar se aproxima o se omite y el resto del cuadro se pinta; el informe dice cuántos y el primero con su motivo.
    /// Sin él, ese comando rechaza el cuadro entero.
    /// </summary>
    public unsafe int Render(IntPtr list, NativeTextHost? textHost, NativeImageStore? images, bool approximate, out NativeGpuSurfaceReport report)
    {
        var inner = new NativeSurfaceRenderReportRaw { Size = (uint)Marshal.SizeOf<NativeSurfaceRenderReportRaw>(), FirstIssueIndex = -1, FirstIssueTag = -1 };
        var raw = new NativeGpuSurfaceReportRaw { Size = (uint)Marshal.SizeOf<NativeGpuSurfaceReportRaw>(), GpuRefusedIndex = -1, Render = (IntPtr)(&inner) };
        var status = NativeMethods.GpuSurfaceRender(Handle, list, textHost?.Handle ?? IntPtr.Zero, images?.Handle ?? IntPtr.Zero,
            approximate ? 1u : 0u, ref raw);
        report = new NativeGpuSurfaceReport((NativeGpuSurfacePath)raw.Path, (NativeGpuRefusal)raw.GpuRefusal, raw.GpuRefusedIndex, raw.GpuFrames,
            raw.CpuFrames, inner.Degraded, inner.Dropped, inner.FirstIssueIndex, inner.FirstIssueReason);
        return status;
    }

    public void Dispose()
    {
        if (_handle != IntPtr.Zero) _ = NativeMethods.GpuSurfaceDestroy(_handle);
        _handle = IntPtr.Zero;
    }
}
