using System.Reflection;
using System.Runtime.InteropServices;
using AetherUI.Runtime;
using AetherUI.Windows.Hosting;
using AetherUI.Windows.Interop;

namespace AetherUI.Tests;

/// <summary>
/// UI-POST Win32 layer: message-only wake window (adaptation of base/message_loop/message_pump_win.cc:109-144), the replacement-message
/// anti-starvation port (:667-745), failed-post recovery (:132-143 + fallback timer), exception route to the owner's fatal path.
/// No visible window, no renderer, no fonts, no sleeps. Every message loop has a watchdog that posts WM_QUIT(99) to the pumping thread,
/// so a regression fails instead of hanging.
/// </summary>
internal static class Win32DispatcherTests
{
    private const int WatchdogExit = 99;
    private static readonly TimeSpan Deadline = TimeSpan.FromSeconds(60);

    private delegate void TimerProc(nint window, uint message, nuint id, uint time);

    /// <summary>Runs a classic GetMessage loop on this thread until WM_QUIT. Returns the exit code (99 = the watchdog fired).</summary>
    private static int Pump(TimeSpan? deadline = null)
    {
        using var watchdog = new CancellationTokenSource(deadline ?? Deadline);
        var thread = NativeMethods.GetCurrentThreadId();
        using var registration = watchdog.Token.Register(() => NativeMethods.PostThreadMessageW(thread, NativeMethods.WmQuit, WatchdogExit, 0));
        while (true)
        {
            var result = NativeMethods.GetMessageW(out var message, nint.Zero, 0, 0);
            if (result <= 0) return result == 0 ? unchecked((int)message.WParam) : -1;
            _ = NativeMethods.TranslateMessage(ref message);
            _ = NativeMethods.DispatchMessageW(ref message);
        }
    }

    public static void BackgroundPostWakesThePumpAndRunsOnTheOwner()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        using var window = new Win32UiDispatcherWindow(dispatcher, error => throw error);
        var owner = Environment.CurrentManagedThreadId;
        var ranOn = -1;
        Task.Run(() => dispatcher.Post(() => { ranOn = Environment.CurrentManagedThreadId; NativeMethods.PostQuitMessage(0); })).Wait();
        Expect.Equal(0, Pump(), "the watchdog fired: the posted task never ran");
        Expect.Equal(owner, ranOn);
    }

    public static void WorkPostedBeforeTheWindowExistedIsPickedUp()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var ran = false;
        dispatcher.Post(() => { ran = true; NativeMethods.PostQuitMessage(0); });
        using var window = new Win32UiDispatcherWindow(dispatcher, error => throw error);
        Expect.Equal(0, Pump());
        Expect.True(ran);
    }

    public static void ContinuouslyRepostedWorkCannotStarveTimersOrPaint()
    {
        // Measured on the unported design (validator scratch/starve): a self-reposting task delivered 0 WM_TIMER in 2 000 000 iterations,
        // because GetMessage returns posted messages before WM_TIMER/WM_PAINT/input. ProcessPumpReplacementMessage (message_pump_win.cc:667)
        // dispatches one pending message per wake, so the timer is delivered at its first opportunity.
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        using var window = new Win32UiDispatcherWindow(dispatcher, error => throw error);
        var timers = 0;
        var callback = new TimerProc((_, _, _, _) => timers++);
        var timer = NativeMethods.SetTimer(nint.Zero, 0, 1, Marshal.GetFunctionPointerForDelegate(callback));
        Expect.True(timer != 0, "SetTimer failed");
        var iterations = 0;
        void Repost()
        {
            iterations++;
            if (timers > 0 || iterations >= 2_000_000)
            {
                NativeMethods.PostQuitMessage(0);
                return;
            }

            dispatcher.Post(Repost);
        }

        try
        {
            dispatcher.Post(Repost);
            Expect.Equal(0, Pump());
        }
        finally
        {
            _ = NativeMethods.KillTimer(nint.Zero, timer);
            GC.KeepAlive(callback);
        }

        Expect.True(timers > 0, $"the thread timer was starved by the re-posted work ({iterations} iterations)");
    }

    public static void AQuitMessageSeenByTheReplacementStepIsPreserved()
    {
        // message_pump_win.cc:703-718: a peeked WM_QUIT is re-posted for the enclosing loop and no have-work is scheduled behind it.
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        using var window = new Win32UiDispatcherWindow(dispatcher, error => throw error);
        var ran = false;
        dispatcher.Post(() => ran = true);
        NativeMethods.PostQuitMessage(7);
        Expect.Equal(7, Pump(), "the quit code must survive the replacement step");
        Expect.True(ran, "the task still ran");
    }

    public static void WakeDeliveredInsideANestedLoopWaitsForTheOuterTask()
    {
        // A task that pumps a nested loop (modal dialog from a task): the wake arrives inside it, the guard returns at once (no busy
        // re-arm from inside), and the posted work runs after the outer task returns.
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        using var window = new Win32UiDispatcherWindow(dispatcher, error => throw error);
        var order = new List<string>();
        var thread = NativeMethods.GetCurrentThreadId();
        dispatcher.Post(() =>
        {
            order.Add("outer-start");
            Task.Run(() =>
            {
                dispatcher.Post(() => { order.Add("inner"); NativeMethods.PostQuitMessage(0); });
                NativeMethods.PostThreadMessageW(thread, NativeMethods.WmApp + 7, 0, 0);   // ends the nested loop after the wake
            });
            while (true)
            {
                var result = NativeMethods.GetMessageW(out var message, nint.Zero, 0, 0);
                if (result <= 0) break;
                if (message.Window == nint.Zero && message.Value == NativeMethods.WmApp + 7) break;
                _ = NativeMethods.TranslateMessage(ref message);
                _ = NativeMethods.DispatchMessageW(ref message);
            }

            order.Add("outer-end");
        });
        Expect.Equal(0, Pump());
        Expect.Equal("outer-start,outer-end,inner", string.Join(',', order));
    }

    public static void WorkRunsInsideANestedLoopStartedOutsideATask()
    {
        // A modal loop started by a window message (not by a task) keeps delivering posted work: the wake is a window message.
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        using var window = new Win32UiDispatcherWindow(dispatcher, error => throw error);
        var ran = false;
        Task.Run(() => dispatcher.Post(() => ran = true)).Wait();
        using var watchdog = new CancellationTokenSource(Deadline);
        var thread = NativeMethods.GetCurrentThreadId();
        using var registration = watchdog.Token.Register(() => NativeMethods.PostThreadMessageW(thread, NativeMethods.WmApp + 8, 0, 0));
        while (!ran && NativeMethods.GetMessageW(out var message, nint.Zero, 0, 0) > 0)
        {
            if (message.Window == nint.Zero && message.Value == NativeMethods.WmApp + 8) break;
            _ = NativeMethods.TranslateMessage(ref message);
            _ = NativeMethods.DispatchMessageW(ref message);
        }

        Expect.True(ran, "the posted task did not run inside the nested loop");
    }

    public static void ATaskExceptionIsForwardedToTheFaultSinkNotThroughTheNativeFrame()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var faults = new List<Exception>();
        using var window = new Win32UiDispatcherWindow(dispatcher, faults.Add);
        var laterRan = false;
        dispatcher.Post(() => throw new InvalidOperationException("boom"));
        dispatcher.Post(() => { laterRan = true; NativeMethods.PostQuitMessage(0); });
        Expect.Equal(0, Pump(), "the loop must survive and the later item must run");
        Expect.True(laterRan);
        Expect.Equal(1, faults.Count);
        Expect.Equal("boom", faults[0].Message);
    }

    public static void AFailedWakePostIsRecoveredByTheFallbackTimer()
    {
        // Queue-full path (message_pump_win.cc:132-143): the post fails, the dedup flag is reset and a timer on the window drains the queue even
        // though no later post will ever come.
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        using var window = new Win32UiDispatcherWindow(dispatcher, error => throw error);
        var failures = 0;
        var real = window.WakePoster;
        window.WakePoster = hwnd => { failures++; return false; };
        var ran = false;
        Task.Run(() => dispatcher.Post(() => { ran = true; NativeMethods.PostQuitMessage(0); })).Wait();
        Expect.Equal(1, failures);
        Expect.True(window.FallbackTimerArmed, "a failed post must arm the fallback timer");
        window.WakePoster = real;
        Expect.Equal(0, Pump(), "the fallback timer never drained the stranded task");
        Expect.True(ran);
        Expect.False(window.FallbackTimerArmed);
        // The dedup flag was reset, so a later post wakes normally again.
        var again = false;
        Task.Run(() => dispatcher.Post(() => { again = true; NativeMethods.PostQuitMessage(0); })).Wait();
        Expect.Equal(0, Pump());
        Expect.True(again);
    }

    public static void DisposingTheWindowWhileThreadsPostIsSafe()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var window = new Win32UiDispatcherWindow(dispatcher, error => throw error);
        using var stop = new CancellationTokenSource();
        using var started = new CountdownEvent(4);
        var tasks = Enumerable.Range(0, 4).Select(_ => Task.Run(() =>
        {
            started.Signal();
            for (var i = 0; i < 100_000 && !stop.IsCancellationRequested; i++) dispatcher.Post(() => { });
        })).ToArray();
        Expect.True(started.Wait(TimeSpan.FromSeconds(20)));
        window.Dispose();
        dispatcher.Shutdown();
        stop.Cancel();
        Expect.True(Task.WaitAll(tasks, TimeSpan.FromSeconds(60)));
        Expect.True(tasks.All(task => task.IsCompletedSuccessfully), "posting threads must never fault while the window is destroyed");
        Expect.Equal(nint.Zero, window.Handle);
        window.Dispose();                                // idempotent
    }

    public static void NativeWindowRequestRenderFromAnotherThreadHopsToTheOwner()
    {
        // Guard test (not an observed failure): RequestRender touches plain bool fields and _windowHandle, so a call from another thread
        // must not touch them there. No renderer is needed: Create builds the HWND only, it is never shown.
        using var window = new NativeWindow(new UiHostOptions());
        window.Create();
        var flags = BindingFlags.Instance | BindingFlags.NonPublic;
        bool Field(string name) => (bool)typeof(NativeWindow).GetField(name, flags)!.GetValue(window)!;
        typeof(NativeWindow).GetMethod("DisarmRenderTimer", flags)!.Invoke(window, null);
        typeof(NativeWindow).GetField("_renderPending", flags)!.SetValue(window, false);
        typeof(NativeWindow).GetField("_paintInvalidated", flags)!.SetValue(window, false);
        var request = typeof(NativeWindow).GetMethod("RequestRender", flags)!;
        Task.Run(() => request.Invoke(window, null)).Wait();
        Expect.False(Field("_renderPending"), "RequestRender wrote _renderPending on a foreign thread");
        Expect.False(Field("_renderTimerArmed"), "RequestRender armed the timer from a foreign thread");
        Expect.False(Field("_paintInvalidated"));
        window.Dispatcher!.DrainPostedWork();
        Expect.True(Field("_renderPending"), "the hop must request the render on the owner thread");
        Expect.True(Field("_renderTimerArmed"));
    }

    private sealed class ForeignContext : SynchronizationContext
    {
    }

    public static void RunInstallsTheDispatcherContextOnlyWhereNoRealContextExists()
    {
        var original = SynchronizationContext.Current;
        try
        {
            var dispatcher = UiDispatcher.CreateForCurrentThread();
            // null context: installed, then restored to null.
            SynchronizationContext.SetSynchronizationContext(null);
            using (var scope = DispatcherContextScope.Install(dispatcher))
            {
                Expect.True(scope.Installed);
                Expect.True(ReferenceEquals(dispatcher.AsSynchronizationContext(), SynchronizationContext.Current));
            }

            Expect.True(SynchronizationContext.Current is null, "the previous (null) context must be restored");

            // The base SynchronizationContext posts to the pool: replaced, and the same instance comes back.
            var basic = new SynchronizationContext();
            SynchronizationContext.SetSynchronizationContext(basic);
            using (var scope = DispatcherContextScope.Install(dispatcher))
            {
                Expect.True(scope.Installed);
            }

            Expect.True(ReferenceEquals(basic, SynchronizationContext.Current));

            // A real context (WinForms/WPF/test STA) is never overridden.
            var real = new ForeignContext();
            SynchronizationContext.SetSynchronizationContext(real);
            using (var scope = DispatcherContextScope.Install(dispatcher))
            {
                Expect.False(scope.Installed);
                Expect.True(ReferenceEquals(real, SynchronizationContext.Current));
            }

            Expect.True(ReferenceEquals(real, SynchronizationContext.Current));

            // Somebody replaced the context while the scope lived: the scope must not clobber it.
            SynchronizationContext.SetSynchronizationContext(null);
            var other = new ForeignContext();
            using (DispatcherContextScope.Install(dispatcher))
            {
                SynchronizationContext.SetSynchronizationContext(other);
            }

            Expect.True(ReferenceEquals(other, SynchronizationContext.Current));
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(original);
        }
    }

    public static void AwaitStartedInsideTheScopeResumesOnTheDrainingThread()
    {
        var original = SynchronizationContext.Current;
        try
        {
            SynchronizationContext.SetSynchronizationContext(null);
            var dispatcher = UiDispatcher.CreateForCurrentThread();
            using var woke = new ManualResetEventSlim();
            dispatcher.WakeRequested += woke.Set;
            using var gate = new SemaphoreSlim(0);
            var resumedOn = -1;
            Task flow;
            using (DispatcherContextScope.Install(dispatcher))
            {
                async Task Flow()
                {
                    await gate.WaitAsync();
                    resumedOn = Environment.CurrentManagedThreadId;
                }

                flow = Flow();                            // as a component constructor would
            }

            Task.Run(() => gate.Release()).Wait();
            Expect.True(woke.Wait(TimeSpan.FromSeconds(20)));
            Expect.False(flow.IsCompleted);
            dispatcher.DrainPostedWork();
            Expect.True(flow.Wait(TimeSpan.FromSeconds(20)));
            Expect.Equal(Environment.CurrentManagedThreadId, resumedOn);
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(original);
        }
    }
}
