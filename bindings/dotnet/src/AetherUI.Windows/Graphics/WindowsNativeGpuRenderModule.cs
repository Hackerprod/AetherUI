using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;

namespace AetherUI.Windows.Graphics;

/// <summary>Una cara TrueType para el host de texto propio: familia CSS, peso y archivo.</summary>
public sealed record NativeGpuFontFace(string Family, int Weight, string Path);

/// <summary>Opciones de <see cref="WindowsNativeGpuRenderModule"/>.</summary>
public sealed class WindowsNativeGpuRenderOptions
{
    /// <summary>
    /// Caras que se registran en el host de texto propio. La primera familia es la de reserva. Vacío: las fuentes
    /// de Windows de <see cref="DefaultFaces"/> que existan en el equipo.
    /// </summary>
    public IReadOnlyList<NativeGpuFontFace> Faces { get; init; } = [];

    /// <summary>
    /// Familias de reserva, en orden, para los caracteres que la fuente pedida no tiene (símbolos y emoji), como hace
    /// DirectWrite. Para un emoji se prefiere la que lo tiene en color. Vacío: las de <see cref="DefaultFallbackFamilies"/>
    /// que se hayan registrado. Después de ellas, cualquier cara registrada.
    /// </summary>
    public IReadOnlyList<string> FallbackFamilies { get; init; } = [];

    /// <summary>Alias CSS (por ejemplo "sans-serif") hacia una familia registrada. Vacío: los de <see cref="DefaultAliases"/>.</summary>
    public IReadOnlyDictionary<string, string> Aliases { get; init; } = new Dictionary<string, string>();

    /// <summary>Presenta con el refresco de la pantalla. Sin él, en cuanto el cuadro está listo.</summary>
    public bool VSync { get; init; } = true;

    /// <summary>Pinta todo por la CPU del render propio (para comparar). La GPU no se usa.</summary>
    public bool CpuOnly { get; init; }

    /// <summary>Usa WARP, el rasterizador por software de Windows, en vez de la GPU.</summary>
    public bool Warp { get; init; }

    /// <summary>
    /// Estricto: un comando que el render propio no sabe pintar rechaza el cuadro entero y la ventana no cambia.
    /// Sin él (por defecto), ese comando se aproxima o se omite, el resto se pinta, y
    /// <see cref="NativeGpuRenderBackend.LastFrame"/> cuenta los afectados con el primero y su motivo; además se
    /// escribe un aviso con <see cref="System.Diagnostics.Trace"/> cada vez que cambia el motivo.
    /// </summary>
    public bool Strict { get; init; }

    public static IReadOnlyList<NativeGpuFontFace> DefaultFaces(string fontsDirectory) =>
    [
        new("Segoe UI", 400, Path.Combine(fontsDirectory, "segoeui.ttf")),
        new("Segoe UI", 300, Path.Combine(fontsDirectory, "segoeuil.ttf")),
        new("Segoe UI", 350, Path.Combine(fontsDirectory, "segoeuisl.ttf")),
        // Semibold también como 500: DirectWrite da la 600 para 500 y las reglas de CSS darían la 400. Así 500 sale
        // como en Direct2D sin tocar las reglas del núcleo; 450 a 499 eligen esta cara (DirectWrite, la 400).
        new("Segoe UI", 500, Path.Combine(fontsDirectory, "seguisb.ttf")),
        new("Segoe UI", 600, Path.Combine(fontsDirectory, "seguisb.ttf")),
        new("Segoe UI", 700, Path.Combine(fontsDirectory, "segoeuib.ttf")),
        // Black: 800 y 900 la eligen (CSS Fonts 4, como DirectWrite) en vez de engordar la 700.
        new("Segoe UI", 900, Path.Combine(fontsDirectory, "seguibl.ttf")),
        new("Arial", 400, Path.Combine(fontsDirectory, "arial.ttf")),
        new("Arial", 700, Path.Combine(fontsDirectory, "arialbd.ttf")),
        new("Times New Roman", 400, Path.Combine(fontsDirectory, "times.ttf")),
        new("Times New Roman", 700, Path.Combine(fontsDirectory, "timesbd.ttf")),
        new("Consolas", 400, Path.Combine(fontsDirectory, "consola.ttf")),
        new("Consolas", 700, Path.Combine(fontsDirectory, "consolab.ttf")),
        new("Segoe UI Emoji", 400, Path.Combine(fontsDirectory, "seguiemj.ttf")),
        new("Segoe UI Symbol", 400, Path.Combine(fontsDirectory, "seguisym.ttf")),
    ];

    /// <summary>
    /// Reserva para emoji en color (🎵 🧑‍💻) y símbolos (▶ ⏮), como la de DirectWrite. El host de texto da a Segoe UI
    /// Emoji la cobertura que mide DirectWrite en Windows (⏮ ⏭ 🎵 de Emoji, en color; ▶ de Segoe UI Symbol, en el color
    /// del texto), y fuera de ella solo la usa para lo que ninguna otra fuente tiene.
    /// </summary>
    public static IReadOnlyList<string> DefaultFallbackFamilies { get; } = ["Segoe UI Emoji", "Segoe UI Symbol"];

    public static IReadOnlyDictionary<string, string> DefaultAliases { get; } = new Dictionary<string, string>
    {
        ["sans-serif"] = "Segoe UI",
        ["system-ui"] = "Segoe UI",
        ["-apple-system"] = "Segoe UI",
        ["serif"] = "Times New Roman",
        ["monospace"] = "Consolas",
    };
}

/// <summary>
/// Experimental (render propio, T6.16): pinta con el render propio del núcleo en la GPU, por Direct3D 11, en vez de
/// Direct2D. Cada cuadro que la GPU no sabe pintar lo pinta la CPU del render propio y se muestra igual. El texto se
/// mide y se pinta con el host de texto propio (TrueType con contornos glyf), así que la medida y lo pintado salen de
/// las mismas fuentes. Diferencias con <see cref="WindowsDirect2DRenderModule"/>: el filtro de fondo (backdrop-filter)
/// no se pinta, no hay render incremental ni composición del scroll, y las fuentes son las que se registran aquí.
/// Requiere el núcleo compilado con el backend Direct3D 11 (AETHER_GPU_D3D11). Hilo propietario.
/// </summary>
public sealed class WindowsNativeGpuRenderModule(WindowsNativeGpuRenderOptions? options = null) : IRenderModule<WindowsRenderTarget>
{
    private readonly WindowsNativeGpuRenderOptions _options = options ?? new WindowsNativeGpuRenderOptions();

    public string Id => "windows.native-gpu";

    public IRenderBackendWithText Create(WindowsRenderTarget target, RenderViewport viewport) =>
        new NativeGpuRenderBackend(target.WindowHandle, Math.Max(1, viewport.PixelWidth), Math.Max(1, viewport.PixelHeight), _options);
}

/// <summary>El backend de <see cref="WindowsNativeGpuRenderModule"/>.</summary>
public sealed class NativeGpuRenderBackend : IRenderBackendWithText, ITextMeasurerLineHeight, ITextMeasurerFontMetrics
{
    private readonly NativeTextHost _text;
    private readonly NativeImageStore _images;
    private readonly NativeGpuSurface _surface;
    private readonly Dictionary<string, ReadOnlyMemory<byte>> _uploaded = new(StringComparer.Ordinal);
    private Func<long, ScrollVisualState>? _scrollState;
    private int _width, _height;
    private bool _disposed;

    internal NativeGpuRenderBackend(nint windowHandle, int width, int height, WindowsNativeGpuRenderOptions options)
    {
        _text = new NativeTextHost();
        _images = new NativeImageStore();
        try
        {
            RegisterFonts(_text, options);
            var flags = (options.VSync ? NativeGpuSurfaceOptions.VSync : 0) | (options.CpuOnly ? NativeGpuSurfaceOptions.CpuOnly : 0) |
                        (options.Warp ? NativeGpuSurfaceOptions.Warp : 0);
            // DPI-01, como el módulo Direct2D: el motor ya escala (entorno de estilos) y aquí se pinta 1:1.
            _surface = new NativeGpuSurface(windowHandle, width, height, 4, flags);
            _approximate = !options.Strict;
            _width = width;
            _height = height;
        }
        catch
        {
            _images.Dispose();
            _text.Dispose();
            throw;
        }
    }

    private readonly bool _approximate;
    private uint _lastIssue;

    /// <summary>Informe del último cuadro (camino GPU o CPU, y por qué; en modo aproximado, lo aproximado y omitido).</summary>
    public NativeGpuSurfaceReport LastFrame { get; private set; }

    /// <summary>Estado de la ABI del último cuadro (0 si se pintó) y lo que la escritura omitió.</summary>
    public int LastStatus { get; private set; }
    public NativeDisplayListWriteReport LastWrite { get; private set; }

    public void Resize(int pixelWidth, int pixelHeight, float dpiScale)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (pixelWidth <= 0 || pixelHeight <= 0) return;  // como Direct2D: un tamaño no positivo se ignora
        if (pixelWidth == _width && pixelHeight == _height) return;
        _surface.Resize(pixelWidth, pixelHeight);
        _width = pixelWidth;
        _height = pixelHeight;
    }

    public void SetScrollOffsetProvider(Func<long, ScrollVisualOffset>? provider) =>
        _scrollState = provider is null ? null : id => new ScrollVisualState(provider(id), default);

    public void SetScrollVisualStateProvider(Func<long, ScrollVisualState>? provider) => _scrollState = provider;

    public void Render(DisplayList displayList, ColorRgba clearColor)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        ArgumentNullException.ThrowIfNull(displayList);
        UploadImages(displayList);
        var list = NativeDisplayListWriter.Create(displayList, new RectF(0, 0, _width, _height), clearColor, _scrollState, out var write);
        try
        {
            LastWrite = write;
            LastStatus = _surface.Render(list, _text, _images, _approximate, out var report);
            LastFrame = report;
            var issue = report.Approximated + report.Omitted > 0 ? report.FirstIssueReason : 0u;
            if (issue != _lastIssue)
            {
                _lastIssue = issue;
                if (issue != 0)
                    System.Diagnostics.Trace.TraceWarning(
                        $"AetherUI render propio: {report.Approximated} comandos aproximados y {report.Omitted} omitidos; el primero, el comando {report.FirstIssueCommand}, por el motivo {report.FirstIssueReason} (aether_surface_render_reason_t).");
            }
        }
        finally
        {
            NativeDisplayListWriter.Destroy(list);
        }
    }

    public TextMetrics MeasureText(string text, ComputedStyle style, float maxWidth = float.PositiveInfinity)
    {
        // Como aether_text_measurer_fn: line-height como multiplicador del tamaño.
        var m = _text.MeasureLegacy(text, ToNative(style), maxWidth);
        return new TextMetrics(m.Width, m.Height, m.Baseline);
    }

    public TextMetrics MeasureText(string text, ComputedStyle style, float usedLineHeight, float maxWidth = float.PositiveInfinity)
    {
        var m = _text.Measure(text, ToNative(style), usedLineHeight, maxWidth);
        return new TextMetrics(m.Width, m.Height, m.Baseline);
    }

    public FontFaceMetrics GetFontMetrics(ComputedStyle style) =>
        _text.FontMetrics(ToNative(style)) is { } m ? new FontFaceMetrics(m.Ascent, m.Descent, m.XHeight) : default;

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        _surface.Dispose();
        _images.Dispose();
        _text.Dispose();
    }

    private static NativeTextStyle ToNative(ComputedStyle style) =>
        new(style.FontFamily ?? string.Empty, style.FontUsedFamily ?? string.Empty, style.FontSize, (int)style.FontWeight,
            style.LineHeight, style.LetterSpacing);

    private void UploadImages(DisplayList displayList)
    {
        foreach (var command in displayList.Commands)
        {
            if (command is not DrawBackgroundImageCommand { Resource: { } resource } image || string.IsNullOrEmpty(image.Source)) continue;
            if (_uploaded.TryGetValue(image.Source, out var known) && known.Equals(resource.Pixels)) continue;
            if (_images.AddPixels(image.Source, resource.Dimensions.Width, resource.Dimensions.Height, resource.Pixels.Span))
                _uploaded[image.Source] = resource.Pixels;
        }
    }

    private static void RegisterFonts(NativeTextHost host, WindowsNativeGpuRenderOptions options)
    {
        var faces = options.Faces.Count > 0
            ? options.Faces
            : WindowsNativeGpuRenderOptions.DefaultFaces(Environment.GetFolderPath(Environment.SpecialFolder.Fonts));
        var registered = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var face in faces)
        {
            if (!File.Exists(face.Path)) continue;
            try
            {
                host.AddFont(face.Family, face.Weight, File.ReadAllBytes(face.Path));
                registered.Add(face.Family);
            }
            catch (InvalidOperationException)
            {
                // Una cara que el decodificador propio no lee (por ejemplo CFF) se salta.
            }
        }
        if (registered.Count == 0)
            throw new InvalidOperationException("WindowsNativeGpuRenderModule no pudo registrar ninguna fuente TrueType.");
        var aliases = options.Aliases.Count > 0 ? options.Aliases : WindowsNativeGpuRenderOptions.DefaultAliases;
        foreach (var (alias, family) in aliases)
            if (registered.Contains(family) && !registered.Contains(alias)) host.AddAlias(alias, family);
        // La reserva solo con familias registradas: una que falta (o que el decodificador no lee) no cuenta.
        var fallback = options.FallbackFamilies.Count > 0 ? options.FallbackFamilies : WindowsNativeGpuRenderOptions.DefaultFallbackFamilies;
        var usable = fallback.Where(registered.Contains).ToArray();
        if (usable.Length > 0) host.SetFallbackFamilies(usable);
    }
}
