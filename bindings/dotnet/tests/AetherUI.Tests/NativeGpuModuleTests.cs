using System.Runtime.InteropServices;
using AetherUI.Core.Native;
using AetherUI.Css;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Windows.Graphics;

namespace AetherUI.Tests;

/// <summary>
/// Render propio T6.16 (ABI 0.54/0.55): el módulo de Windows con GPU. La lista gestionada se escribe en el formato del
/// núcleo (aether_display_list_create) con el scroll resuelto y las barras como rellenos; el texto se mide con el host
/// propio; y, si el núcleo cargado tiene el backend Direct3D 11, una ventana real pinta por la GPU.
/// </summary>
internal static class NativeGpuModuleTests
{
    internal static void WriterMatchesNativeLayout()
    {
        var gradient = new LinearGradient(1, 0, [new GradientStop(new ColorRgba(1, 0, 0), 0), new GradientStop(new ColorRgba(0, 0, 1), 1)]);
        var commands = new List<PaintCommand>
        {
            new FillRoundedRectangleCommand(new RectF(10, 10, 100, 40), CornerRadii.Uniform(6), new ColorRgba(0, .5f, 0)),
            new FillRoundedRectangleGradientCommand(new RectF(10, 60, 100, 20), CornerRadii.Zero, new RectF(10, 60, 100, 20), gradient, 1),
            new PushClipCommand(new RectF(100, 90, 150, 60), CornerRadii.Uniform(10)),
            new PushScrollOffsetCommand(7),
            new DrawTextCommand("Desplazado", new RectF(110, 100, 140, 24), "sans-serif", 16, FontWeight.Bold, TextAlign.Left, new ColorRgba(0, 0, 0)),
            new PopScrollOffsetCommand(),
            new PopClipCommand(),
            new DrawScrollbarChromeCommand(7),
            new DrawTextGradientCommand("Degradado", new RectF(120, 150, 120, 24), "sans-serif", 14, FontWeight.Normal, TextAlign.Left, gradient, .5f, 1.5f),
            new ApplyBackdropFilterCommand(new RectF(0, 0, 10, 10), CornerRadii.Zero, []),
        };
        var chrome = new ScrollbarChrome(false, true, default, default, new RectF(245, 90, 5, 60), new RectF(245, 95, 5, 20), default);
        ScrollVisualState State(long id) => id == 7 ? new ScrollVisualState(new ScrollVisualOffset(0, 12), chrome) : default;
        var list = NativeDisplayListWriter.Create(new DisplayList(commands), new RectF(0, 0, 260, 190), new ColorRgba(1, 1, 1), State, out var report);
        try
        {
            Expect.True(report is { Commands: 10, ScrollOffsets: 1, ScrollbarChromes: 1, SkippedBackdropFilters: 1 },
                $"informe de escritura inesperado: {report}");
            var tags = new List<int>();
            var size = (int)NativeMethods.PaintCommandSize();
            var buffer = Marshal.AllocHGlobal(size);
            try
            {
                var count = NativeMethods.DisplayListGetCount(list);
                for (var i = 0; i < count; i++)
                {
                    Expect.True(NativeMethods.DisplayListGetCommand(list, i, buffer) == 0, "aether_display_list_get_command");
                    var bytes = new byte[size];
                    Marshal.Copy(buffer, bytes, 0, size);
                    tags.Add(BitConverter.ToInt32(bytes, 0));
                    if (i == 4)
                        Expect.True(BitConverter.ToSingle(bytes, NativePaintCommandLayout.TransformMatrix + 20) == -12f,
                            "el desplazamiento del scroll va como una traslación de -12");
                    if (i == 5)
                        Expect.True(Marshal.PtrToStringUTF8(new IntPtr(BitConverter.ToInt64(bytes, NativePaintCommandLayout.TextPointer))) == "Desplazado" &&
                                        BitConverter.ToInt32(bytes, NativePaintCommandLayout.TextWeight) == 700, "texto y peso");
                    if (i == 9)
                        Expect.True(Marshal.PtrToStringUTF8(new IntPtr(BitConverter.ToInt64(bytes, NativePaintCommandLayout.TextPointer))) == "Degradado" &&
                                        BitConverter.ToSingle(bytes, NativePaintCommandLayout.TextGradientData) == 1 &&
                                        BitConverter.ToInt32(bytes, NativePaintCommandLayout.TextGradientData + 16) == 2 &&
                                        BitConverter.ToSingle(bytes, NativePaintCommandLayout.TextGradientOpacity) == .5f &&
                                        BitConverter.ToSingle(bytes, NativePaintCommandLayout.TextGradientLetterSpacing) == 1.5f, "texto con su degradado entero");
                    NativeMethods.PaintCommandFree(buffer);
                }
            }
            finally
            {
                Marshal.FreeHGlobal(buffer);
            }
            // Relleno del clear, relleno, degradado, recorte, traslación, texto, fin, fin, barra, texto con degradado.
            Expect.True(string.Join(",", tags) == "0,0,2,6,12,4,13,7,0,5", "orden de comandos: " + string.Join(",", tags));
        }
        finally
        {
            NativeDisplayListWriter.Destroy(list);
        }
    }

    /// <summary>Con la superficie: pinta por la GPU en una ventana. Sin backend en el núcleo cargado, solo lo anuncia.</summary>
    /// <summary>
    /// La reserva de símbolos y emoji (NativeTextHost.SetFallbackFamilies) con las fuentes sintéticas del repo:
    /// AetherComplex no tiene ▶ ni 😀; con la reserva, ▶ mide con AetherSymbol (600 unidades) y 😀 con la cara en
    /// color AetherColor (1000), aunque AetherSymbol también lo tenga en monocromo.
    /// </summary>
    internal static void FallbackFamiliesReachSymbolsAndEmoji()
    {
        var fonts = Path.Combine(FindRepositoryRoot(), "native", "tests", "fixtures", "fonts");
        using var host = new NativeTextHost();
        host.AddFont("AetherComplex", 400, File.ReadAllBytes(Path.Combine(fonts, "aethercomplex-400.ttf")));
        host.AddFont("AetherSymbol", 400, File.ReadAllBytes(Path.Combine(fonts, "aethersymbol-400.ttf")));
        host.AddFont("AetherColor", 400, File.ReadAllBytes(Path.Combine(fonts, "aethercolor-400.ttf")));
        var style = new NativeTextStyle("AetherComplex", "AetherComplex", 20, 400, 0, 0);
        host.SetFallbackFamilies(["AetherSymbol", "AetherColor"]);
        var play = host.Measure("\u25B6", style, -1, 0).Width;
        var emoji = host.Measure("\U0001F600", style, -1, 0).Width;
        var technologist = host.Measure("\U0001F9D1\u200D\U0001F4BB", style, -1, 0).Width;
        Expect.True(Math.Abs(play - 12) < .01f, $"▶ con AetherSymbol: {play}");
        Expect.True(Math.Abs(emoji - 20) < .01f, $"😀 con AetherColor: {emoji}");
        Expect.True(Math.Abs(technologist - 20) < .01f, $"persona + ZWJ + portátil en un glifo: {technologist}");
        host.SetFallbackFamilies(["AetherSymbol"]);
        var text = host.Measure("\U0001F600\uFE0E", style, -1, 0).Width;
        Expect.True(Math.Abs(text - 12) < .01f, $"😀 con presentación de texto, de AetherSymbol: {text}");
        // La reserva de Windows va con la de color primero: ⏮ sale de AetherColor (1000 unidades).
        host.SetFallbackFamilies(["AetherColor", "AetherSymbol"]);
        var previous = host.Measure("\u23EE", style, -1, 0).Width;
        Expect.True(Math.Abs(previous - 20) < .01f, $"⏮ con la de color primero: {previous}");
        Expect.True(WindowsNativeGpuRenderOptions.DefaultFallbackFamilies[0] == "Segoe UI Emoji", "Segoe UI Emoji va primero en la reserva");
        Expect.True(WindowsNativeGpuRenderOptions.DefaultFaces("F").Any(f => f.Family == "Segoe UI" && f.Weight == 900),
            "Segoe UI Black (900) está entre las caras por defecto");
        Expect.True(WindowsNativeGpuRenderOptions.DefaultFaces("F").Any(f => f.Family == "Segoe UI" && f.Weight == 500 && f.Path.EndsWith("seguisb.ttf")),
            "500 usa Segoe UI Semibold, como DirectWrite");
        // Segoe UI Emoji entra con la cobertura de DirectWrite: ▶ sale de la de símbolos (600 unidades) aunque la de
        // emoji vaya antes y lo tenga, y ⏮ de la de emoji (1000).
        using (var windows = new NativeTextHost())
        {
            windows.AddFont("AetherComplex", 400, File.ReadAllBytes(Path.Combine(fonts, "aethercomplex-400.ttf")));
            windows.AddFont("Segoe UI Emoji", 400, File.ReadAllBytes(Path.Combine(fonts, "aethercolor-400.ttf")));
            windows.AddFont("Segoe UI Symbol", 400, File.ReadAllBytes(Path.Combine(fonts, "aethersymbol-400.ttf")));
            windows.SetFallbackFamilies(WindowsNativeGpuRenderOptions.DefaultFallbackFamilies);
            var play2 = windows.Measure("\u25B6", style, -1, 0).Width;
            var previous2 = windows.Measure("\u23EE", style, -1, 0).Width;
            Expect.True(Math.Abs(play2 - 12) < .01f && Math.Abs(previous2 - 20) < .01f, $"▶ {play2} y ⏮ {previous2} como DirectWrite");
        }
        host.SetFallbackFamilies([]);
        var threw = false;
        try { host.SetFallbackFamilies([""]); } catch (ArgumentException) { threw = true; }
        Expect.True(threw, "una familia vacía se rechaza");
    }

    private static string FindRepositoryRoot()
    {
        for (var dir = new DirectoryInfo(AppContext.BaseDirectory); dir is not null; dir = dir.Parent)
            if (File.Exists(Path.Combine(dir.FullName, "native", "include", "aether", "aether.h")))
                return dir.FullName;
        throw new InvalidOperationException("Raíz del repositorio (native/include/aether/aether.h) no encontrada sobre " + AppContext.BaseDirectory);
    }

    internal static void WindowPaintsThroughGpu()
    {
        var window = CreateWindowExW(0, "STATIC", "AetherUI GPU", 0x10CF0000u, 0, 0, 320, 200, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
        Expect.True(window != IntPtr.Zero, "no se pudo crear la ventana de prueba");
        try
        {
            NativeGpuRenderBackend backend;
            try
            {
                backend = (NativeGpuRenderBackend)new WindowsNativeGpuRenderModule(new WindowsNativeGpuRenderOptions { VSync = false })
                    .Create(new WindowsRenderTarget(window), new RenderViewport(300, 160, 1));
            }
            catch (PlatformNotSupportedException)
            {
                Console.WriteLine("      (el núcleo cargado no tiene el backend Direct3D 11: compilarlo con -DAETHER_GPU_D3D11=ON)");
                return;
            }
            using (backend)
            {
                var style = new ComputedStyle { FontFamily = "Segoe UI", FontSize = 16, FontWeight = FontWeight.Normal };
                // Por la interfaz de altura de línea, como la llama el motor: en la clase,
                // MeasureText("Hola", style, 24f) es la sobrecarga de ancho máximo.
                var metrics = ((ITextMeasurerLineHeight)backend).MeasureText("Hola", style, 24f);
                Expect.True(metrics.Width > 10 && metrics.Height == 24, $"medida con el host propio: {metrics}");
                var list = new DisplayList(
                [
                    new FillRoundedRectangleCommand(new RectF(10, 10, 120, 40), CornerRadii.Uniform(8), new ColorRgba(.2f, .4f, .9f)),
                    new DrawTextCommand("Hola", new RectF(20, 18, 100, 24), "Segoe UI", 16, FontWeight.Normal, TextAlign.Left, new ColorRgba(1, 1, 1)),
                    new DrawBoxShadowCommand(new RectF(160, 20, 80, 40), CornerRadii.Zero, new BoxShadow(0, 2, 6, 0, new ColorRgba(0, 0, 0, .3f), false)),
                    new DrawTextShadowCommand("Difusa", new RectF(20, 70, 100, 24), "Segoe UI", 16, FontWeight.Normal, TextAlign.Left, new BoxShadow(1, 2, 5, 0, new ColorRgba(0, 0, 0, .6f), false)),
                    new DrawTextGradientCommand("Degradado", new RectF(20, 100, 120, 24), "Segoe UI", 16, FontWeight.Bold, TextAlign.Left,
                        new LinearGradient(1, 0, [new GradientStop(new ColorRgba(1, 0, 0), 0), new GradientStop(new ColorRgba(0, 0, 1), 1)]), 1),
                ]);
                backend.Render(list, new ColorRgba(1, 1, 1));
                Expect.True(backend.LastStatus == 0, $"estado del cuadro {backend.LastStatus}");
                Expect.True(backend.LastFrame.Path == NativeGpuSurfacePath.Gpu, $"el cuadro debía ir por la GPU: {backend.LastFrame}");
                // Una sombra con radio la pinta la GPU, también bajo un recorte con
                // radio que la corta.
                var rounded = new DrawBoxShadowCommand(new RectF(20, 20, 80, 40), CornerRadii.Uniform(10),
                    new BoxShadow(0, 2, 6, 0, new ColorRgba(0, 0, 0, .3f), false));
                backend.Render(new DisplayList([rounded]), new ColorRgba(1, 1, 1));
                Expect.True(backend.LastStatus == 0 && backend.LastFrame.Path == NativeGpuSurfacePath.Gpu,
                    $"sombra con radio por la GPU: {backend.LastFrame}");
                backend.Render(new DisplayList([new PushClipCommand(new RectF(24, 24, 120, 70), CornerRadii.Uniform(12)), rounded,
                    new PopClipCommand()]), new ColorRgba(1, 1, 1));
                Expect.True(backend.LastStatus == 0 && backend.LastFrame.Path == NativeGpuSurfacePath.Gpu,
                    $"sombra con radio bajo recorte con radio por la GPU: {backend.LastFrame}");
                // Una sombra con más desenfoque del que se pinta (80 px, tope 64), como la
                // del reproductor de música: se aproxima, el resto del cuadro se pinta y
                // el informe dice cuál y por qué.
                var blurred = new DisplayList(
                [
                    new FillRoundedRectangleCommand(new RectF(10, 10, 120, 40), CornerRadii.Uniform(8), new ColorRgba(.2f, .4f, .9f)),
                    new DrawBoxShadowCommand(new RectF(20, 20, 80, 40), CornerRadii.Uniform(12),
                        new BoxShadow(0, 25, 80, -12, new ColorRgba(0, 0, 0, .25f), false)),
                ]);
                backend.Render(blurred, new ColorRgba(1, 1, 1));
                Expect.True(backend.LastStatus == 0 && backend.LastFrame.Path == NativeGpuSurfacePath.Gpu &&
                                backend.LastFrame.Approximated + backend.LastFrame.Omitted >= 1 && backend.LastFrame.FirstIssueCommand >= 0 &&
                                backend.LastFrame.FirstIssueReason == 32, $"sombra de 80 px aproximada: {backend.LastFrame}");
                // Una imagen más ancha que una página del atlas (4096 px) cae a la
                // CPU, y el cuadro se pinta igual.
                var wide = new byte[4096 * 4 * 4];
                for (var i = 3; i < wide.Length; i += 4) wide[i] = 255;
                var strip = new RectF(0, 10, 4096, 4);
                backend.Render(new DisplayList([new DrawBackgroundImageCommand("franja", strip, default, default, BackgroundImageSizeKind.Auto,
                    default, default, BackgroundRepeat.NoRepeat, BackgroundRepeat.NoRepeat, 1, new RectF(0, 0, 4096, 4), strip, true,
                    new(new(4096, 4), wide))]), new ColorRgba(1, 1, 1));
                Expect.True(backend.LastStatus == 0 && backend.LastFrame.Path == NativeGpuSurfacePath.Cpu &&
                                backend.LastFrame.Refusal == NativeGpuRefusal.Limit, $"vuelta a la CPU: {backend.LastFrame}");
                backend.Resize(200, 120, 1);
                backend.Render(list, new ColorRgba(1, 1, 1));
                Expect.True(backend.LastStatus == 0 && backend.LastFrame.Path == NativeGpuSurfacePath.Gpu, "tras cambiar de tamaño");
            }
        }
        finally
        {
            DestroyWindow(window);
        }
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateWindowExW(uint exStyle, string className, string windowName, uint style, int x, int y, int width, int height,
        IntPtr parent, IntPtr menu, IntPtr instance, IntPtr param);

    [DllImport("user32.dll")]
    private static extern bool DestroyWindow(IntPtr window);
}
