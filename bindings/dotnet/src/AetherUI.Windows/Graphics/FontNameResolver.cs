using System.Text;
using AetherUI.Layout;

namespace AetherUI.Windows.Graphics;

/// <summary>
/// The one place where a CSS family string becomes the DirectWrite family name used by every text format (measurement, drawing,
/// text shadows, face metrics). Matches Chrome on Windows (measured, P0-09 phase 4): the generic keywords map to monospace ->
/// Consolas, sans-serif -> Arial, serif -> Times New Roman, system-ui -> Segoe UI; the <c>ui-*</c> keywords (ui-monospace,
/// ui-serif, ui-sans-serif, ui-rounded) and emoji/fangsong/math/cursive/fantasy are not mapped and behave like an unknown name
/// (Chrome's standard font, Times New Roman); Helvetica -> Arial and Courier -> Courier New (Windows font substitution).
/// <para>
/// Input is either one name (what the engine publishes as <c>font_used_family</c>) or a whole comma-separated list (what is
/// published when no host probe is installed): the list is walked like Chrome does, the first token family, mappable generic or
/// installed family wins, and a list without any usable family resolves to <see cref="DefaultFamily"/>.
/// Results are cached; the cache must be cleared when the set of installed fonts changes (<see cref="Clear"/>).
/// UI thread only.
/// </para>
/// </summary>
internal sealed class FontNameResolver
{
    /// <summary>Chrome's standard font on Windows: the result when no family of the list is usable.</summary>
    internal const string DefaultFamily = "Times New Roman";

    private readonly Func<string, bool>? _isInstalled;
    private readonly Dictionary<string, string> _cache = new(StringComparer.Ordinal);

    /// <param name="isInstalled">Is this family installed? Null: every non-generic name is accepted unchanged.</param>
    internal FontNameResolver(Func<string, bool>? isInstalled) => _isInstalled = isInstalled;

    /// <summary>Number of cached resolutions (tests).</summary>
    internal int CacheCount => _cache.Count;

    /// <summary>Number of times the underlying walk ran (tests: a cached input must not walk again).</summary>
    internal int ResolveCount { get; private set; }

    internal void Clear() => _cache.Clear();

    /// <summary>The generic keyword's Windows family, or null when the keyword has no mapping (ui-*, cursive, ...).</summary>
    internal static string? MapGeneric(string keyword) => keyword.ToLowerInvariant() switch
    {
        "monospace" => "Consolas",
        "sans-serif" => "Arial",
        "serif" => "Times New Roman",
        "system-ui" => "Segoe UI",
        _ => null,
    };

    /// <summary>Windows font substitutions Chrome applies to legacy names (measured: Helvetica = Arial, Courier = Courier New).</summary>
    internal static string? MapAlias(string name) => name.ToLowerInvariant() switch
    {
        "helvetica" => "Arial",
        "courier" => "Courier New",
        _ => null,
    };

    internal static bool IsUnmappedGeneric(string name)
    {
        var lower = name.ToLowerInvariant();
        return lower.StartsWith("ui-", StringComparison.Ordinal) ||
               lower is "cursive" or "fantasy" or "emoji" or "math" or "fangsong";
    }

    internal string Resolve(string? family)
    {
        if (string.IsNullOrWhiteSpace(family)) return "Segoe UI"; // unchanged rule for an empty request
        if (_cache.TryGetValue(family, out var cached)) return cached;
        ResolveCount++;
        var result = Walk(family);
        _cache[family] = result;
        return result;
    }

    private string Walk(string family)
    {
        foreach (var (name, quoted) in SplitFamilies(family))
        {
            if (FontFaceToken.IsToken(name)) return name;
            // A quoted name is a family literal, never a generic keyword.
            if (!quoted && MapGeneric(name) is { } generic)
            {
                // Chrome falls to the next entry when the mapped family is missing (not on a stock Windows).
                if (_isInstalled is null || _isInstalled(generic)) return generic;
                continue;
            }

            if (!quoted && IsUnmappedGeneric(name)) continue;
            var target = MapAlias(name) ?? name;
            if (_isInstalled is null || _isInstalled(target)) return target;
        }

        return DefaultFamily;
    }

    /// <summary>Splits a font-family list on top-level commas and strips one pair of quotes and surrounding blanks.</summary>
    internal static IEnumerable<(string Name, bool Quoted)> SplitFamilies(string list)
    {
        var current = new StringBuilder();
        char quote = '\0';
        var quoted = false;
        foreach (var c in list)
        {
            if (quote != '\0')
            {
                if (c == quote) quote = '\0';
                else current.Append(c);
            }
            else if (c == '"' || c == '\'')
            {
                quote = c;
                quoted = true;
            }
            else if (c == ',')
            {
                var item = Collapse(current);
                current.Clear();
                if (item.Length > 0) yield return (item, quoted);
                quoted = false;
            }
            else
            {
                current.Append(c);
            }
        }

        var last = Collapse(current);
        if (last.Length > 0) yield return (last, quoted);
    }

    private static string Collapse(StringBuilder text) =>
        string.Join(' ', text.ToString().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries));
}
