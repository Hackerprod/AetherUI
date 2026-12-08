using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>
/// FONT-DIAG + DIAG-NET: UiHostOptions.CssDiagnosticSink (native diagnostics callback thunk: rooting, disposal guard, null strings,
/// exception safety, de-duplication per load) and the host font diagnostics (AETHER-HOST-FONT-LOAD / -DECODE / -NO-SRC, emitted
/// from the face pump). Synthetic font bytes only; the registry double rejects empty bytes like TryPrepareFont would reject garbage.
/// </summary>
internal static class FontDiagnosticsTests
{
    private sealed class Host : IRenderBackend, IFontFaceRegistry, ITextMeasurer
    {
        public readonly List<string> Prepared = [];
        public readonly HashSet<string> Accepted = new(StringComparer.Ordinal);
        public bool IsFamilyInstalled(string family) => family == "Arial";
        public void RefreshInstalledFonts() { }
        public bool TryPrepareFont(string sourceKey, Func<byte[]?> readBytes)
        {
            Prepared.Add(sourceKey);
            if (Accepted.Contains(sourceKey)) return true;
            if (readBytes() is not { Length: > 0 } bytes || bytes[^1] == 0xEE) return false; // 0xEE = "garbage" marker
            Accepted.Add(sourceKey);
            return true;
        }

        public void SetFaces(IReadOnlyList<FontFaceRegistration> faces) { }
        public void Resize(int pixelWidth, int pixelHeight, float dpiScale) { }
        public void Render(DisplayList displayList, ColorRgba clearColor) { }
        public void Dispose() { }
        public TextMetrics MeasureText(string text, ComputedStyle style, float maxWidth = float.PositiveInfinity) => new(text.Length * 10, 20, 16);
    }

    private sealed class Mutable(string markup) : UiComponent
    {
        public string Markup { get; private set; } = markup;
        public void Change(string markup) { Markup = markup; StateHasChanged(); }
        protected override void BuildRenderTree(MarkupWriter writer) => writer.WriteLiteral(Markup);
    }

    private static string Page(string css) => "<style>" + css + "</style><body><div id='a'>A</div></body>";

    private static (UiDocumentHost Host, Host Fake, Mutable Component) Open(string dir, string css, Action<CssStyleDiagnostic>? sink)
    {
        var fake = new Host();
        var component = new Mutable(Page(css));
        var host = new UiDocumentHost(component, fake, fake, new UiHostOptions { Width = 400, Height = 300, FontBasePath = dir, CssDiagnosticSink = sink });
        host.SetViewport(400, 300, 1);
        host.Render();
        return (host, fake, component);
    }

    private static string NewDir()
    {
        var dir = Directory.CreateTempSubdirectory("aether-fontdiag-").FullName;
        File.WriteAllBytes(Path.Combine(dir, "ok.ttf"), [0, 1, 0, 0, 4]);
        File.WriteAllBytes(Path.Combine(dir, "bad.ttf"), [0, 1, 0, 0, 0xEE]);
        return dir;
    }

    internal static void Woff2OnlyReportsFormatAndNoSrc()
    {
        var dir = NewDir();
        try
        {
            var got = new List<CssStyleDiagnostic>();
            var (host, _, _) = Open(dir, "@font-face{font-family:W;src:url(/lib/w.woff2) format(\"woff2\")} #a{font-family:W}", got.Add);
            using (host)
            {
                Require(got.Count(d => d.Code == "AETHER-CSS-FONT-FORMAT" && d.Value == "/lib/w.woff2" && d.Property == "src") == 1, "one FORMAT: " + Dump(got));
                Require(got.Count(d => d.Code == "AETHER-HOST-FONT-NO-SRC" && d.Value == "W" && d.Property == "font-family") == 1, "one NO-SRC for the family: " + Dump(got));
                Require(got.Count == 2, "nothing else: " + Dump(got));
            }
        }
        finally { Directory.Delete(dir, true); }
    }

    internal static void Woff2ThenTtfFallsThroughQuietly()
    {
        var dir = NewDir();
        try
        {
            var got = new List<CssStyleDiagnostic>();
            var (host, fake, _) = Open(dir,
                "@font-face{font-family:W;src:url(w.woff2) format(\"woff2\"),url(ok.ttf) format(\"truetype\")} #a{font-family:W}", got.Add);
            using (host)
            {
                Require(got.Count == 1 && got[0].Code == "AETHER-CSS-FONT-FORMAT" && got[0].Value == "w.woff2", "only the woff2 FORMAT: " + Dump(got));
                Require(fake.Prepared.Count == 1 && fake.Prepared[0].Contains("ok.ttf"), "the ttf sibling is prepared, the woff2 never");
                var token = host.Layout!.FindPrimaryBox(host.Document!.GetElementById("a")!)!.Style.FontUsedFamily;
                Require(FontFaceToken.IsToken(token), "the face loaded: used family is a face token, got " + token);
            }
        }
        finally { Directory.Delete(dir, true); }
    }

    internal static void LoadAndDecodeFailuresAreDistinct()
    {
        var dir = NewDir();
        try
        {
            var got = new List<CssStyleDiagnostic>();
            var css = "@font-face{font-family:M;src:url(missing.ttf)} @font-face{font-family:G;src:url(bad.ttf)} #a{font-family:M}";
            var (host, _, _) = Open(dir, css, got.Add);
            using (host)
            {
                var load = got.Single(d => d.Code == "AETHER-HOST-FONT-LOAD");
                Require(load.Value == "missing.ttf" && load.Message.StartsWith("Failed to load font:", StringComparison.Ordinal), "LOAD: " + load.Message);
                var decode = got.Single(d => d.Code == "AETHER-HOST-FONT-DECODE");
                Require(decode.Value == "bad.ttf" && decode.Message.StartsWith("Failed to decode downloaded font:", StringComparison.Ordinal), "DECODE: " + decode.Message);
                Require(got.Count(d => d.Code == "AETHER-HOST-FONT-NO-SRC") == 2, "both faces end without a usable src: " + Dump(got));
            }

            // http urls and a missing base path are load failures too (never "decode").
            var got2 = new List<CssStyleDiagnostic>();
            var (host2, _, _) = Open(dir, "@font-face{font-family:H;src:url(https://example.test/h.ttf)} #a{font-family:H}", got2.Add);
            using (host2)
            {
                Require(got2.Any(d => d.Code == "AETHER-HOST-FONT-LOAD") && !got2.Any(d => d.Code == "AETHER-HOST-FONT-DECODE"), "http url: LOAD only: " + Dump(got2));
            }
        }
        finally { Directory.Delete(dir, true); }
    }

    internal static void NullAndThrowingSinks()
    {
        var dir = NewDir();
        try
        {
            var css = "@font-face{font-family:W;src:url(w.woff2) format(\"woff2\"),url(ok.ttf)} #a{font-family:W;backdrop-filter:brightness(1.2)}";
            var (nullHost, _, _) = Open(dir, css, null);
            using (nullHost)
            {
                Require(FontFaceToken.IsToken(nullHost.Layout!.FindPrimaryBox(nullHost.Document!.GetElementById("a")!)!.Style.FontUsedFamily), "null sink: behaviour identical");
            }

            var calls = 0;
            var (throwing, _, _) = Open(dir, css, _ => { calls++; throw new InvalidOperationException("sink boom"); });
            using (throwing)
            {
                Require(calls >= 2, $"the throwing sink was called for native and resolve-time diagnostics, calls={calls}");
                Require(FontFaceToken.IsToken(throwing.Layout!.FindPrimaryBox(throwing.Document!.GetElementById("a")!)!.Style.FontUsedFamily), "load and text still resolved");
            }
        }
        finally { Directory.Delete(dir, true); }
    }

    internal static void DedupeAndResetOnLoad()
    {
        var dir = NewDir();
        try
        {
            var got = new List<CssStyleDiagnostic>();
            var css = "@font-face{font-family:W;src:url(w.woff2) format(\"woff2\")} #a{font-family:W;backdrop-filter:brightness(1.2)}";
            var (host, _, component) = Open(dir, css, got.Add);
            using (host)
            {
                var first = got.Count;
                Require(got.Count(d => d.Code == "AETHER-CSS-BACKDROP-FILTER") == 1, "an unrelated AETHER-CSS diagnostic reaches the sink through the host: " + Dump(got));
                host.SetViewport(401, 300, 1); host.Render();
                host.SetViewport(402, 300, 1); host.Render();
                Require(got.Count == first, "re-resolves do not repeat: " + Dump(got));
                component.Change(Page(css));
                host.Render();
                Require(got.Count == first * 2, $"a new load reports again ({first} -> {got.Count}): " + Dump(got));
            }
        }
        finally { Directory.Delete(dir, true); }
    }

    internal static void ThunkLifetimeDisposalAndCap()
    {
        var seen = new List<(string, string, string, string)>();
        void Sink(string c, string p, string v, string m) => seen.Add((c, p, v, m));
        var dom = NativeDomDocument.Parse("<body><div id='a'></div></body>");
        var a = new StyleRuntimeInterop(400, 300, 1, Sink);
        GC.Collect(); GC.WaitForPendingFinalizers(); GC.Collect();
        a.Load(dom, string.Empty, "@font-face{font-family:W;src:url(w.woff2) format(\"woff2\")}");
        GC.Collect(); GC.WaitForPendingFinalizers(); GC.Collect();
        a.Load(dom, string.Empty, "@font-face{font-family:W;src:url(w.woff2) format(\"woff2\")}");
        Require(seen.Count(s => s.Item1 == "AETHER-CSS-FONT-FORMAT") == 2, "the rooted thunk survives GC across loads (reset on Load): " + seen.Count);

        // Null strings from the host path become empty strings; the cap emits one LIMIT then drops.
        a.ReportHostDiagnostic("X", null!, null!, null!);
        Require(seen.Contains(("X", "", "", "")), "null strings map to empty");
        var before = seen.Count;
        for (var i = 0; i < 1500; i++) a.ReportHostDiagnostic("AETHER-HOST-TEST", "p", "v" + i, "m");
        // The seen set holds FORMAT (second load) and X: the rest of the cap goes to the flood.
        Require(seen.Count(s => s.Item1 == "AETHER-HOST-TEST") == StyleRuntimeInterop.DiagnosticDedupeCap - 2,
            "exactly the cap of distinct diagnostics is forwarded: " + seen.Count(s => s.Item1 == "AETHER-HOST-TEST"));
        Require(seen.Count(s => s.Item1 == "AETHER-HOST-DIAG-LIMIT") == 1, "one LIMIT diagnostic");
        var afterCap = seen.Count;
        a.ReportHostDiagnostic("AETHER-HOST-TEST", "p", "v-new", "m");
        Require(seen.Count == afterCap, "dropped after the cap");
        a.Load(dom, string.Empty, string.Empty);
        a.ReportHostDiagnostic("AETHER-HOST-TEST", "p", "v-new", "m");
        Require(seen.Count == afterCap + 1, "a load resets the cap and the seen set");
        _ = before;

        // Dispose: no callback afterwards, from the disposed runtime or from another runtime that reports the same sheet.
        a.Dispose();
        var disposedCount = seen.Count;
        a.ReportHostDiagnostic("AETHER-HOST-TEST", "p", "after-dispose", "m");
        using (var b = new StyleRuntimeInterop(400, 300, 1))
        {
            b.Load(dom, string.Empty, "@font-face{font-family:W;src:url(w.woff2) format(\"woff2\")}");
            GC.Collect(); GC.WaitForPendingFinalizers(); GC.Collect();
        }

        Require(seen.Count == disposedCount, "no callback after dispose");
        dom.Dispose();
    }

    private static string Dump(IEnumerable<CssStyleDiagnostic> list) => string.Join(" | ", list.Select(d => $"{d.Code}:{d.Property}:{d.Value}"));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
