using AetherUI.Events;

namespace AetherUI.Runtime;

/// <summary>
/// Base type generated for every .cshtml view. Component state remains alive between renders.
/// </summary>
public abstract class UiComponent : IDisposable
{
    private readonly Dictionary<string, UiEventHandler> _events = new(StringComparer.Ordinal);
    private long _nextEventId;
    private volatile bool _disposed;
    private volatile UiDispatcher? _dispatcher;

    public event EventHandler? Invalidated;

    public string RenderMarkup()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        _events.Clear();
        _nextEventId = 0;
        var writer = new MarkupWriter(this);
        BuildRenderTree(writer);
        return writer.ToString();
    }

    protected abstract void BuildRenderTree(MarkupWriter writer);

    /// <summary>
    /// Requests a re-render. Callable from ANY thread (UI-POST): on the UI thread it invalidates synchronously as before; from another
    /// thread the host marshals the invalidation to the UI thread (coalesced: any number of calls between two drains produce one
    /// invalidation) and never touches document state on the calling thread. After the component is disposed a call from another
    /// thread is a silent no-op (it races shutdown by nature); on the UI thread it still throws <see cref="ObjectDisposedException"/>.
    /// <para>
    /// Lock contract: <see cref="BuildRenderTree"/> always runs on the UI thread. State that a background thread mutates (and then
    /// reports with this method) must be guarded by the same lock inside <see cref="BuildRenderTree"/>, or be mutated through
    /// <c>AetherDispatcher.InvokeAsync</c> so only the UI thread ever touches it. This method never waits for the UI thread, so calling it
    /// while holding that lock cannot deadlock.
    /// </para>
    /// </summary>
    protected void StateHasChanged()
    {
        if (_disposed)
        {
            if (_dispatcher is { } attached && !attached.CheckAccess()) return;
            ObjectDisposedException.ThrowIf(true, this);
        }

        Invalidated?.Invoke(this, EventArgs.Empty);
    }

    /// <summary>
    /// The dispatcher of the host this component is attached to: <c>Post</c>/<c>InvokeAsync</c>/<c>CheckAccess</c> to reach UI-thread
    /// state from background work. The name is deliberately prefixed: this base class is the parent of every generated component and a
    /// plain <c>Dispatcher</c>, <c>InvokeAsync</c> or <c>CheckAccess</c> member would collide with (and be hidden by) client members.
    /// Throws <see cref="InvalidOperationException"/> before a host attached the component.
    /// </summary>
    protected UiDispatcher AetherDispatcher =>
        _dispatcher ?? throw new InvalidOperationException("The component is not attached to a UiDocumentHost yet, so it has no UI thread to marshal to.");

    internal void AttachDispatcher(UiDispatcher dispatcher) => _dispatcher = dispatcher;

    internal string RegisterEvent(UiEventHandler handler)
    {
        var token = $"aether:{_nextEventId++:x}";
        _events.Add(token, handler);
        return token;
    }

    internal bool TryGetEventHandler(string token, out UiEventHandler handler) =>
        _events.TryGetValue(token, out handler!);

    protected virtual void Dispose(bool disposing)
    {
        if (!disposing || _disposed)
        {
            return;
        }

        _events.Clear();
        _disposed = true;
    }

    public void Dispose()
    {
        Dispose(true);
        GC.SuppressFinalize(this);
    }
}
