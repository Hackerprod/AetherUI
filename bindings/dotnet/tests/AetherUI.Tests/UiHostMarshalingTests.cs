using System.Collections.Concurrent;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>
/// UI-POST: cross-thread invalidation (StateHasChanged / image loader events from a foreign thread) must never touch host state
/// on that thread. Blink model: document state is main-thread-only (core/dom/document.cc:456 DCHECK(IsMainThread())), other
/// threads reach it through PostCrossThreadTask (platform/scheduler/public/post_cross_thread_task.h:19-23). Tests use no sleeps,
/// no real fonts; threads are joined through Task.Wait or gated by SemaphoreSlim/ManualResetEventSlim.
/// </summary>
internal static class UiHostMarshalingTests
{
    private sealed class CounterComponent : UiComponent
    {
        public int N;
        // true: the next BuildRenderTree runs a background StateHasChanged after reading N (UI thread blocked, so the
        // foreign call lands exactly between RenderMarkup() and the dirty-flag clear: UiDocumentHost.cs:311 .. :370).
        public bool BumpDuringNextBuild;

        public UiDispatcher Dispatcher => AetherDispatcher;
        public void BumpOnThisThread() => StateHasChanged();

        public void Bump()
        {
            Interlocked.Increment(ref N);
            StateHasChanged();
        }

        protected override void BuildRenderTree(MarkupWriter writer)
        {
            var seen = Volatile.Read(ref N);
            if (BumpDuringNextBuild)
            {
                BumpDuringNextBuild = false;
                Task.Run(Bump).Wait();
            }

            writer.WriteLiteral($"<body><p id='n'>{seen}</p></body>");
        }
    }

    private sealed class NullRenderer : IRenderBackend
    {
        public void Resize(int pixelWidth, int pixelHeight, float dpiScale) { }
        public void Render(DisplayList displayList, ColorRgba clearColor) { }
        public void Dispose() { }
    }

    private sealed class StubImages : IImageResourceResolver
    {
        public event EventHandler<ImageResourceChangedEventArgs>? Changed;
        public void Request(string source) { }
        public bool TryGetDimensions(string source, out ImageDimensions dimensions) { dimensions = default; return false; }
        public bool TryGetResource(string source, out ImageResourceResult resource) { resource = null!; return false; }
        public void RaiseChanged() => Changed?.Invoke(this, new("a.png", ImageResourceState.Ready, null));
    }

    private static UiDocumentHost Create(UiComponent component, UiHostOptions? options = null)
    {
        var host = new UiDocumentHost(component, new ApproximateTextMeasurer(), new NullRenderer(), options ?? new UiHostOptions());
        host.SetViewport(200, 100, 1);
        host.Render();
        return host;
    }

    private static string Shown(UiDocumentHost host) => host.Document!.GetElementById("n")!.TextContent;

    /// <summary>
    /// Red on 004b672: UiDocumentHost.cs:414-419 + UiDocumentHost.Render.cs:137 raise RenderRequested synchronously on the
    /// calling pool thread and write _markupDirty/_invalidation there.
    /// </summary>
    public static void BackgroundStateHasChangedDoesNotRaiseRenderRequestedOffThread()
    {
        var owner = Environment.CurrentManagedThreadId;
        var component = new CounterComponent();
        using var host = Create(component);
        var raisedOn = new ConcurrentQueue<int>();
        host.RenderRequested += (_, _) => raisedOn.Enqueue(Environment.CurrentManagedThreadId);
        Task.Run(component.Bump).Wait();
        Expect.True(raisedOn.All(thread => thread == owner), "RenderRequested was raised on a foreign thread");
        Expect.True(host.NeedsRender, "a queued cross-thread invalidation must be visible to NeedsRender pollers");
    }

    /// <summary>
    /// Red on 004b672: the foreign StateHasChanged between RenderMarkup() (UiDocumentHost.cs:311) and the flag clear (:370) is
    /// overwritten (NeedsRender false, second Render does not rebuild). Deterministic: the UI thread blocks inside BuildRenderTree.
    /// After the fix the invalidation is queued (NeedsRender accounts for it) and the next Render shows it.
    /// </summary>
    public static void LostUpdateWindowInsideBuildRenderTreeIsClosed()
    {
        var component = new CounterComponent();
        using var host = Create(component);
        Expect.Equal("0", Shown(host));
        component.BumpDuringNextBuild = true;
        component.Bump();                       // UI thread: marks dirty (N=1), the build below then bumps again (N=2) from a pool thread
        // The synchronous UI-thread call above already made markup dirty; the build reads N=1 then a pool thread sets N=2.
        host.Render();
        Expect.Equal("1", Shown(host));
        Expect.True(host.NeedsRender, "the invalidation that arrived while building must survive the frame");
        host.Render();
        Expect.Equal("2", Shown(host));
    }

    /// <summary>
    /// Red on 004b672: ImageResources.cs:83-95 raises Changed from the loader continuation and OnImageResourceChanged
    /// (UiDocumentHost.Render.cs:139-147) only marshals when a SynchronizationContext was captured.
    /// </summary>
    public static void ImageChangedFromLoaderThreadIsNotHandledOffThread()
    {
        var owner = Environment.CurrentManagedThreadId;
        var images = new StubImages();
        var component = new CounterComponent();
        using var host = Create(component, new UiHostOptions { ImageResolver = images });
        var raisedOn = new ConcurrentQueue<int>();
        host.RenderRequested += (_, _) => raisedOn.Enqueue(Environment.CurrentManagedThreadId);
        Task.Run(images.RaiseChanged).Wait();
        Expect.True(raisedOn.All(thread => thread == owner), "image Changed invalidated the host on the loader thread");
        Expect.True(host.NeedsRender);
    }

    private sealed class RecordingContext : SynchronizationContext
    {
        public readonly ConcurrentQueue<(SendOrPostCallback Callback, object? State)> Posts = new();
        public override void Post(SendOrPostCallback d, object? state) => Posts.Enqueue((d, state));
    }

    public static void BackgroundInvalidationAppliesOnTheOwnerAfterTheDrain()
    {
        var owner = Environment.CurrentManagedThreadId;
        var component = new CounterComponent();
        using var host = Create(component);
        var raisedOn = new ConcurrentQueue<int>();
        host.RenderRequested += (_, _) => raisedOn.Enqueue(Environment.CurrentManagedThreadId);
        Task.Run(component.Bump).Wait();
        Expect.Equal(0, raisedOn.Count, "nothing is applied before the owner drains");
        host.Dispatcher.DrainPostedWork();
        Expect.Equal(1, raisedOn.Count);
        Expect.Equal(owner, raisedOn.Single());
        host.Render();
        Expect.Equal("1", Shown(host));
        Expect.False(host.NeedsRender);
    }

    public static void ManyBackgroundInvalidationsCoalesceToOneRenderRequest()
    {
        var component = new CounterComponent();
        using var host = Create(component);
        var requests = 0;
        host.RenderRequested += (_, _) => requests++;
        var tasks = Enumerable.Range(0, 8).Select(_ => Task.Run(() => { for (var i = 0; i < 125; i++) component.Bump(); })).ToArray();
        Expect.True(Task.WaitAll(tasks, TimeSpan.FromSeconds(30)));
        host.Dispatcher.DrainPostedWork();
        Expect.Equal(1, requests, "1000 foreign invalidations between two drains are one invalidation");
        host.Render();
        Expect.Equal("1000", Shown(host));
    }

    public static void PostedWorkAndInvalidationKeepTheirOrder()
    {
        var component = new CounterComponent();
        using var host = Create(component);
        var order = new ConcurrentQueue<string>();
        host.RenderRequested += (_, _) => order.Enqueue("invalidated");
        Task.Run(() =>
        {
            host.Dispatcher.Post(() => order.Enqueue("A"));
            component.Bump();
            host.Dispatcher.Post(() => order.Enqueue("B"));
        }).Wait();
        host.Dispatcher.DrainPostedWork();
        Expect.Equal("A,invalidated,B", string.Join(',', order));
    }

    public static void RenderFoldsInAQueuedInvalidationWithoutAPump()
    {
        var component = new CounterComponent();
        using var host = Create(component);
        var requests = 0;
        host.RenderRequested += (_, _) => requests++;
        Task.Run(component.Bump).Wait();
        Expect.True(host.NeedsRender, "pollers see the queued invalidation");
        host.Render();                                  // no DrainPostedWork: a polling embedder (headless tools, Linux) still converges
        Expect.Equal("1", Shown(host));
        Expect.False(host.NeedsRender);
        var afterRender = requests;
        host.Dispatcher.DrainPostedWork();              // the queued item finds nothing left to apply
        Expect.Equal(afterRender, requests, $"applied by Render itself: the stale queued item must not request another frame (after render {afterRender})");
        Expect.False(host.NeedsRender);
    }

    public static void ImageChangedFromLoaderThreadIsMarshaledToTheOwner()
    {
        var owner = Environment.CurrentManagedThreadId;
        var images = new StubImages();
        using var host = Create(new CounterComponent(), new UiHostOptions { ImageResolver = images });
        var raisedOn = new ConcurrentQueue<int>();
        host.RenderRequested += (_, _) => raisedOn.Enqueue(Environment.CurrentManagedThreadId);
        Task.Run(images.RaiseChanged).Wait();
        Expect.Equal(0, raisedOn.Count);
        host.Dispatcher.DrainPostedWork();
        Expect.Equal(owner, raisedOn.Single());
        Expect.True(host.NeedsRender);
    }

    public static void DisposeClosesTheDispatcherAndLateCallsAreHarmless()
    {
        var component = new CounterComponent();
        var host = Create(component);
        var requests = 0;
        host.RenderRequested += (_, _) => requests++;
        var dispatcher = host.Dispatcher;
        var pending = dispatcher.PostAsync(() => { });
        host.Dispose();
        Expect.True(dispatcher.IsShutdown, "a host-owned dispatcher is shut down on Dispose");
        Expect.True(pending.IsCanceled);
        Expect.False(dispatcher.Post(() => { }));
        Task.Run(component.Bump).Wait();                // foreign StateHasChanged after dispose: silent no-op
        Expect.Equal(0, requests);
        Expect.Throws<ObjectDisposedException>(component.BumpOnThisThread);   // owner thread: still a programmer error
    }

    public static void DisposeWhileAForeignThreadIsInsideStateHasChanged()
    {
        // Deterministic: the foreign thread is parked inside Invalidated (ahead of the host handler) while the owner disposes.
        var component = new CounterComponent();
        using var entered = new ManualResetEventSlim();
        using var release = new ManualResetEventSlim();
        component.Invalidated += (_, _) => { entered.Set(); release.Wait(TimeSpan.FromSeconds(20)); };
        var host = Create(component);
        var requests = 0;
        host.RenderRequested += (_, _) => requests++;
        var foreign = Task.Run(component.Bump);
        Expect.True(entered.Wait(TimeSpan.FromSeconds(20)));
        host.Dispose();
        release.Set();
        Expect.True(foreign.Wait(TimeSpan.FromSeconds(20)));
        Expect.True(foreign.IsCompletedSuccessfully, "the foreign thread must not fault on a disposed host");
        Expect.Equal(0, requests);
    }

    public static void DisposeWhileThreadsHammerStateHasChanged()
    {
        // Stress (timing dependent by nature, not a regression gate): bounded loops, joined with a timeout.
        var component = new CounterComponent();
        var host = Create(component);
        using var stop = new CancellationTokenSource();
        using var started = new CountdownEvent(8);
        var tasks = Enumerable.Range(0, 8).Select(_ => Task.Run(() =>
        {
            started.Signal();
            for (var i = 0; i < 200_000 && !stop.IsCancellationRequested; i++) component.Bump();
        })).ToArray();
        Expect.True(started.Wait(TimeSpan.FromSeconds(20)));
        host.Dispatcher.DrainPostedWork();
        host.Dispose();
        stop.Cancel();
        Expect.True(Task.WaitAll(tasks, TimeSpan.FromSeconds(60)), "hammer threads must finish");
        Expect.True(tasks.All(task => task.IsCompletedSuccessfully), "no thread may fault while the host disposes");
    }

    public static void ExplicitDispatcherMustBelongToTheConstructingThread()
    {
        UiDispatcher foreign = null!;
        Task.Run(() => foreign = UiDispatcher.CreateForCurrentThread()).Wait();
        Expect.Throws<InvalidOperationException>(() =>
            new UiDocumentHost(new CounterComponent(), new ApproximateTextMeasurer(), new NullRenderer(), new UiHostOptions(), foreign));
        var mine = UiDispatcher.CreateForCurrentThread();
        var host = new UiDocumentHost(new CounterComponent(), new ApproximateTextMeasurer(), new NullRenderer(), new UiHostOptions(), mine);
        Expect.True(ReferenceEquals(mine, host.Dispatcher));
        host.Dispose();
        Expect.False(mine.IsShutdown, "a dispatcher the host did not create is shut down by its creator");
    }

    public static void WakeWiringPrecedence()
    {
        var previous = SynchronizationContext.Current;
        try
        {
            // (2) a real UI context: the owned dispatcher posts its wake to it, once per 0-to-1 transition.
            var ui = new RecordingContext();
            SynchronizationContext.SetSynchronizationContext(ui);
            var component = new CounterComponent();
            using (var host = Create(component))
            {
                Task.Run(component.Bump).Wait();
                Task.Run(component.Bump).Wait();
                Expect.Equal(1, ui.Posts.Count, "one wake for two coalesced invalidations");
                var (callback, state) = ui.Posts.Single();
                callback(state);                        // what the UI thread's loop does
                Expect.True(host.NeedsRender);
                host.Render();
                Expect.Equal("2", Shown(host));
            }

            // (3) the base SynchronizationContext posts to the pool: never wired (it would drain on the wrong thread).
            SynchronizationContext.SetSynchronizationContext(new SynchronizationContext());
            using (var host = Create(new CounterComponent())) { Task.Run(() => host.Document!.ToString()).Wait(); }

            // (1) the dispatcher's own context: adopted, never wired back onto itself (wake -> sc.Post(drain) -> Post -> wake).
            var dispatcher = UiDispatcher.CreateForCurrentThread();
            var wakes = 0;
            dispatcher.WakeRequested += () => Interlocked.Increment(ref wakes);
            SynchronizationContext.SetSynchronizationContext(dispatcher.AsSynchronizationContext());
            var component3 = new CounterComponent();
            using (var host = Create(component3))
            {
                Expect.True(ReferenceEquals(dispatcher, host.Dispatcher));
                Task.Run(component3.Bump).Wait();
                Expect.Equal(1, wakes);
                dispatcher.DrainPostedWork();
                Expect.Equal(1, wakes, "draining must not wake itself");
                Expect.True(host.NeedsRender);
            }

            Expect.False(dispatcher.IsShutdown, "an adopted dispatcher is not the host's to shut down");
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(previous);
        }
    }

    public static void ComponentDispatcherAccessor()
    {
        var component = new CounterComponent();
        Expect.Throws<InvalidOperationException>(() => _ = component.Dispatcher);
        using var host = Create(component);
        Expect.True(ReferenceEquals(host.Dispatcher, component.Dispatcher));
    }
}
