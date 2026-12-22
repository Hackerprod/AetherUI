using AetherUI.Rendering;
using AetherUI.Runtime;
using AetherUI.Windows.Graphics;

namespace AetherUI.Windows.Hosting;

/// <summary>Entry point for running an AetherUI component in a native Win32 window.</summary>
public static class WindowsUiApplication
{
    public static int Run<TComponent>(UiHostOptions? options = null)
        where TComponent : UiComponent, new() =>
        Run(static () => new TComponent(), options);

    public static int Run(Func<UiComponent> componentFactory, UiHostOptions? options = null) =>
        Run(componentFactory, options, renderModule: null);

    /// <summary>
    /// Como <see cref="Run(Func{UiComponent}, UiHostOptions?)"/>, con el módulo de pintado elegido, por ejemplo
    /// <see cref="WindowsNativeGpuRenderModule"/>. Null: <see cref="WindowsDirect2DRenderModule"/>.
    /// </summary>
    public static int Run(Func<UiComponent> componentFactory, UiHostOptions? options, IRenderModule<WindowsRenderTarget>? renderModule)
    {
        ArgumentNullException.ThrowIfNull(componentFactory);
        if (!OperatingSystem.IsWindows())
        {
            throw new PlatformNotSupportedException("AetherUI.Windows requiere Windows 10 o posterior.");
        }

        using var window = new NativeWindow(options ?? new UiHostOptions(), renderModule);
        // The dispatcher (and its wake window) must exist BEFORE the factory runs so `await` started in the component constructor
        // already captures the UI context.
        using var contextScope = DispatcherContextScope.Install(window.EnsureDispatcher());
        var component = componentFactory() ?? throw new InvalidOperationException("La fábrica devolvió un componente nulo.");
        var ownershipTransferred = false;
        try
        {
            window.Create();
            ownershipTransferred = true;
            window.Attach(component);
            window.Show();
            return window.RunMessageLoop();
        }
        catch
        {
            // Attach takes ownership at entry and disposes the component if initialization fails.
            if (!ownershipTransferred)
            {
                component.Dispose();
            }

            throw;
        }
    }
}

/// <summary>
/// Installs the UI dispatcher as <see cref="SynchronizationContext.Current"/> for the duration of <see cref="WindowsUiApplication.Run"/>
/// so `await` continuations started on the UI thread resume there, and restores the previous context. Host-own (Blink/Chromium has no
/// .NET analogue; the Chromium spelling is <c>SingleThreadTaskRunner::GetCurrentDefault</c>, single_thread_task_runner.h:67).
/// Never overrides a real context the embedder already has (WinForms/WPF): only a null context or the base pool-posting
/// <see cref="SynchronizationContext"/> is replaced. Behaviour change for component code: continuations now run only when the loop drains
/// the dispatcher; code that blocks the UI thread on `.Result`/`.Wait()` of an awaited task can now deadlock where it used to resume on the pool.
/// </summary>
internal readonly struct DispatcherContextScope : IDisposable
{
    private readonly SynchronizationContext? _previous;
    private readonly SynchronizationContext? _installed;

    private DispatcherContextScope(SynchronizationContext? previous, SynchronizationContext? installed)
    {
        _previous = previous;
        _installed = installed;
    }

    public bool Installed => _installed is not null;

    public static DispatcherContextScope Install(UiDispatcher dispatcher)
    {
        var current = SynchronizationContext.Current;
        if (current is not null && current.GetType() != typeof(SynchronizationContext))
        {
            return new DispatcherContextScope(current, null);
        }

        var context = dispatcher.AsSynchronizationContext();
        SynchronizationContext.SetSynchronizationContext(context);
        return new DispatcherContextScope(current, context);
    }

    public void Dispose()
    {
        // Restore only what this scope installed, and only if nobody replaced it meanwhile.
        if (_installed is not null && ReferenceEquals(SynchronizationContext.Current, _installed))
        {
            SynchronizationContext.SetSynchronizationContext(_previous);
        }
    }
}
