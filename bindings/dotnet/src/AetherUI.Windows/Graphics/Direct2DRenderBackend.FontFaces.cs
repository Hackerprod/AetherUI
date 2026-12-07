using AetherUI.Layout;
using Vortice.DirectWrite;
using UiFontWeight = AetherUI.Css.FontWeight;

namespace AetherUI.Windows.Graphics;

/// <summary>
/// Direct2D renderer region: @font-face faces (P0-09 phase 3). The backend owns one <see cref="FontFaceRegistry"/> on its single
/// <c>IDWriteFactory5</c>. Token families (<c>@aether-face:&lt;id&gt;</c>) are created from the registry's collection and always at
/// weight 400 / Normal style (the engine picked the face; any other request makes DirectWrite synthesise bold/italic and widen advances).
/// Known difference to Chrome: a glyph missing from a token face is drawn from DirectWrite's system fallback (Segoe UI), Chrome falls
/// to the next family of the font-family list. Not fixed here.
/// </summary>
public sealed partial class Direct2DRenderBackend : IFontFaceRegistry
{
    private FontFaceRegistry? _fontFaces;
    private FontNameResolver? _fontNamesInstance;
    // Without the registry (no IDWriteFactory5) every non-generic name is accepted as written, as before phase 4.
    private FontNameResolver _fontNames => _fontNamesInstance ??= new FontNameResolver(family => _fontFaces?.IsFamilyInstalled(family) ?? true);

    internal FontFaceRegistry? FontFaceRegistryForTests => _fontFaces;

    /// <summary>Number of times the face set changed and every family-keyed cache was cleared.</summary>
    internal int FontFaceCacheClears { get; private set; }

    private void CreateFontFaceRegistry()
    {
        // IDWriteFactory5 needs Windows 10 1809+; without it (or without the in-memory loader) @font-face faces stay unsupported.
        if (_writeFactory is IDWriteFactory5 factory5)
        {
            try { _fontFaces = new FontFaceRegistry(factory5); }
            catch (Exception) { _fontFaces = null; }
        }
    }

    /// <summary>The custom collection for a token family; null for any other family.</summary>
    private IDWriteFontCollection? TokenCollection(string family) =>
        FontFaceToken.IsToken(family) ? _fontFaces?.Collection : null;

    /// <summary>Weight to create/measure with: tokens are registered at 400 and always requested at 400 (no synthetic emboldening).</summary>
    private static UiFontWeight EffectiveWeight(string family, UiFontWeight weight) =>
        FontFaceToken.IsToken(family) ? UiFontWeight.Normal : weight;

    private void OnFontFacesChanged()
    {
        foreach (var format in _textFormats.Values) format.Dispose();
        _textFormats.Clear();
        _faceMetrics.Clear();
        _textShadowMasks.Clear();
        FontFaceCacheClears++;
    }

    /// <summary>
    /// The engine's font probe. Installed families answer from the system collection; the four generic keywords this host can map
    /// (monospace, sans-serif, serif, system-ui) answer true when their Windows family is installed, so a list such as
    /// "monospace, Arial" stops at the keyword like Chrome. ui-* and the other unmapped keywords answer false (they are not
    /// families on Windows: the walk skips them).
    /// </summary>
    bool IFontFaceRegistry.IsFamilyInstalled(string family) =>
        FontNameResolver.MapGeneric(family) is { } generic
            ? _fontFaces?.IsFamilyInstalled(generic) ?? false
            : _fontFaces?.IsFamilyInstalled(family) ?? false;

    void IFontFaceRegistry.RefreshInstalledFonts()
    {
        _fontFaces?.RefreshInstalledFonts();
        // The resolver cache (and every family-keyed cache built from it) depends on what is installed.
        _fontNames.Clear();
        OnFontFacesChanged();
    }

    /// <summary>The shared family resolver (tests).</summary>
    internal FontNameResolver FontNameResolverForTests => _fontNames;

    bool IFontFaceRegistry.TryPrepareFont(string sourceKey, Func<byte[]?> readBytes)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        return _fontFaces?.TryPrepareFont(sourceKey, readBytes) ?? false;
    }

    void IFontFaceRegistry.SetFaces(IReadOnlyList<FontFaceRegistration> faces)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (_fontFaces is null) return;
        if (_fontFaces.SetFaces(faces)) OnFontFacesChanged();
    }
}
