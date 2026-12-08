using System.ComponentModel;
using System.Runtime.ExceptionServices;

namespace AetherUI.Runtime;

/// <summary>
/// Single-thread task runner bound to the thread that created it (the UI/owner thread). It is how any other thread reaches
/// document state: all DOM/style/layout/native-engine state is owner-thread-only and foreign threads post work instead of touching it.
/// <para>
/// Chromium/Blink reference. Faithful: <c>base/task/task_runner.h:31-32</c> (PostTask never runs the task synchronously, not even
/// on the owning thread: <see cref="Post"/> always enqueues), <c>:44-47</c> (every method is safe on any thread),
/// <c>:63-68</c> (returns false when the task will definitely never run: after <see cref="Shutdown"/>);
/// <c>base/task/single_thread_task_runner.h:50</c> (<c>BelongsToCurrentThread</c> = <see cref="CheckAccess"/>);
/// <c>third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h:19-23</c> (the sanctioned way for another thread to
/// reach main-thread state); <c>base/message_loop/message_pump_win.cc:109-144</c> ScheduleWork (the only method callable off the bound
/// thread; deduplicated by an atomic flag, <see cref="WakeRequested"/>; the flag is reset when the platform could not deliver the wake,
/// <c>:132-143</c>) and <c>:690-700</c> (the flag is cleared BEFORE work is dequeued so a post racing the drain re-arms the wake).
/// Host-own (no Blink equivalent): one FIFO queue at one priority (Blink's per-TaskType queues, priorities, throttling and delayed
/// tasks exist for page-lifecycle policy this host does not have); <see cref="InvokeAsync{T}"/>/<see cref="PostAsync"/> task
/// completion contract (.NET idiom); batch bounded by the queue length snapshotted at entry (Chromium bounds by work_batch_size /
/// duration in <c>sequence_manager/thread_controller_with_message_pump_impl.cc:157-160,417-423</c>).
/// </para>
/// </summary>
public sealed class UiDispatcher
{
    private abstract class WorkItem
    {
        public abstract void Run();
        public abstract void Cancel();
    }

    private sealed class ActionItem(Action action) : WorkItem
    {
        public override void Run() => action();
        public override void Cancel() { }
    }

    private sealed class TaskItem<T>(Func<T> func) : WorkItem
    {
        private readonly TaskCompletionSource<T> _completion = new(TaskCreationOptions.RunContinuationsAsynchronously);
        public Task<T> Task => _completion.Task;

        public override void Run()
        {
            try { _completion.TrySetResult(func()); }
            catch (Exception exception) { _completion.TrySetException(exception); }
        }

        public override void Cancel() => _completion.TrySetCanceled();
    }

    private readonly object _gate = new();
    private readonly Queue<WorkItem> _queue = new();
    private readonly int _ownerThreadId = Environment.CurrentManagedThreadId;
    private readonly UiSynchronizationContext _synchronizationContext;
    private bool _closed;
    // 1 while a wake has been requested and not yet consumed (message_pump_win.cc native_msg_scheduled_).
    private int _wakePending;
    // Owner thread only.
    private bool _draining;
    private bool _wakeSwallowedWhileDraining;

    private UiDispatcher()
    {
        _synchronizationContext = new UiSynchronizationContext(this);
    }

    /// <summary>
    /// Creates a dispatcher bound to the calling thread. There is deliberately no public constructor: a dispatcher created on the
    /// wrong thread would silently break the native engine's thread affinity.
    /// </summary>
    public static UiDispatcher CreateForCurrentThread() => new();

    /// <summary>True when the caller is on the owner thread (<c>SingleThreadTaskRunner::BelongsToCurrentThread</c>).</summary>
    public bool CheckAccess() => Environment.CurrentManagedThreadId == _ownerThreadId;

    /// <summary>Throws <see cref="InvalidOperationException"/> when called from a thread other than the owner.</summary>
    public void VerifyAccess()
    {
        if (!CheckAccess())
        {
            throw new InvalidOperationException(
                $"This member must be called on the UI thread that created the dispatcher (managed thread {_ownerThreadId}); " +
                $"the caller is on thread {Environment.CurrentManagedThreadId}. Use Post/InvokeAsync to reach it.");
        }
    }

    /// <summary>True once <see cref="Shutdown"/> ran: posted work will never run.</summary>
    public bool IsShutdown
    {
        get { lock (_gate) return _closed; }
    }

    /// <summary>True when queued work exists (a snapshot, racy by nature).</summary>
    public bool HasPendingWork
    {
        get { lock (_gate) return _queue.Count != 0; }
    }

    /// <summary>
    /// Raised on ANY thread when queued work needs a drain, deduplicated 0-to-1 (a new event only after
    /// <see cref="DrainPostedWork"/> consumed the previous one). This is <c>MessagePumpForUI::ScheduleWork</c>: subscribers must be
    /// thread-safe, fast and non-blocking, and must arrange for <see cref="DrainPostedWork"/> to run on the owner thread.
    /// If they cannot deliver the wake they must call <see cref="NotifyWakeFailed"/>.
    /// </summary>
    [EditorBrowsable(EditorBrowsableState.Advanced)]
    public event Action? WakeRequested;

    /// <summary>
    /// Enqueues <paramref name="action"/> to run on the owner thread at a later drain. Safe from any thread. Never runs inline, even
    /// on the owner thread (<c>task_runner.h:31-32</c>). Returns false when the dispatcher is shut down and the action will never run.
    /// An exception thrown by the action is not swallowed: it surfaces from <see cref="DrainPostedWork"/> after the rest of the batch ran.
    /// </summary>
    public bool Post(Action action)
    {
        ArgumentNullException.ThrowIfNull(action);
        return Enqueue(new ActionItem(action));
    }

    /// <summary>
    /// Like <see cref="Post"/> but returns a task that completes on the owner thread (never inline, even on the owner thread). The
    /// action's exception faults the task instead of surfacing from the drain. After <see cref="Shutdown"/> the task is faulted with
    /// <see cref="ObjectDisposedException"/>; work still queued at shutdown is canceled.
    /// </summary>
    public Task PostAsync(Action action)
    {
        ArgumentNullException.ThrowIfNull(action);
        return EnqueueTask(new TaskItem<object?>(() => { action(); return null; }));
    }

    /// <summary>
    /// Runs <paramref name="func"/> on the owner thread: inline (already-completed or faulted task) when the caller is on the owner
    /// thread, otherwise queued like <see cref="PostAsync"/>. Never blocks the caller.
    /// </summary>
    public Task<T> InvokeAsync<T>(Func<T> func)
    {
        ArgumentNullException.ThrowIfNull(func);
        if (CheckAccess())
        {
            if (IsShutdown) return Task.FromException<T>(new ObjectDisposedException(nameof(UiDispatcher)));
            try { return Task.FromResult(func()); }
            catch (Exception exception) { return Task.FromException<T>(exception); }
        }

        return EnqueueTask(new TaskItem<T>(func));
    }

    /// <summary>Action overload of <see cref="InvokeAsync{T}"/>.</summary>
    public Task InvokeAsync(Action action)
    {
        ArgumentNullException.ThrowIfNull(action);
        return InvokeAsync<object?>(() => { action(); return null; });
    }

    private Task<T> EnqueueTask<T>(TaskItem<T> item) =>
        Enqueue(item) ? item.Task : Task.FromException<T>(new ObjectDisposedException(nameof(UiDispatcher)));

    private bool Enqueue(WorkItem item)
    {
        lock (_gate)
        {
            if (_closed) return false;
            _queue.Enqueue(item);
        }

        ScheduleWake();
        return true;
    }

    /// <summary>
    /// Port of <c>MessagePumpForUI::ScheduleWork</c> (<c>message_pump_win.cc:109-144</c>): raise <see cref="WakeRequested"/> only on the
    /// 0-to-1 transition of the pending flag (<c>:121-125</c>). A throwing subscriber resets the flag, so the queued work is not stranded by a
    /// stuck flag, and the exception reaches the poster.
    /// </summary>
    internal void ScheduleWake()
    {
        if (Interlocked.Exchange(ref _wakePending, 1) != 0) return;
        try
        {
            WakeRequested?.Invoke();
        }
        catch
        {
            Volatile.Write(ref _wakePending, 0);
            throw;
        }
    }

    /// <summary>
    /// The platform could not deliver the wake that <see cref="WakeRequested"/> announced (for example the Win32 message queue was
    /// full): resets the dedup flag so the next post retries (<c>message_pump_win.cc:132-143</c>).
    /// </summary>
    [EditorBrowsable(EditorBrowsableState.Advanced)]
    public void NotifyWakeFailed() => Volatile.Write(ref _wakePending, 0);

    /// <summary>
    /// Marks the wake as consumed. A platform wake handler that has to do something between receiving the wake and draining (the Win32
    /// replacement-message dispatch) calls this first, as <c>ProcessPumpReplacementMessage</c> does at <c>message_pump_win.cc:690-700</c>.
    /// It then calls <see cref="DrainPostedWork(bool)"/> with false.
    /// </summary>
    internal void ConsumeWake() => Volatile.Write(ref _wakePending, 0);

    /// <summary>
    /// Runs the queued work on the owner thread. The wake flag is cleared BEFORE anything is dequeued (<c>message_pump_win.cc:690-700</c>)
    /// so a post racing this drain raises a new wake instead of being stranded. The batch is bounded to the queue length at entry: work
    /// enqueued while draining (including by running tasks) runs in the next batch, whose wake those posts already requested, so a
    /// self-reposting task cannot monopolise the thread inside one drain.
    /// <para>
    /// Re-entrancy (a nested pump entered from inside a task, for example a modal dialog): the inner call returns immediately and does not
    /// re-arm from inside the guard; when the outer task returns, the outer drain resets the flag and re-arms if work remains. This is
    /// host-own: Chromium's HandleWorkMessage does not run tasks outside its run loop and does not re-arm
    /// (<c>message_pump_win.cc:426-430</c> clears the flag and returns); we choose to keep delivering work inside native nested loops.
    /// </para>
    /// Exceptions: each work item runs in its own try/catch so one failure never skips the rest of the batch; afterwards a single failure
    /// is rethrown with its original stack and several are rethrown as one <see cref="AggregateException"/>. Faults of
    /// <see cref="PostAsync"/>/<see cref="InvokeAsync{T}"/> work are captured into their tasks instead.
    /// </summary>
    public void DrainPostedWork() => DrainPostedWork(consumeWake: true);

    /// <summary>
    /// <paramref name="consumeWake"/> false is for a platform handler that already consumed the wake itself and may have deliberately
    /// re-armed one (Win32: the replacement-message step, <c>message_pump_win.cc:738-741</c>): clearing the flag again here would let
    /// every posted task add a second wake message while that one is still queued.
    /// </summary>
    internal void DrainPostedWork(bool consumeWake)
    {
        VerifyAccess();
        if (_draining)
        {
            _wakeSwallowedWhileDraining = true;
            return;
        }

        if (consumeWake) Volatile.Write(ref _wakePending, 0);
        int batch;
        lock (_gate) batch = _queue.Count;
        List<Exception>? failures = null;
        _draining = true;
        try
        {
            for (var index = 0; index < batch; index++)
            {
                WorkItem? item;
                lock (_gate) item = _queue.Count == 0 ? null : _queue.Dequeue();
                if (item is null) break;
                try
                {
                    item.Run();
                }
                catch (Exception exception)
                {
                    (failures ??= []).Add(exception);
                }
            }
        }
        finally
        {
            _draining = false;
            if (_wakeSwallowedWhileDraining)
            {
                // A wake message was consumed by a nested pump while a task ran and nothing was re-armed from inside the guard.
                // The flag may be stuck at 1 with its message gone: reset it, then re-arm only if work remains.
                _wakeSwallowedWhileDraining = false;
                Volatile.Write(ref _wakePending, 0);
                if (HasPendingWork) ScheduleWake();
            }
        }

        if (failures is null) return;
        if (failures.Count == 1) ExceptionDispatchInfo.Capture(failures[0]).Throw();
        throw new AggregateException(failures);
    }

    /// <summary>
    /// Stops accepting work (<see cref="Post"/> returns false afterwards) and cancels everything still queued without running it, so no
    /// awaiter hangs (Blink drops unrun tasks at shutdown; the cancellation is the .NET completion contract). Idempotent, any thread.
    /// </summary>
    public void Shutdown()
    {
        WorkItem[] pending;
        lock (_gate)
        {
            if (_closed) return;
            _closed = true;
            pending = _queue.ToArray();
            _queue.Clear();
        }

        foreach (var item in pending)
        {
            item.Cancel();
        }
    }

    /// <summary>
    /// A <see cref="SynchronizationContext"/> over this dispatcher so <c>await</c> continuations captured on the owner thread resume
    /// there. Host-own: the .NET spelling of Chromium's <c>SingleThreadTaskRunner::GetCurrentDefault</c>
    /// (<c>single_thread_task_runner.h:67</c>). Blocking <c>Send</c> from another thread is not supported.
    /// </summary>
    public SynchronizationContext AsSynchronizationContext() => _synchronizationContext;
}

/// <summary><see cref="SynchronizationContext"/> that posts to a <see cref="UiDispatcher"/>.</summary>
internal sealed class UiSynchronizationContext(UiDispatcher dispatcher) : SynchronizationContext
{
    public UiDispatcher Dispatcher { get; } = dispatcher;

    public override void Post(SendOrPostCallback d, object? state)
    {
        ArgumentNullException.ThrowIfNull(d);
        // A false return means the dispatcher is shut down and the continuation will never run (task_runner.h:63-68).
        _ = Dispatcher.Post(() => d(state));
    }

    /// <summary>
    /// Inline on the owner thread. From another thread a blocking send could deadlock against an owner thread that waits for the caller
    /// (UI-POST v1 deliberately has no blocking Invoke), so it is rejected.
    /// </summary>
    public override void Send(SendOrPostCallback d, object? state)
    {
        ArgumentNullException.ThrowIfNull(d);
        if (!Dispatcher.CheckAccess())
        {
            throw new NotSupportedException("Blocking Send to the UI thread is not supported; use Post or UiDispatcher.InvokeAsync.");
        }

        d(state);
    }

    public override SynchronizationContext CreateCopy() => this;
}
