namespace AetherUI.Windows.Hosting;

/// <summary>
/// UI-thread-owned contract for a single outstanding DXGI frame opportunity.
/// DXGI callbacks may only publish a matching signal; they never mutate this type.
/// </summary>
internal sealed class FramePacingStateMachine
{
    internal enum Phase { Idle, Waiting, Ready, Painting, Disposed }
    internal enum WakeAction { None, ArmWait, WakeUi, Invalidate, Render, ReArm }
    internal readonly record struct Ticket(long WindowGeneration, long SwapChainGeneration, long WaitToken);
    internal readonly record struct Transition(WakeAction Action, Ticket Ticket, long FrameEpoch = 0);
    internal sealed record Signal(Ticket Ticket, nint Window, long QpcTimestamp);

    /// <summary>Lock-free callback-to-UI publication slot. A failed PostMessage leaves the real signal available to the watchdog.</summary>
    internal sealed class SignalMailbox
    {
        private Signal? _published;
        internal bool Publish(Signal signal) => Interlocked.CompareExchange(ref _published, signal, null) is null;
        internal Signal? Peek() => Volatile.Read(ref _published);
        internal Signal? Take() => Interlocked.Exchange(ref _published, null);
        internal void Clear() => Interlocked.Exchange(ref _published, null);
    }

    private Phase _phase;
    private long _windowGeneration = 1;
    private long _swapChainGeneration = 1;
    private long _waitToken;
    private long _requestEpoch;
    private long _paintEpoch;
    private bool _damage;
    private bool _signaled;
    private bool _suspended;

    internal Phase CurrentPhase => _phase;
    internal long RequestEpoch => _requestEpoch;
    internal bool HasDamage => _damage;

    internal Transition RequestRender()
    {
        if (_phase == Phase.Disposed) return None();
        _requestEpoch++;
        _damage = true;
        if (_phase == Phase.Ready && _signaled)
            return _suspended ? None() : new(WakeAction.Invalidate, CurrentTicket());
        return _phase == Phase.Idle && !_suspended ? Arm() : None();
    }

    internal Transition OnWaitSignaled(Ticket ticket)
    {
        if (_phase != Phase.Waiting || !Matches(ticket)) return None();
        _signaled = true;
        return new(WakeAction.WakeUi, ticket);
    }

    internal Transition OnWake(Ticket ticket)
    {
        if (_phase != Phase.Waiting || !Matches(ticket) || !_signaled) return None();
        _phase = Phase.Ready;
        return new(WakeAction.Invalidate, ticket);
    }

    internal Transition RetryTimedOutWait()
    {
        if (_phase != Phase.Waiting || _signaled) return None();
        _phase = Phase.Idle;
        _waitToken++;
        return _damage && !_suspended ? Arm(force: true) : None();
    }

    internal Transition OnExposurePaint()
    {
        if (_phase == Phase.Disposed) return None();
        _damage = true;
        _requestEpoch++;
        // Validate the OS update region, but do not convert exposure into permission to Present.
        return _phase == Phase.Idle ? Arm() : None();
    }

    internal Transition BeginPaint()
    {
        if (_phase != Phase.Ready || !_signaled) return None();
        _phase = Phase.Painting;
        _signaled = false;
        _paintEpoch = _requestEpoch;
        return new(WakeAction.Render, CurrentTicket(), _paintEpoch);
    }

    internal Transition CompletePaint()
    {
        if (_phase != Phase.Painting) return None();
        _damage = _requestEpoch > _paintEpoch;
        _phase = Phase.Idle;
        return _damage && !_suspended ? Arm(force: true) : None();
    }

    /// <summary>Keep the real DXGI permit when host rendering returned without reaching Present.</summary>
    internal Transition RetainPermitAfterNoPresent()
    {
        if (_phase != Phase.Painting) return None();
        _phase = Phase.Ready;
        _signaled = true;
        _damage = _requestEpoch > _paintEpoch;
        return _damage ? new(WakeAction.Invalidate, CurrentTicket()) : None();
    }

    internal Transition AbortPaint(bool deviceLost)
    {
        if (_phase != Phase.Painting) return None();
        _damage = true;
        _requestEpoch++;
        _phase = Phase.Idle;
        _signaled = false;
        if (deviceLost) _swapChainGeneration++;
        return _suspended ? None() : Arm(force: true);
    }

    internal Transition ResizeOrDeviceRecreated()
    {
        if (_phase == Phase.Disposed) return None();
        _swapChainGeneration++;
        _requestEpoch++;
        _damage = true;
        _signaled = false;
        // Any old wait/callback/message is stale. The caller unregisters it before changing handles.
        if (_phase == Phase.Painting) return None();
        _phase = Phase.Idle;
        return Arm(force: true);
    }

    internal Transition SynchronizeSwapChainGeneration(long generation, bool preserveReadyPermit = true)
    {
        if (_phase == Phase.Disposed || generation < _swapChainGeneration) return None();
        if (generation == _swapChainGeneration) return None();
        var hadReadyPermit = _phase == Phase.Ready && _signaled;
        _swapChainGeneration = generation;
        _requestEpoch++;
        _damage = true;
        if (!hadReadyPermit) _signaled = false;
        if (_phase == Phase.Painting) return None();
        if (hadReadyPermit && preserveReadyPermit)
        {
            _phase = Phase.Ready;
            _signaled = true;
            _waitToken++;
            return !_suspended ? new(WakeAction.Invalidate, CurrentTicket()) : None();
        }
        _phase = Phase.Idle;
        return !_suspended ? Arm(force: true) : None();
    }

    internal Transition Suspend()
    {
        if (_phase == Phase.Disposed) return None();
        _suspended = true;
        // A consumed DXGI wait signal is a real capacity permit. Keep it parked across
        // hide/show and same-chain resize until Present consumes it.
        if (_phase == Phase.Waiting)
        {
            _phase = Phase.Idle;
            _signaled = false;
        }
        return None();
    }

    internal Transition Resume()
    {
        if (_phase == Phase.Disposed || !_suspended) return None();
        _suspended = false;
        if (_phase == Phase.Ready && _signaled)
            return _damage ? new(WakeAction.Invalidate, CurrentTicket()) : None();
        return _damage && _phase == Phase.Idle ? Arm(force: true) : None();
    }

    internal void Dispose()
    {
        if (_phase == Phase.Disposed) return;
        _phase = Phase.Disposed;
        _windowGeneration++;
        _waitToken++;
        _signaled = false;
        _damage = false;
    }

    private Transition Arm(bool force = false)
    {
        if (_phase == Phase.Disposed || _suspended || _phase == Phase.Waiting || _phase == Phase.Ready || _phase == Phase.Painting)
            return None();
        if (!force && !_damage) return None();
        _phase = Phase.Waiting;
        _signaled = false;
        _waitToken++;
        return new(WakeAction.ArmWait, CurrentTicket());
    }

    private bool Matches(Ticket ticket) =>
        ticket.WindowGeneration == _windowGeneration &&
        ticket.SwapChainGeneration == _swapChainGeneration &&
        ticket.WaitToken == _waitToken;

    private Ticket CurrentTicket() => new(_windowGeneration, _swapChainGeneration, _waitToken);
    private Transition None() => new(WakeAction.None, CurrentTicket());
}
