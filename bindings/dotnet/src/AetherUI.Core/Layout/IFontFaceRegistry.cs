namespace AetherUI.Layout;

/// <summary>One face handed to <see cref="IFontFaceRegistry.SetFaces"/>: the engine's face id and the cache key of its prepared font bytes.</summary>
public readonly record struct FontFaceRegistration(uint FaceId, string SourceKey);

/// <summary>Naming of the private family tokens the engine publishes for loaded @font-face faces.</summary>
public static class FontFaceToken
{
    public const string Prefix = "@aether-face:";

    public static string Name(uint faceId) => Prefix + faceId.ToString(System.Globalization.CultureInfo.InvariantCulture);

    public static bool IsToken(string? family) => family is not null && family.StartsWith(Prefix, StringComparison.Ordinal);

    public static bool TryParse(string? family, out uint faceId)
    {
        faceId = 0;
        return IsToken(family) && uint.TryParse(family.AsSpan(Prefix.Length), System.Globalization.NumberStyles.None,
            System.Globalization.CultureInfo.InvariantCulture, out faceId);
    }
}

/// <summary>
/// Host side of @font-face (ABI 0.42). A text backend that can draw registered font bytes implements it; the document host
/// (<c>UiDocumentHost</c>) drives it between loading a document and its first style resolution.
/// Every face is registered under the token family <see cref="FontFaceToken.Name"/> at one fixed weight (400, Normal, Normal)
/// and must always be requested at 400/Normal: DirectWrite would otherwise embolden or slant it (and change its advances)
/// when the request differs from the registered face; the engine already selected the face by CSS rules. UI thread only.
/// </summary>
public interface IFontFaceRegistry
{
    /// <summary>True when a font family with this name is installed (case-insensitive). Called from the engine's font probe
    /// during style resolution: it must not call back into the runtime.</summary>
    bool IsFamilyInstalled(string family);

    /// <summary>Forgets cached installed-family answers (the installed-font set changed). The caller must install the probe again.</summary>
    void RefreshInstalledFonts();

    /// <summary>
    /// Validates the TrueType/OpenType bytes for <paramref name="sourceKey"/> and keeps one native copy for the life of the
    /// registry (a known key is answered from the cache without calling <paramref name="readBytes"/>). False when the bytes
    /// are missing, are not a single usable face, or are rejected.
    /// </summary>
    bool TryPrepareFont(string sourceKey, Func<byte[]?> readBytes);

    /// <summary>Replaces the registered face set (token per face id; keys must have been prepared). Clears every cache keyed by family.</summary>
    void SetFaces(IReadOnlyList<FontFaceRegistration> faces);
}
