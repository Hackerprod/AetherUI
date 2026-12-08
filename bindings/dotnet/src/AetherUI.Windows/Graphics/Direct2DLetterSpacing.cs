using Vortice.DirectWrite;

namespace AetherUI.Windows.Graphics;

/// <summary>
/// TYP-01 (ABI 0.46): CSS <c>letter-spacing</c> in the DirectWrite host.
/// The native engine adds <c>spacing x grapheme clusters</c> to every width it measures, so painting must lay the glyphs out
/// with exactly the same model: the spacing goes AFTER every cluster (trailing amount of
/// <c>IDWriteTextLayout1.SetCharacterSpacing(0, spacing, 0)</c>, validated for negative values with a DirectWrite spike),
/// the layout width and alignment then include it as in Chrome. Chrome also disables <c>liga</c>/<c>clig</c> when the
/// spacing is not zero; DirectWrite does not, so both the measure and the paint layouts switch them off here.
/// <see cref="Direct2DRenderBackend.MeasureText"/> never adds the spacing itself.
/// </summary>
internal static class Direct2DLetterSpacing
{
    internal static bool Active(float spacing) => spacing != 0f && float.IsFinite(spacing);

    /// <summary>
    /// Features switched off by Blink when letter-spacing is not zero (optional ligatures only).
    /// </summary>
    private static readonly FontFeatureTag[] Disabled =
    [
        FontFeatureTag.StandardLigatures, FontFeatureTag.ContextualLigatures, FontFeatureTag.DiscretionaryLigatures,
        FontFeatureTag.HistoricalLigatures, FontFeatureTag.ContextualAlternates,
    ];

    /// <summary>
    /// Shaping features DirectWrite and Chrome keep on for every run. <c>SetTypography</c> REPLACES DirectWrite's default
    /// feature set instead of adding to it, so a typography that only lists the disabled ligatures also loses <c>kern</c>
    /// (widths of kerned pairs such as TA/AT/AV grew by up to 7 px; LAYOUT-KERN-LS). They are listed again explicitly.
    /// </summary>
    private static readonly FontFeatureTag[] Kept =
    [
        FontFeatureTag.Kerning, FontFeatureTag.GlyphCompositionDecomposition, FontFeatureTag.LocalizedForms,
        FontFeatureTag.MarkPositioning, FontFeatureTag.MarkToMarkPositioning, FontFeatureTag.RequiredLigatures,
        FontFeatureTag.CursivePositioning,
    ];

    /// <summary>
    /// Chrome's feature set for non-zero letter-spacing on the whole text: the defaults, minus the optional ligatures
    /// (liga, clig, dlig, hlig, calt). Shared by measurement and every paint path so the cluster counts agree.
    /// </summary>
    internal static void DisableLigatures(IDWriteFactory factory, IDWriteTextLayout layout, int length)
    {
        if (length <= 0) return;
        using var typography = factory.CreateTypography();
        foreach (var tag in Kept) typography.AddFontFeature(new FontFeature { NameTag = tag, Parameter = 1 });
        foreach (var tag in Disabled) typography.AddFontFeature(new FontFeature { NameTag = tag, Parameter = 0 });
        layout.SetTypography(typography, new TextRange(0, (uint)length));
    }

    /// <summary>Applies the spacing after every cluster plus the ligature switch; no-op for 0 / non-finite spacing.</summary>
    internal static void Apply(IDWriteFactory factory, IDWriteTextLayout layout, int length, float spacing)
    {
        if (!Active(spacing) || length <= 0) return;
        DisableLigatures(factory, layout, length);
        using var layout1 = layout.QueryInterface<IDWriteTextLayout1>();
        layout1.SetCharacterSpacing(0f, spacing, 0f, new TextRange(0, (uint)length));
    }

    /// <summary>
    /// Chrome does not clip overflow:visible ink: with negative spacing the last glyph overhangs the (shrunken) layout box
    /// by |spacing|, so the horizontal clip grows by that amount on both sides (left for end/centre alignment, right for start).
    /// </summary>
    internal static float ClipOverhang(float spacing) => Active(spacing) && spacing < 0f ? -spacing : 0f;
}
