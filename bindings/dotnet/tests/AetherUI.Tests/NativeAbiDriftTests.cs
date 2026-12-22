using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using AetherUI.Core.Native;
using AetherUI.Css;

namespace AetherUI.Tests;

/// <summary>
/// Drift protection: compares the managed ABI contract against the native headers that ship in
/// the repository and against the loaded runtime. A native bump that is not mirrored by the
/// managed binding fails here with an explicit instruction instead of at application startup.
/// </summary>
internal static class NativeAbiDriftTests
{
    // Exported by aether_core but declared only in the private header native/src/animations/transition_runtime.h.
    // ABI-hygiene finding for the native owner; the managed binding already imports them.
    private static readonly string[] ExportedButNotInPublicHeaders =
    [
        "aether_transition_runtime_create",
        "aether_transition_runtime_destroy",
        "aether_transition_runtime_has_active",
        "aether_transition_runtime_observe",
        "aether_transition_runtime_opacity_override",
        "aether_transition_runtime_tick",
        "aether_transition_runtime_transform_override",
        "aether_display_list_builder_set_transition_runtime",
    ];

    internal static void VersionMatchesHeader()
    {
        var header = ReadAetherHeader();
        uint Define(string name)
        {
            var m = Regex.Match(header, @"#\s*define\s+AETHER_ABI_VERSION_" + name + @"\s+(\d+)u?");
            Require(m.Success, $"AETHER_ABI_VERSION_{name} not found in aether.h (header format changed?)");
            return uint.Parse(m.Groups[1].Value);
        }
        var (major, minor, patch) = (Define("MAJOR"), Define("MINOR"), Define("PATCH"));
        Require(major == NativeAbiContract.ExpectedMajor && minor == NativeAbiContract.ExpectedMinor && patch == NativeAbiContract.ExpectedPatch,
            $"aether.h is {major}.{minor}.{patch} but NativeAbiContract expects {NativeAbiContract.ExpectedMajor}.{NativeAbiContract.ExpectedMinor}.{NativeAbiContract.ExpectedPatch}. " +
            "Review the header diff, update NativeAbiContract (Expected*, ExpectedVersionText, layout, KnownCapabilities) and rerun.");
        Require(NativeAbiContract.ExpectedVersionText == $"{major}.{minor}.{patch}", "ExpectedVersionText is out of sync with the numeric version.");
        var runtime = NativeMethods.AbiVersion();
        Require(runtime == NativeAbiContract.ExpectedVersion,
            $"Loaded aether_core reports 0x{runtime:X8}, managed contract expects 0x{NativeAbiContract.ExpectedVersion:X8}. Rebuild/reinstall the native runtime.");
    }

    internal static void CapabilityBitsAreKnown()
    {
        var header = ReadAetherHeader();
        var matches = Regex.Matches(header, @"#\s*define\s+AETHER_CAPABILITY_\w+\s+\(\s*UINT64_C\(\s*1\s*\)\s*<<\s*(\d+)\s*\)");
        Require(matches.Count > 0, "No AETHER_CAPABILITY_* defines parsed from aether.h (header format changed?)");
        ulong all = 0;
        foreach (Match m in matches)
            all |= 1UL << int.Parse(m.Groups[1].Value);
        Require((NativeAbiContract.RequiredCapabilities & ~all) == 0, "RequiredCapabilities contains bits the header does not define.");
        Require(all == NativeAbiContract.KnownCapabilities,
            $"Header capability bits are 0x{all:X} but NativeAbiContract.KnownCapabilities is 0x{NativeAbiContract.KnownCapabilities:X}. " +
            "A native capability was added/removed: decide whether the managed binding requires it, then update KnownCapabilities/RequiredCapabilities.");
        var runtime = NativeMethods.AbiCapabilities();
        Require((runtime & NativeAbiContract.RequiredCapabilities) == NativeAbiContract.RequiredCapabilities,
            $"Loaded runtime capabilities 0x{runtime:X} do not contain required 0x{NativeAbiContract.RequiredCapabilities:X}.");
    }

    /// <summary>LH-01: capability bit 9 and the AETHER_TEXT_MEASURE_* option bits mirror the header and the runtime.</summary>
    internal static void TextMeasureOptionMirrorsHeader()
    {
        var root = FindRepositoryRoot();
        var aether = ReadAetherHeader();
        var m = Regex.Match(aether, @"#\s*define\s+AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS\s+\(\s*UINT64_C\(\s*1\s*\)\s*<<\s*(\d+)\s*\)");
        Require(m.Success && int.Parse(m.Groups[1].Value) == 9,
            "AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS must be capability bit 9 in aether.h (ABI 0.41).");
        Require((NativeAbiContract.KnownCapabilities & (1UL << 9)) != 0, "KnownCapabilities does not include the text-measure-options bit.");
        Require((NativeMethods.AbiCapabilities() & (1UL << 9)) != 0, "Loaded runtime does not advertise the text-measure-options capability.");
        // The managed host opts in only when its measurer implements ITextMeasurerLineHeight, so the bit is not required.
        Require((NativeAbiContract.RequiredCapabilities & (1UL << 9)) == 0, "RequiredCapabilities must not require the opt-in bit.");

        var layoutHeader = File.ReadAllText(Path.Combine(HeaderDirectory(), "aether_contextual_layout.h"));
        var option = Regex.Match(layoutHeader, @"#\s*define\s+AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE\s+UINT32_C\((\d+)\)");
        Require(option.Success && uint.Parse(option.Groups[1].Value) == NativeLayoutInterop.TextMeasureNormalLineHeightNegative,
            "NativeLayoutInterop.TextMeasureNormalLineHeightNegative does not mirror AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE.");
        Require(Regex.IsMatch(layoutHeader, @"AETHER_API\s+void\s+aether_layout_set_text_measure_options\s*\("),
            "aether_layout_set_text_measure_options is not declared in aether_contextual_layout.h.");
        _ = root;
    }

    /// <summary>P0-09 phase 2: capability bit 10 (FONT_FACES), the appended font_used_family field and the 0.42 face-table exports.</summary>
    internal static void FontFacesMirrorHeader()
    {
        var aether = ReadAetherHeader();
        var m = Regex.Match(aether, @"#\s*define\s+AETHER_CAPABILITY_FONT_FACES\s+\(\s*UINT64_C\(\s*1\s*\)\s*<<\s*(\d+)\s*\)");
        Require(m.Success && int.Parse(m.Groups[1].Value) == 10,
            "AETHER_CAPABILITY_FONT_FACES must be capability bit 10 in aether.h (ABI 0.42).");
        Require((NativeAbiContract.KnownCapabilities & (1UL << 10)) != 0, "KnownCapabilities does not include the font-faces bit.");
        Require((NativeAbiContract.KnownCapabilities & 0x7FF) == 0x7FF, "KnownCapabilities must include bits 0..10 (0x7FF since ABI 0.42; 0.47 widened the mask to 0xFFF).");
        Require((NativeMethods.AbiCapabilities() & (1UL << 10)) != 0, "Loaded runtime does not advertise the font-faces capability.");
        Require((NativeAbiContract.RequiredCapabilities & (1UL << 10)) == 0, "RequiredCapabilities must not require the font-faces bit.");
        // font_used_family[64] is appended after transition_timing (0.42: 1352 -> 1416 bytes); 0.46 appended float
        // letter_spacing at 1416 (-> 1424 bytes with alignment 8). Same checks as before, new reason: TYP-01.
        Require(NativeMethods.ComputedStyleSize() == 1424, $"Native computed-style size is {NativeMethods.ComputedStyleSize()}, expected 1424 for ABI 0.46 (0.42 appended font_used_family, 0.46 appended letter_spacing).");
        Require(StyleRuntimeInterop.ComputedStyleSize == 1424, $"Managed computed-style size is {StyleRuntimeInterop.ComputedStyleSize}, expected 1424.");
        Require(Regex.IsMatch(aether, @"char\s+font_used_family\[64\]\s*;"), "aether_computed_style_t.font_used_family[64] is missing from aether.h.");
        foreach (var name in new[] { "table_version", "count", "get", "get_src", "set_state" })
            Require(Regex.IsMatch(aether, @"AETHER_API\s+[^;{]*aether_style_runtime_font_face_" + name + @"\s*\("), "aether_style_runtime_font_face_" + name + " is not declared.");
        Require(Regex.IsMatch(aether, @"AETHER_API\s+void\s+aether_style_runtime_set_font_probe\s*\("), "aether_style_runtime_set_font_probe is not declared.");
    }

    /// <summary>TYP-01 (ABI 0.46): float letter_spacing appended to the computed style and to the three text payloads; no capability bit.</summary>
    internal static void LetterSpacingMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        Require(minor.Success && int.Parse(minor.Groups[1].Value) >= 46 && NativeAbiContract.ExpectedMinor >= 46, "letter-spacing needs ABI 0.46 or newer in aether.h and NativeAbiContract.");
        Require(Regex.IsMatch(aether, @"char\s+font_used_family\[64\]\s*;\s*(?:/\*.*?\*/\s*)?float\s+letter_spacing\s*;", RegexOptions.Singleline),
            "float letter_spacing must follow font_used_family at the end of aether_computed_style_t.");
        Require(NativeMethods.ComputedStyleSize() == 1424 && StyleRuntimeInterop.ComputedStyleSize == 1424, "computed style is 1424 bytes native and managed.");
        Require((NativeAbiContract.KnownCapabilities & 0x7FF) == 0x7FF, "ABI 0.46 added no capability bit (bits 0..10 stay known; 0.47 added bit 11).");
        Require(Regex.IsMatch(aether, @"aether_bool_t wrap; float letter_spacing;[^}]*\} draw_text;"), "draw_text must end with float letter_spacing after wrap.");
        Require(Regex.IsMatch(aether, @"float opacity; float letter_spacing;[^}]*\} draw_text_gradient;"), "draw_text_gradient must end with float letter_spacing after opacity.");
        Require(Regex.IsMatch(aether, @"aether_bool_t wrap; float letter_spacing;[^}]*\} draw_text_shadow;"), "draw_text_shadow must end with float letter_spacing after wrap.");
        Require(NativePaintCommandLayout.TextWrap == 124 && NativePaintCommandLayout.TextLetterSpacing == 128, "draw_text letter_spacing offset 128 (after wrap@124).");
        Require(NativePaintCommandLayout.TextGradientOpacity == 136 && NativePaintCommandLayout.TextGradientLetterSpacing == 140, "draw_text_gradient letter_spacing offset 140.");
        Require(NativePaintCommandLayout.TextShadowWrap == 144 && NativePaintCommandLayout.TextShadowLetterSpacing == 148, "draw_text_shadow letter_spacing offset 148.");
        Require((nuint)NativePaintCommandLayout.MinimumBufferSize <= NativeMethods.PaintCommandSize() && NativeMethods.PaintCommandSize() == 200,
            "the paint command size stays 200 bytes.");
    }

    /// <summary>SCROLL-GUTTER (ABI 0.47): capability bit 11, mask 0xFFF, the opt-in setter and the model struct; not required by the pipeline.</summary>
    internal static void ScrollbarModelMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var m = Regex.Match(aether, @"#\s*define\s+AETHER_CAPABILITY_SCROLLBAR_MODEL\s+\(\s*UINT64_C\(\s*1\s*\)\s*<<\s*(\d+)\s*\)");
        Require(m.Success && int.Parse(m.Groups[1].Value) == 11, "AETHER_CAPABILITY_SCROLLBAR_MODEL must be capability bit 11 in aether.h (ABI 0.47).");
        Require((NativeAbiContract.KnownCapabilities & 0xFFF) == 0xFFF, "KnownCapabilities must include bits 0..11 (0xFFF since ABI 0.47; 0.48 widened the mask to 0x1FFF).");
        Require(NativeAbiContract.ExpectedMinor >= 47, "NativeAbiContract must expect ABI 0.47 or newer (0.48 added bit 12).");
        Require((NativeMethods.AbiCapabilities() & (1UL << 11)) != 0, "Loaded runtime does not advertise the scrollbar-model capability.");
        Require((NativeAbiContract.RequiredCapabilities & (1UL << 11)) == 0, "RequiredCapabilities must not require the opt-in scrollbar-model bit.");
        var layoutHeader = File.ReadAllText(Path.Combine(HeaderDirectory(), "aether_contextual_layout.h"));
        Require(Regex.IsMatch(layoutHeader, @"AETHER_API\s+aether_status_t\s+aether_layout_set_scrollbar_model\s*\("), "aether_layout_set_scrollbar_model is not declared in aether_contextual_layout.h.");
        Require(Regex.IsMatch(layoutHeader, @"uint32_t\s+size;\s*int32_t\s+classic;\s*float\s+auto_px;\s*uint32_t\s+reserved;\s*\}\s*aether_scrollbar_model_t"), "aether_scrollbar_model_t layout drifted from NativeScrollbarModel.");
        Require(System.Runtime.InteropServices.Marshal.SizeOf<NativeScrollbarModel>() == 16, "NativeScrollbarModel must be 16 bytes.");
    }

    /// <summary>V1a (ABI 0.48): capability bit 12, mask 0x1FFF, the font metrics setter and the 16-byte versioned struct; not required by the pipeline.</summary>
    internal static void FontMetricsMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var m = Regex.Match(aether, @"#\s*define\s+AETHER_CAPABILITY_FONT_METRICS\s+\(\s*UINT64_C\(\s*1\s*\)\s*<<\s*(\d+)\s*\)");
        Require(m.Success && int.Parse(m.Groups[1].Value) == 12, "AETHER_CAPABILITY_FONT_METRICS must be capability bit 12 in aether.h (ABI 0.48).");
        Require((NativeAbiContract.KnownCapabilities & 0x1FFF) == 0x1FFF, "KnownCapabilities must include bits 0..12 (0x1FFF since ABI 0.48; 0.49 widened the mask to 0x3FFF).");
        Require(NativeAbiContract.ExpectedMinor >= 48, "NativeAbiContract must expect ABI 0.48 or newer (0.48 added bit 12).");
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        Require(minor.Success && int.Parse(minor.Groups[1].Value) >= 48, "aether.h must define AETHER_ABI_VERSION_MINOR 48u or newer.");
        Require((NativeMethods.AbiCapabilities() & (1UL << 12)) != 0, "Loaded runtime does not advertise the font-metrics capability.");
        Require((NativeAbiContract.RequiredCapabilities & (1UL << 12)) == 0, "RequiredCapabilities must not require the opt-in font-metrics bit.");
        var layoutHeader = File.ReadAllText(Path.Combine(HeaderDirectory(), "aether_contextual_layout.h"));
        Require(Regex.IsMatch(layoutHeader, @"AETHER_API\s+aether_status_t\s+aether_layout_set_font_metrics\s*\("), "aether_layout_set_font_metrics is not declared in aether_contextual_layout.h.");
        Require(Regex.IsMatch(layoutHeader, @"uint32_t\s+size;\s*float\s+ascent;\s*float\s+descent;\s*float\s+x_height;\s*\}\s*aether_font_metrics_t"), "aether_font_metrics_t layout drifted from NativeFontMetrics.");
        Require(Marshal.SizeOf<NativeFontMetrics>() == 16, "NativeFontMetrics must be 16 bytes.");
    }

    /// <summary>INL-01b (ABI 0.49): capability bit 13, mask 0x3FFF, the per-element inline fragment accessors and the 60-byte versioned struct; not required by the pipeline.</summary>
    internal static void InlineFragmentsMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var m = Regex.Match(aether, @"#\s*define\s+AETHER_CAPABILITY_INLINE_FRAGMENTS\s+\(\s*UINT64_C\(\s*1\s*\)\s*<<\s*(\d+)\s*\)");
        Require(m.Success && int.Parse(m.Groups[1].Value) == 13, "AETHER_CAPABILITY_INLINE_FRAGMENTS must be capability bit 13 in aether.h (ABI 0.49).");
        // Relaxed from == to a mask / >= when ABI 0.50 (TEXT-EDIT P1, bit 14) widened the mask to 0x7FFF and the minor to 50: the 0.49 bit and accessors are
        // unchanged, only the "current version" pins moved (same precedent as the 0.46 .. 0.48 tests above). TextEditMirrorsHeader pins 0.50 exactly.
        Require((NativeAbiContract.KnownCapabilities & 0x3FFF) == 0x3FFF, "KnownCapabilities must include bits 0..13 (0x3FFF since ABI 0.49; 0.50 widened the mask to 0x7FFF).");
        Require(NativeAbiContract.ExpectedMinor >= 49, "NativeAbiContract must expect ABI 0.49 or newer.");
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        Require(minor.Success && int.Parse(minor.Groups[1].Value) >= 49, "aether.h must define AETHER_ABI_VERSION_MINOR 49u or newer.");
        Require((NativeMethods.AbiCapabilities() & (1UL << 13)) != 0, "Loaded runtime does not advertise the inline-fragments capability.");
        Require((NativeAbiContract.RequiredCapabilities & (1UL << 13)) == 0, "RequiredCapabilities must not require the opt-in inline-fragments bit.");
        Require(Regex.IsMatch(aether, @"AETHER_API\s+int32_t\s+aether_layout_result_get_inline_fragment_count\s*\(\s*aether_layout_result_t\s+\w+\s*,\s*aether_node_t\s+\w+\s*\)"), "aether_layout_result_get_inline_fragment_count is not declared in aether.h.");
        Require(Regex.IsMatch(aether, @"AETHER_API\s+aether_status_t\s+aether_layout_result_get_inline_fragment\s*\("), "aether_layout_result_get_inline_fragment is not declared in aether.h.");
        Require(Regex.IsMatch(aether, @"uint32_t\s+size;\s*aether_rectf\s+border_box;\s*aether_thicknessf\s+border;\s*aether_thicknessf\s+padding;\s*uint32_t\s+flags;\s*uint32_t\s+line;\s*\}\s*aether_inline_fragment_t"), "aether_inline_fragment_t layout drifted from NativeInlineFragment.");
        Require(Marshal.SizeOf<NativeInlineFragment>() == 60, "NativeInlineFragment must be 60 bytes.");
    }

    /// <summary>TEXT-EDIT P1 (ABI 0.50): capability bit 14, mask 0x7FFF, the document-independent edit transformer and the builder-side view / geometry calls; not required by the pipeline.</summary>
    internal static void TextEditMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var m = Regex.Match(aether, @"#\s*define\s+AETHER_CAPABILITY_TEXT_EDIT\s+\(\s*UINT64_C\(\s*1\s*\)\s*<<\s*(\d+)\s*\)");
        Require(m.Success && int.Parse(m.Groups[1].Value) == 14, "AETHER_CAPABILITY_TEXT_EDIT must be capability bit 14 in aether.h (ABI 0.50).");
        Require((NativeAbiContract.KnownCapabilities & 0x7FFF) == 0x7FFF, "KnownCapabilities must include bit 14 (0x7FFF since ABI 0.50; 0.52 widened it to 0xFFFF).");
        // Relaxed from == 50 to >= 50 when ABI 0.51 (text font_style and decoration) moved the minor: the 0.50 bit and calls are unchanged.
        // TextDecorationMirrorsHeader pins 0.51 exactly.
        Require(NativeAbiContract.ExpectedMinor >= 50, "NativeAbiContract must expect ABI 0.50 or newer.");
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        Require(minor.Success && int.Parse(minor.Groups[1].Value) >= 50, "aether.h must define AETHER_ABI_VERSION_MINOR 50u or newer.");
        Require((NativeMethods.AbiCapabilities() & (1UL << 14)) != 0, "Loaded runtime does not advertise the text-edit capability.");
        Require((NativeAbiContract.RequiredCapabilities & (1UL << 14)) == 0, "RequiredCapabilities must not require the opt-in text-edit bit.");
        var edit = Regex.Replace(File.ReadAllText(Path.Combine(HeaderDirectory(), "aether_text_edit.h")), @"/\*.*?\*/", "", RegexOptions.Singleline);   // the layout checks below are comment free
        foreach (var name in new[] { "aether_text_edit_apply", "aether_display_list_builder_set_text_edit_view", "aether_display_list_builder_text_edit_offset_at_point",
                                     "aether_display_list_builder_text_edit_caret_rect", "aether_display_list_builder_text_edit_reveal" })
            Require(Regex.IsMatch(edit, @"AETHER_API\s+aether_status_t\s+" + name + @"\s*\("), name + " is not declared in aether_text_edit.h.");
        Require(Regex.IsMatch(edit, @"uint32_t\s+size;\s*aether_text_edit_command_kind_t\s+kind;\s*aether_text_edit_key_t\s+key;\s*uint32_t\s+modifiers;\s*const\s+uint16_t\*\s+text;\s*size_t\s+text_length;\s*int32_t\s+anchor;\s*int32_t\s+focus;\s*uint32_t\s+reserved\[4\];[^}]*\}\s*aether_text_edit_command_t", RegexOptions.Singleline),
            "aether_text_edit_command_t layout drifted from NativeTextEditCommand.");
        Require(Marshal.SizeOf<NativeTextEditCommand>() == 56 && Marshal.SizeOf<NativeTextEditResult>() == 48 && Marshal.SizeOf<NativeTextEditOptions>() == 24 && Marshal.SizeOf<NativeTextEditView>() == 72,
            "NativeTextEdit* structs must match the C layout (command 56, result 48, options 24, view 72).");
    }

    /// <summary>Render propio T3.5/T3.6 (ABI 0.51): int32 font_style and the 28-byte aether_text_decoration appended to the three text payloads;
    /// no capability bit, command size stays 200. The managed pipeline ignores the new fields (the engine leaves them zero).</summary>
    /// <summary>Render propio T5.3 (ABI 0.52): public opacity groups, opt-in on the builder, capability bit 15.</summary>
    internal static void OpacityGroupsMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        // Relaxed from == 52 to >= 52 when ABI 0.53 (text host shaping and base direction) moved the minor; TextShapingMirrorsHeader pins 0.53.
        Require(minor.Success && int.Parse(minor.Groups[1].Value) >= 52, "aether.h must define AETHER_ABI_VERSION_MINOR 52u or newer.");
        Require(NativeAbiContract.ExpectedMinor >= 52, "NativeAbiContract must expect ABI 0.52 or newer.");
        Require(NativeAbiContract.KnownCapabilities == 0xFFFF, "ABI 0.52 added capability bit 15 (mask 0xFFFF).");
        Require((NativeAbiContract.RequiredCapabilities & (1UL << 15)) == 0, "RequiredCapabilities must not require the opt-in opacity-group bit.");
        var flat = Regex.Replace(aether, @"/\*.*?\*/", "", RegexOptions.Singleline);
        Require(Regex.IsMatch(flat, @"#\s*define\s+AETHER_CAPABILITY_OPACITY_GROUPS\s+\(UINT64_C\(1\)\s*<<\s*15\)"), "AETHER_CAPABILITY_OPACITY_GROUPS must be bit 15.");
        Require(Regex.IsMatch(flat, @"AETHER_API\s+aether_status_t\s+aether_display_list_builder_set_opacity_groups\s*\("), "aether_display_list_builder_set_opacity_groups is not declared.");
        Require(Regex.IsMatch(flat, @"struct\s*\{\s*uint64_t\s+group_id;\s*uint64_t\s+parent_id;\s*float\s+opacity;\s*\}\s*opacity_group;"), "opacity_group payload drifted (group_id, parent_id, opacity).");
    }

    internal static void TextDecorationMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        // Relaxed from == 51 to >= 51 when ABI 0.52 (public opacity groups) moved the minor; OpacityGroupsMirrorsHeader pins 0.52.
        Require(minor.Success && int.Parse(minor.Groups[1].Value) >= 51, "aether.h must define AETHER_ABI_VERSION_MINOR 51u or newer.");
        Require(NativeAbiContract.ExpectedMinor >= 51, "NativeAbiContract must expect ABI 0.51 or newer.");
        Require((NativeAbiContract.KnownCapabilities & 0x7FFF) == 0x7FFF, "ABI 0.51 added no capability bit (bits 0-14 stay known).");
        var flat = Regex.Replace(aether, @"/\*.*?\*/", "", RegexOptions.Singleline);
        Require(Regex.IsMatch(flat, @"uint32_t\s+lines;\s*int32_t\s+style;\s*aether_color_rgba\s+color;\s*float\s+thickness;\s*\}\s*aether_text_decoration"),
            "aether_text_decoration layout drifted (lines, style, color, thickness = 28 bytes).");
        foreach (var payload in new[] { "draw_text", "draw_text_gradient", "draw_text_shadow" })
            Require(Regex.IsMatch(flat, @"float\s+letter_spacing;\s*int32_t\s+font_style;\s*aether_text_decoration\s+decoration;\s*\}\s*" + payload + ";"),
                payload + " must end with letter_spacing, font_style, decoration.");
        Require(NativePaintCommandLayout.TextFontStyle == NativePaintCommandLayout.TextLetterSpacing + 4 && NativePaintCommandLayout.TextDecoration == 136, "draw_text font_style 132, decoration 136.");
        Require(NativePaintCommandLayout.TextGradientFontStyle == NativePaintCommandLayout.TextGradientLetterSpacing + 4 && NativePaintCommandLayout.TextGradientDecoration == 148, "draw_text_gradient font_style 144, decoration 148.");
        Require(NativePaintCommandLayout.TextShadowFontStyle == NativePaintCommandLayout.TextShadowLetterSpacing + 4 && NativePaintCommandLayout.TextShadowDecoration == 156, "draw_text_shadow font_style 152, decoration 156.");
        Require(NativePaintCommandLayout.TextShadowDecoration + 28 <= NativePaintCommandLayout.MinimumBufferSize && NativeMethods.PaintCommandSize() == 200, "the paint command size stays 200 bytes.");
    }

    /// <summary>Render propio T7.1-T7.3 (ABI 0.53): aether_text_host_set_shaping and aether_text_host_set_base_direction in the
    /// experimental aether_text_host.h, with the AETHER_TEXT_DIRECTION_* values; no capability bit, no struct change. Not bound by .NET.</summary>
    internal static void TextShapingMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        // Relaxed from == 53 to >= 53 when ABI 0.54 (GPU surface) moved the minor; GpuSurfaceMirrorsHeader pins 0.54.
        Require(minor.Success && int.Parse(minor.Groups[1].Value) >= 53, "aether.h must define AETHER_ABI_VERSION_MINOR 53u or newer.");
        Require(NativeAbiContract.ExpectedMinor >= 53, "NativeAbiContract must expect ABI 0.53 or newer.");
        Require(NativeAbiContract.KnownCapabilities == 0xFFFF, "ABI 0.53 added no capability bit (mask stays 0xFFFF).");
        var host = Regex.Replace(File.ReadAllText(Path.Combine(HeaderDirectory(), "aether_text_host.h")), @"/\*.*?\*/", "", RegexOptions.Singleline);
        Require(Regex.IsMatch(host, @"AETHER_API\s+aether_status_t\s+aether_text_host_set_shaping\s*\(\s*aether_text_host_t\s+host\s*,\s*aether_bool_t\s+enabled\s*\)"),
            "aether_text_host_set_shaping(aether_text_host_t, aether_bool_t) is not declared in aether_text_host.h.");
        Require(Regex.IsMatch(host, @"AETHER_API\s+aether_status_t\s+aether_text_host_set_base_direction\s*\(\s*aether_text_host_t\s+host\s*,\s*int32_t\s+direction\s*\)"),
            "aether_text_host_set_base_direction(aether_text_host_t, int32_t) is not declared in aether_text_host.h.");
        foreach (var (name, value) in new[] { ("LTR", 0), ("RTL", 1), ("AUTO", 2) })
            Require(Regex.IsMatch(host, @"#\s*define\s+AETHER_TEXT_DIRECTION_" + name + @"\s+INT32_C\(\s*" + value + @"\s*\)"), "AETHER_TEXT_DIRECTION_" + name + " must be " + value + ".");
    }

    /// <summary>Render propio T6.16 (ABI 0.54): the GPU surface (aether_gpu_surface.h) paints a general-path list in a window
    /// through Direct3D 11 and falls back to the CPU per frame; no capability bit, no struct change in aether.h.</summary>
    internal static void GpuSurfaceMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        // Relaxed from == 54 to >= 54 when ABI 0.55 (aether_display_list_create) moved the minor; DisplayListCreateMirrorsHeader pins 0.55.
        Require(minor.Success && int.Parse(minor.Groups[1].Value) >= 54, "aether.h must define AETHER_ABI_VERSION_MINOR 54u or newer.");
        Require(NativeAbiContract.ExpectedMinor >= 54, "NativeAbiContract must expect ABI 0.54 or newer.");
        Require(NativeAbiContract.KnownCapabilities == 0xFFFF, "ABI 0.54 added no capability bit (mask stays 0xFFFF).");
        var gpu = Regex.Replace(File.ReadAllText(Path.Combine(HeaderDirectory(), "aether_gpu_surface.h")), @"/\*.*?\*/", "", RegexOptions.Singleline);
        foreach (var name in new[] { "aether_gpu_surface_create", "aether_gpu_surface_destroy", "aether_gpu_surface_resize", "aether_gpu_surface_render" })
            Require(Regex.IsMatch(gpu, @"AETHER_API\s+aether_status_t\s+" + name + @"\s*\("), name + " is not declared in aether_gpu_surface.h.");
        Require(Regex.IsMatch(gpu, @"AETHER_API\s+size_t\s+aether_gpu_surface_report_size\s*\(\s*void\s*\)"), "aether_gpu_surface_report_size(void) is not declared.");
        foreach (var (name, value) in new[] { ("SURFACE_VSYNC", 1), ("SURFACE_CPU_ONLY", 2), ("SURFACE_WARP", 4), ("SURFACE_PATH_NONE", 0), ("SURFACE_PATH_GPU", 1), ("SURFACE_PATH_CPU", 2),
                                              ("REFUSAL_NONE", 0), ("REFUSAL_UNSUPPORTED", 1), ("REFUSAL_DEVICE", 2), ("REFUSAL_LIMIT", 3) })
            Require(Regex.IsMatch(gpu, @"#\s*define\s+AETHER_GPU_" + name + @"\s+" + value + @"u\b"), "AETHER_GPU_" + name + " must be " + value + "u.");
    }

    /// <summary>Render propio T6.16 (ABI 0.55): aether_display_list_create builds a list from host commands (the input of the
    /// Windows GPU module); no capability bit, no struct change.</summary>
    internal static void DisplayListCreateMirrorsHeader()
    {
        var aether = ReadAetherHeader();
        var minor = Regex.Match(aether, @"#\s*define\s+AETHER_ABI_VERSION_MINOR\s+(\d+)u");
        Require(minor.Success && int.Parse(minor.Groups[1].Value) == 55, "aether.h must define AETHER_ABI_VERSION_MINOR 55u.");
        Require(NativeAbiContract.ExpectedMinor == 55 && NativeAbiContract.ExpectedVersionText == "0.55.0", "NativeAbiContract must expect ABI 0.55.0.");
        Require(NativeAbiContract.KnownCapabilities == 0xFFFF, "ABI 0.55 added no capability bit (mask stays 0xFFFF).");
        var flat = Regex.Replace(aether, @"/\*.*?\*/", "", RegexOptions.Singleline);
        Require(Regex.IsMatch(flat, @"AETHER_API\s+aether_status_t\s+aether_display_list_create\s*\(\s*const\s+aether_paint_command_t\s*\*\s*commands\s*,\s*size_t\s+count\s*,\s*aether_display_list_t\s*\*\s*out_list\s*\)"),
            "aether_display_list_create(const aether_paint_command_t*, size_t, aether_display_list_t*) is not declared in aether.h.");
        Require(Regex.IsMatch(flat, @"#\s*define\s+AETHER_DISPLAY_LIST_CREATE_MAX_COMMANDS\s+1048576u"), "AETHER_DISPLAY_LIST_CREATE_MAX_COMMANDS must be 1048576u.");
    }

    internal static void EntryPointsAreExportedAndDeclared()
    {
        var root = FindRepositoryRoot();
        var source = File.ReadAllText(Path.Combine(root, "bindings", "dotnet", "src", "AetherUI.Core.Native.Interop", "NativeMethods.cs"));
        var names = Regex.Matches(source, "EntryPoint\\s*=\\s*\"([A-Za-z0-9_]+)\"")
            .Select(m => m.Groups[1].Value).Distinct(StringComparer.Ordinal).ToArray();
        Require(names.Length > 100, $"Only {names.Length} EntryPoints parsed from NativeMethods.cs (expected ~105).");

        _ = NativeMethods.AbiVersion(); // ensure aether_core is resolvable/loaded
        Require(NativeLibrary.TryLoad("aether_core", typeof(NativeMethods).Assembly, null, out var handle), "aether_core could not be loaded.");
        var missingExports = names.Where(n => !NativeLibrary.TryGetExport(handle, n, out _)).ToArray();
        Require(missingExports.Length == 0, "Managed P/Invokes missing from aether_core exports: " + string.Join(", ", missingExports));

        var headerText = string.Join('\n', Directory.GetFiles(HeaderDirectory(), "*.h").Select(File.ReadAllText));
        var undeclared = names
            .Where(n => !Regex.IsMatch(headerText, @"AETHER_API[^;{]*\b" + Regex.Escape(n) + @"\s*\("))
            .ToArray();
        var unexpected = undeclared.Except(ExportedButNotInPublicHeaders, StringComparer.Ordinal).ToArray();
        Require(unexpected.Length == 0, "Managed entry points not declared in public headers (removed/renamed natively?): " + string.Join(", ", unexpected));
        var stale = ExportedButNotInPublicHeaders.Except(undeclared, StringComparer.Ordinal).ToArray();
        Require(stale.Length == 0, "Allow-list entries now declared in public headers, remove them: " + string.Join(", ", stale));
    }

    internal static void LayoutAndEnumsMatchHeader()
    {
        var root = FindRepositoryRoot();
        var header = StripComments(ReadAetherHeader());

        Require((nuint)NativePaintCommandLayout.MinimumBufferSize <= NativeMethods.PaintCommandSize(),
            "Native paint command is smaller than the managed minimum readable size.");
        Require(NativeMethods.ComputedStyleSize() == (nuint)StyleRuntimeInterop.ComputedStyleSize,
            "Native computed-style size differs from the managed buffer size.");

        var units = ParseEnum(header, "aether_css_unit_t");
        var managedUnits = Enum.GetNames<CssUnit>();
        Require(units.Count == managedUnits.Length, $"aether_css_unit_t has {units.Count} values, managed CssUnit has {managedUnits.Length}.");
        for (var i = 0; i < units.Count; i++)
        {
            Require((int)Enum.Parse<CssUnit>(managedUnits[i]) == i, $"CssUnit.{managedUnits[i]} is not {i}.");
            var native = units[i].Replace("AETHER_CSS_UNIT_", "", StringComparison.Ordinal).Replace("_", "", StringComparison.Ordinal);
            var expectedName = managedUnits[i].Replace("Pixels", "Px", StringComparison.Ordinal)
                .Replace("ViewportWidth", "Vw", StringComparison.Ordinal).Replace("ViewportHeight", "Vh", StringComparison.Ordinal)
                .Replace("ViewportMin", "Vmin", StringComparison.Ordinal).Replace("ViewportMax", "Vmax", StringComparison.Ordinal);
            Require(string.Equals(native, expectedName, StringComparison.OrdinalIgnoreCase),
                $"Unit #{i}: header {units[i]} vs managed CssUnit.{managedUnits[i]}.");
        }

        var tags = ParseEnum(header, "aether_paint_command_tag_t");
        var decoder = File.ReadAllText(Path.Combine(root, "bindings", "dotnet", "src", "AetherUI.Core", "Rendering", "RenderingInterop.cs"));
        var handled = Regex.Matches(decoder, @"(?m)^\s*(?:case\s+)?(\d+)\s*(?:=>|:)").Select(m => int.Parse(m.Groups[1].Value)).ToHashSet();
        for (var i = 0; i < tags.Count; i++)
            Require(handled.Contains(i), $"Paint tag {i} ({tags[i]}) is not handled by the managed decoder.");
        Require(tags.Count == 21 && tags[0] == "AETHER_PAINT_FILL_ROUNDED_RECT" && tags[^1] == "AETHER_PAINT_END_OPACITY_GROUP",
            $"Paint command tags changed ({tags.Count} values, last {tags[^1]}); review the managed decoder and this test.");
    }

    internal static void DisplayKindMatchesHeader()
    {
        var header = StripComments(ReadAetherHeader());
        var native = ParseEnum(header, "aether_display_kind_t");
        var managed = Enum.GetNames<DisplayKind>();
        Require(native.Count == managed.Length, $"aether_display_kind_t has {native.Count} values, managed DisplayKind has {managed.Length}.");
        for (var i = 0; i < native.Count; i++)
        {
            Require((int)Enum.Parse<DisplayKind>(managed[i]) == i, $"DisplayKind.{managed[i]} is not {i}.");
            var expected = native[i].Replace("AETHER_DISPLAY_", "", StringComparison.Ordinal).Replace("_", "", StringComparison.Ordinal);
            Require(string.Equals(expected, managed[i], StringComparison.OrdinalIgnoreCase),
                $"Display #{i}: header {native[i]} vs managed DisplayKind.{managed[i]}.");
        }
        Require(Enum.GetValues<DisplayKind>().Max() == (DisplayKind)16 && managed[10] == "ListItem" && managed[14] == "TableCaption" && managed[15] == "InlineFlex" && managed[16] == "Grid",
            "DisplayKind 10..16 must be ListItem, TableRowGroup, TableHeaderGroup, TableFooterGroup, TableCaption, InlineFlex, Grid.");
    }

    /// <summary>
    /// aether_justify_content_t and aether_align_self_t carry explicit enumerator values (aliases, -1), which
    /// <see cref="ParseEnum"/> rejects, so this check resolves values itself: explicit number, alias to an earlier
    /// enumerator, or previous + 1. P0-05b (ABI 0.45) appended SpaceAround/SpaceEvenly/Baseline.
    /// </summary>
    internal static void FlexAlignmentEnumsMatchHeader()
    {
        var header = StripComments(ReadAetherHeader());
        void Compare<TEnum>(string nativeType, string prefix) where TEnum : struct, Enum
        {
            var native = ParseEnumValues(header, nativeType);
            foreach (var name in Enum.GetNames<TEnum>())
            {
                var key = prefix + Regex.Replace(name, "(?<!^)([A-Z])", "_$1").ToUpperInvariant();
                Require(native.TryGetValue(key, out var value), $"{nativeType} has no enumerator {key} for managed {typeof(TEnum).Name}.{name}.");
                Require(Convert.ToInt64(Enum.Parse<TEnum>(name)) == value,
                    $"{typeof(TEnum).Name}.{name} is {Convert.ToInt64(Enum.Parse<TEnum>(name))} but {key} is {value} in aether.h.");
            }
        }
        // Historical managed aliases (FlexStart/FlexEnd/LogicalStart/LogicalEnd) map onto START/END/LOGICAL_*.
        var justify = ParseEnumValues(header, "aether_justify_content_t");
        Require(justify["AETHER_JUSTIFY_SPACE_AROUND"] == 6 && justify["AETHER_JUSTIFY_SPACE_EVENLY"] == 7 && justify["AETHER_JUSTIFY_LOGICAL_END"] == 5,
            "aether_justify_content_t: SPACE_AROUND/SPACE_EVENLY must be 6/7 (appended in ABI 0.45).");
        Require((int)JustifyContent.SpaceAround == justify["AETHER_JUSTIFY_SPACE_AROUND"] && (int)JustifyContent.SpaceEvenly == justify["AETHER_JUSTIFY_SPACE_EVENLY"] &&
                (int)JustifyContent.SpaceBetween == justify["AETHER_JUSTIFY_SPACE_BETWEEN"] && (int)JustifyContent.LogicalEnd == justify["AETHER_JUSTIFY_LOGICAL_END"],
            "JustifyContent does not mirror aether_justify_content_t.");
        Compare<AlignItems>("aether_align_items_t", "AETHER_ALIGN_");
        var self = ParseEnumValues(header, "aether_align_self_t", ParseEnumValues(header, "aether_align_items_t"));
        Require(self["AETHER_ALIGN_SELF_AUTO"] == -1 && self["AETHER_ALIGN_SELF_BASELINE"] == 4, "aether_align_self_t: AUTO must be -1 and BASELINE 4.");
        Require((int)AlignSelf.Auto == -1 && (int)AlignSelf.Baseline == self["AETHER_ALIGN_SELF_BASELINE"] && (int)AlignSelf.End == self["AETHER_ALIGN_SELF_END"],
            "AlignSelf does not mirror aether_align_self_t.");
    }

    private static Dictionary<string, long> ParseEnumValues(string strippedHeader, string typeName, IReadOnlyDictionary<string, long>? outer = null)
    {
        var m = Regex.Match(strippedHeader, @"typedef\s+enum\s*\{([^}]*)\}\s*" + Regex.Escape(typeName) + @"\s*;");
        Require(m.Success, $"enum {typeName} not found in aether.h (header format changed?)");
        var values = new Dictionary<string, long>();
        long next = 0;
        foreach (var part in m.Groups[1].Value.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            var pieces = part.Split('=', 2, StringSplitOptions.TrimEntries);
            if (pieces.Length == 2)
            {
                var text = pieces[1];
                next = long.TryParse(text, out var number) ? number
                    : values.TryGetValue(text, out var alias) ? alias
                    : outer is not null && outer.TryGetValue(text, out var outerAlias) ? outerAlias
                    : throw new InvalidOperationException($"{typeName}.{pieces[0]}: cannot resolve '{text}'.");
            }
            values[pieces[0]] = next++;
        }
        return values;
    }

    // ---- helpers -----------------------------------------------------------------------------

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static string StripComments(string text) =>
        Regex.Replace(Regex.Replace(text, @"/\*.*?\*/", "", RegexOptions.Singleline), @"//[^\n]*", "");

    private static List<string> ParseEnum(string strippedHeader, string typeName)
    {
        var m = Regex.Match(strippedHeader, @"typedef\s+enum\s*\{([^}]*)\}\s*" + Regex.Escape(typeName) + @"\s*;");
        Require(m.Success, $"enum {typeName} not found in aether.h (header format changed?)");
        var names = new List<string>();
        foreach (var part in m.Groups[1].Value.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            Require(!part.Contains('=') || names.Count == 0, $"{typeName}: explicit enumerator values after the first are not supported by this test: {part}");
            names.Add(part.Split('=')[0].Trim());
        }
        return names;
    }

    private static string FindRepositoryRoot()
    {
        for (var dir = new DirectoryInfo(AppContext.BaseDirectory); dir is not null; dir = dir.Parent)
            if (File.Exists(Path.Combine(dir.FullName, "native", "include", "aether", "aether.h")))
                return dir.FullName;
        throw new InvalidOperationException("Repository root (native/include/aether/aether.h) not found above " + AppContext.BaseDirectory);
    }

    private static string HeaderDirectory()
    {
        var root = FindRepositoryRoot();
        var primary = Path.Combine(root, "native", "include", "aether");
        if (File.Exists(Path.Combine(primary, "aether.h"))) return primary;
        var installed = Path.Combine(root, "artifacts", "native", "win-x64", "include", "aether");
        Require(File.Exists(Path.Combine(installed, "aether.h")), "aether.h not found in native/include or artifacts/native/win-x64/include.");
        return installed;
    }

    private static string ReadAetherHeader() => File.ReadAllText(Path.Combine(HeaderDirectory(), "aether.h"));
}
