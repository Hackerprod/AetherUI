using AetherUI.Core.Native;
using AetherUI.Generator;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.Text;
using System.Reflection;

namespace AetherUI.Tests;

/// <summary>
/// Compiles the real examples/dotnet/RegistrationApp view (markup + css + code-behind) with the
/// generator and drives its first frame headlessly through the native engine.
/// </summary>
internal static class RegistrationFirstFrameTests
{
    internal static void Run()
    {
        var root = FindRepositoryRoot();
        var views = Path.Combine(root, "examples", "dotnet", "RegistrationApp", "Views");
        var markup = File.ReadAllText(Path.Combine(views, "RegistrationView.view.html"));
        var css = File.ReadAllText(Path.Combine(views, "RegistrationView.view.css"));
        var codeBehind = File.ReadAllText(Path.Combine(views, "RegistrationView.cs"));

        var result = new ViewCompiler("Views/RegistrationView.view.html", SourceText.From(markup), "RegistrationApp.Views",
            ViewSyntax.Modern, SourceText.From(css)).Compile();
        Require(result.Diagnostics.Length == 0, "RegistrationView markup produced generator diagnostics.");
        var generated = result.Source ?? throw new InvalidOperationException("RegistrationView generated no source.");

        var component = (UiComponent)Activator.CreateInstance(CompileView(generated, codeBehind))!;
        var renderer = new CapturingRenderer();
        using (component)
        using (var host = new UiDocumentHost(component, new ApproximateTextMeasurer(), renderer,
                   new UiHostOptions { Width = 900, Height = 680 }))
        {
            host.SetViewport(900, 680, 1);
            host.Render();

            var layout = host.Layout ?? throw new InvalidOperationException("No layout after first render.");
            Require(host.Metrics.LayoutBuilds >= 1, "Native layout was not built.");
            Require(layout.Root.BorderBox.Width == 900f, $"Layout root width {layout.Root.BorderBox.Width}, expected 900.");
            Require(layout.Root.BorderBox.Height >= 680f - 0.01f, $"Layout root height {layout.Root.BorderBox.Height}, expected >= 680.");

            var document = host.Document ?? throw new InvalidOperationException("No document.");
            foreach (var id in new[] { "nombre", "btnEnviar", "mensajeResultado" })
            {
                var element = document.GetElementById(id) ?? throw new InvalidOperationException($"#{id} missing from document.");
                var box = layout.FindPrimaryBox(element) ?? throw new InvalidOperationException($"#{id} has no layout box.");
                var b = box.BorderBox;
                Require(float.IsFinite(b.X) && float.IsFinite(b.Y) && float.IsFinite(b.Width) && float.IsFinite(b.Height),
                    $"#{id} box is not finite.");
                Require(b.Width > 0 && b.Height > 0, $"#{id} box is empty ({b.Width}x{b.Height}).");
                Require(b.X >= 0 && b.Y >= 0 && b.Right <= 900f + 0.01f && b.Bottom <= 680f + 0.01f,
                    $"#{id} box ({b.X},{b.Y},{b.Width},{b.Height}) lies outside the 900x680 viewport.");
            }

            var list = renderer.Last ?? throw new InvalidOperationException("Renderer received no display list.");
            Require(list.Commands.Count > 0, "Display list is empty.");
            Require(list.Commands.OfType<FillRoundedRectangleCommand>().Any(), "No fill commands in first frame.");
            Require(list.Commands.OfType<DrawTextCommand>().Any(c => c.Text.Contains("Enviar", StringComparison.Ordinal)),
                "Submit button text was not painted.");
        }
    }

    private static Type CompileView(string generated, string codeBehind)
    {
        var trusted = AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") as string
            ?? throw new InvalidOperationException("TRUSTED_PLATFORM_ASSEMBLIES unavailable.");
        var references = trusted.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries)
            .Select(static p => (MetadataReference)MetadataReference.CreateFromFile(p)).ToList();
        references.Add(MetadataReference.CreateFromFile(typeof(UiComponent).Assembly.Location));
        var compilation = CSharpCompilation.Create(
            "RegistrationApp.FirstFrame." + Guid.NewGuid().ToString("N"),
            [
                CSharpSyntaxTree.ParseText(generated, new CSharpParseOptions(LanguageVersion.Latest), path: "RegistrationView.AetherUI.g.cs"),
                CSharpSyntaxTree.ParseText(codeBehind, new CSharpParseOptions(LanguageVersion.Latest), path: "RegistrationView.cs"),
            ],
            references,
            new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary, nullableContextOptions: NullableContextOptions.Enable));
        using var stream = new MemoryStream();
        var emit = compilation.Emit(stream);
        if (!emit.Success)
            throw new InvalidOperationException("RegistrationView did not compile:" + Environment.NewLine +
                string.Join(Environment.NewLine, emit.Diagnostics.Where(static d => d.Severity == DiagnosticSeverity.Error)));
        var assembly = Assembly.Load(stream.ToArray());
        return assembly.GetType("RegistrationApp.Views.RegistrationView", throwOnError: true)!;
    }

    private static string FindRepositoryRoot()
    {
        for (var dir = new DirectoryInfo(AppContext.BaseDirectory); dir is not null; dir = dir.Parent)
            if (Directory.Exists(Path.Combine(dir.FullName, "examples", "dotnet", "RegistrationApp", "Views")))
                return dir.FullName;
        throw new InvalidOperationException("Repository root with examples/dotnet/RegistrationApp not found.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private sealed class CapturingRenderer : IRenderBackend
    {
        public DisplayList? Last { get; private set; }
        public void Resize(int pixelWidth, int pixelHeight, float dpiScale) { }
        public void Render(DisplayList displayList, ColorRgba clearColor) => Last = displayList;
        public void Dispose() { }
    }
}
