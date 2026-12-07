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

    /// <summary>Disables standard and contextual ligatures on the whole text (measure and paint when spacing != 0).</summary>
    internal static void DisableLigatures(IDWriteFactory factory, IDWriteTextLayout layout, int length)
    {
        if (length <= 0) return;
        using var typography = factory.CreateTypography();
        typography.AddFontFeature(new FontFeature { NameTag = FontFeatureTag.StandardLigatures, Parameter = 0 });
        typography.AddFontFeature(new FontFeature { NameTag = FontFeatureTag.ContextualLigatures, Parameter = 0 });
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
