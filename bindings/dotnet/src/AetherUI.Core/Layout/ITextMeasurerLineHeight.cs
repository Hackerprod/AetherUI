using AetherUI.Css;

namespace AetherUI.Layout;

/// <summary>
/// Opt-in contextual text measurer (LH-01, native ABI 0.41 capability 9). A host that implements this
/// next to <see cref="ITextMeasurer"/> is registered with the native layout engine through the
/// contextual callback plus <c>AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE</c>, so it receives the
/// engine's used line-height instead of the flat legacy projection.
/// </summary>
public interface ITextMeasurerLineHeight
{
    /// <summary>
    /// Measures <paramref name="text"/> for one line. <paramref name="usedLineHeight"/> is the used CSS-px
    /// line-height (already resolved against the element's own font size), or a negative value for the
    /// computed value <c>normal</c>, in which case the measurer answers the font's natural line spacing.
    /// The returned height is the line pitch (the used value, never smaller) and the baseline is the
    /// distance from the line top to the glyph baseline (it may exceed the height when the used
    /// line-height is smaller than the font's ascent). Empty text answers <c>(0, pitch, baseline)</c>.
    /// </summary>
    TextMetrics MeasureText(string text, ComputedStyle style, float usedLineHeight, float maxWidth = float.PositiveInfinity);
}
