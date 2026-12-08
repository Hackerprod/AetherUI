using AetherUI.Css;
using AetherUI.Layout;
using Vortice.DirectWrite;
using UiFontWeight = AetherUI.Css.FontWeight;
using UiTextAlign = AetherUI.Css.TextAlign;
using UiTextMetrics = AetherUI.Layout.TextMetrics;

namespace AetherUI.Windows.Graphics;

/// <summary>
/// Direct2D renderer region: Chrome-compatible line metrics (LH-01). The host answers the engine with
/// the used line-height as the line pitch and the baseline Chrome computes from the face metrics, and
/// DrawText places glyphs on that baseline (uniform DirectWrite line spacing).
/// </summary>
public sealed partial class Direct2DRenderBackend : ITextMeasurerLineHeight, ITextMeasurerFontMetrics
{
    private readonly record struct FaceMetricsKey(string Family, UiFontWeight Weight);

    // Face metrics are size independent; a fallback entry (family not installed) is derived from DirectWrite's
    // own line metrics. Cleared with the text formats: a changed font collection must not reuse stale entries.
    private readonly Dictionary<FaceMetricsKey, DirectWriteFaceMetrics> _faceMetrics = new();

    private DirectWriteFaceMetrics ResolveFaceMetrics(string family, UiFontWeight weight)
    {
        family = _fontNames.Resolve(family);
        if (FontFaceToken.IsToken(family) && TokenCollection(family) is null) family = "Segoe UI";
        weight = EffectiveWeight(family, weight);
        var key = new FaceMetricsKey(family, weight);
        if (_faceMetrics.TryGetValue(key, out var cached))
        {
            return cached;
        }

        const float probeSize = 100f;
        var format = GetTextFormat(family, probeSize, weight, UiTextAlign.Start, wrap: false, verticalCenter: false);
        using var collection = format.FontCollection;
        var resolved = DirectWriteFaceMetrics.TryResolve(_writeFactory, collection, family, weight);
        if (resolved is null)
        {
            // Unresolvable family (list, fallback font): use what DirectWrite lays out, still rounded Chrome-style.
            using var layout = _writeFactory.CreateTextLayout("M", format, 1_000_000f, 1_000f);
            var lines = new LineMetrics[1];
            layout.GetLineMetrics(lines, out var count);
            var baseline = count > 0 && float.IsFinite(lines[0].Baseline) ? lines[0].Baseline : probeSize * .8f;
            var height = count > 0 && float.IsFinite(lines[0].Height) ? lines[0].Height : probeSize * 1.2f;
            resolved = new DirectWriteFaceMetrics(baseline, MathF.Max(0f, height - baseline), 0f, probeSize);
        }

        _faceMetrics.Add(key, resolved.Value);
        return resolved.Value;
    }

    /// <inheritdoc />
    /// <remarks>
    /// Does NOT apply <c>letter-spacing</c> (ABI 0.46): the native engine adds <c>style.LetterSpacing x clusters</c> to
    /// every width this method returns, so adding it here would count it twice. Only painting applies the spacing.
    /// </remarks>
    public UiTextMetrics MeasureText(string text, ComputedStyle style, float usedLineHeight, float maxWidth = float.PositiveInfinity)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        ArgumentNullException.ThrowIfNull(text);
        ArgumentNullException.ThrowIfNull(style);

        var size = float.IsFinite(style.FontSize) && style.FontSize > 0 ? style.FontSize : 16f;
        var line = ResolveFaceMetrics(style.EffectiveFontFamily, style.FontWeight).Line(size, usedLineHeight);
        if (text.Length == 0)
        {
            return new UiTextMetrics(0, line.Pitch, line.Baseline);
        }

        var width = float.IsFinite(maxWidth) && maxWidth > 0 ? maxWidth : 1_000_000f;
        var format = GetTextFormat(style.EffectiveFontFamily, size, style.FontWeight, UiTextAlign.Start, wrap: false, verticalCenter: false);
        using var layout = _writeFactory.CreateTextLayout(text, format, width, MathF.Max(256f, line.Pitch * 4f));
        // TYP-01: letter-spacing is never added here (the engine does), but ligatures are off whenever it is set so the
        // cluster count the engine multiplies equals the glyph clusters this layout (and the paint layout) produces.
        if (Direct2DLetterSpacing.Active(style.LetterSpacing)) Direct2DLetterSpacing.DisableLigatures(_writeFactory, layout, text.Length);
        var lines = new LineMetrics[1];
        layout.GetLineMetrics(lines, out var lineCount);
        return new UiTextMetrics(
            MathF.Max(0, layout.Metrics.WidthIncludingTrailingWhitespace),
            MathF.Max(1, lineCount) * line.Pitch,
            line.Baseline);
    }

    /// <inheritdoc />
    /// <remarks>
    /// V1a (ABI 0.48): ascent / descent are the rounded Chrome values of <see cref="ChromeLineMetrics"/> (no leading), the x-height is the
    /// DirectWrite face's sxHeight scaled to the size and NOT rounded. The face is resolved exactly like the line metrics (generic families,
    /// @aether-face tokens, weight) and cached per (family, weight) in <c>_faceMetrics</c>; italic is not part of the key (same limitation as
    /// the line metrics). An unresolvable family reports x-height 0 so the engine falls back to 0.56 x ascent.
    /// </remarks>
    public FontFaceMetrics GetFontMetrics(ComputedStyle style)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        ArgumentNullException.ThrowIfNull(style);
        var size = float.IsFinite(style.FontSize) && style.FontSize > 0 ? style.FontSize : 16f;
        var face = ResolveFaceMetrics(style.EffectiveFontFamily, style.FontWeight);
        var line = face.Line(size, -1f);
        return new FontFaceMetrics(line.Ascent, line.Descent, face.XHeightAt(size));
    }

    /// <summary>Applies Chrome's baseline to a single-line draw layout; true when the rule applied.</summary>
    private bool ApplyLineSpacing(IDWriteTextLayout layout, string text, bool wrap, string family, float size,
        UiFontWeight weight, float rectangleHeight)
    {
        var face = ResolveFaceMetrics(family, weight);
        if (!face.TryGetUniformSpacing(text, wrap, size, rectangleHeight, out var height, out var baseline))
        {
            return false;
        }

        layout.SetLineSpacing(LineSpacingMethod.Uniform, height, baseline);
        return true;
    }
}
