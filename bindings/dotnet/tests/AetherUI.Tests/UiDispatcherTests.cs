using System.Collections.Concurrent;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>
/// UiDispatcher unit tests (UI-POST). The model under test is Chromium's SingleThreadTaskRunner + MessagePumpForUI::ScheduleWork:
/// base/task/task_runner.h:31-32,44-47,63-68, single_thread_task_runner.h:50, message_pump_win.cc:109-144,690-700.
/// No sleeps: foreign threads are joined with Task.Wait or gated on events; every wait has a generous timeout so a regression fails.
/// </summary>
internal static class UiDispatcherTests
{
    private static readonly TimeSpan Timeout = TimeSpan.FromSeconds(20);

    private static int Wakes(UiDispatcher dispatcher, out Func<int> read)
    {
        var count = 0;
        dispatcher.WakeRequested += () => Interlocked.Increment(ref count);
        read = () => Volatile.Read(ref count);
        return 0;
    }

    public static void PostIsFifoAndNeverInline()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var order = new List<string>();
        Expect.True(dispatcher.Post(() => order.Add("a")));
        Expect.True(dispatcher.Post(() => order.Add("b")));
        Expect.Equal(0, order.Count, "Post must not run inline on the owner thread (task_runner.h:31-32)");
        dispatcher.DrainPostedWork();
        Expect.Equal("a,b", string.Join(',', order));
    }

    public static void PostersKeepTheirOwnOrderAcrossThreads()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        const int threads = 8, perThread = 500;
        var seen = new ConcurrentDictionary<int, List<int>>();
        var tasks = Enumerable.Range(0, threads).Select(thread => Task.Run(() =>
        {
            for (var i = 0; i < perThread; i++)
            {
                var n = i;
                dispatcher.Post(() => seen.GetOrAdd(thread, _ => []).Add(n));
            }
        })).ToArray();
        Expect.True(Task.WaitAll(tasks, Timeout));
        dispatcher.DrainPostedWork();
        Expect.Equal(threads, seen.Count);
        foreach (var list in seen.Values)
            Expect.True(list.SequenceEqual(Enumerable.Range(0, perThread)), "a thread's posts must run in its own order");
    }

    public static void InvokeAsyncIsInlineOnTheOwnerAndQueuedElsewhere()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var owner = Environment.CurrentManagedThreadId;
        var inline = dispatcher.InvokeAsync(() => Environment.CurrentManagedThreadId);
        Expect.True(inline.IsCompletedSuccessfully);
        Expect.Equal(owner, inline.Result);
        var faulted = dispatcher.InvokeAsync<int>(() => throw new FormatException("x"));
        Expect.True(faulted.IsFaulted);
        Expect.True(faulted.Exception!.InnerException is FormatException);

        Task<int> remote = null!;
        Task.Run(() => { remote = dispatcher.InvokeAsync(() => Environment.CurrentManagedThreadId); }).Wait();
        Expect.False(remote.IsCompleted, "off-thread InvokeAsync must wait for the owner thread");
        dispatcher.DrainPostedWork();
        Expect.True(remote.Wait(Timeout));
        Expect.Equal(owner, remote.Result);

        var posted = dispatcher.PostAsync(() => { });
        Expect.False(posted.IsCompleted, "PostAsync never completes inline, even on the owner thread");
        dispatcher.DrainPostedWork();
        Expect.True(posted.IsCompletedSuccessfully);
    }

    public static void WakeIsDeduplicatedAndClearedBeforeDequeue()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        Wakes(dispatcher, out var wakes);
        dispatcher.Post(() => { });
        dispatcher.Post(() => { });
        dispatcher.Post(() => { });
        Expect.Equal(1, wakes(), "0-to-1 dedup (message_pump_win.cc:121-125)");
        // A post issued by a running task must raise a NEW wake: the flag was cleared before the batch was dequeued (:690-700).
        dispatcher.Post(() => dispatcher.Post(() => { }));
        dispatcher.DrainPostedWork();
        Expect.Equal(2, wakes(), "a post during the drain must re-arm the wake");
        dispatcher.DrainPostedWork();
        Expect.False(dispatcher.HasPendingWork);
        dispatcher.Post(() => { });
        Expect.Equal(3, wakes(), "after a drain the next post wakes again");
    }

    public static void FailedWakeResetsTheDedupFlag()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        Wakes(dispatcher, out var wakes);
        dispatcher.Post(() => { });
        Expect.Equal(1, wakes());
        dispatcher.NotifyWakeFailed();                       // message_pump_win.cc:132-143
        dispatcher.Post(() => { });
        Expect.Equal(2, wakes(), "after a failed wake the next post must retry");
    }

    public static void ThrowingWakeSubscriberDoesNotStrandWork()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var attempts = 0;
        dispatcher.WakeRequested += () =>
        {
            if (attempts++ == 0) throw new InvalidOperationException("subscriber");
        };
        Expect.Throws<InvalidOperationException>(() => dispatcher.Post(() => { }));
        Expect.True(dispatcher.HasPendingWork, "the item stays queued");
        dispatcher.Post(() => { });
        Expect.Equal(2, attempts, "the flag was reset, so the next post raises the wake again");
    }

    public static void DrainBatchIsBoundedToTheEntrySnapshot()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        Wakes(dispatcher, out var wakes);
        var generations = new List<int>();
        void Step(int generation)
        {
            generations.Add(generation);
            if (generation < 3) dispatcher.Post(() => Step(generation + 1));
        }

        dispatcher.Post(() => Step(1));
        dispatcher.DrainPostedWork();
        Expect.Equal("1", string.Join(',', generations));
        Expect.Equal(2, wakes(), "the re-posting task re-armed the wake");
        dispatcher.DrainPostedWork();
        Expect.Equal("1,2", string.Join(',', generations));
        dispatcher.DrainPostedWork();
        Expect.Equal("1,2,3", string.Join(',', generations));
        Expect.False(dispatcher.HasPendingWork);
    }

    public static void NestedDrainIsGuardedAndDoesNotRearmFromInside()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        Wakes(dispatcher, out var wakes);
        var order = new List<string>();
        dispatcher.Post(() =>
        {
            order.Add("outer");
            dispatcher.DrainPostedWork();                    // nested pump (modal dialog analogue): guard returns at once
            order.Add("outer-after-nested");
        });
        dispatcher.Post(() => order.Add("second"));
        dispatcher.DrainPostedWork();
        Expect.Equal("outer,outer-after-nested,second", string.Join(',', order));
        Expect.False(dispatcher.HasPendingWork);
        var before = wakes();
        dispatcher.Post(() => { });
        Expect.Equal(before + 1, wakes(), "the flag swallowed by the nested call is reset when the outer drain ends");

        // Work posted from the task that then pumps nested must still get a wake once the outer task returned.
        var d2 = UiDispatcher.CreateForCurrentThread();
        Wakes(d2, out var wakes2);
        var ran = false;
        d2.Post(() =>
        {
            d2.Post(() => ran = true);
            d2.DrainPostedWork();                            // swallowed
            Expect.False(ran, "the nested drain must not run the item");
        });
        d2.DrainPostedWork();
        Expect.False(ran);
        Expect.True(wakes2() >= 2, "re-armed after the outer task returned");
        d2.DrainPostedWork();
        Expect.True(ran);
    }

    public static void ExceptionsAreIsolatedAndSurfaceFromTheDrain()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var ran = new List<string>();
        var task = dispatcher.PostAsync(() => throw new FormatException("async"));
        dispatcher.Post(() => throw new InvalidOperationException("first"));
        dispatcher.Post(() => ran.Add("after"));
        var thrown = Expect.Throws<InvalidOperationException>(dispatcher.DrainPostedWork);
        Expect.Equal("first", thrown.Message);
        Expect.Equal("after", string.Join(',', ran), "the rest of the batch ran");
        Expect.True(task.IsFaulted && task.Exception!.InnerException is FormatException, "PostAsync faults its task");

        dispatcher.Post(() => throw new InvalidOperationException("one"));
        dispatcher.Post(() => throw new FormatException("two"));
        var aggregate = Expect.Throws<AggregateException>(dispatcher.DrainPostedWork);
        Expect.Equal(2, aggregate.InnerExceptions.Count);
    }

    public static void ShutdownDiscardsPendingAndCancelsAwaiters()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var ran = false;
        Expect.True(dispatcher.Post(() => ran = true));
        var pending = dispatcher.PostAsync(() => ran = true);
        dispatcher.Shutdown();
        dispatcher.Shutdown();
        Expect.True(pending.IsCanceled, "unrun PostAsync work is canceled");
        Expect.False(dispatcher.Post(() => ran = true), "Post after shutdown returns false (task_runner.h:63-68)");
        var late = dispatcher.PostAsync(() => ran = true);
        Expect.True(late.IsFaulted && late.Exception!.InnerException is ObjectDisposedException);
        Expect.True(dispatcher.InvokeAsync(() => 1).IsFaulted, "owner-thread InvokeAsync after shutdown faults too");
        dispatcher.DrainPostedWork();
        Expect.False(ran, "discarded work never runs");
        Expect.True(dispatcher.IsShutdown);
    }

    public static void OwnerThreadIsEnforcedWhereItMatters()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        Expect.True(dispatcher.CheckAccess());
        Expect.False(Task.Run(dispatcher.CheckAccess).Result);
        var verify = Task.Run(() => { try { dispatcher.VerifyAccess(); return null; } catch (Exception e) { return e; } }).Result;
        Expect.True(verify is InvalidOperationException);
        var drain = Task.Run(() => { try { dispatcher.DrainPostedWork(); return null; } catch (Exception e) { return e; } }).Result;
        Expect.True(drain is InvalidOperationException, "draining from a foreign thread would run UI work on it");
    }

    public static void SynchronizationContextPostsToTheDispatcher()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var owner = Environment.CurrentManagedThreadId;
        var context = dispatcher.AsSynchronizationContext();
        Expect.True(ReferenceEquals(context, dispatcher.AsSynchronizationContext()));
        var ranOn = new ConcurrentQueue<int>();
        Task.Run(() => context.Post(_ => ranOn.Enqueue(Environment.CurrentManagedThreadId), null)).Wait();
        Expect.Equal(0, ranOn.Count);
        dispatcher.DrainPostedWork();
        Expect.Equal(owner, ranOn.Single());
        var sent = false;
        context.Send(_ => sent = true, null);
        Expect.True(sent, "Send on the owner thread is inline");
        var send = Task.Run(() => { try { context.Send(_ => { }, null); return null; } catch (Exception e) { return e; } }).Result;
        Expect.True(send is NotSupportedException, "blocking Send from another thread is rejected in v1");
    }

    public static void AwaitContinuationResumesOnlyWhenTheOwnerDrains()
    {
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        var owner = Environment.CurrentManagedThreadId;
        using var woke = new ManualResetEventSlim();
        dispatcher.WakeRequested += woke.Set;
        using var gate = new SemaphoreSlim(0);
        var resumedOn = -1;
        var previous = SynchronizationContext.Current;
        Task flow;
        SynchronizationContext.SetSynchronizationContext(dispatcher.AsSynchronizationContext());
        try
        {
            async Task Flow()
            {
                await gate.WaitAsync();                      // completes on a pool thread
                resumedOn = Environment.CurrentManagedThreadId;
            }

            flow = Flow();
        }
        finally
        {
            SynchronizationContext.SetSynchronizationContext(previous);
        }

        Task.Run(() => gate.Release()).Wait();
        Expect.True(woke.Wait(Timeout), "the continuation must have been posted to the dispatcher");
        Expect.False(flow.IsCompleted, "the continuation must not run before the owner drains");
        dispatcher.DrainPostedWork();
        Expect.True(flow.Wait(Timeout));
        Expect.Equal(owner, resumedOn);
    }
}
