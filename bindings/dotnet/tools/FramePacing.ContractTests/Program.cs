using AetherUI.Windows.Hosting;
using System.Diagnostics;

var tests = new (string Name, Action Run)[]
{
    ("first frame requires a real signal and UI wake", FirstFrameIsGated),
    ("exposure paint cannot authorize Present", ExposureCannotAuthorize),
    ("coalesced epochs produce one next wait", CoalescingKeepsNewestEpoch),
    ("late callback survives failed post/watchdog ticks", LateCallbackIsRecoverable),
    ("post failure preserves signal and unregister race", SignalMailboxClosesRace),
    ("callback published after dispose is stale", CallbackAfterDisposeIsRejected),
    ("backend rejects missing, repeated and stale permits", BackendPermitIsOneShotAndGenerationBound),
    ("resize invalidates old generations", ResizeMakesOldTicketsStale),
    ("dispose rejects callbacks and renders", DisposeRejectsWork),
    ("idle does not arm a wait", IdleHasNoWait),
    ("suspend retains damage until resume", SuspendRetainsDamage),
    ("aborted frame keeps damage and changes generation", AbortRetainsDamage),
    ("reentrant invalidation schedules next frame", ReentrantInvalidationSchedulesNext),
    ("suspend during paint waits for resume", SuspendDuringPaintWaitsForResume),
    ("modal pump requests coalesce while waiting", ModalRequestsCoalesce),
    ("no-op render keeps its real DXGI permit for later damage", NoPresentRetainsPermit),
    ("suspend after a published signal parks the permit", SuspendAfterPublishedSignalKeepsPermit),
    ("new swap-chain generation rejects parked permit", NewGenerationRejectsParkedPermit),
};

foreach (var (name, run) in tests)
{
    run();
    Console.WriteLine($"PASS {name}");
}

static void FirstFrameIsGated()
{
    var m = new FramePacingStateMachine();
    var arm = m.RequestRender();
    Equal(FramePacingStateMachine.WakeAction.ArmWait, arm.Action);
    Equal(FramePacingStateMachine.WakeAction.None, m.BeginPaint().Action);
    Equal(FramePacingStateMachine.WakeAction.WakeUi, m.OnWaitSignaled(arm.Ticket).Action);
    Equal(FramePacingStateMachine.WakeAction.Invalidate, m.OnWake(arm.Ticket).Action);
    Equal(FramePacingStateMachine.WakeAction.Render, m.BeginPaint().Action);
}

static void ExposureCannotAuthorize()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    Equal(FramePacingStateMachine.WakeAction.None, m.OnExposurePaint().Action);
    Equal(FramePacingStateMachine.WakeAction.None, m.BeginPaint().Action);
    m.OnWaitSignaled(wait.Ticket);
    m.OnWake(wait.Ticket);
    Equal(FramePacingStateMachine.WakeAction.Render, m.BeginPaint().Action);
}

static void CoalescingKeepsNewestEpoch()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    m.RequestRender();
    m.RequestRender();
    m.OnWaitSignaled(wait.Ticket);
    m.OnWake(wait.Ticket);
    var frame = m.BeginPaint();
    Equal(m.RequestEpoch, frame.FrameEpoch);
    m.CompletePaint();
    Equal(FramePacingStateMachine.Phase.Idle, m.CurrentPhase);
}

static void LateCallbackIsRecoverable()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    // A failed PostMessage leaves the real signal published for a watchdog tick to collect.
    Equal(FramePacingStateMachine.WakeAction.None, m.OnWake(wait.Ticket).Action);
    Equal(FramePacingStateMachine.Phase.Waiting, m.CurrentPhase);
    m.OnWaitSignaled(wait.Ticket);
    Equal(FramePacingStateMachine.WakeAction.Invalidate, m.OnWake(wait.Ticket).Action);
}

static void SignalMailboxClosesRace()
{
    var mailbox = new FramePacingStateMachine.SignalMailbox();
    var ticket = new FramePacingStateMachine.Ticket(1, 1, 1);
    using var callbackMayPublish = new ManualResetEventSlim(false);
    using var callbackDone = new ManualResetEventSlim(false);
    var callback = Task.Run(() =>
    {
        callbackMayPublish.Wait();
        mailbox.Publish(new FramePacingStateMachine.Signal(ticket, new nint(7), Stopwatch.GetTimestamp()));
        callbackDone.Set();
    });
    Equal<FramePacingStateMachine.Signal?>(null, mailbox.Peek()); // watchdog's pre-unregister check
    callbackMayPublish.Set(); // real signal arrives while unregister is draining callback work
    callbackDone.Wait();
    var published = mailbox.Take();
    Equal(ticket, published!.Ticket);
    Equal(new nint(7), published.Window);
    callback.GetAwaiter().GetResult();
}

static void CallbackAfterDisposeIsRejected()
{
    var machine = new FramePacingStateMachine();
    var wait = machine.RequestRender();
    var mailbox = new FramePacingStateMachine.SignalMailbox();
    machine.Dispose(); // teardown invalidates generations before unregister/drain completes
    mailbox.Publish(new FramePacingStateMachine.Signal(wait.Ticket, new nint(7), Stopwatch.GetTimestamp()));
    var late = mailbox.Take();
    Equal(FramePacingStateMachine.WakeAction.None, machine.OnWaitSignaled(late!.Ticket).Action);
}

static void BackendPermitIsOneShotAndGenerationBound()
{
    var backend = new FramePresentPermitLatch(required: true);
    backend.SetSwapChainGeneration(1);
    Throws<InvalidOperationException>(backend.Consume);
    var permit = new FramePacingStateMachine.Ticket(1, 1, 1);
    backend.Authorize(permit);
    Equal(true, backend.IsAuthorizedFor(permit));
    Equal(false, backend.IsAuthorizedFor(new FramePacingStateMachine.Ticket(1, 1, 9)));
    backend.Consume();
    Equal(false, backend.IsPending);
    Throws<InvalidOperationException>(backend.Consume);
    backend.Authorize(new FramePacingStateMachine.Ticket(1, 1, 2));
    backend.SetSwapChainGeneration(2); // resize/device recreation retires any old permit
    Throws<InvalidOperationException>(() => backend.Authorize(permit));
    Throws<InvalidOperationException>(backend.Consume);
}

static void ResizeMakesOldTicketsStale()
{
    var m = new FramePacingStateMachine();
    var old = m.RequestRender();
    var resized = m.ResizeOrDeviceRecreated();
    Equal(FramePacingStateMachine.WakeAction.ArmWait, resized.Action);
    Equal(FramePacingStateMachine.WakeAction.None, m.OnWaitSignaled(old.Ticket).Action);
    Equal(FramePacingStateMachine.WakeAction.WakeUi, m.OnWaitSignaled(resized.Ticket).Action);
}

static void DisposeRejectsWork()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    m.Dispose();
    Equal(FramePacingStateMachine.WakeAction.None, m.OnWaitSignaled(wait.Ticket).Action);
    Equal(FramePacingStateMachine.WakeAction.None, m.RequestRender().Action);
    Equal(FramePacingStateMachine.Phase.Disposed, m.CurrentPhase);
}

static void IdleHasNoWait()
{
    var m = new FramePacingStateMachine();
    Equal(FramePacingStateMachine.Phase.Idle, m.CurrentPhase);
    Equal(FramePacingStateMachine.WakeAction.None, m.CompletePaint().Action);
}

static void SuspendRetainsDamage()
{
    var m = new FramePacingStateMachine();
    m.RequestRender();
    m.Suspend();
    Equal(FramePacingStateMachine.WakeAction.None, m.RequestRender().Action);
    Equal(FramePacingStateMachine.Phase.Idle, m.CurrentPhase);
    Equal(FramePacingStateMachine.WakeAction.ArmWait, m.Resume().Action);
}

static void AbortRetainsDamage()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    m.OnWaitSignaled(wait.Ticket);
    m.OnWake(wait.Ticket);
    m.BeginPaint();
    var retry = m.AbortPaint(deviceLost: true);
    Equal(FramePacingStateMachine.WakeAction.ArmWait, retry.Action);
    Equal(FramePacingStateMachine.WakeAction.None, m.OnWaitSignaled(wait.Ticket).Action);
    Equal(FramePacingStateMachine.WakeAction.WakeUi, m.OnWaitSignaled(retry.Ticket).Action);
}

static void ReentrantInvalidationSchedulesNext()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    m.OnWaitSignaled(wait.Ticket);
    m.OnWake(wait.Ticket);
    m.BeginPaint();
    m.RequestRender();
    Equal(FramePacingStateMachine.WakeAction.ArmWait, m.CompletePaint().Action);
    Equal(FramePacingStateMachine.Phase.Waiting, m.CurrentPhase);
}

static void SuspendDuringPaintWaitsForResume()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    m.OnWaitSignaled(wait.Ticket);
    m.OnWake(wait.Ticket);
    m.BeginPaint();
    m.Suspend();
    m.RequestRender();
    Equal(FramePacingStateMachine.WakeAction.None, m.CompletePaint().Action);
    Equal(FramePacingStateMachine.WakeAction.ArmWait, m.Resume().Action);
}

static void ModalRequestsCoalesce()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    for (var i = 0; i < 100; i++) Equal(FramePacingStateMachine.WakeAction.None, m.RequestRender().Action);
    Equal(FramePacingStateMachine.WakeAction.WakeUi, m.OnWaitSignaled(wait.Ticket).Action);
    m.OnWake(wait.Ticket);
    var frame = m.BeginPaint();
    Equal(m.RequestEpoch, frame.FrameEpoch);
}

static void NoPresentRetainsPermit()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    m.OnWaitSignaled(wait.Ticket);
    m.OnWake(wait.Ticket);
    Equal(wait.Ticket, m.BeginPaint().Ticket);
    Equal(FramePacingStateMachine.WakeAction.None, m.RetainPermitAfterNoPresent().Action);
    Equal(FramePacingStateMachine.Phase.Ready, m.CurrentPhase);

    // Repeated host no-ops reuse the still-live permit; they must not register a new DXGI wait.
    for (var i = 0; i < 3; i++)
    {
        Equal(FramePacingStateMachine.WakeAction.Invalidate, m.RequestRender().Action);
        Equal(wait.Ticket, m.BeginPaint().Ticket);
        Equal(FramePacingStateMachine.WakeAction.None, m.RetainPermitAfterNoPresent().Action);
    }

    Equal(FramePacingStateMachine.WakeAction.Invalidate, m.RequestRender().Action);
    Equal(wait.Ticket, m.BeginPaint().Ticket);
    // This is the first render that reaches Present and consumes the permit.
    Equal(FramePacingStateMachine.WakeAction.None, m.CompletePaint().Action);
    Equal(FramePacingStateMachine.Phase.Idle, m.CurrentPhase);
}

static void SuspendAfterPublishedSignalKeepsPermit()
{
    var m = new FramePacingStateMachine();
    var wait = m.RequestRender();
    m.OnWaitSignaled(wait.Ticket); // callback published before WM_SIZE/visibility handler
    m.OnWake(wait.Ticket);
    m.Suspend();
    Equal(FramePacingStateMachine.Phase.Ready, m.CurrentPhase);
    Equal(FramePacingStateMachine.WakeAction.None, m.RequestRender().Action);
    Equal(FramePacingStateMachine.WakeAction.Invalidate, m.Resume().Action);
    Equal(wait.Ticket, m.BeginPaint().Ticket);
}

static void NewGenerationRejectsParkedPermit()
{
    var m = new FramePacingStateMachine();
    var backend = new FramePresentPermitLatch(required: true);
    backend.SetSwapChainGeneration(1);
    var wait = m.RequestRender();
    backend.Authorize(wait.Ticket);
    m.OnWaitSignaled(wait.Ticket);
    m.OnWake(wait.Ticket);
    m.Suspend();
    // Resize with a parked permit recreates the swap chain; the old permit cannot cross it.
    backend.SetSwapChainGeneration(2);
    Equal(false, backend.IsAuthorizedFor(wait.Ticket));
    var newWait = m.SynchronizeSwapChainGeneration(2, preserveReadyPermit: false);
    Equal(FramePacingStateMachine.WakeAction.None, newWait.Action); // still suspended
    newWait = m.Resume();
    Equal(FramePacingStateMachine.WakeAction.ArmWait, newWait.Action);
    Equal(FramePacingStateMachine.WakeAction.None, m.OnWaitSignaled(wait.Ticket).Action);
}

static void Equal<T>(T expected, T actual)
{
    if (!EqualityComparer<T>.Default.Equals(expected, actual))
        throw new InvalidOperationException($"Expected {expected}, got {actual}.");
}

static void Throws<TException>(Action action) where TException : Exception
{
    try { action(); }
    catch (TException) { return; }
    throw new InvalidOperationException($"Expected {typeof(TException).Name}.");
}
