namespace AetherUI.Core.Native;

/// <summary>
/// Versioned contract for the native tagged display-list ABI. The managed
/// decoder uses byte offsets, so pre-1.0 bindings require an exact ABI match.
/// </summary>
public static class NativeAbiContract
{
    public const uint ExpectedMajor = 0, ExpectedMinor = 54, ExpectedPatch = 0;
    public const uint ExpectedVersion = (ExpectedMajor << 24) | (ExpectedMinor << 16) | ExpectedPatch;
    public const string ExpectedVersionText = "0.54.0";
    public const uint ExpectedMajor = 0, ExpectedMinor = 52, ExpectedPatch = 0;
    public const uint ExpectedVersion = (ExpectedMajor << 24) | (ExpectedMinor << 16) | ExpectedPatch;
    public const string ExpectedVersionText = "0.52.0";
    public const ulong RequiredCapabilities =
        (1UL << 0) | (1UL << 1) | (1UL << 2) | (1UL << 3) | (1UL << 4) | (1UL << 5) | (1UL << 6);

    /// <summary>
    /// Every capability bit defined by the native header the binding was written against
    /// (bits 0..14). Bits 7/8/9/10/11/12/13/14 (surface, html-ltr, text-measure-options, font-faces, scrollbar-model, font-metrics, inline-fragments, text-edit) are not required by the managed pipeline and are
    /// intentionally not required; this mask exists so the drift test notices new native bits.
    /// </summary>
    public const ulong KnownCapabilities = 0xFFFF;

    /// <summary>Validates the loaded runtime before native resources are created.</summary>
    public static int EnsureCompatible()
    {
        if (IntPtr.Size != 8)
            throw new PlatformNotSupportedException(
                $"AetherUI .NET display-list decoding for ABI {ExpectedVersionText} currently requires a 64-bit process.");
        var commandSize = Validate(NativeMethods.AbiVersion(), NativeMethods.AbiCapabilities(), NativeMethods.PaintCommandSize());
        ValidateComputedStyleSize(NativeMethods.ComputedStyleSize(), StyleRuntimeInterop.ComputedStyleSize);
        return commandSize;
    }

    public static int Validate(uint version, ulong capabilities, nuint commandSize)
    {
        if (version != ExpectedVersion)
            throw new InvalidOperationException(
                $"AetherUI native ABI mismatch: managed binding expects {ExpectedVersionText} (0x{ExpectedVersion:X8}), " +
                $"but the loaded runtime reports 0x{version:X8}.");
        if ((capabilities & RequiredCapabilities) != RequiredCapabilities)
            throw new InvalidOperationException(
                $"AetherUI native runtime is missing required capabilities: expected mask 0x{RequiredCapabilities:X}, " +
                $"actual mask 0x{capabilities:X}.");
        if (commandSize < NativePaintCommandLayout.MinimumBufferSize || commandSize > int.MaxValue)
            throw new InvalidOperationException(
                $"AetherUI native paint-command size {commandSize} is incompatible with ABI {ExpectedVersionText} " +
                $"(minimum readable size {NativePaintCommandLayout.MinimumBufferSize}).");
        return checked((int)commandSize);
    }

    /// <summary>Rejects a native style layout that cannot fit in the managed interop buffer.</summary>
    public static void ValidateComputedStyleSize(nuint nativeSize, int managedSize)
    {
        if (nativeSize != checked((nuint)managedSize))
            throw new InvalidOperationException(
                $"AetherUI native computed-style size {nativeSize} does not match the managed ABI {ExpectedVersionText} size {managedSize}.");
    }
}

/// <summary>Byte layout of aether_paint_command_t for ABI 0.49.0 (unchanged since 0.46, which appended a float letter_spacing to the three text payloads; the command size is unchanged) on supported 64-bit ABIs.</summary>
public static class NativePaintCommandLayout
{
    public const int Tag = 0;
    public const int FillRect = 8, FillRadii = 24, FillColor = 56;
    public const int ShadowRect = 8, ShadowRadii = 24, ShadowOffsetX = 56, ShadowColor = 72, ShadowInset = 88;
    public const int GradientRect = 8, GradientRadii = 24, GradientCoordinateRect = 56,
        GradientData = 72, GradientOpacity = 96;
    public const int StrokeRect = 8, StrokeRadii = 24, StrokeWidth = 56, StrokeColor = 60;
    public const int TextPointer = 8, TextRect = 16, TextFamily = 32, TextSize = 96,
        TextWeight = 100, TextAlignment = 104, TextColor = 108, TextWrap = 124, TextLetterSpacing = 128;
    public const int TextGradientData = 112, TextGradientOpacity = 136, TextGradientLetterSpacing = 140;
    public const int TextShadowOffsetX = 108, TextShadowColor = 124, TextShadowInset = 140, TextShadowWrap = 144, TextShadowLetterSpacing = 148;
    // ABI 0.51 (render propio T3.5/T3.6): int32 font_style + aether_text_decoration (28 bytes) after letter_spacing.
    // The managed decoder does not read them yet; the drift test pins the offsets.
    public const int TextFontStyle = 132, TextDecoration = 136;
    public const int TextGradientFontStyle = 144, TextGradientDecoration = 148;
    public const int TextShadowFontStyle = 152, TextShadowDecoration = 156;
    public const int ClipRect = 8, ClipRadii = 24;
    public const int BorderOuterRect = 8, BorderOuterRadii = 24, BorderInnerRect = 56,
        BorderInnerRadii = 72, BorderSide = 104, BorderStyle = 108, BorderColor = 112;
    public const int BackgroundImageSource = 8, BackgroundImageRect = 16, BackgroundImagePositionX = 32,
        BackgroundImagePositionY = 60, BackgroundImageSizeKind = 88, BackgroundImageSizeX = 92,
        BackgroundImageSizeY = 120, BackgroundImageRepeatX = 148, BackgroundImageRepeatY = 152,
        BackgroundImageOpacity = 156, BackgroundImageSourceRect = 160,
        BackgroundImageDestinationRect = 176, BackgroundImageHasResolvedGeometry = 192;
    public const int BackdropRect = 8, BackdropRadii = 24, BackdropFilters = 56, BackdropFilterCount = 64;
    public const int TransformMatrix = 8;
    public const int ScrollContainerId = 8;
    public const int PaintChunkStyleNodeId = 8;

    public const int MinimumBufferSize = BackgroundImageHasResolvedGeometry + sizeof(int);
}
