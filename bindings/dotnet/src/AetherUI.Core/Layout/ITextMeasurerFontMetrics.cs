using AetherUI.Css;

namespace AetherUI.Layout;

/// <summary>Face metrics of one font at one size, in CSS px (Blink SimpleFontData FontMetrics).</summary>
/// <param name="Ascent">Font ascent without leading, rounded to whole px (FixedAscent). 0 = unknown.</param>
/// <param name="Descent">Font descent without leading, rounded to whole px (FixedDescent). 0 = unknown.</param>
/// <param name="XHeight">x-height at the style's font size, NOT rounded (the OS/2 sxHeight). 0 = unknown.</param>
public readonly record struct FontFaceMetrics(float Ascent, float Descent, float XHeight);

/// <summary>
/// Opt-in font metrics (native ABI 0.48, capability 12). A host that implements this next to <see cref="ITextMeasurerLineHeight"/> lets the
/// native engine position <c>vertical-align: middle</c> (parent x-height) and <c>text-top</c> / <c>text-bottom</c> (parent ascent / descent)
/// exactly like Chrome. Without it the engine derives ascent / descent from the line strut and uses 0.56 x ascent for the x-height
/// (Blink simple_font_data.cc:165), which is within a fraction of a pixel for common fonts. Cairo/Pango hosts do not implement the
/// line-height measurer, never enter the baseline model and therefore leave <c>vertical-align</c> inert.
/// </summary>
public interface ITextMeasurerFontMetrics
{
    /// <summary>Metrics of the font <paramref name="style"/> resolves to (family list, @aether-face token, generic family, weight, size).</summary>
    FontFaceMetrics GetFontMetrics(ComputedStyle style);
}
