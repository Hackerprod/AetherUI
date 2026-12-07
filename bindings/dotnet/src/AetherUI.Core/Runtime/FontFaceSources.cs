using System.Security.Cryptography;
using System.Text;

namespace AetherUI.Runtime;

/// <summary>A font source resolved from an @font-face src url(): a stable cache key and a lazy byte reader.</summary>
public readonly record struct FontFaceSource(string Key, Func<byte[]?> Read);

/// <summary>
/// Resolves @font-face <c>url()</c> values to font bytes: <c>data:</c> URLs (ttf/otf, base64 or percent-encoded), <c>file:</c> URLs,
/// absolute paths and relative paths (against <see cref="UiHostOptions.FontBasePath"/>). http(s) and every other scheme are
/// not supported. A <see cref="UiHostOptions.FontResolver"/> is asked first for every url.
/// </summary>
public static class FontFaceSources
{
    /// <summary>Largest accepted font file (matches the engine-side limit of the roadmap note).</summary>
    public const int MaximumFontBytes = 16 * 1024 * 1024;

    public static bool TryResolve(string url, UiHostOptions options, out FontFaceSource source)
    {
        ArgumentNullException.ThrowIfNull(options);
        return TryResolve(url, options.FontBasePath, options.FontResolver, out source);
    }

    public static bool TryResolve(string url, string? basePath, Func<string, byte[]?>? resolver, out FontFaceSource source)
    {
        source = default;
        if (string.IsNullOrWhiteSpace(url)) return false;
        url = url.Trim();
        var builtIn = TryResolveBuiltIn(url, basePath, out var found) ? found : (FontFaceSource?)null;
        if (resolver is null)
        {
            if (builtIn is null) return false;
            source = builtIn.Value;
            return true;
        }

        // The resolver is asked first; when it declines (null) the built-in loader is tried. Keyed per url so a face is read once.
        var fallback = builtIn;
        source = new FontFaceSource("resolver:" + url + "|" + (fallback?.Key ?? string.Empty),
            () => Guard(resolver(url)) ?? fallback?.Read());
        return true;
    }

    private static bool TryResolveBuiltIn(string url, string? basePath, out FontFaceSource source)
    {
        source = default;
        if (url.StartsWith("data:", StringComparison.OrdinalIgnoreCase))
        {
            if (!TryDecodeData(url, out var bytes)) return false;
            source = new FontFaceSource("data:" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))), () => bytes);
            return true;
        }

        if (!TryResolvePath(url, basePath, out var path)) return false;
        long length, ticks;
        try
        {
            var info = new FileInfo(path);
            if (!info.Exists) return false;
            length = info.Length;
            ticks = info.LastWriteTimeUtc.Ticks;
        }
        catch (Exception)
        {
            return false;
        }

        if (length is <= 0 or > MaximumFontBytes) return false;
        source = new FontFaceSource($"file:{path}|{length}|{ticks}", () =>
        {
            try { return File.ReadAllBytes(path); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return null; }
        });
        return true;
    }

    private static byte[]? Guard(byte[]? bytes) => bytes is { Length: > 0 and <= MaximumFontBytes } ? bytes : null;

    internal static bool TryResolvePath(string url, string? basePath, out string path)
    {
        path = string.Empty;
        string candidate;
        if (url.StartsWith("file:", StringComparison.OrdinalIgnoreCase))
        {
            if (!Uri.TryCreate(url, UriKind.Absolute, out var uri) || !uri.IsFile) return false;
            candidate = uri.LocalPath;
        }
        else if (HasScheme(url))
        {
            return false; // http(s), ftp, blob: ... (a single letter before ':' is a drive)
        }
        else
        {
            var relative = url;
            var cut = relative.IndexOfAny(['?', '#']);
            if (cut >= 0) relative = relative[..cut];
            try { relative = Uri.UnescapeDataString(relative); }
            catch (UriFormatException) { return false; }
            relative = relative.Replace('/', Path.DirectorySeparatorChar);
            if (Path.IsPathRooted(relative)) candidate = relative;
            else if (!string.IsNullOrEmpty(basePath)) candidate = Path.Combine(basePath, relative);
            else return false;
        }

        try
        {
            path = Path.GetFullPath(candidate);
            return true;
        }
        catch (Exception)
        {
            return false;
        }
    }

    private static bool HasScheme(string url)
    {
        var colon = url.IndexOf(':');
        if (colon < 2) return false;
        for (var i = 0; i < colon; i++)
        {
            var c = url[i];
            if (!(char.IsAsciiLetter(c) || (i > 0 && (char.IsAsciiDigit(c) || c is '+' or '-' or '.')))) return false;
        }
        return true;
    }

    /// <summary>Parses <c>data:[mime][;base64],payload</c>. woff/woff2 mime types are rejected; the bytes are validated by the registry.</summary>
    internal static bool TryDecodeData(string url, out byte[] bytes)
    {
        bytes = [];
        var comma = url.IndexOf(',');
        if (comma < 0) return false;
        var header = url.AsSpan(5, comma - 5).ToString();
        var payload = url[(comma + 1)..];
        var parts = header.Split(';');
        var mime = parts[0].Trim().ToLowerInvariant();
        if (mime.Contains("woff", StringComparison.Ordinal) || mime == "image/svg+xml" || mime.StartsWith("text/", StringComparison.Ordinal)) return false;
        var base64 = parts.Skip(1).Any(static p => p.Trim().Equals("base64", StringComparison.OrdinalIgnoreCase));
        try
        {
            if (base64)
            {
                var text = Uri.UnescapeDataString(payload);
                bytes = Convert.FromBase64String(text);
            }
            else
            {
                bytes = Encoding.Latin1.GetBytes(Uri.UnescapeDataString(payload));
            }
        }
        catch (FormatException) { return false; }
        return bytes.Length is > 0 and <= MaximumFontBytes;
    }
}
