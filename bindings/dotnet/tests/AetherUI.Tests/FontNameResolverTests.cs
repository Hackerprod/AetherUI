using AetherUI.Css;
using AetherUI.Dom;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;
using AetherUI.Windows.Graphics;

namespace AetherUI.Tests;

/// <summary>
/// P0-09 phase 4, headless part: the generic-family resolver table (Chrome on Windows, measured), its caching and clearing, and the
/// engine's family-list walk with a host probe that answers like the Windows host (installed families, the four mappable generic
/// keywords true, ui-* false). Real DirectWrite widths against the Chrome numbers are in AetherUI.Windows.RegressionTests.
/// </summary>
internal static class FontNameResolverTests
{
    private static readonly HashSet<string> Stock = new(StringComparer.OrdinalIgnoreCase)
    {
        "Arial", "Consolas", "Times New Roman", "Segoe UI", "Courier New", "Georgia",
    };

    internal static void ResolverTable()
    {
        var resolver = new FontNameResolver(Stock.Contains);
        void Case(string input, string expected) =>
            Require(resolver.Resolve(input) == expected, $"'{input}' -> '{resolver.Resolve(input)}', expected '{expected}'");

        // Generic keywords (case-insensitive).
        Case("monospace", "Consolas");
        Case("MONOSPACE", "Consolas");
        Case("sans-serif", "Arial");
        Case("serif", "Times New Roman");
        Case("system-ui", "Segoe UI");
        // ui-* and the other unsupported keywords behave like an unknown name: Chrome's standard font.
        foreach (var keyword in new[] { "ui-monospace", "ui-serif", "ui-sans-serif", "ui-rounded", "emoji", "fangsong", "math", "cursive", "fantasy" })
        {
            Case(keyword, "Times New Roman");
        }

        // Unknown single names; installed names pass through; aliases.
        Case("Nope", "Times New Roman");
        Case("Roboto", "Times New Roman");
        Case("Georgia", "Georgia");
        Case("arial", "arial");
        Case("Helvetica", "Arial");
        Case("Courier", "Courier New");
        Case("-apple-system", "Times New Roman");
        // A quoted name is a family literal, never a keyword (Chrome: "monospace" in quotes = unknown name).
        Case("\"monospace\"", "Times New Roman");
        // Lists: first usable entry wins.
        Case("ui-monospace, Consolas, \"SF Mono\", monospace", "Consolas");
        Case("ui-monospace, \"SF Mono\", monospace", "Consolas");
        Case("ui-monospace, \"SF Mono\", Menlo, Monaco, Consolas, \"Liberation Mono\", \"Courier New\", monospace", "Consolas");
        Case("Nope, sans-serif", "Arial");
        Case("Nope, monospace", "Consolas");
        Case("monospace, Arial", "Consolas");
        Case("Inter, system-ui, sans-serif", "Segoe UI");
        Case("system-ui, -apple-system, \"Segoe UI\", Roboto, sans-serif", "Segoe UI");
        Case("Inter, sans-serif", "Arial");
        Case("'Courier New', monospace", "Courier New");
        Case("\"Times New Roman\"", "Times New Roman");
        Case("  Segoe   UI ,Arial", "Segoe UI");
        Case("Nope, ui-monospace", "Times New Roman");
        // Face tokens pass through; empty requests keep the previous default.
        Case(FontFaceToken.Name(4), FontFaceToken.Name(4));
        Case("Nope, " + FontFaceToken.Name(4), FontFaceToken.Name(4));
        Case("", "Segoe UI");
        Case("   ", "Segoe UI");

        // A mapped family that is not installed falls to the next entry.
        var poor = new FontNameResolver(name => name == "Arial");
        Require(poor.Resolve("monospace, sans-serif") == "Arial", "monospace not installed -> next entry sans-serif");
        Require(poor.Resolve("monospace") == "Times New Roman", "nothing usable -> default");

        // Without an installed-family check every non-generic name is accepted as written (host without a registry).
        var open = new FontNameResolver(null);
        Require(open.Resolve("Nope") == "Nope" && open.Resolve("monospace") == "Consolas" && open.Resolve("Nope, serif") == "Nope", "no check: names accepted");

        Require(FontNameResolver.MapGeneric("ui-monospace") is null && FontNameResolver.MapGeneric("cursive") is null, "unmapped keywords have no mapping");
        Require(FontNameResolver.MapGeneric("Monospace") == "Consolas", "mapping is case-insensitive");
    }

    internal static void CachingAndClearing()
    {
        var installed = new HashSet<string>(Stock, StringComparer.OrdinalIgnoreCase);
        var asked = new List<string>();
        var resolver = new FontNameResolver(name => { asked.Add(name); return installed.Contains(name); });

        Require(resolver.Resolve("Inter, sans-serif") == "Arial", "Inter missing -> Arial");
        var walks = resolver.ResolveCount;
        var probes = asked.Count;
        for (var i = 0; i < 50; i++) resolver.Resolve("Inter, sans-serif");
        Require(resolver.ResolveCount == walks && asked.Count == probes, "a cached input neither walks nor probes again");
        Require(resolver.CacheCount == 1, "one cached input");

        // An installed-font change must be visible after Clear and not before.
        installed.Add("Inter");
        Require(resolver.Resolve("Inter, sans-serif") == "Arial", "the cache keeps the old answer until cleared");
        resolver.Clear();
        Require(resolver.CacheCount == 0, "Clear empties the cache");
        Require(resolver.Resolve("Inter, sans-serif") == "Inter", "after Clear the newly installed family wins");
        Require(resolver.ResolveCount == walks + 1, "walked once more");
    }

    private sealed class Host : IRenderBackend, IFontFaceRegistry, ITextMeasurer
    {
        // Answers like Direct2DRenderBackend.IsFamilyInstalled: installed families, mappable generic keywords true, ui-* false.
        private readonly HashSet<string> _installed = new(StringComparer.OrdinalIgnoreCase) { "Arial", "Consolas" };
        public readonly List<string> Probed = [];
        public bool IsFamilyInstalled(string family)
        {
            Probed.Add(family);
            var generic = FontNameResolver.MapGeneric(family);
            return _installed.Contains(generic ?? family);
        }

        public void RefreshInstalledFonts() { }
        public bool TryPrepareFont(string sourceKey, Func<byte[]?> readBytes) => false;
        public void SetFaces(IReadOnlyList<FontFaceRegistration> faces) { }
        public void Resize(int pixelWidth, int pixelHeight, float dpiScale) { }
        public void Render(DisplayList displayList, ColorRgba clearColor) { }
        public void Dispose() { }
        public TextMetrics MeasureText(string text, ComputedStyle style, float maxWidth = float.PositiveInfinity) => new(text.Length * 10, 20, 16);
    }

    private sealed class Page(string markup) : UiComponent
    {
        protected override void BuildRenderTree(MarkupWriter writer) => writer.WriteLiteral(markup);
    }

    internal static void ProbeWalkAndPublishedFamily()
    {
        (string Id, string Css)[] cases =
        [
            ("a", "ui-monospace, Consolas, 'SF Mono', monospace"),
            ("b", "ui-monospace, 'SF Mono', monospace"),
            ("c", "monospace, Arial"),
            ("d", "Nope, sans-serif"),
            ("e", "ui-monospace"),
            ("f", "Arial"),
            ("g", "system-ui, Arial"), // Segoe UI is not installed in this fake: the walk continues to Arial
            ("h", "Nope, Arial"),
        ];
        var html = "<style>html,body{margin:0}</style><body>" +
                   string.Concat(cases.Select(c => $"<div id='{c.Id}' style=\"font-family:{c.Css}\">x</div>")) + "</body>";
        var fake = new Host();
        using var host = new UiDocumentHost(new Page(html), fake, fake, new UiHostOptions { Width = 400, Height = 300 });
        host.SetViewport(400, 300, 1);
        host.Render();
        string Used(string id) => host.Layout!.FindPrimaryBox(host.Document!.GetElementById(id)!)!.Style.EffectiveFontFamily;
        var resolver = new FontNameResolver(name => fake.IsFamilyInstalled(name));
        var expected = new Dictionary<string, string>
        {
            // what the engine publishes -> what the host resolves it to
            ["a"] = "Consolas", ["b"] = "monospace", ["c"] = "monospace", ["d"] = "sans-serif", ["e"] = "ui-monospace",
            ["f"] = "Arial", ["g"] = "Arial", ["h"] = "Arial",
        };
        var final = new Dictionary<string, string>
        {
            ["a"] = "Consolas", ["b"] = "Consolas", ["c"] = "Consolas", ["d"] = "Arial", ["e"] = "Times New Roman",
            ["f"] = "Arial", ["g"] = "Arial", ["h"] = "Arial",
        };
        foreach (var (id, _) in cases)
        {
            Require(Used(id) == expected[id], $"#{id} published '{Used(id)}', expected '{expected[id]}'");
            Require(resolver.Resolve(Used(id)) == final[id], $"#{id} resolves '{Used(id)}' -> '{resolver.Resolve(Used(id))}', expected '{final[id]}'");
        }

        // The probe is asked about generic keywords and ui-* too.
        Require(fake.Probed.Contains("monospace") && fake.Probed.Contains("ui-monospace") && fake.Probed.Contains("sans-serif"), "probe asked about generics and ui-*: " + string.Join(",", fake.Probed.Distinct()));
        Require(!fake.IsFamilyInstalled("ui-monospace") && !fake.IsFamilyInstalled("ui-serif") && fake.IsFamilyInstalled("monospace"), "probe: ui-* false, mappable generic true");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
