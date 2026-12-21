using System.ComponentModel;
using System.Runtime.InteropServices;
using AetherUI.Runtime;
using AetherUI.Windows.Interop;

namespace AetherUI.Windows.Hosting;

/// <summary>
/// Win32 wake source of a <see cref="UiDispatcher"/>: a hidden message-only window on the UI thread that receives one have-work message
/// per 0-to-1 wake and drains the dispatcher from its window procedure.
/// <para>
/// Chromium reference, <c>base/message_loop/message_pump_win.cc</c>. ADAPTATION, not a copy: Chromium reaches this path only while in a
/// native nested loop (<c>ScheduleWork</c> :113 takes the dedup + <c>PostMessage(message_window_, kMsgHaveWork)</c> branch :121-135 only
/// when <c>in_nested_native_loop_with_application_tasks_</c>; the normal run loop uses <c>event_.Signal()</c> :117 and waits on that
/// event in <c>MsgWaitForMultipleObjectsEx</c> :343-350). Aether's loop is a plain <c>GetMessageW</c> loop that cannot wait on an event
/// handle, so the message-only window is used for the whole lifetime. Ported as written: the dedup flag and the reset when the post
/// failed (:121-125, :132-143, in <see cref="UiDispatcher"/>), the message-only window (:102-103), and
/// <c>ProcessPumpReplacementMessage</c> (:667-745) so a continuously re-posted have-work message cannot starve input, <c>WM_PAINT</c> and
/// <c>WM_TIMER</c> (posted messages outrank all of them in <c>GetMessage</c>; measured: 2M self-reposts, zero timers delivered).
/// Host-own: <c>kMsgHaveWork</c> is <c>WM_APP + 1</c> (Chromium uses <c>WM_USER + 1</c>, :71); tasks also run when the pump is not "in a
/// run loop" (Chromium's <c>HandleWorkMessage</c> :426-430 does nothing there) so work keeps flowing through modal loops; the failed-post
/// recovery is a fallback timer on this window (Chromium's is its native timer, :420-444), the only path that cannot itself depend on
/// another post.
/// </para>
/// </summary>
internal sealed class Win32UiDispatcherWindow : IDisposable
{
    internal const uint WmHaveWork = NativeMethods.WmApp + 1;
    private const string WindowClassName = "AetherUI.Dispatcher.1";
    private const nuint FallbackTimerId = 1;
    private const uint FallbackTimerMilliseconds = 10;
    private static readonly object ClassGate = new();
    private static readonly NativeMethods.WindowProcedure WindowProcedure = StaticWindowProcedure;
    private static ushort _windowClassAtom;
    private static nint _moduleHandle;

    private readonly UiDispatcher _dispatcher;
    private readonly Action<Exception> _onFault;
    // Guards _hwnd and _fallbackTimerArmed. Held across PostMessage/SetTimer (neither blocks), so a wake raised by a foreign thread can
    // never post to a destroyed or reused HWND (a race Chromium accepts, message_pump_win.cc:129).
    private readonly object _gate = new();
    private readonly Action _wake;
    private GCHandle _selfHandle;
    private nint _hwnd;
    private bool _fallbackTimerArmed;

    /// <summary>Test seam: how the have-work message is posted. Returns false when the post failed (full queue).</summary>
    internal Func<nint, bool> WakePoster { get; set; } = static hwnd => NativeMethods.PostMessageW(hwnd, WmHaveWork, 0, 0);

    /// <param name="dispatcher">Bound to the calling thread, which must be (and stay) the thread that pumps messages.</param>
    /// <param name="onFault">Receives an exception that escaped a drained task (never lets it cross the native window-procedure frame).</param>
    public Win32UiDispatcherWindow(UiDispatcher dispatcher, Action<Exception> onFault)
    {
        _dispatcher = dispatcher ?? throw new ArgumentNullException(nameof(dispatcher));
        _onFault = onFault ?? throw new ArgumentNullException(nameof(onFault));
        dispatcher.VerifyAccess();
        EnsureWindowClass();
        _selfHandle = GCHandle.Alloc(this, GCHandleType.Normal);
        var hwnd = NativeMethods.CreateWindowExW(
            0, WindowClassName, string.Empty, 0, 0, 0, 0, 0,
            NativeMethods.HwndMessage, nint.Zero, _moduleHandle, nint.Zero);
        if (hwnd == nint.Zero)
        {
            var error = Marshal.GetLastWin32Error();
            _selfHandle.Free();
            throw new Win32Exception(error, "Could not create the AetherUI dispatcher message-only window.");
        }

        _ = NativeMethods.SetWindowLongPtr(hwnd, NativeMethods.GwlpUserData, GCHandle.ToIntPtr(_selfHandle));
        _wake = Wake;
        lock (_gate) _hwnd = hwnd;
        dispatcher.WakeRequested += _wake;
        // Work posted before the window existed raised its wake into the void (the dedup flag stayed set): re-arm it now.
        if (dispatcher.HasPendingWork)
        {
            dispatcher.ConsumeWake();
            dispatcher.ScheduleWake();
        }
    }

    internal nint Handle
    {
        get { lock (_gate) return _hwnd; }
    }

    internal bool FallbackTimerArmed
    {
        get { lock (_gate) return _fallbackTimerArmed; }
    }

    // ScheduleWork (message_pump_win.cc:109-144): ANY thread, never blocks, never runs user code.
    private void Wake()
    {
        lock (_gate)
        {
            if (_hwnd == nint.Zero) return;
            if (WakePoster(_hwnd)) return;
            // The post failed (about 10 000 pending messages). Chromium :132-143 resets the dedup flag and relies on its native timer.
            // Reset the flag so the next post retries, and arm a timer ON THIS WINDOW so already-queued work cannot be stranded when no
            // later post ever comes (a drain at the top of the render timer would not help: that timer is armed by a posted task).
            _dispatcher.NotifyWakeFailed();
            if (!_fallbackTimerArmed)
            {
                _fallbackTimerArmed = NativeMethods.SetTimer(_hwnd, FallbackTimerId, FallbackTimerMilliseconds, nint.Zero) != 0;
            }
        }
    }

    private static void EnsureWindowClass()
    {
        if (_windowClassAtom != 0) return;
        lock (ClassGate)
        {
            if (_windowClassAtom != 0) return;
            _moduleHandle = NativeMethods.GetModuleHandleW(null);
            var windowClass = new NativeMethods.WindowClassEx
            {
                Size = (uint)Marshal.SizeOf<NativeMethods.WindowClassEx>(),
                WindowProcedure = Marshal.GetFunctionPointerForDelegate(WindowProcedure),
                Instance = _moduleHandle,
                ClassName = WindowClassName,
            };
            var atom = NativeMethods.RegisterClassExW(ref windowClass);
            if (atom == 0 && Marshal.GetLastWin32Error() != NativeMethods.ErrorClassAlreadyExists)
            {
                throw new Win32Exception(Marshal.GetLastWin32Error(), "Could not register the AetherUI dispatcher window class.");
            }

            _windowClassAtom = atom != 0 ? atom : (ushort)1;
        }
    }

    private static nint StaticWindowProcedure(nint window, uint message, nuint wParam, nint lParam)
    {
        var pointer = NativeMethods.GetWindowLongPtr(window, NativeMethods.GwlpUserData);
        if (pointer != nint.Zero && GCHandle.FromIntPtr(pointer).Target is Win32UiDispatcherWindow instance)
        {
            // An exception must never leave a managed window procedure (it would cross a native frame and end the process). It goes to
            // the owner of the loop, which treats it exactly like NativeWindow's own wndproc catch (NativeWindow.StaticWindowProcedure).
            try
            {
                if (message == WmHaveWork)
                {
                    instance.HandleWorkMessage();
                    return nint.Zero;
                }

                if (message == NativeMethods.WmTimer && wParam == FallbackTimerId)
                {
                    instance.HandleFallbackTimer();
                    return nint.Zero;
                }
            }
            catch (Exception exception)
            {
                instance.Fault(exception);
                return nint.Zero;
            }
        }

        return NativeMethods.DefWindowProcW(window, message, wParam, lParam);
    }

    private void Fault(Exception exception)
    {
        try { _onFault(exception); }
        catch { /* the fault sink must not be able to unwind into native code either */ }
    }

    // MessagePumpForUI::HandleWorkMessage (message_pump_win.cc:420-444), without the "not in a run loop" early-out (:426-430).
    private void HandleWorkMessage()
    {
        ProcessPumpReplacementMessage();
        _dispatcher.DrainPostedWork(consumeWake: false);
    }

    private void HandleFallbackTimer()
    {
        lock (_gate)
        {
            if (_hwnd != nint.Zero) _ = NativeMethods.KillTimer(_hwnd, FallbackTimerId);
            _fallbackTimerArmed = false;
        }

        _dispatcher.DrainPostedWork();
    }

    /// <summary>
    /// Port of <c>MessagePumpForUI::ProcessPumpReplacementMessage</c> (<c>message_pump_win.cc:667-745</c>). Peek one pending message while
    /// no have-work message can be pending (the dedup flag is still set), reset the flag, then dispatch the peeked message, so a continuous
    /// stream of have-work messages stays as non-intrusive as possible. Without this, <c>GetMessage</c> returns posted messages before
    /// <c>WM_TIMER</c>, <c>WM_PAINT</c> and input, and a self-reposting task would starve rendering.
    /// </summary>
    private void ProcessPumpReplacementMessage()
    {
        var haveMessage = NativeMethods.PeekMessageW(out var message, nint.Zero, 0, 0, NativeMethods.PmRemove);
        // :690-700: flag reset between the peek and the dispatch, so the replacement dispatch below may re-post.
        _dispatcher.ConsumeWake();
        if (!haveMessage) return;

        if (message.Value == NativeMethods.WmQuit)
        {
            // :703-718: let the enclosing loop see the quit again. Do NOT schedule work here: WM_QUIT is only returned when the queue is
            // otherwise idle, so a have-work message posted now would loop (have-work first -> re-post quit -> ...).
            NativeWindow.MessagePumpTraceForTesting?.Invoke($"dispatcher-replacement: observed WM_QUIT wParam={message.WParam} nativeThread={NativeMethods.GetCurrentThreadId()}");
            NativeMethods.PostQuitMessage(unchecked((int)message.WParam));
            NativeWindow.MessagePumpTraceForTesting?.Invoke($"dispatcher-replacement: reposted WM_QUIT nativeThread={NativeMethods.GetCurrentThreadId()}");
            return;
        }

        if (message.Window == Handle && message.Value == WmHaveWork)
        {
            // Cannot happen in Chromium (DCHECK at :685); here a failed-post recovery can leave a second wake queued. The drain that
            // follows serves it, so it is simply consumed.
            return;
        }

        // :738-741: guarantee another time slice in case the replacement goes into native code (a modal loop).
        _dispatcher.ScheduleWake();
        _ = NativeMethods.TranslateMessage(ref message);
        _ = NativeMethods.DispatchMessageW(ref message);
    }

    public void Dispose()
    {
        nint hwnd;
        lock (_gate)
        {
            hwnd = _hwnd;
            _hwnd = nint.Zero;
            _fallbackTimerArmed = false;
        }

        _dispatcher.WakeRequested -= _wake;
        if (hwnd != nint.Zero)
        {
            _ = NativeMethods.KillTimer(hwnd, FallbackTimerId);
            _ = NativeMethods.SetWindowLongPtr(hwnd, NativeMethods.GwlpUserData, nint.Zero);
            _ = NativeMethods.DestroyWindow(hwnd);
        }

        if (_selfHandle.IsAllocated) _selfHandle.Free();
    }
}
