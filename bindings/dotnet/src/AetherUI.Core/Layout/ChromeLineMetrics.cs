namespace AetherUI.Layout;

/// <summary>
/// Chrome/Blink line metrics from design-unit font metrics (pure, platform independent).
/// Ascent, descent and line gap are rounded to whole CSS pixels independently (Skia SimpleFontData),
/// `normal` is <c>A + D + G</c>, an explicit line-height is used as is, and the baseline from the line
/// top is <c>A + floor((pitch - (A + D)) / 2)</c> (half-leading below the rounded content area; negative
/// half-leading when the line is shorter than the font).
/// </summary>
public static class ChromeLineMetrics
{
    public readonly record struct Result(float Ascent, float Descent, float LineGap, float Pitch, float Baseline)
    {
        /// <summary>Natural line spacing of the font at this size: <c>A + D + G</c>.</summary>
        public float Natural => Ascent + Descent + LineGap;
    }

    /// <summary>Rounds half up (Blink uses lroundf on positive values).</summary>
    public static float Round(float value) => MathF.Floor(value + 0.5f);

    /// <param name="ascent">Positive ascent in design units.</param>
    /// <param name="descent">Positive descent in design units.</param>
    /// <param name="lineGap">Line gap in design units (negative values are clamped to 0).</param>
    /// <param name="unitsPerEm">Design units per em.</param>
    /// <param name="size">Font size in CSS px.</param>
    /// <param name="usedLineHeight">Used line-height in CSS px, or a negative value for <c>normal</c>.</param>
    public static Result Compute(float ascent, float descent, float lineGap, float unitsPerEm, float size, float usedLineHeight)
    {
        var scale = unitsPerEm > 0 ? size / unitsPerEm : 0f;
        var a = Round(ascent * scale);
        var d = Round(descent * scale);
        var g = MathF.Max(0f, Round(lineGap * scale));
        var pitch = usedLineHeight < 0f || !float.IsFinite(usedLineHeight) ? a + d + g : usedLineHeight;
        return new Result(a, d, g, pitch, a + MathF.Floor((pitch - (a + d)) / 2f));
    }
}
