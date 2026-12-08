using AetherUI.Layout;
using Vortice.DirectWrite;
using DWriteFontWeight = Vortice.DirectWrite.FontWeight;
using UiFontWeight = AetherUI.Css.FontWeight;

namespace AetherUI.Windows.Graphics;

/// <summary>
/// Design-unit metrics of the DirectWrite face that draws a family/weight (IDWriteFontFace.Metrics: the same
/// data Chrome's Skia backend uses, e.g. the win metrics of Consolas/Calibri, typo metrics of Inter).
/// </summary>
internal readonly record struct DirectWriteFaceMetrics(float Ascent, float Descent, float LineGap, float UnitsPerEm, float XHeight = 0f)
{
    /// <summary>Spacing is not forced for a rectangle taller than this many natural lines (form-control content boxes).</summary>
    internal const float MaximumLinesPerRectangle = 4f;

    /// <summary>
    /// Resolves the face from <paramref name="collection"/> (the one the text formats are created from) or the
    /// system collection when null. Returns null when the family is not installed.
    /// </summary>
    internal static DirectWriteFaceMetrics? TryResolve(
        IDWriteFactory factory, IDWriteFontCollection? collection, string family, UiFontWeight weight)
    {
        try
        {
            family = string.IsNullOrWhiteSpace(family) ? "Segoe UI" : family;
            var owned = collection is null ? factory.GetSystemFontCollection(false) : null;
            var source = collection ?? owned!;
            try
            {
                if (!source.FindFamilyName(family, out var index)) return null;
                using var fontFamily = source.GetFontFamily(index);
                using var font = fontFamily.GetFirstMatchingFont(
                    (DWriteFontWeight)(ushort)weight, FontStretch.Normal, Vortice.DirectWrite.FontStyle.Normal);
                using var face = font.CreateFontFace();
                var m = face.Metrics;
                return m.DesignUnitsPerEm == 0 ? null : new DirectWriteFaceMetrics(m.Ascent, m.Descent, m.LineGap, m.DesignUnitsPerEm, m.XHeight);
            }
            finally
            {
                owned?.Dispose();
            }
        }
        catch
        {
            return null;
        }
    }

    /// <summary>
    /// x-height at <paramref name="size"/> CSS px (IDWriteFontFace.Metrics.xHeight = the OS/2 sxHeight, the value Skia reports as
    /// fXHeight and Chrome reads for <c>vertical-align: middle</c> and <c>ex</c>); 0 when the face reports none or the family is unresolved.
    /// </summary>
    internal float XHeightAt(float size) => XHeight > 0f && UnitsPerEm > 0f ? XHeight / UnitsPerEm * size : 0f;

    internal ChromeLineMetrics.Result Line(float size, float usedLineHeight) =>
        ChromeLineMetrics.Compute(Ascent, Descent, LineGap, UnitsPerEm, size, usedLineHeight);

    /// <summary>
    /// Uniform DirectWrite line spacing that lands a single-line draw of a fragment of height
    /// <paramref name="rectangleHeight"/> on Chrome's baseline. False for wrapped or multi-line draws and for
    /// rectangles far taller than a line (control content boxes keep the legacy top alignment).
    /// </summary>
    internal bool TryGetUniformSpacing(string text, bool wrap, float size, float rectangleHeight,
        out float height, out float baseline)
    {
        height = baseline = 0f;
        if (wrap || !float.IsFinite(rectangleHeight) || rectangleHeight <= 0f || text.AsSpan().IndexOfAny('\n', '\r') >= 0)
        {
            return false;
        }

        var line = Line(size, rectangleHeight);
        if (rectangleHeight > MaximumLinesPerRectangle * MathF.Max(1f, line.Natural))
        {
            return false;
        }

        height = rectangleHeight;
        baseline = line.Baseline;
        return true;
    }
}
