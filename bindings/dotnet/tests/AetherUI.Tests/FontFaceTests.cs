using AetherUI.Css;
using AetherUI.Dom;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>
/// P0-09 phase 3, headless part: token naming, the font source resolver (data:/file:/relative/resolver), and the face pump
/// of UiDocumentHost (enumerate, first supported src, register, set_state, probe, caches, rebuild) against a recording registry
/// double. The real DirectWrite behaviour (advances, weights, line metrics, memory) is in AetherUI.Windows.RegressionTests.
/// </summary>
internal static class FontFaceTests
{
    internal static void TokenNaming()
    {
        Require(FontFaceToken.Prefix == "@aether-face:", "token prefix");
        Require(FontFaceToken.Name(7) == "@aether-face:7", "token name");
        Require(FontFaceToken.IsToken("@aether-face:12") && !FontFaceToken.IsToken("Arial") && !FontFaceToken.IsToken(null), "IsToken");
        Require(FontFaceToken.TryParse("@aether-face:42", out var id) && id == 42, "TryParse");
        Require(!FontFaceToken.TryParse("@aether-face:x", out _) && !FontFaceToken.TryParse("@aether-face:-1", out _) && !FontFaceToken.TryParse("Arial", out _), "TryParse rejects");
        var style = new ComputedStyle { FontFamily = "Syn" };
        Require(style.EffectiveFontFamily == "Syn", "no used family: the specified family");
        style.FontUsedFamily = "@aether-face:3";
        Require(style.EffectiveFontFamily == "@aether-face:3", "used family wins");
        Require(ComputedStyle.InheritFrom(style).FontUsedFamily.Length == 0, "the used family is a computed value, never inherited");
    }

    internal static void SourceResolver()
    {
        var dir = Directory.CreateTempSubdirectory("aether-fonts-").FullName;
        try
        {
            var bytes = new byte[] { 0, 1, 0, 0, 7, 7, 7 };
            File.WriteAllBytes(Path.Combine(dir, "a.ttf"), bytes);
            Directory.CreateDirectory(Path.Combine(dir, "sub dir"));
            File.WriteAllBytes(Path.Combine(dir, "sub dir", "b.otf"), bytes);

            bool Resolve(string url, string? basePath, out FontFaceSource source, Func<string, byte[]?>? resolver = null) =>
                FontFaceSources.TryResolve(url, basePath, resolver, out source);

            Require(Resolve("a.ttf", dir, out var rel) && rel.Read()!.SequenceEqual(bytes), "relative url against the base path");
            Require(Resolve("./a.ttf?v=3#frag", dir, out var query) && query.Key == rel.Key, "query and fragment are ignored");
            Require(Resolve("sub%20dir/b.otf", dir, out var enc) && enc.Read()!.Length == bytes.Length, "percent-encoded relative path");
            Require(!Resolve("a.ttf", null, out _), "a relative url without a base path does not resolve");
            Require(!Resolve("missing.ttf", dir, out _), "a missing file does not resolve");
            Require(Resolve(Path.Combine(dir, "a.ttf"), null, out var abs) && abs.Key == rel.Key, "absolute path");
            Require(Resolve(new Uri(Path.Combine(dir, "a.ttf")).AbsoluteUri, null, out var file) && file.Key == rel.Key, "file: url");
            Require(!Resolve("https://example.test/a.ttf", dir, out _) && !Resolve("http://example.test/a.ttf", dir, out _) &&
                    !Resolve("blob:abc", dir, out _), "network and blob urls are not supported");

            var b64 = Convert.ToBase64String(bytes);
            Require(Resolve($"data:font/ttf;base64,{b64}", null, out var data) && data.Read()!.SequenceEqual(bytes), "data: base64 ttf");
            Require(Resolve($"data:application/x-font-opentype;base64,{b64}", null, out _), "data: otf mime");
            Require(Resolve($"data:;base64,{b64}", null, out _), "data: without a mime");
            Require(Resolve("data:font/ttf,%00%01%00%00", null, out var pct) && pct.Read()!.SequenceEqual(new byte[] { 0, 1, 0, 0 }), "data: percent-encoded");
            Require(!Resolve($"data:font/woff2;base64,{b64}", null, out _) && !Resolve($"data:font/woff;base64,{b64}", null, out _), "data: woff/woff2 is not a ttf/otf");
            Require(!Resolve("data:font/ttf;base64,@@@", null, out _) && !Resolve("data:font/ttf;base64", null, out _), "malformed data: urls");
            Require(Resolve($"data:font/ttf;base64,{b64}", null, out var data2) && data2.Key == data.Key, "data: key is stable");

            // The key follows size and write time: an edited file is a new source.
            File.WriteAllBytes(Path.Combine(dir, "a.ttf"), [..bytes, 9]);
            Require(Resolve("a.ttf", dir, out var edited) && edited.Key != rel.Key, "an edited file gets a new key");

            // A resolver is asked first; null falls back to the built-in loader; the key is per url.
            var asked = new List<string>();
            Func<string, byte[]?> resolver = url => { asked.Add(url); return url == "custom.ttf" ? [5, 5] : null; };
            Require(Resolve("custom.ttf", null, out var custom, resolver) && custom.Read()!.SequenceEqual(new byte[] { 5, 5 }), "resolver bytes");
            Require(Resolve("a.ttf", dir, out var fallback, resolver) && fallback.Read()!.Length == bytes.Length + 1, "resolver declines: built-in loader");
            Require(asked.SequenceEqual(["custom.ttf", "a.ttf"]), "the resolver sees the url as written");
            Require(Resolve("nothing.ttf", dir, out var none, resolver) && none.Read() is null, "resolver and built-in both decline: null bytes");
        }
        finally
        {
            Directory.Delete(dir, true);
        }
    }

    private sealed class Host : IRenderBackend, IFontFaceRegistry, ITextMeasurer
    {
        public readonly HashSet<string> Installed = new(StringComparer.OrdinalIgnoreCase) { "Arial" };
        public readonly List<string> Probed = [];
        public readonly List<string> Prepared = [];
        public readonly List<IReadOnlyList<FontFaceRegistration>> SetCalls = [];
        public readonly HashSet<string> Accepted = new(StringComparer.Ordinal);
        public readonly List<string> Measured = [];
        public int Refreshes;
        public bool IsFamilyInstalled(string family) { Probed.Add(family); return Installed.Contains(family); }
        public void RefreshInstalledFonts() => Refreshes++;
        public bool TryPrepareFont(string sourceKey, Func<byte[]?> readBytes)
        {
            Prepared.Add(sourceKey);
            if (Accepted.Contains(sourceKey)) return true;
            if (readBytes() is not { Length: > 0 }) return false;
            Accepted.Add(sourceKey);
            return true;
        }

        public void SetFaces(IReadOnlyList<FontFaceRegistration> faces) => SetCalls.Add(faces.ToArray());
        public void Resize(int pixelWidth, int pixelHeight, float dpiScale) { }
        public void Render(DisplayList displayList, ColorRgba clearColor) { }
        public void Dispose() { }
        public TextMetrics MeasureText(string text, ComputedStyle style, float maxWidth = float.PositiveInfinity)
        {
            Measured.Add(text + "|" + style.EffectiveFontFamily + "|" + style.FontFamily);
            return new TextMetrics(text.Length * 10, 20, 16);
        }
    }

    private sealed class Mutable(string markup) : UiComponent
    {
        public string Markup { get; private set; } = markup;
        public void Change(string markup) { Markup = markup; StateHasChanged(); }
        protected override void BuildRenderTree(MarkupWriter writer) => writer.WriteLiteral(Markup);
    }

    private const string Css = """
        @font-face{font-family:Syn;font-weight:400;src:url(a.woff2) format("woff2"),url(syn400.ttf) format("truetype")}
        @font-face{font-family:Syn;font-weight:900;src:url(syn900.ttf) format("truetype")}
        @font-face{font-family:Bad;src:url(missing.ttf) format("truetype")}
        @font-face{font-family:Loc;src:local(Arial)}
        html,body{margin:0}
        #a{font-family:Syn;font-weight:400}
        #b{font-family:Syn;font-weight:700}
        #c{font-family:Bad,Arial}
        #d{font-family:Nope,Arial}
        #e{font-family:Loc,Arial}
        #f{font-family:Arial}
        """;

    private static string Page(string css = Css) =>
        "<style>" + css + "</style><body><div id='a'>A</div><div id='b'>B</div><div id='c'>C</div><div id='d'>D</div><div id='e'>E</div><div id='f'>F</div></body>";

    private static string Used(UiDocumentHost host, string id) =>
        host.Layout!.FindPrimaryBox(host.Document!.GetElementById(id)!)!.Style.FontUsedFamily;

    internal static void FacePumpProbeAndCaches()
    {
        var dir = Directory.CreateTempSubdirectory("aether-fonts-").FullName;
        try
        {
            File.WriteAllBytes(Path.Combine(dir, "syn400.ttf"), [0, 1, 0, 0, 4]);
            File.WriteAllBytes(Path.Combine(dir, "syn900.ttf"), [0, 1, 0, 0, 9]);
            var fake = new Host();
            var component = new Mutable(Page());
            using var host = new UiDocumentHost(component, fake, fake, new UiHostOptions { Width = 400, Height = 300, FontBasePath = dir });
            host.SetViewport(400, 300, 1);
            host.Render();

            // Pump: woff2 skipped (unsupported), first supported src used, missing/local faces failed, one SetFaces call, before the first resolve.
            Require(fake.SetCalls.Count == 1, $"one registration pass, got {fake.SetCalls.Count}");
            var faces = fake.SetCalls[0];
            Require(faces.Count == 2, $"two faces register (Syn 400, Syn 900); Bad and Loc fail; got {faces.Count}");
            Require(fake.Prepared.Count(static k => k.Contains("syn400")) == 1 && fake.Prepared.Count(static k => k.Contains("syn900")) == 1, "each file prepared once");
            Require(!fake.Prepared.Any(static k => k.Contains("a.woff2")), "the woff2 src is never offered to the registry");
            Require(host.FontPumpCount == 1, "the pump ran once");

            // Used family: token of the selected face; the 700 request selects the 900 face; failed faces fall to the next family.
            var token400 = FontFaceToken.Name(faces[0].FaceId);
            var token900 = FontFaceToken.Name(faces[1].FaceId);
            Require(Used(host, "a") == token400, $"#a used {Used(host, "a")}, expected {token400}");
            Require(Used(host, "b") == token900, $"#b used {Used(host, "b")}, expected {token900}");
            Require(Used(host, "c") == "Arial" && Used(host, "d") == "Arial", "failed face and unknown family fall to the installed name");
            Require(Used(host, "e") == "Arial", "local() is never loaded: the face stays unavailable and the list continues");
            Require(Used(host, "f").Length == 0, "the specified first family needs no used family (empty means font_family)");
            var style = host.Layout!.FindPrimaryBox(host.Document!.GetElementById("a")!)!.Style;
            Require(style.FontFamily == "Syn" && style.FontUsedFamily == token400, "specified family stays, used family is separate");

            // Measurement receives the used family (the legacy callback gets the flat style with both fields).
            Require(fake.Measured.Any(m => m == $"A|{token400}|Syn"), "the measure callback sees font_used_family: " + string.Join(";", fake.Measured));
            Require(fake.Measured.Any(m => m == $"B|{token900}|Syn"), "weight 700 measured with the 900 face token");

            // The probe is asked about names that are not @font-face families only, never about the tokens, and answers the host.
            Require(fake.Probed.Contains("Arial") && fake.Probed.Contains("Nope"), "probe asked about Arial and Nope");
            Require(!fake.Probed.Any(static p => p.StartsWith("@aether-face:", StringComparison.Ordinal)), "no token reaches the probe");
            Require(!fake.Probed.Contains("Syn", StringComparer.OrdinalIgnoreCase), "declared families are never probed");

            // A second probe installation after the installed-font set changed.
            fake.Installed.Add("Nope");
            Require(Used(host, "d") == "Arial", "cached answer until the probe is installed again");
            host.NotifyInstalledFontsChanged();
            host.Render();
            Require(fake.Refreshes == 1, "the registry forgot its installed-family cache");
            Require(Used(host, "d").Length == 0, $"after the installed set changed #d uses its own first family Nope (empty used family), got {Used(host, "d")}");
            Require(fake.SetCalls.Count == 1, "no face re-registration for a probe change");

            // Markup rebuild: the engine allocates new face ids (never reused); the host re-registers them from the cached keys
            // (same source keys -> the registry answers from its cache without re-reading) and reports every face again.
            var preparedBefore = fake.Prepared.Count;
            component.Change(Page(Css + " #g{font-family:Syn}"));
            host.Render();
            Require(fake.SetCalls.Count == 2, "rebuild registers again");
            var again = fake.SetCalls[1];
            Require(again.Count == 2 && again[0].FaceId != faces[0].FaceId && again[0].SourceKey == faces[0].SourceKey && again[1].SourceKey == faces[1].SourceKey,
                "rebuild: new face ids, identical source keys");
            Require(Used(host, "a") == FontFaceToken.Name(again[0].FaceId), "the rebuilt document uses the new tokens");
            Require(fake.Prepared.Count > preparedBefore && fake.Accepted.Count == 2, "no new sources were accepted by the rebuild");

            // A document without @font-face drops every face (empty set) so no old family/token stays registered.
            component.Change("<body><div id='a'>A</div></body>");
            host.Render();
            Require(fake.SetCalls.Count == 3 && fake.SetCalls[2].Count == 0, "a document without faces clears the registry");
            Require(Used(host, "a").Length == 0 || Used(host, "a") == "Arial", "no token survives");
        }
        finally
        {
            Directory.Delete(dir, true);
        }
    }

    internal static void NoRegistryKeepsLegacyBehaviour()
    {
        // A host without IFontFaceRegistry installs no probe and loads nothing: @font-face faces stay unavailable and the
        // first family is used exactly as before this feature.
        var measured = new List<string>();
        using var host = new UiDocumentHost(new Mutable(Page()), new RecordingMeasurer(measured), new NullRenderer(), new UiHostOptions());
        host.SetViewport(400, 300, 1);
        host.Render();
        Require(Used(host, "a").Length == 0 && Used(host, "d").Length == 0, "no probe and no registry: nothing is published");
        Require(host.FontPumpCount >= 1, "the pump saw the table");
    }

    private sealed class NullRenderer : IRenderBackend
    {
        public void Resize(int pixelWidth, int pixelHeight, float dpiScale) { }
        public void Render(DisplayList displayList, ColorRgba clearColor) { }
        public void Dispose() { }
    }

    private sealed class RecordingMeasurer(List<string> seen) : ITextMeasurer
    {
        public TextMetrics MeasureText(string text, ComputedStyle style, float maxWidth = float.PositiveInfinity)
        {
            seen.Add(text);
            return new TextMetrics(text.Length * 10, 20, 16);
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
