using AetherUI.Css;
using AetherUI.Primitives;

namespace AetherUI.Runtime;

/// <summary>
/// Physical outer-window bounds supplied by a desktop host before its native window is created.
/// Width and height include the platform window frame rather than only the client area.
/// </summary>
public readonly record struct WindowBounds(int X, int Y, int Width, int Height)
{
    public bool IsUsable => Width > 0 && Height > 0;
}

public sealed class UiHostOptions
{
    public string Title { get; init; } = "AetherUI";

    /// <summary>
    /// Receives CSS diagnostics reported by the native engine (AETHER-CSS-*: ignored declarations, @font-face src entries the
    /// engine cannot decode, ...) and by the host (AETHER-HOST-*: font load/decode/no-src failures). Invoked synchronously on the
    /// thread that loads or resolves the document (the UI thread), never marshalled. It must not call back into the host;
    /// exceptions it throws are swallowed. Each distinct (code, property, value) is reported once per document load; after a
    /// large number of distinct ones a single AETHER-HOST-DIAG-LIMIT is reported and the rest are dropped. Null (default) disables
    /// the native callback entirely. The AETHER-CSS-FONT-FORMAT / AETHER-HOST-FONT-* codes are AetherUI additions (Blink reports
    /// only "Failed to decode downloaded font", remote_font_face_source.cc:227-232).
    /// </summary>
    public Action<CssStyleDiagnostic>? CssDiagnosticSink { get; init; }
    public int Width { get; init; } = 960;
    public int Height { get; init; } = 640;
    public int MinimumWidth { get; init; } = 420;
    public int MinimumHeight { get; init; } = 260;
    /// <summary>
    /// Optional physical outer-window placement to use at creation time. Hosts that do not supply
    /// it retain the platform-default placement and client-size behavior.
    /// </summary>
    public WindowBounds? InitialWindowBounds { get; init; }
    public ColorRgba ClearColor { get; init; } = ColorRgba.White;
    public IImageResourceResolver? ImageResolver { get; init; }
    public Action<UiDocumentHostMetrics>? MetricsSink { get; init; }
    /// <summary>
    /// Directory that relative @font-face <c>url()</c> values are resolved against (normally the directory of the HTML file).
    /// Without it relative urls fail to load; absolute paths, <c>file:</c> and <c>data:</c> urls work either way.
    /// </summary>
    public string? FontBasePath { get; init; }
    /// <summary>
    /// Optional loader for @font-face urls: receives the url as written and returns the ttf/otf bytes, or null to fall back
    /// to the built-in loader (data:, file:, paths). Called on the UI thread between loading a document and its first style resolution.
    /// </summary>
    public Func<string, byte[]?>? FontResolver { get; init; }
    /// <summary>
    /// SCROLL-GUTTER (native ABI 0.47): Chrome's classic, layout-taking scrollbars. Default <c>false</c> keeps the overlay
    /// model (bars take no space), so every existing consumer keeps its numbers. Hosts that want Chrome's layout (the
    /// Windows window host, the validator capture tool) opt in. Headless Chrome and the engine's native thickness are
    /// 15 CSS px (Fluent theme constant); <see cref="ScrollbarThicknessPx"/> lets a host pass the OS metric instead.
    /// </summary>
    public bool ClassicScrollbars { get => _classicScrollbars ?? false; init => _classicScrollbars = value; }
    private bool? _classicScrollbars;
    /// <summary>
    /// The options a host presents to <see cref="UiDocumentHost"/> when the caller did not choose a scrollbar model:
    /// the Windows window host passes <c>true</c> (Chrome-on-Windows layout), library users keep overlay.
    /// An explicit <see cref="ClassicScrollbars"/> always wins.
    /// </summary>
    public UiHostOptions WithClassicScrollbarsDefault(bool classic)
    {
        if (_classicScrollbars.HasValue) return this;
        var copy = (UiHostOptions)MemberwiseClone();
        copy._classicScrollbars = classic;
        return copy;
    }
    /// <summary>Native ("auto") scrollbar thickness in CSS px for <see cref="ClassicScrollbars"/>; the engine scales it by the document DPI and rounds.</summary>
    public float ScrollbarThicknessPx { get; init; } = 15f;
    /// <summary>
    /// Opt-in (native ABI 0.49): the layout keeps the per-line rectangles of non-atomic inline elements (UiDocumentHost.GetInlineFragments, what
    /// <c>getClientRects()</c> reports in Chrome). Needs a measurer that implements ITextMeasurerLineHeight; with ITextMeasurerFontMetrics the
    /// rectangles use the exact rounded font ascent / descent, otherwise the strut fallback. Off by default: the font metrics callback is then asked only for `vertical-align`.
    /// </summary>
    public bool InlineFragments { get; init; }
}
