using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using SharpGen.Runtime;
using AetherUI.Css;
using AetherUI.Events;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;
using AetherUI.Windows.Graphics;
using AetherUI.Windows.Interop;

namespace AetherUI.Windows.Hosting;

internal sealed class NativeWindow : IDisposable
{
    internal static Action<string>? MessagePumpTraceForTesting;
    internal static Action<string>? FramePacingTraceForTesting;
    internal static Action<nint>? NestedPumpForTesting;
    internal static Action<nint>? OwnerCommandForTesting;
    internal static bool ShowNoActivateForTesting;
    private const string WindowClassName = "AetherUI.NativeWindow.1";
    private const uint ClientHitTest = 1;
    private const nuint RenderTimerId = 1;
    private const nuint CaretTimerId = 2;
    private const nuint FramePacingWatchdogTimerId = 3;
    private const uint DefaultCaretBlinkMilliseconds = 500;
    private const uint RenderFrameDelayMilliseconds = 16;
    private const uint FramePacingWatchdogIntervalMilliseconds = 100;
    private static readonly long FramePacingWatchdogTimeoutTicks = 5 * Stopwatch.Frequency;
    private static readonly object ClassGate = new();
    private static readonly NativeMethods.WindowProcedure WindowProcedure = StaticWindowProcedure;
    private static ushort _windowClassAtom;
    private static nint _moduleHandle;

    private readonly UiHostOptions _options;
    private readonly ViewportUpdateCoalescer _viewportUpdates = new();
    private GCHandle _selfHandle;
    private nint _windowHandle;
    private UiDocumentHost? _host;
    private Exception? _fatalException;
    private float _dpiScale = 1f;
    private ViewportUpdate? _appliedViewport;
    private bool _trackingMouse;
    private bool _renderPending;
    private bool _renderTimerArmed;
    private bool _paintInvalidated;
    private readonly FramePacingStateMachine _framePacing = new();
    private IFramePresentGate? _framePacingBackend;
    private bool _framePacingEnabled;
    private bool _framePacingRenderActive;
    private RegisteredWaitHandle? _frameWaitRegistration;
    private EventWaitHandle? _frameWaitSource;
    private FrameWaitCallbackState? _frameWaitCallbackState;
    private readonly FramePacingStateMachine.SignalMailbox _frameSignalMailbox = new();
    private long _frameWaitDeadline;
    private int _frameWaitTimeoutRecoveries;
    private long _scrollInputSequence;
    internal static Func<nint, uint, bool>? FrameWakePostForTesting;
    private bool _disposed;
    // UI-POST: the UI thread is the thread that constructs the window (the native engine is affine to it). Every field above is
    // owner-thread-only; RequestRender is the one entry a foreign thread could still reach (a third party raising RenderRequested).
    private readonly int _uiThreadId = Environment.CurrentManagedThreadId;
    private UiDispatcher? _dispatcher;
    private Win32UiDispatcherWindow? _dispatcherWindow;
    private CursorKind _cursor = CursorKind.Default;

    public NativeWindow(UiHostOptions options, IRenderModule<WindowsRenderTarget>? renderModule = null)
    {
        _options = options ?? throw new ArgumentNullException(nameof(options));
        _renderModule = renderModule;
    }

    private readonly IRenderModule<WindowsRenderTarget>? _renderModule;

    /// <summary>
    /// Creates (once) the dispatcher of this window's UI thread and the message-only window that wakes it. Idempotent. Called by
    /// <see cref="Create"/>; <see cref="WindowsUiApplication"/> may call it earlier so the dispatcher exists before the component factory.
    /// </summary>
    internal UiDispatcher EnsureDispatcher()
    {
        ThrowIfDisposed();
        if (_dispatcher is { } existing) return existing;
        var dispatcher = UiDispatcher.CreateForCurrentThread();
        _dispatcherWindow = new Win32UiDispatcherWindow(dispatcher, OnDispatcherFault);
        _dispatcher = dispatcher;
        return dispatcher;
    }

    internal UiDispatcher? Dispatcher => _dispatcher;

    // An exception from a posted task is as fatal as any other unhandled UI-thread exception (same policy as StaticWindowProcedure's
    // catch below): remember it, end the loop, RunMessageLoop rethrows it.
    private void OnDispatcherFault(Exception exception)
    {
        _fatalException = _fatalException is null ? exception : new AggregateException(_fatalException, exception);
        NativeMethods.PostQuitMessage(1);
    }

    public void Create()
    {
        ThrowIfDisposed();
        _ = EnsureDispatcher();
        if (_windowHandle != nint.Zero)
        {
            throw new InvalidOperationException("La ventana ya fue creada.");
        }

        _ = NativeMethods.SetProcessDpiAwarenessContext(NativeMethods.DpiAwarenessContextPerMonitorAwareV2);
        EnsureWindowClass();
        const uint initialDpi = 96;
        var initialBounds = _options.InitialWindowBounds;
        var outer = new NativeMethods.Rect();
        var x = unchecked((int)NativeMethods.CwUseDefault);
        var y = unchecked((int)NativeMethods.CwUseDefault);
        if (initialBounds is { IsUsable: true } placement)
        {
            outer.Left = placement.X;
            outer.Top = placement.Y;
            outer.Right = placement.X + placement.Width;
            outer.Bottom = placement.Y + placement.Height;
            x = placement.X;
            y = placement.Y;
        }
        else
        {
            outer.Left = 0;
            outer.Top = 0;
            outer.Right = Math.Max(1, _options.Width);
            outer.Bottom = Math.Max(1, _options.Height);
            _ = NativeMethods.AdjustWindowRectExForDpi(
                ref outer,
                NativeMethods.WsOverlappedWindow,
                false,
                0,
                initialDpi);
        }

        _selfHandle = GCHandle.Alloc(this, GCHandleType.Normal);
        _windowHandle = NativeMethods.CreateWindowExW(
            0,
            WindowClassName,
            _options.Title,
            NativeMethods.WsOverlappedWindow,
            x,
            y,
            Math.Max(1, outer.Width),
            Math.Max(1, outer.Height),
            nint.Zero,
            nint.Zero,
            _moduleHandle,
            GCHandle.ToIntPtr(_selfHandle));
        if (_windowHandle == nint.Zero)
        {
            var error = Marshal.GetLastWin32Error();
            _selfHandle.Free();
            throw new Win32Exception(error, "No se pudo crear la ventana nativa de AetherUI.");
        }

        QueueDpiAndViewport();
    }

    public void Attach(UiComponent component)
    {
        ThrowIfDisposed();
        ArgumentNullException.ThrowIfNull(component);
        if (_windowHandle == nint.Zero)
        {
            throw new InvalidOperationException("Create debe ejecutarse antes de Attach.");
        }

        if (_host is not null)
        {
            throw new InvalidOperationException("La ventana ya tiene un componente asociado.");
        }

        NativeMethods.GetClientRect(_windowHandle, out var client);
        IRenderBackendWithText? renderer = null;
        UiDocumentHost? host = null;
        try
        {
            _framePacingEnabled = string.Equals(
                Environment.GetEnvironmentVariable("AETHERUI_EXPERIMENTAL_FRAME_PACING"), "1", StringComparison.Ordinal);
            var pacingDriver = Environment.GetEnvironmentVariable("AETHERUI_EXPERIMENTAL_FRAME_PACING_DRIVER");
            if (pacingDriver is not (null or "" or "hardware" or "warp"))
                throw new InvalidOperationException("Render driver must be 'hardware' or 'warp'.");
            if (_framePacingEnabled)
            {
                DisarmRenderTimer();
                _renderPending = false;
            }
            // Un módulo elegido por la aplicación (por ejemplo WindowsNativeGpuRenderModule) sustituye a Direct2D.
            renderer = (_renderModule ?? new WindowsDirect2DRenderModule(enableFramePacing: _framePacingEnabled,
                forceWarp: string.Equals(pacingDriver, "warp", StringComparison.Ordinal),
                forceHardware: string.Equals(pacingDriver, "hardware", StringComparison.Ordinal))).Create(
                new WindowsRenderTarget(_windowHandle),
                new RenderViewport(Math.Max(1, client.Width), Math.Max(1, client.Height), _dpiScale));
            _framePacingBackend = renderer as IFramePresentGate;
            if (_framePacingEnabled && (_framePacingBackend is null || _framePacingBackend.FrameLatencyWaitableObject == nint.Zero))
                throw new InvalidOperationException("Experimental frame pacing requires a supported DXGI waitable swap chain.");
            // SCROLL-GUTTER: the Windows host opts into Chrome's layout-taking scrollbars (native thickness 15 CSS px, like headless
            // Chrome and Blink's Fluent theme; real Chrome-on-Windows classic bars are 17 px at 100% but the engine keeps 15).
            host = new UiDocumentHost(component, renderer, renderer, _options.WithClassicScrollbarsDefault(true), EnsureDispatcher());
            host.RenderRequested += OnRenderRequested;
            // TEXT-EDIT P1: the caret blinks at the user's Windows interval (Blink: renderer preferences caret_blink_interval, web_view_impl.cc:3887-3891).
            host.CaretBlinkInterval = CaretBlinkInterval();
            host.CaretBlinkChanged += OnCaretBlinkChanged;
            _host = host;
            host = null;
            renderer = null; // UiDocumentHost owns the backend after a successful construction.
            QueueDpiAndViewport();
            ApplyPendingViewport();
            RequestRender();
        }
        catch
        {
            if (host is not null)
            {
                host.RenderRequested -= OnRenderRequested;
                host.CaretBlinkChanged -= OnCaretBlinkChanged;
                host.Dispose();
            }
            else
            {
                renderer?.Dispose();
                component.Dispose();
            }

            throw;
        }
    }

    public void Show()
    {
        ThrowIfDisposed();
        if (_windowHandle == nint.Zero)
        {
            throw new InvalidOperationException("La ventana todavía no fue creada.");
        }

        _ = NativeMethods.ShowWindow(_windowHandle,
            ShowNoActivateForTesting ? NativeMethods.SwShowNoActivate : NativeMethods.SwShow);
        _ = NativeMethods.UpdateWindow(_windowHandle);
    }

    public int RunMessageLoop()
    {
        TraceFramePacing("run-loop-enter", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
        ThrowIfDisposed();
        try
        {
            return PumpMessages();
        }
        finally
        {
            // The loop ended (WM_QUIT): nothing will drain again, so release awaiters now instead of at Dispose.
            TraceFramePacing("run-loop-finally-enter", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
            _dispatcher?.Shutdown();
            TraceFramePacing("run-loop-finally-exit", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
        }
    }

    private int PumpMessages()
    {
        while (true)
        {
            var result = NativeMethods.GetMessageW(out var message, nint.Zero, 0, 0);
            if (result <= 0)
                TraceFramePacing($"getmessage-result-{result}-msg-{message.Value:X}-wparam-{message.WParam}", default,
                    Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
            if (result == -1)
            {
                throw new Win32Exception(Marshal.GetLastWin32Error(), "GetMessageW falló.");
            }

            if (result == 0)
            {
                if (_fatalException is not null)
                {
                    throw new InvalidOperationException("La ventana de AetherUI terminó por un error no controlado.", _fatalException);
                }

                return unchecked((int)message.WParam);
            }

            _ = NativeMethods.TranslateMessage(ref message);
            _ = NativeMethods.DispatchMessageW(ref message);
            MessagePumpTraceForTesting?.Invoke($"dispatch msg=0x{message.Value:X} nativeThread={NativeMethods.GetCurrentThreadId()}");
        }
    }

    private static void EnsureWindowClass()
    {
        if (_windowClassAtom != 0)
        {
            return;
        }

        lock (ClassGate)
        {
            if (_windowClassAtom != 0)
            {
                return;
            }

            _moduleHandle = NativeMethods.GetModuleHandleW(null);
            var windowClass = new NativeMethods.WindowClassEx
            {
                Size = (uint)Marshal.SizeOf<NativeMethods.WindowClassEx>(),
                Style = NativeMethods.CsOwnDc,
                WindowProcedure = Marshal.GetFunctionPointerForDelegate(WindowProcedure),
                Instance = _moduleHandle,
                Cursor = NativeMethods.LoadCursorW(nint.Zero, new nint(NativeMethods.IdcArrow)),
                ClassName = WindowClassName,
            };
            _windowClassAtom = NativeMethods.RegisterClassExW(ref windowClass);
            if (_windowClassAtom == 0)
            {
                throw new Win32Exception(Marshal.GetLastWin32Error(), "No se pudo registrar la clase Win32 de AetherUI.");
            }
        }
    }

    private static nint StaticWindowProcedure(nint window, uint message, nuint wParam, nint lParam)
    {
        NativeWindow? instance = null;
        if (message == NativeMethods.WmNcCreate)
        {
            var creation = Marshal.PtrToStructure<NativeMethods.CreateStruct>(lParam);
            if (creation.CreateParameters != nint.Zero)
            {
                var handle = GCHandle.FromIntPtr(creation.CreateParameters);
                instance = handle.Target as NativeWindow;
                if (instance is not null)
                {
                    instance._windowHandle = window;
                    _ = NativeMethods.SetWindowLongPtr(window, NativeMethods.GwlpUserData, creation.CreateParameters);
                }
            }
        }
        else
        {
            var pointer = NativeMethods.GetWindowLongPtr(window, NativeMethods.GwlpUserData);
            if (pointer != nint.Zero)
            {
                instance = GCHandle.FromIntPtr(pointer).Target as NativeWindow;
            }
        }

        if (instance is null)
        {
            return NativeMethods.DefWindowProcW(window, message, wParam, lParam);
        }

        try
        {
            var result = instance.HandleMessage(message, wParam, lParam);
            if (message is NativeMethods.WmClose or NativeMethods.WmDestroy or NativeMethods.WmNcDestroy)
                instance.TraceFramePacing($"wndproc-return-msg-{message:X}", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
            return result;
        }
        catch (Exception exception)
        {
            instance._fatalException ??= exception;
            NativeMethods.PostQuitMessage(1);
            return nint.Zero;
        }
    }

    private nint HandleMessage(uint message, nuint wParam, nint lParam)
    {
        switch (message)
        {
            case NativeMethods.WmEraseBackground:
                return new nint(1);
            case NativeMethods.WmPaint:
                TraceFramePacing("wm-paint-enter", default, Stopwatch.GetTimestamp());
                Paint();
                return nint.Zero;
            case NativeMethods.WmFramePacingWake:
                TraceFramePacing("wm-wake-enter", default, Stopwatch.GetTimestamp());
                ConsumePublishedFrameSignal();
                return nint.Zero;
            case NativeMethods.WmFramePacingNestedPump:
                NestedPumpForTesting?.Invoke(_windowHandle);
                return nint.Zero;
            case NativeMethods.WmFramePacingOwnerCommand:
                OwnerCommandForTesting?.Invoke(_windowHandle);
                TraceFramePacing("owner-command-ack", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
                return nint.Zero;
            case NativeMethods.WmSize:
                NativeMethods.GetClientRect(_windowHandle, out var sizeTraceClient);
                TraceFramePacing($"wm-size-enter-{(wParam & 0xffff)}-{sizeTraceClient.Width}x{sizeTraceClient.Height}-send{NativeMethods.InSendMessageEx(nint.Zero)}", default, Stopwatch.GetTimestamp());
                QueueDpiAndViewport();
                if (_framePacingEnabled)
                {
                    if (_framePacingRenderActive)
                    {
                        SuspendFramePacing();
                        return nint.Zero;
                    }
                    var viewportBeforeSizeMessage = _appliedViewport;
                    if ((wParam & 0xffff) == 1)
                    {
                        SuspendFramePacing();
                    }
                    else
                    {
                        SuspendFramePacing();
                        ApplyPendingViewport();
                        if (viewportBeforeSizeMessage == _appliedViewport)
                        {
                            ResumeFramePacing();
                            TraceFramePacing("wm-size-no-viewport-change", default, Stopwatch.GetTimestamp());
                            return nint.Zero;
                        }
                        var requested = _framePacing.RequestRender();
                        if (requested.Action == FramePacingStateMachine.WakeAction.Invalidate) InvalidateForPaint();
                        if (requested.Action == FramePacingStateMachine.WakeAction.ArmWait) ArmFrameWait(requested.Ticket);
                        ResumeFramePacing();
                        TraceFramePacing("wm-size-exit", default, Stopwatch.GetTimestamp());
                    }
                    return nint.Zero;
                }
                if (_host is not null && (wParam & 0xffff) != 1)
                {
                    // DPI-05: present a frame laid out for the new client size right away instead of waiting for the render
                    // timer/WM_PAINT, so the window does not keep showing the previous frame at the wrong size.
                    // (Skipped while minimized: SIZE_MINIMIZED = 1.)
                    DisarmRenderTimer();
                    _renderPending = false;
                    ApplyPendingViewport();
                    _host.Render();
                }
                else
                {
                    RequestRender();
                }
                return nint.Zero;
            case NativeMethods.WmShowWindow:
                TraceFramePacing($"wm-show-{wParam}", default, Stopwatch.GetTimestamp());
                if (_framePacingEnabled)
                {
                    if (wParam == 0)
                    {
                        SuspendFramePacing();
                    }
                    else
                    {
                        QueueDpiAndViewport();
                        ApplyPendingViewport();
                        _ = _framePacing.RequestRender();
                        ResumeFramePacing();
                    }
                    return nint.Zero;
                }
                break;
            case NativeMethods.WmDpiChanged:
                TraceFramePacing("wm-dpi-changed", default, Stopwatch.GetTimestamp());
                ApplyDpiChange(wParam, lParam);
                return nint.Zero;
            case 0x0047: // WM_WINDOWPOSCHANGED (diagnostic only; continue to DefWindowProc)
                var position = Marshal.PtrToStructure<NativeMethods.WindowPos>(lParam);
                TraceFramePacing($"wm-windowposchanged-{position.X},{position.Y},{position.Width}x{position.Height}-flags{position.Flags}-send{NativeMethods.InSendMessageEx(nint.Zero)}", default, Stopwatch.GetTimestamp());
                break;
            case NativeMethods.WmMouseMove:
                MouseMoved(lParam);
                return nint.Zero;
            case NativeMethods.WmMouseWheel:
                MouseWheel(wParam, lParam, horizontal: (wParam & 0xffffu & NativeMethods.MkShift) != 0);
                TraceFramePacing("scroll-applied", default, Stopwatch.GetTimestamp(), ++_scrollInputSequence,
                    ownerThreadId: Environment.CurrentManagedThreadId);
                return nint.Zero;
            case NativeMethods.WmMouseHWheel:
                MouseWheel(wParam, lParam, horizontal: true);
                return nint.Zero;
            case NativeMethods.WmTimer:
                if (_framePacingEnabled && wParam == FramePacingWatchdogTimerId)
                    TraceFramePacing("watchdog-timer-enter", default, Stopwatch.GetTimestamp());
                if (_framePacingEnabled && wParam == FramePacingWatchdogTimerId)
                {
                    OnFramePacingWatchdog();
                    return nint.Zero;
                }
                if (wParam == RenderTimerId)
                {
                    OnRenderTimer();
                    return nint.Zero;
                }

                if (wParam == CaretTimerId)
                {
                    _host?.CaretBlinkTick();
                    return nint.Zero;
                }

                break;
            case NativeMethods.WmMouseLeave:
                _trackingMouse = false;
                _host?.PointerLeft();
                _cursor = CursorKind.Default;
                return nint.Zero;
            case NativeMethods.WmLButtonDown:
                _ = NativeMethods.SetCapture(_windowHandle);
                _ = NativeMethods.SetFocus(_windowHandle);
                _host?.PointerPressed(ToLogicalPoint(lParam));
                return nint.Zero;
            case NativeMethods.WmLButtonUp:
                _ = NativeMethods.ReleaseCapture();
                _host?.PointerReleased(ToLogicalPoint(lParam));
                return nint.Zero;
            case NativeMethods.WmSetFocus:
                _host?.SetWindowActive(true);
                break;
            case NativeMethods.WmKillFocus:
                _host?.SetWindowActive(false);
                break;
            case NativeMethods.WmKeyDown:
                if (MapKey((uint)wParam) is { } key)
                {
                    _host?.KeyPressed(key, CurrentModifiers());
                }
                return nint.Zero;
            case NativeMethods.WmChar:
                var character = unchecked((char)(uint)wParam);
                if (!char.IsControl(character))
                {
                    _host?.TextInput(character);
                }
                return nint.Zero;
            case NativeMethods.WmSetCursor:
                if ((uint)((long)lParam & 0xffff) == ClientHitTest)
                {
                    SetCursor(_cursor);
                    return new nint(1);
                }
                break;
            case NativeMethods.WmGetMinMaxInfo:
                ApplyMinimumSize(lParam);
                return nint.Zero;
            case NativeMethods.WmGetDlgCode:
                return new nint(NativeMethods.DlGcWantAllKeys | NativeMethods.DlGcWantArrows | NativeMethods.DlGcWantTab);
            case NativeMethods.WmClose:
                TraceFramePacing("close-owner-ack", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
                StopFramePacingBeforeDestroy();
                _ = NativeMethods.DestroyWindow(_windowHandle);
                return nint.Zero;
            case NativeMethods.WmDestroy:
                TraceFramePacing("destroy-owner-enter", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
                NativeMethods.PostQuitMessage(0);
                TraceFramePacing("destroy-owner-exit", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
                return nint.Zero;
            case NativeMethods.WmNcDestroy:
            {
                TraceFramePacing("ncdestroy-enter", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
                var destroyedWindow = _windowHandle;
                StopFramePacingBeforeDestroy();
                _ = NativeMethods.SetWindowLongPtr(destroyedWindow, NativeMethods.GwlpUserData, nint.Zero);
                _windowHandle = nint.Zero;
                var result = NativeMethods.DefWindowProcW(destroyedWindow, message, wParam, lParam);
                TraceFramePacing("ncdestroy-exit", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
                return result;
            }
        }

        return NativeMethods.DefWindowProcW(_windowHandle, message, wParam, lParam);
    }

    private void Paint()
    {
        _ = NativeMethods.BeginPaint(_windowHandle, out var paint);
        try
        {
            if (_framePacingEnabled)
            {
                DisarmRenderTimer();
                _paintInvalidated = false;
                ApplyPendingViewport();
                if (_framePacing.CurrentPhase != FramePacingStateMachine.Phase.Ready)
                {
                    var exposure = _framePacing.OnExposurePaint();
                    TraceFramePacing("paint-observed", default, Stopwatch.GetTimestamp());
                    if (exposure.Action == FramePacingStateMachine.WakeAction.ArmWait) ArmFrameWait(exposure.Ticket);
                }

                var frame = _framePacing.BeginPaint();
                if (frame.Action == FramePacingStateMachine.WakeAction.Render)
                {
                    var retainAuthorization = false;
                    try
                    {
                        if (!_framePacingBackend!.HasFrameAuthorization(frame.Ticket.WindowGeneration,
                                frame.Ticket.SwapChainGeneration, frame.Ticket.WaitToken))
                            _framePacingBackend.AuthorizeFrame(frame.Ticket.WindowGeneration,
                                frame.Ticket.SwapChainGeneration, frame.Ticket.WaitToken);
                        TraceFramePacing("render-start", frame.Ticket, Stopwatch.GetTimestamp());
                        _framePacingRenderActive = true;
                        try { _host?.Render(); }
                        finally { _framePacingRenderActive = false; }
                        TraceFramePacing("render-return", frame.Ticket, Stopwatch.GetTimestamp());
                        ApplyPendingViewport();
                        TickTransitionsIfActive();
                        var noPresent = _framePacingBackend!.FrameAuthorizationPending;
                        retainAuthorization = noPresent;
                        TraceFramePacing(noPresent ? "render-no-present-permit-retained" : "render-present-consumed-permit",
                            frame.Ticket, Stopwatch.GetTimestamp());
                        var next = noPresent ? _framePacing.RetainPermitAfterNoPresent() : _framePacing.CompletePaint();
                        TraceFramePacing("paint-complete", frame.Ticket, Stopwatch.GetTimestamp());
                        if (next.Action == FramePacingStateMachine.WakeAction.ArmWait) ArmFrameWait(next.Ticket);
                        if (next.Action == FramePacingStateMachine.WakeAction.Invalidate) InvalidateForPaint();
                        ResumeFramePacing();
                    }
                    catch (Exception exception)
                    {
                        _framePacingBackend?.CancelFrameAuthorization();
                        if (IsDeviceLoss(exception))
                        {
                            SuspendFramePacing();
                            _framePacingBackend!.RecreateAfterDeviceLoss();
                            _ = _framePacing.AbortPaint(deviceLost: true);
                            _ = _framePacing.SynchronizeSwapChainGeneration(_framePacingBackend.SwapChainGeneration);
                            ResumeFramePacing();
                        }
                        else
                        {
                            _framePacing.Dispose();
                            _fatalException ??= exception;
                            throw;
                        }
                    }
                    finally
                    {
                        if (!retainAuthorization) _framePacingBackend?.CancelFrameAuthorization();
                    }
                }
                return;
            }

            DisarmRenderTimer();
            _renderPending = false;
            _paintInvalidated = false;
            ApplyPendingViewport();
            TraceFramePacing("render-start", default, Stopwatch.GetTimestamp());
            _host?.Render();
            TraceFramePacing("render-return", default, Stopwatch.GetTimestamp());
            TickTransitionsIfActive();
        }
        finally
        {
            _ = NativeMethods.EndPaint(_windowHandle, ref paint);
        }
    }

    /// <summary>
    /// Drives the CSS transition clock while transitions are active. Each tick advances the runtime
    /// and requests a fresh frame; the host keeps re-requesting until the last transition finishes,
    /// then paints its end value exactly once and stops. Any window hosting a UiDocumentHost gets
    /// this behavior automatically.
    /// </summary>
    private void TickTransitionsIfActive()
    {
        if (_host is null || !_host.HasActiveTransitions)
        {
            return;
        }

        _host.TickTransitions(Environment.TickCount64);
    }

    private void MouseMoved(nint lParam)
    {
        ApplyPendingViewport();
        if (!_trackingMouse)
        {
            var tracking = new NativeMethods.TrackMouseEventData
            {
                Size = (uint)Marshal.SizeOf<NativeMethods.TrackMouseEventData>(),
                Flags = NativeMethods.TmeLeave,
                TrackWindow = _windowHandle,
            };
            _trackingMouse = NativeMethods.TrackMouseEvent(ref tracking);
        }

        var point = ToLogicalPoint(lParam);
        var nextCursor = _host?.PointerMoved(point) ?? CursorKind.Default;
        if (nextCursor != _cursor)
        {
            _cursor = nextCursor;
            SetCursor(_cursor);
        }
    }

    private void MouseWheel(nuint wParam, nint lParam, bool horizontal)
    {
        ApplyPendingViewport();
        // High word of wParam is the signed wheel delta in multiples of WHEEL_DELTA (120).
        var rawDelta = unchecked((short)((wParam >> 16) & 0xffff));
        var notches = rawDelta / 120f;

        // lParam here is screen coordinates, unlike every other mouse message's client-relative
        // lParam (see ToLogicalPoint) — must convert before it means anything to the host/layout.
        var screenPoint = new NativeMethods.Point
        {
            X = unchecked((short)((long)lParam & 0xffff)),
            Y = unchecked((short)(((long)lParam >> 16) & 0xffff)),
        };
        _ = NativeMethods.ScreenToClient(_windowHandle, ref screenPoint);
        var point = new PointF(screenPoint.X, screenPoint.Y);   // DPI-01: physical px (the engine owns the scale)
        if (horizontal)
        {
            _host?.MouseHorizontalWheelScrolled(point, notches);
        }
        else
        {
            _host?.MouseWheelScrolled(point, notches);
        }
    }

    private void QueueDpiAndViewport()
    {
        if (_windowHandle == nint.Zero)
        {
            return;
        }

        var dpi = NativeMethods.GetDpiForWindow(_windowHandle);
        _dpiScale = dpi == 0 ? 1f : dpi / 96f;
        if (NativeMethods.GetClientRect(_windowHandle, out var client) && client.Width > 0 && client.Height > 0)
        {
            _viewportUpdates.Queue(client.Width, client.Height, _dpiScale);
        }
    }

    private void ApplyPendingViewport()
    {
        if (_framePacingEnabled && _framePacingRenderActive) return;
        if (_host is null || !_viewportUpdates.TryTake(out var viewport))
        {
            return;
        }

        if (_appliedViewport == viewport)
        {
            return;
        }

        var resumePacing = _framePacingEnabled && _framePacing.CurrentPhase != FramePacingStateMachine.Phase.Disposed;
        if (resumePacing) SuspendFramePacing();
        _host.SetViewport(viewport.PixelWidth, viewport.PixelHeight, viewport.DpiScale);
        _appliedViewport = viewport;
        TraceFramePacing($"viewport-applied-{viewport.PixelWidth}x{viewport.PixelHeight}", default, Stopwatch.GetTimestamp());
        if (resumePacing) ResumeFramePacing();
    }

    private void ApplyDpiChange(nuint wParam, nint lParam)
    {
        var dpi = (uint)(wParam & 0xffff);
        _dpiScale = dpi == 0 ? 1f : dpi / 96f;
        var suggested = Marshal.PtrToStructure<NativeMethods.Rect>(lParam);
        _ = NativeMethods.SetWindowPos(
            _windowHandle,
            nint.Zero,
            suggested.Left,
            suggested.Top,
            Math.Max(1, suggested.Width),
            Math.Max(1, suggested.Height),
            NativeMethods.SwpNoActivate | NativeMethods.SwpNoZOrder);
        QueueDpiAndViewport();
    }

    private void ApplyMinimumSize(nint lParam)
    {
        var minimum = Marshal.PtrToStructure<NativeMethods.MinMaxInfo>(lParam);
        minimum.MinTrackSize.X = Math.Max(1, (int)MathF.Ceiling(_options.MinimumWidth * _dpiScale));
        minimum.MinTrackSize.Y = Math.Max(1, (int)MathF.Ceiling(_options.MinimumHeight * _dpiScale));
        Marshal.StructureToPtr(minimum, lParam, false);
    }

    private PointF ToLogicalPoint(nint lParam)
    {
        var packed = unchecked((long)lParam);
        var x = unchecked((short)(packed & 0xffff));
        var y = unchecked((short)((packed >> 16) & 0xffff));
        return new PointF(x, y);   // DPI-01: physical client px, same unit as the engine layout
    }

    /// <summary>The modifier keys down right now (the state at the time of the message being processed, Blink's WebInputEvent modifiers).</summary>
    private static UiModifiers CurrentModifiers()
    {
        var modifiers = UiModifiers.None;
        if ((NativeMethods.GetKeyState(NativeMethods.VkShift) & 0x8000) != 0) modifiers |= UiModifiers.Shift;
        if ((NativeMethods.GetKeyState(NativeMethods.VkControl) & 0x8000) != 0) modifiers |= UiModifiers.Control;
        if ((NativeMethods.GetKeyState(NativeMethods.VkMenu) & 0x8000) != 0) modifiers |= UiModifiers.Alt;
        if ((NativeMethods.GetKeyState(NativeMethods.VkLWin) & 0x8000) != 0 || (NativeMethods.GetKeyState(NativeMethods.VkRWin) & 0x8000) != 0) modifiers |= UiModifiers.Meta;
        return modifiers;
    }

    // GetCaretBlinkTime: INFINITE = the user turned blinking off, 0 = failure (use the Chrome default, 500 ms).
    private static TimeSpan? CaretBlinkInterval()
    {
        var milliseconds = NativeMethods.GetCaretBlinkTime();
        if (milliseconds == uint.MaxValue) return null;
        return TimeSpan.FromMilliseconds(milliseconds == 0 ? DefaultCaretBlinkMilliseconds : milliseconds);
    }

    // The caret blink timer restarts on every selection / value / focus change (Blink: StopCaretBlinkTimer in DidSetSelectionDeprecated, then StartBlinkCaret).
    private void OnCaretBlinkChanged(object? sender, EventArgs e)
    {
        if (_windowHandle == nint.Zero || _host is null) return;
        if (_host.CaretBlinkActive && _host.CaretBlinkInterval is { } interval)
            _ = NativeMethods.SetTimer(_windowHandle, CaretTimerId, (uint)Math.Max(1, interval.TotalMilliseconds), nint.Zero);
        else
            _ = NativeMethods.KillTimer(_windowHandle, CaretTimerId);
    }

    private static UiKey? MapKey(uint key) => key switch
    {
        0x08 => UiKey.Backspace,
        0x09 => UiKey.Tab,
        0x0D => UiKey.Enter,
        0x1B => UiKey.Escape,
        0x20 => UiKey.Space,
        0x23 => UiKey.End,
        0x24 => UiKey.Home,
        0x25 => UiKey.Left,
        0x26 => UiKey.Up,
        0x27 => UiKey.Right,
        0x28 => UiKey.Down,
        0x2E => UiKey.Delete,
        _ => null,
    };

    private static void SetCursor(CursorKind cursor)
    {
        var cursorId = cursor switch
        {
            CursorKind.Text => NativeMethods.IdcIBeam,
            CursorKind.Pointer => NativeMethods.IdcHand,
            _ => NativeMethods.IdcArrow,
        };
        _ = NativeMethods.SetCursor(NativeMethods.LoadCursorW(nint.Zero, new nint(cursorId)));
    }

    private void OnRenderRequested(object? sender, EventArgs e) => RequestRender();

    private void RequestRender()
    {
        if (Environment.CurrentManagedThreadId != _uiThreadId)
        {
            // Not the UI thread: the timer/paint flags below are plain fields and _windowHandle is zeroed by Dispose. Hop first
            // (the host itself never raises RenderRequested off-thread; this guards third parties).
            _ = _dispatcher?.Post(RequestRender);
            return;
        }

        if (_windowHandle == nint.Zero)
        {
            return;
        }

        if (_framePacingEnabled)
        {
            if (!NativeMethods.IsWindowVisible(_windowHandle) || NativeMethods.IsIconic(_windowHandle))
                SuspendFramePacing();
            var paced = _framePacing.RequestRender();
            TraceFramePacing("render-request", paced.Ticket, Stopwatch.GetTimestamp());
            if (paced.Action == FramePacingStateMachine.WakeAction.ArmWait) ArmFrameWait(paced.Ticket);
            if (paced.Action == FramePacingStateMachine.WakeAction.Invalidate) InvalidateForPaint();
            return;
        }

        _renderPending = true;
        TraceFramePacing("render-request", default, Stopwatch.GetTimestamp());
        if (_paintInvalidated || _renderTimerArmed)
        {
            return;
        }

        _renderTimerArmed = NativeMethods.SetTimer(
            _windowHandle,
            RenderTimerId,
            RenderFrameDelayMilliseconds,
            nint.Zero) != 0;
        TraceFramePacing("timer-armed", default, Stopwatch.GetTimestamp());
        if (!_renderTimerArmed)
        {
            InvalidateForPaint();
        }
    }

    private void OnRenderTimer()
    {
        TraceFramePacing("timer-fired", default, Stopwatch.GetTimestamp());
        DisarmRenderTimer();
        if (_renderPending)
        {
            InvalidateForPaint();
        }
    }

    private void InvalidateForPaint()
    {
        if (_windowHandle == nint.Zero || _paintInvalidated)
        {
            TraceFramePacing("invalidate-skipped", default, Stopwatch.GetTimestamp());
            return;
        }

        _paintInvalidated = true;
        var posted = NativeMethods.InvalidateRect(_windowHandle, nint.Zero, false);
        TraceFramePacing($"invalidate-result-{posted}", default, Stopwatch.GetTimestamp());
    }

    private void DisarmRenderTimer()
    {
        if (!_renderTimerArmed || _windowHandle == nint.Zero)
        {
            _renderTimerArmed = false;
            return;
        }

        _ = NativeMethods.KillTimer(_windowHandle, RenderTimerId);
        _renderTimerArmed = false;
    }

    private void SuspendFramePacing()
    {
        if (!_framePacingEnabled) return;
        TraceFramePacing($"suspend-enter-{_framePacing.CurrentPhase}", default, Stopwatch.GetTimestamp());
        if (_framePacing.CurrentPhase == FramePacingStateMachine.Phase.Waiting)
        {
            // Drain the one-shot callback before suspending; its publication represents a
            // consumed DXGI signal and must become a parked permit, not a lost wake.
            StopFrameWait(clearPublication: false);
            var publication = _frameSignalMailbox.Take();
            if (publication is not null && publication.Window == _windowHandle && !_disposed)
            {
                if (_framePacing.OnWaitSignaled(publication.Ticket).Action == FramePacingStateMachine.WakeAction.WakeUi)
                {
                    var ready = _framePacing.OnWake(publication.Ticket);
                    if (ready.Action == FramePacingStateMachine.WakeAction.Invalidate)
                    {
                        _framePacingBackend!.AuthorizeFrame(publication.Ticket.WindowGeneration,
                            publication.Ticket.SwapChainGeneration, publication.Ticket.WaitToken);
                        TraceFramePacing("suspend-adopted-signal", publication.Ticket, Stopwatch.GetTimestamp());
                    }
                }
            }
        }
        _ = _framePacing.Suspend();
        StopFrameWait(clearPublication: true);
        TraceFramePacing($"suspend-exit-{_framePacing.CurrentPhase}", default, Stopwatch.GetTimestamp());
    }

    private void ResumeFramePacing()
    {
        if (!_framePacingEnabled || _framePacing.CurrentPhase == FramePacingStateMachine.Phase.Disposed) return;
        if (_framePacingBackend is null || _windowHandle == nint.Zero) return;
        if (!NativeMethods.IsWindowVisible(_windowHandle) || NativeMethods.IsIconic(_windowHandle))
        {
            SuspendFramePacing();
            return;
        }
        var generationChange = _framePacing.SynchronizeSwapChainGeneration(
            _framePacingBackend.SwapChainGeneration, preserveReadyPermit: false);
        if (generationChange.Action == FramePacingStateMachine.WakeAction.ArmWait) ArmFrameWait(generationChange.Ticket);
        if (generationChange.Action == FramePacingStateMachine.WakeAction.Invalidate) InvalidateForPaint();
        var resumed = _framePacing.Resume();
        TraceFramePacing($"resume-action-{resumed.Action}", resumed.Ticket, Stopwatch.GetTimestamp());
        if (resumed.Action == FramePacingStateMachine.WakeAction.ArmWait) ArmFrameWait(resumed.Ticket);
        if (resumed.Action == FramePacingStateMachine.WakeAction.Invalidate) InvalidateForPaint();
    }

    private void ArmFrameWait(FramePacingStateMachine.Ticket ticket)
    {
        if (!_framePacingEnabled || _framePacingBackend is null || _windowHandle == nint.Zero) return;
        if (_frameWaitRegistration is not null) throw new InvalidOperationException("Only one DXGI wait may be registered at a time.");
        var handle = _framePacingBackend.FrameLatencyWaitableObject;
        if (handle == nint.Zero) throw new InvalidOperationException("The experimental frame pacer has no live DXGI waitable object.");
        TraceFramePacing($"wait-arm-handle-{handle.ToInt64():X}", ticket, Stopwatch.GetTimestamp());

        var waitSource = new EventWaitHandle(false, EventResetMode.AutoReset);
        waitSource.SafeWaitHandle = new SafeWaitHandle(handle, ownsHandle: false);
        var timer = NativeMethods.SetTimer(_windowHandle, FramePacingWatchdogTimerId,
            FramePacingWatchdogIntervalMilliseconds, nint.Zero);
        if (timer == 0)
        {
            waitSource.Dispose();
            throw new Win32Exception(Marshal.GetLastWin32Error(), "Could not arm the frame pacing watchdog.");
        }

        _frameWaitSource = waitSource;
        _frameWaitDeadline = Stopwatch.GetTimestamp() + FramePacingWatchdogTimeoutTicks;
        var publication = new FramePacingStateMachine.Signal(ticket, _windowHandle, 0);
        var callbackState = new FrameWaitCallbackState(this, publication);
        _frameWaitCallbackState = callbackState;
        try
        {
            _frameWaitRegistration = ThreadPool.RegisterWaitForSingleObject(
                waitSource,
                static (state, _) =>
                {
                    var callback = (FrameWaitCallbackState)state!;
                    try
                    {
                        callback.Owner._frameSignalMailbox.Publish(callback.Publication with { QpcTimestamp = Stopwatch.GetTimestamp() });
                        callback.Owner.TraceFramePacing("wait-callback-published", callback.Publication.Ticket, Stopwatch.GetTimestamp());
                        var post = Volatile.Read(ref FrameWakePostForTesting);
                        if (post is null)
                            _ = NativeMethods.PostMessageW(callback.Publication.Window, NativeMethods.WmFramePacingWake, 0, nint.Zero);
                        else
                            _ = post(callback.Publication.Window, NativeMethods.WmFramePacingWake);
                    }
                    finally
                    {
                        callback.Completed.Set();
                    }
                },
                callbackState, Timeout.Infinite, executeOnlyOnce: true);
        }
        catch
        {
            _ = NativeMethods.KillTimer(_windowHandle, FramePacingWatchdogTimerId);
            _frameWaitSource = null;
            waitSource.Dispose();
            _frameWaitCallbackState?.Completed.Dispose();
            _frameWaitCallbackState = null;
            throw;
        }
    }

    private void ConsumePublishedFrameSignal()
    {
        var publication = _frameSignalMailbox.Take();
        if (publication is null || publication.Window != _windowHandle || _disposed) return;
        TraceFramePacing("wait-signal-consumed", publication.Ticket, publication.QpcTimestamp);
        var signal = _framePacing.OnWaitSignaled(publication.Ticket);
        if (signal.Action != FramePacingStateMachine.WakeAction.WakeUi) return;
        StopFrameWait(clearPublication: false);
        var ready = _framePacing.OnWake(publication.Ticket);
        if (ready.Action == FramePacingStateMachine.WakeAction.Invalidate)
        {
            _framePacingBackend!.AuthorizeFrame(publication.Ticket.WindowGeneration,
                publication.Ticket.SwapChainGeneration, publication.Ticket.WaitToken);
            _frameWaitTimeoutRecoveries = 0;
            InvalidateForPaint();
        }
    }

    private void OnFramePacingWatchdog()
    {
        if (_frameSignalMailbox.Peek() is not null)
        {
            ConsumePublishedFrameSignal();
            return;
        }
        if (Stopwatch.GetTimestamp() < _frameWaitDeadline) return;

        StopFrameWait(clearPublication: false);
        if (_frameSignalMailbox.Peek() is not null)
        {
            // A DXGI signal can race the timeout check while Unregister waits for the callback.
            // It is still a real permit, so collect it before advancing the wait token.
            ConsumePublishedFrameSignal();
            return;
        }
        if (_frameWaitTimeoutRecoveries++ != 0)
        {
            _framePacing.Dispose();
            throw new TimeoutException("DXGI did not signal two bounded frame pacing waits; the experimental scheduler stopped without presenting.");
        }

        Trace.TraceWarning("DXGI frame wait exceeded 5 seconds; preserving damage and rearming once.");
        var retry = _framePacing.RetryTimedOutWait();
        if (retry.Action == FramePacingStateMachine.WakeAction.ArmWait) ArmFrameWait(retry.Ticket);
    }

    private void StopFrameWait(bool clearPublication)
    {
        if (_windowHandle != nint.Zero) _ = NativeMethods.KillTimer(_windowHandle, FramePacingWatchdogTimerId);
        var registration = _frameWaitRegistration;
        _frameWaitRegistration = null;
        if (registration is not null)
        {
            using var callbacksDone = new ManualResetEvent(false);
            var unregisterRequested = registration.Unregister(callbacksDone);
            TraceFramePacing($"wait-unregister-pending-{unregisterRequested}", default, Stopwatch.GetTimestamp(),
                ownerThreadId: Environment.CurrentManagedThreadId);
            if (unregisterRequested)
            {
                _ = callbacksDone.WaitOne();
            }
            else
            {
                // One-shot waits can already be detached while their callback is still posting.
                _frameWaitCallbackState?.Completed.Wait();
            }
        }
        _frameWaitSource?.Dispose();
        _frameWaitSource = null;
        _frameWaitCallbackState?.Completed.Dispose();
        _frameWaitCallbackState = null;
        if (clearPublication) _frameSignalMailbox.Clear();
    }

    private void StopFramePacingBeforeDestroy()
    {
        _framePacing.Dispose();
        StopFrameWait(clearPublication: true);
    }

    private static bool IsDeviceLoss(Exception exception)
    {
        if (exception is SharpGenException sharp)
            return sharp.ResultCode == Vortice.DXGI.ResultCode.DeviceRemoved ||
                sharp.ResultCode == Vortice.DXGI.ResultCode.DeviceReset;
        return exception.HResult is unchecked((int)0x887A0005) or unchecked((int)0x887A0007);
    }

    private void TraceFramePacing(string name, FramePacingStateMachine.Ticket ticket, long qpc, long inputSequence = 0, int ownerThreadId = 0) =>
        FramePacingTraceForTesting?.Invoke(string.Join(',', name, qpc, inputSequence, ticket.WindowGeneration,
            ticket.SwapChainGeneration, ticket.WaitToken, _framePacing.RequestEpoch, ownerThreadId,
            ownerThreadId == 0 ? 0 : NativeMethods.GetCurrentThreadId()));

    private sealed class FrameWaitCallbackState(NativeWindow owner, FramePacingStateMachine.Signal publication)
    {
        internal NativeWindow Owner { get; } = owner;
        internal FramePacingStateMachine.Signal Publication { get; } = publication;
        internal ManualResetEventSlim Completed { get; } = new(false);
    }

    private void ThrowIfDisposed() => ObjectDisposedException.ThrowIf(_disposed, this);

    public void Dispose()
    {
        TraceFramePacing("dispose-enter", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
        if (_disposed)
        {
            return;
        }

        _framePacing.Dispose();
        StopFrameWait(clearPublication: true);

        // Shut the dispatcher down BEFORE any native free: pending posted work is discarded unrun, new Post returns false, so a foreign
        // thread inside StateHasChanged can no longer reach host or window state while it is being torn down.
        _dispatcher?.Shutdown();
        if (_host is not null)
        {
            _host.RenderRequested -= OnRenderRequested;
            _host.CaretBlinkChanged -= OnCaretBlinkChanged;
            _host.Dispose();
            _host = null;
        }

        if (_windowHandle != nint.Zero)
        {
            DisarmRenderTimer();
            _ = NativeMethods.KillTimer(_windowHandle, CaretTimerId);
            _ = NativeMethods.DestroyWindow(_windowHandle);
            _windowHandle = nint.Zero;
        }

        // Destroyed last: a wake posted before Shutdown is still delivered and finds an empty queue.
        _dispatcherWindow?.Dispose();
        _dispatcherWindow = null;

        if (_selfHandle.IsAllocated)
        {
            _selfHandle.Free();
        }

        _disposed = true;
        FrameWakePostForTesting = null;
        NestedPumpForTesting = null;
        OwnerCommandForTesting = null;
        FramePacingTraceForTesting = null;
        MessagePumpTraceForTesting = null;
        ShowNoActivateForTesting = false;
        TraceFramePacing("dispose-exit", default, Stopwatch.GetTimestamp(), ownerThreadId: Environment.CurrentManagedThreadId);
        GC.SuppressFinalize(this);
    }
}
