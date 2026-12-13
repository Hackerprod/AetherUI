using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Reflection;
using Microsoft.Win32.SafeHandles;
using AetherUI.Primitives;
using AetherUI.Dom;
using AetherUI.Rendering;
using AetherUI.Runtime;
using AetherUI.Windows.Graphics;
using AetherUI.Windows.Hosting;
using AetherUI.Windows.Interop;

if (args.Contains("--close-smoke", StringComparer.Ordinal))
{
    RunWin32CloseSmoke();
    return;
}

if (args.Contains("--visual", StringComparer.Ordinal))
{
    var visualDriver = args.FirstOrDefault(argument => argument is "warp" or "hardware") ?? "warp";
    RunVisualComparison(visualDriver);
    return;
}

if (args.Contains("--native-host", StringComparer.Ordinal))
{
    RunNativeWindowHostProbe(args.Contains("--paced", StringComparer.Ordinal),
        args.Contains("--hardware", StringComparer.Ordinal) ? "hardware" : "warp",
        args.Contains("--visual-host", StringComparer.Ordinal));
    return;
}

if (!OperatingSystem.IsWindows()) throw new PlatformNotSupportedException();
var driver = args.FirstOrDefault()?.ToLowerInvariant() ?? "warp";
if (driver is not ("warp" or "hardware")) throw new ArgumentException("Use warp or hardware.");
var forceWarp = driver == "warp";
var forceHardware = driver == "hardware";
var hwnd = Win32.CreateWindowExW(0, "STATIC", "AetherUI pacing probe", 0, 0, 0, 800, 600,
    nint.Zero, nint.Zero, nint.Zero, nint.Zero);
if (hwnd == nint.Zero) throw new InvalidOperationException($"CreateWindowExW failed: {Marshal.GetLastWin32Error()}");

var rows = new List<string> { "mode,driver,event_qpc,signal_qpc,render_start_qpc,present_return_qpc,latency_ms" };
try
{
    var commands = new PaintCommand[]
    {
        new FillRoundedRectangleCommand(new RectF(0, 0, 800, 600), CornerRadii.Zero,
            new ColorRgba(.08f, .12f, .18f, 1f)),
        new FillRoundedRectangleCommand(new RectF(20, 20, 300, 180), CornerRadii.Uniform(14),
            new ColorRgba(.2f, .6f, .9f, 1f)),
    };
    var displayList = new DisplayList(commands);
    Run(false, "timer16", forceWarp, forceHardware, hwnd, displayList, rows);
    Run(true, "dxgiWait", forceWarp, forceHardware, hwnd, displayList, rows);
    var outputDirectory = Path.Combine(Environment.CurrentDirectory, "artifacts", "visible-login-trace");
    Directory.CreateDirectory(outputDirectory);
    var output = Path.Combine(outputDirectory, $"pacing-{driver}-hidden-hwnd.csv");
    File.WriteAllLines(output, rows);
    Report(rows, output, driver);
}
finally
{
    _ = Win32.DestroyWindow(hwnd);
}

static void Run(bool paced, string mode, bool forceWarp, bool forceHardware, nint hwnd,
    DisplayList displayList, List<string> rows)
{
    using var backend = new WindowsDirect2DRenderModule(enableFramePacing: paced,
        forceWarp: forceWarp, forceHardware: forceHardware).Create(
            new WindowsRenderTarget(hwnd), new RenderViewport(800, 600, 1f));
    var gate = (IFramePresentGate)backend;
    EventWaitHandle? waitSource = null;
    if (paced)
    {
        waitSource = new EventWaitHandle(false, EventResetMode.AutoReset);
        waitSource.SafeWaitHandle = new SafeWaitHandle(gate.FrameLatencyWaitableObject, ownsHandle: false);
    }

    try
    {
        // First-frame contract: no call reaches Present unless the one-shot DXGI object signals.
        for (var index = 0; index < 24; index++)
        {
            var eventQpc = Stopwatch.GetTimestamp();
            long signalQpc;
            if (paced)
            {
                if (!waitSource!.WaitOne(TimeSpan.FromSeconds(5)))
                    throw new TimeoutException($"{driverName(forceWarp, forceHardware)} waitable object did not signal.");
                signalQpc = Stopwatch.GetTimestamp();
                gate.AuthorizeFrame(1, gate.SwapChainGeneration, index + 1);
            }
            else
            {
                Thread.Sleep(16);
                signalQpc = Stopwatch.GetTimestamp();
            }

            var renderStart = Stopwatch.GetTimestamp();
            backend.Render(displayList, new ColorRgba(.01f, .01f, .015f, 1f));
            var presentReturn = Stopwatch.GetTimestamp();
            rows.Add(string.Join(',', mode, driverName(forceWarp, forceHardware), eventQpc, signalQpc,
                renderStart, presentReturn, ((presentReturn - eventQpc) * 1000d / Stopwatch.Frequency).ToString("F3", System.Globalization.CultureInfo.InvariantCulture)));
            Thread.Sleep(100);
        }

        var changedCommands = displayList.Commands.ToArray();
        changedCommands[1] = new FillRoundedRectangleCommand(new RectF(20, 20, 300, 180), CornerRadii.Uniform(14),
            new ColorRgba(.85f, .35f, .25f, 1f));
        var changedDisplayList = new DisplayList(changedCommands);
        if (paced)
        {
            if (!waitSource!.WaitOne(TimeSpan.FromSeconds(5))) throw new TimeoutException("No permit for incremental-path diagnostic.");
            gate.AuthorizeFrame(1, gate.SwapChainGeneration, 25);
        }
        else Thread.Sleep(16);
        var incrementalSequenceBefore = ((Direct2DRenderBackend)backend).SuccessfulPresentSequence;
        if (backend is not IIncrementalRenderBackend incremental ||
            !incremental.TryRenderIncremental(changedDisplayList, new ColorRgba(.01f, .01f, .015f, 1f)))
            throw new InvalidOperationException("Backend incremental-path diagnostic was rejected.");
        var concreteBackend = (Direct2DRenderBackend)backend;
        if (concreteBackend.SuccessfulPresentSequence <= incrementalSequenceBefore || concreteBackend.LastPresentStatusCode != 0)
            throw new InvalidOperationException("Incremental backend diagnostic did not issue an S_OK Present.");
        Console.WriteLine($"{mode} {driverName(forceWarp, forceHardware)} separate hidden-backend incremental diagnostic PASS seq={concreteBackend.SuccessfulPresentSequence} status=0x{concreteBackend.LastPresentStatusCode:X8}");

        if (paced)
        {
            // No-token render must fail at the backend Present gate.
            try
            {
                backend.Render(displayList, new ColorRgba(.01f, .01f, .015f, 1f));
                throw new InvalidOperationException("Renderer accepted a Present without a frame permit.");
            }
            catch (InvalidOperationException exception) when (exception.Message.Contains("fresh DXGI frame permit", StringComparison.Ordinal))
            {
            }

            var oldGeneration = gate.SwapChainGeneration;
            gate.CancelFrameAuthorization();
            backend.Resize(804, 604, 1f);
            if (gate.SwapChainGeneration <= oldGeneration)
                throw new InvalidOperationException("Resize did not advance the swap-chain generation.");
            var oldTokenRejected = false;
            try { gate.AuthorizeFrame(1, oldGeneration, 99); }
            catch (InvalidOperationException) { oldTokenRejected = true; }
            if (!oldTokenRejected) throw new InvalidOperationException("Resize accepted a token from the old swap-chain generation.");
            if (!waitSource!.WaitOne(TimeSpan.FromSeconds(5))) throw new TimeoutException("No wait signal after resize.");
            gate.AuthorizeFrame(1, gate.SwapChainGeneration, 100);
            backend.Render(displayList, new ColorRgba(.01f, .01f, .015f, 1f));
        }
    }
    finally
    {
        waitSource?.Dispose(); // non-owning SafeWaitHandle: backend closes the DXGI handle after unregister.
    }
}

static void RunNativeWindowHostProbe(bool paced, string driver, bool visualOnly = false)
{
    var percentileGate = new[] { 9d, 1d, 5d, 3d, 7d };
    if (Percentile(percentileGate, .50) != 5d || Percentile(percentileGate, .95) != 9d)
        throw new InvalidOperationException("Percentile order-independence contract failed.");
    Environment.SetEnvironmentVariable("AETHERUI_EXPERIMENTAL_FRAME_PACING", paced ? "1" : null);
    Environment.SetEnvironmentVariable("AETHERUI_EXPERIMENTAL_FRAME_PACING_DRIVER", driver);
    var outputDirectory = Path.Combine(Environment.CurrentDirectory, "artifacts", "visible-login-trace");
    Directory.CreateDirectory(outputDirectory);
    var runId = DateTime.UtcNow.ToString("yyyyMMdd-HHmmss-fff", System.Globalization.CultureInfo.InvariantCulture);
    var debugPath = Path.Combine(outputDirectory, $"native-window-debug-{driver}-{(paced ? "dxgi" : "timer16")}-{runId}.csv");
    var offsetPath = Path.Combine(outputDirectory, $"native-window-scroll-offsets-{driver}-{(paced ? "dxgi" : "timer16")}-{runId}.csv");
    const int traceCapacity = 20000;
    var traces = new System.Collections.Concurrent.ConcurrentQueue<string>();
    var traceCount = 0;
    var traceOverflow = 0;
    void AddTrace(string line)
    {
        line = NormalizeProbeCsvRow(line);
        if (Interlocked.Increment(ref traceCount) > traceCapacity)
        {
            Interlocked.Exchange(ref traceOverflow, 1);
            return;
        }
        traces.Enqueue(line);
    }
    void WriteTrace(string path)
    {
        var lines = traces.ToArray();
        foreach (var line in lines) ValidateProbeCsvRow(line);
        File.WriteAllLines(path, new[] { "event,qpc,input_sequence,window_generation,swapchain_generation,wait_token,request_epoch,managed_thread_id,native_thread_id" }.Concat(lines));
    }
    var frameReturned = Enumerable.Range(0, 40).Select(_ => new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously)).ToArray();
    var inputAcknowledged = Enumerable.Range(0, 48).Select(_ => new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously)).ToArray();
    var inputPresented = Enumerable.Range(0, 48).Select(_ => new TaskCompletionSource<long>(TaskCreationOptions.RunContinuationsAsynchronously)).ToArray();
    var backendFrameSequenceAtStart = -1L;
    var anyBackendFrameSequenceAtStart = -1L;
    var inputWatermarkAtStart = 0;
    var incrementalCountAtStart = 0L;
    var scrollCountAtStart = 0L;
    var lastAppliedInputSequence = 0;
    var backendFrameSequence = -1L;
    long fullPresents = 0, incrementalPresents = 0, scrollPresents = 0;
    var closeAcknowledged = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var unregisterWaitingForCallback = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var rendered = 0;
    var serialPresentSequences = new List<long>(24);
    using var callback2Entered = new ManualResetEventSlim(false);
    using var nestedPumpEntered = new ManualResetEventSlim(false);
    using var nestedPumpFinished = new ManualResetEventSlim(false);
    using var finalCallbackEntered = new ManualResetEventSlim(false);
    using var releaseFinalCallback = new ManualResetEventSlim(false);
    var windowReady = new TaskCompletionSource<nint>(TaskCreationOptions.RunContinuationsAsynchronously);
    var positionAcknowledged = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var noopPositionAcknowledged = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var visualCaptureArmed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var visualCaptureCompleted = new TaskCompletionSource<CapturedFrame>(TaskCreationOptions.RunContinuationsAsynchronously);
    var visualScrollOffset = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
    var serialScrollOffset = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
    var burstScrollOffset = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
    Direct2DRenderBackend? visualCaptureBackend = null;
    var armVisualCapture = 0;
    var visualCapturePending = 0;
    var callbackCount = 0;
    var blockFinalCallback = 0;
    var ownerCommandCount = 0;
    var expectFinalUnregister = 0;
    NativeWindow window = null!;
    var fixtureComponent = new ScrollProbeComponent();

    void TraceProbePhase(string name) => AddTrace(string.Join(',', name, Stopwatch.GetTimestamp(), 0, 0, 0, 0, 0,
        Environment.CurrentManagedThreadId, NativeMethods.GetCurrentThreadId()));
    void TraceInputDispatched(int sequence) => AddTrace(string.Join(',', "input-dispatched", Stopwatch.GetTimestamp(), sequence,
        0, 0, 0, 0, Environment.CurrentManagedThreadId, NativeMethods.GetCurrentThreadId()));

    NativeWindow.FramePacingTraceForTesting = line =>
    {
        AddTrace(line);
        if (line.StartsWith("wait-arm-", StringComparison.Ordinal) ||
            line.StartsWith("wait-callback-", StringComparison.Ordinal) ||
            line.StartsWith("wm-wake-", StringComparison.Ordinal) ||
            line.StartsWith("wm-paint-", StringComparison.Ordinal) ||
            line.StartsWith("watchdog-", StringComparison.Ordinal) ||
            line.StartsWith("wm-show-", StringComparison.Ordinal) ||
            line.StartsWith("wm-dpi-", StringComparison.Ordinal) ||
            line.StartsWith("wm-windowposchanged", StringComparison.Ordinal) ||
            line.StartsWith("suspend-", StringComparison.Ordinal) ||
            line.StartsWith("resume-", StringComparison.Ordinal) ||
            line.StartsWith("invalidate-", StringComparison.Ordinal) ||
            line.StartsWith("wm-size-", StringComparison.Ordinal) ||
            line.StartsWith("owner-command-ack", StringComparison.Ordinal) ||
            line.StartsWith("wait-unregister-pending-", StringComparison.Ordinal) ||
            line.StartsWith("close-owner-ack", StringComparison.Ordinal) ||
            line.StartsWith("wmclose-handler-", StringComparison.Ordinal) ||
            line.StartsWith("destroy-owner-", StringComparison.Ordinal) ||
            line.StartsWith("run-loop-", StringComparison.Ordinal) ||
            line.StartsWith("dispose-", StringComparison.Ordinal) ||
            line.StartsWith("ncdestroy-", StringComparison.Ordinal) ||
            line.StartsWith("wndproc-return-", StringComparison.Ordinal) ||
            line.StartsWith("getmessage-result-", StringComparison.Ordinal) ||
            line.StartsWith("getmessage-after-close-", StringComparison.Ordinal) ||
            line.StartsWith("teardown-peek-removed", StringComparison.Ordinal) ||
            line.StartsWith("dispose-peek-removed", StringComparison.Ordinal))
        {
            // Timing rows remain memory-only; the driver writes the bounded buffer after the phase.
        }
        if (line.StartsWith("render-start,", StringComparison.Ordinal))
        {
            var backend = GetHostDiagnosticBackend(window);
            backendFrameSequenceAtStart = backend.SuccessfulPresentSequence;
            anyBackendFrameSequenceAtStart = backend.BackendFrameSequence;
            inputWatermarkAtStart = Volatile.Read(ref lastAppliedInputSequence);
            var metricsAtStart = GetHostMetrics(window);
            incrementalCountAtStart = metricsAtStart.IncrementalRenderCalls;
            scrollCountAtStart = metricsAtStart.ScrollCompositions;
        }
        else if (line.StartsWith("render-return,", StringComparison.Ordinal))
        {
            var backend = GetHostDiagnosticBackend(window);
            var after = backend.SuccessfulPresentSequence;
            var metrics = GetHostMetrics(window);
            if (backend.BackendFrameSequence > anyBackendFrameSequenceAtStart && backend.LastPresentStatusCode != 0)
                AddTrace(string.Join(',', $"present-nonzero-status-{backend.LastPresentStatusCode}-input-watermark-{inputWatermarkAtStart}",
                    line.Split(',')[1], backend.BackendFrameSequence, 0, 0, 0, 0, Environment.CurrentManagedThreadId, NativeMethods.GetCurrentThreadId()));
            if (after > backendFrameSequenceAtStart)
            {
                if (metrics.IncrementalRenderCalls > incrementalCountAtStart) Interlocked.Increment(ref incrementalPresents);
                else if (metrics.ScrollCompositions > scrollCountAtStart) Interlocked.Increment(ref scrollPresents);
                else Interlocked.Increment(ref fullPresents);
                var returnFields = line.Split(',');
                if (returnFields.Length != 9) throw new InvalidDataException("render-return trace has an unexpected field count.");
                AddTrace(string.Join(',', $"successful-present-input-{inputWatermarkAtStart}", returnFields[1],
                    after, returnFields[3], returnFields[4], returnFields[5], returnFields[6], returnFields[7], returnFields[8]));
                for (var sequence = 1; sequence <= Math.Min(48, inputWatermarkAtStart); sequence++)
                    inputPresented[sequence - 1].TrySetResult(after);
                backendFrameSequence = after;
            }
            var index = Interlocked.Increment(ref rendered) - 1;
            if ((uint)index < (uint)frameReturned.Length) frameReturned[index].TrySetResult();
            if (Interlocked.Exchange(ref visualCapturePending, 0) != 0)
            {
                try
                {
                    visualCaptureCompleted.TrySetResult(visualCaptureBackend!.TakeDiagnosticCapture(1));
                    visualScrollOffset.TrySetResult(GetHostScrollOffset(window));
                }
                catch (Exception exception) { visualCaptureCompleted.TrySetException(exception); }
            }
        }
        else if (line.StartsWith("scroll-applied,", StringComparison.Ordinal))
        {
            var sequence = int.Parse(line.Split(',')[2], System.Globalization.CultureInfo.InvariantCulture);
            Volatile.Write(ref lastAppliedInputSequence, sequence);
            if ((uint)(sequence - 1) < (uint)inputAcknowledged.Length) inputAcknowledged[sequence - 1].TrySetResult();
        }
        else if (line.StartsWith("close-owner-ack,", StringComparison.Ordinal)) closeAcknowledged.TrySetResult();
        else if (line.StartsWith("wait-unregister-pending-", StringComparison.Ordinal) &&
            Volatile.Read(ref expectFinalUnregister) != 0) unregisterWaitingForCallback.TrySetResult();
    };
    NativeWindow.MessagePumpTraceForTesting = line =>
    {
        if (line.Contains("msg=0x5 ", StringComparison.Ordinal) || line.Contains("msg=0x8341 ", StringComparison.Ordinal) ||
            line.Contains("msg=0xF ", StringComparison.Ordinal) || line.Contains("msg=0x113 ", StringComparison.Ordinal) ||
            line.Contains("WM_QUIT", StringComparison.Ordinal))
            AddTrace(string.Join(',', "pump", Stopwatch.GetTimestamp(), 0, 0, 0, 0, 0, Environment.CurrentManagedThreadId, NativeMethods.GetCurrentThreadId()));
    };
    NativeWindow.ShowNoActivateForTesting = true;
    NativeWindow.NestedPumpForTesting = hwnd =>
    {
        nestedPumpEntered.Set();
        try
        {
            while (true)
            {
                var result = NativeMethods.GetMessageW(out var message, nint.Zero, 0, 0);
                if (result <= 0 || message.Value == NativeMethods.WmFramePacingNestedPumpExit) break;
                NativeMethods.TranslateMessage(ref message);
                NativeMethods.DispatchMessageW(ref message);
            }
        }
        finally
        {
            nestedPumpFinished.Set();
        }
    };
    NativeWindow.OwnerCommandForTesting = hwnd =>
    {
        if (Interlocked.Exchange(ref armVisualCapture, 0) != 0)
        {
            visualCaptureBackend = GetHostDiagnosticBackend(window);
            var capture = new CaptureRequest(1, visualCaptureBackend.DiagnosticTargetPixelWidth,
                visualCaptureBackend.DiagnosticTargetPixelHeight, visualCaptureBackend.DiagnosticTargetDpiScale);
            visualCaptureBackend.BeginDiagnosticCapture(capture);
            Interlocked.Exchange(ref visualCapturePending, 1);
            visualCaptureArmed.TrySetResult();
            return;
        }
        var commandNumber = Interlocked.Increment(ref ownerCommandCount);
        if (commandNumber == 3) { serialScrollOffset.TrySetResult(GetHostScrollOffset(window)); return; }
        if (commandNumber == 4) { burstScrollOffset.TrySetResult(GetHostScrollOffset(window)); return; }
        if (!NativeMethods.SetWindowPos(hwnd, nint.Zero, -30000, -30000, 900, 700,
            NativeMethods.SwpNoActivate | NativeMethods.SwpNoZOrder))
            throw new InvalidOperationException("Owner-thread SetWindowPos failed in the host probe.");
        if (commandNumber == 1) positionAcknowledged.TrySetResult();
        else noopPositionAcknowledged.TrySetResult();
    };
    NativeWindow.FrameWakePostForTesting = (hwnd, message) =>
    {
        var ordinal = Interlocked.Increment(ref callbackCount);
        if (!paced) return NativeMethods.PostMessageW(hwnd, message, 0, nint.Zero);
        if (ordinal == 1)
        {
            var posted = NativeMethods.PostMessageW(hwnd, message, 0, nint.Zero);
            return posted;
        }
        if (ordinal == 2)
        {
            callback2Entered.Set();
            TraceProbePhase("probe-second-callback-post-failed-wake-pending");
            return false;
        }
        if (Volatile.Read(ref blockFinalCallback) != 0)
        {
            TraceProbePhase("probe-final-callback-entered-blocked");
            finalCallbackEntered.Set();
            _ = releaseFinalCallback.Wait(TimeSpan.FromSeconds(8));
            TraceProbePhase("probe-final-callback-released");
            return false;
        }
        return NativeMethods.PostMessageW(hwnd, message, 0, nint.Zero);
    };

    var options = new UiHostOptions
    {
        Title = $"AetherUI frame pacing {driver} {(paced ? "paced" : "baseline")}",
        Width = 800,
        Height = 600,
        InitialWindowBounds = new WindowBounds(-2048, -256, 800, 600),
    };
    window = new NativeWindow(options);
    var driverTask = Task.Run(async () =>
    {
        var phase = "start";
        try
        {
            phase = "window-ready";
            var hwnd = await windowReady.Task.WaitAsync(TimeSpan.FromSeconds(8));
            phase = "first-frame";
            await frameReturned[0].Task.WaitAsync(TimeSpan.FromSeconds(10));
            if (visualOnly)
            {
                Interlocked.Exchange(ref armVisualCapture, 1);
                if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmFramePacingOwnerCommand, 2, nint.Zero))
                    throw new InvalidOperationException("Could not post visual capture arm command.");
                await visualCaptureArmed.Task.WaitAsync(TimeSpan.FromSeconds(8));
                var screenX = -2030;
                var screenY = -210;
                var packed = unchecked((int)((ushort)(short)screenX | ((uint)(ushort)(short)screenY << 16)));
                var wheel = unchecked((nuint)(uint)(-120 << 16));
                TraceInputDispatched(1);
                if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmMouseWheel, wheel, new nint(packed)))
                    throw new InvalidOperationException("Could not post visual fixture wheel input.");
                await inputAcknowledged[0].Task.WaitAsync(TimeSpan.FromSeconds(8));
                var frame = await visualCaptureCompleted.Task.WaitAsync(TimeSpan.FromSeconds(8));
                var scrollOffset = await visualScrollOffset.Task.WaitAsync(TimeSpan.FromSeconds(8));
                var visualPath = Path.Combine(outputDirectory, $"visual-host-{driver}-{(paced ? "dxgiWait" : "timer16")}-{frame.PixelWidth}x{frame.PixelHeight}-dpi{frame.DpiScale}-wheel1.bgra");
                File.WriteAllBytes(visualPath, frame.BgraPremultiplied);
                Console.WriteLine($"visual host capture {driver} {(paced ? "DXGI" : "timer16")}: {frame.PixelWidth}x{frame.PixelHeight} dpi={frame.DpiScale} scrollOffset={scrollOffset} inputSequence=1 bytes={frame.BgraPremultiplied.Length} sha256={Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(frame.BgraPremultiplied))} readback_qpc={frame.ReadbackStartTicks}..{frame.ReadbackEndTicks} path={visualPath}");
                if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmClose, 0, nint.Zero))
                    throw new InvalidOperationException("Could not post visual host close command.");
                await closeAcknowledged.Task.WaitAsync(TimeSpan.FromSeconds(8));
                return;
            }
            if (paced)
            {
                phase = "nested-pump-start";
                _ = NativeMethods.PostMessageW(hwnd, NativeMethods.WmFramePacingNestedPump, 0, nint.Zero);
                if (!nestedPumpEntered.Wait(TimeSpan.FromSeconds(8))) throw new TimeoutException("Nested pump did not start.");
                _ = NativeMethods.PostMessageW(hwnd, NativeMethods.WmPaint, 0, nint.Zero);
                TraceProbePhase("probe-nested-pump-while-wake-pending");
                phase = "second-callback";
                if (!callback2Entered.Wait(TimeSpan.FromSeconds(8))) throw new TimeoutException("Second one-shot callback did not arrive.");
                phase = "nested-frame";
                await frameReturned[1].Task.WaitAsync(TimeSpan.FromSeconds(8));
                _ = NativeMethods.PostMessageW(hwnd, NativeMethods.WmFramePacingNestedPumpExit, 0, nint.Zero);
                phase = "nested-pump-exit";
                if (!nestedPumpFinished.Wait(TimeSpan.FromSeconds(8))) throw new TimeoutException("Nested message pump did not exit.");
            }

            var beforeResize = Volatile.Read(ref rendered);
            phase = "resize-owner-ack";
            if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmFramePacingOwnerCommand, 0, nint.Zero))
                throw new InvalidOperationException("Could not post owner-thread SetWindowPos command.");
            await positionAcknowledged.Task.WaitAsync(TimeSpan.FromSeconds(8));
            phase = "resize-frame";
            await frameReturned[Math.Min(beforeResize, frameReturned.Length - 1)].Task.WaitAsync(TimeSpan.FromSeconds(8));

            var beforeNoop = Volatile.Read(ref rendered);
            phase = "noop-owner-ack";
            if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmFramePacingOwnerCommand, 1, nint.Zero))
                throw new InvalidOperationException("Could not post owner-thread no-op resize command.");
            await noopPositionAcknowledged.Task.WaitAsync(TimeSpan.FromSeconds(8));
            phase = "noop-settle";
            await Task.Delay(200);
            if (Volatile.Read(ref rendered) != beforeNoop)
                throw new InvalidOperationException("No-op SetWindowPos caused an unexpected render.");


            for (var index = 0; index < 24; index++)
            {
                phase = $"serial-wheel-input-{index + 1}";
                var before = Volatile.Read(ref rendered);
                var beforePresentSequence = GetHostDiagnosticBackend(window).SuccessfulPresentSequence;
                var screenX = -29900;
                var screenY = -29900;
                var packed = unchecked((int)((ushort)(short)screenX | ((uint)(ushort)(short)screenY << 16)));
                var wheel = unchecked((nuint)(uint)(-120 << 16));
                TraceInputDispatched(index + 1);
                if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmMouseWheel, wheel, new nint(packed)))
                    throw new InvalidOperationException("Could not post wheel input to the offscreen HWND.");
                await inputAcknowledged[index].Task.WaitAsync(TimeSpan.FromSeconds(8));
                phase = $"serial-wheel-frame-{index + 1}";
                await frameReturned[Math.Min(before, frameReturned.Length - 1)].Task.WaitAsync(TimeSpan.FromSeconds(8));
                var presentSequence = await inputPresented[index].Task.WaitAsync(TimeSpan.FromSeconds(8));
                if (presentSequence <= beforePresentSequence)
                    throw new InvalidOperationException($"Serial wheel {index + 1} did not pair to a successful Present after render start.");
                serialPresentSequences.Add(presentSequence);
                await Task.Delay(100);
            }
            if (serialPresentSequences.Distinct().Count() != 24)
                throw new InvalidOperationException("Serial wheels did not each pair to a distinct successful Present sequence.");

            phase = "serial-scroll-offset-diagnostic";
            if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmFramePacingOwnerCommand, 2, nint.Zero))
                throw new InvalidOperationException("Could not post serial offset diagnostic command.");
            var serialOffset = await serialScrollOffset.Task.WaitAsync(TimeSpan.FromSeconds(8));

            var burstFrame = Volatile.Read(ref rendered);
            for (var index = 0; index < 24; index++)
            {
                var screenX = -29900;
                var screenY = -29900;
                var packed = unchecked((int)((ushort)(short)screenX | ((uint)(ushort)(short)screenY << 16)));
                var wheel = unchecked((nuint)(uint)(-120 << 16));
                TraceInputDispatched(index + 25);
                if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmMouseWheel, wheel, new nint(packed)))
                    throw new InvalidOperationException("Could not post burst wheel input to the offscreen HWND.");
            }
            for (var index = 24; index < 48; index++)
            {
                phase = $"burst-wheel-input-{index - 23}";
                await inputAcknowledged[index].Task.WaitAsync(TimeSpan.FromSeconds(8));
            }
            phase = "burst-frame";
            await frameReturned[Math.Min(burstFrame, frameReturned.Length - 1)].Task.WaitAsync(TimeSpan.FromSeconds(8));
            var burstPresent = await inputPresented[47].Task.WaitAsync(TimeSpan.FromSeconds(8));
            var burstProof = traces.LastOrDefault(row => row.StartsWith("\"successful-present-input-48\",", StringComparison.Ordinal));
            if (burstPresent <= 0 || burstProof is null)
                throw new InvalidOperationException("24-wheel burst did not reach watermark 48 on a subsequent successful Present.");
            phase = "burst-scroll-offset-diagnostic";
            if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmFramePacingOwnerCommand, 3, nint.Zero))
                throw new InvalidOperationException("Could not post burst offset diagnostic command.");
            var burstOffset = await burstScrollOffset.Task.WaitAsync(TimeSpan.FromSeconds(8));
            AddTrace(string.Join(',', "scroll-offset-summary", Stopwatch.GetTimestamp(), 0, 0, 0, 0, 0,
                Environment.CurrentManagedThreadId, NativeMethods.GetCurrentThreadId()));
            var serialParts = serialOffset.Split(',');
            var burstParts = burstOffset.Split(',');
            if (serialParts.Length != 2 || burstParts.Length != 2) throw new InvalidDataException("Scroll offset diagnostic was malformed.");
            var culture = System.Globalization.CultureInfo.InvariantCulture;
            _ = float.Parse(serialParts[0], culture); _ = float.Parse(serialParts[1], culture);
            _ = float.Parse(burstParts[0], culture); _ = float.Parse(burstParts[1], culture);
            File.WriteAllLines(offsetPath, new[] { "phase,offset_x_css,offset_y_css", $"serial,{serialParts[0]},{serialParts[1]}", $"burst,{burstParts[0]},{burstParts[1]}" });

            if (!paced)
            {
                if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmClose, 0, nint.Zero))
                    throw new InvalidOperationException("Could not post close command.");
                await closeAcknowledged.Task.WaitAsync(TimeSpan.FromSeconds(8));
                return;
            }
            Interlocked.Exchange(ref blockFinalCallback, 1);
            phase = "final-callback-enter";
            _ = NativeMethods.PostMessageW(hwnd, NativeMethods.WmPaint, 0, nint.Zero);
            if (!finalCallbackEntered.Wait(TimeSpan.FromSeconds(8))) throw new TimeoutException("Final callback did not enter before close.");
            phase = "close-owner-ack-racing-callback";
            Interlocked.Exchange(ref expectFinalUnregister, 1);
            if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmClose, 0, nint.Zero))
                throw new InvalidOperationException("Could not post close command while callback is active.");
            await closeAcknowledged.Task.WaitAsync(TimeSpan.FromSeconds(8));
            phase = "wait-unregister-callback-in-flight";
            await unregisterWaitingForCallback.Task.WaitAsync(TimeSpan.FromSeconds(8));
            releaseFinalCallback.Set();
            phase = "callback-released-close-complete";
        }
        catch
        {
            TraceProbePhase($"probe-driver-failed-{phase}");
            releaseFinalCallback.Set();
            WriteTrace(debugPath);
            if (GetNativeWindowHandle(window) is var hwnd && hwnd != nint.Zero)
                _ = NativeMethods.PostMessageW(hwnd, NativeMethods.WmClose, 0, 0);
            throw;
        }
    });

    try
    {
        window.Create();
        window.Attach(fixtureComponent);
        window.Show();
        var readyHwnd = GetNativeWindowHandle(window);
        windowReady.TrySetResult(readyHwnd);
        _ = window.RunMessageLoop();
        window.Dispose(); // paced close deliberately arrives while its one-shot callback is still active.
        driverTask.GetAwaiter().GetResult();
    }
    finally
    {
        releaseFinalCallback.Set();
        try { window.Dispose(); } finally
        {
            NativeWindow.FramePacingTraceForTesting = null;
            NativeWindow.FrameWakePostForTesting = null;
            NativeWindow.NestedPumpForTesting = null;
            NativeWindow.OwnerCommandForTesting = null;
            NativeWindow.ShowNoActivateForTesting = false;
            Environment.SetEnvironmentVariable("AETHERUI_EXPERIMENTAL_FRAME_PACING", null);
            Environment.SetEnvironmentVariable("AETHERUI_EXPERIMENTAL_FRAME_PACING_DRIVER", null);
        }
    }

    var output = Path.Combine(outputDirectory, $"native-window-{driver}-{(paced ? "dxgi" : "timer16")}-{runId}.csv");
    WriteTrace(output);
    var inputTimes = traces.Where(line => line.StartsWith("\"scroll-applied\",", StringComparison.Ordinal))
        .Select(line => long.Parse(line.Split(',')[1], System.Globalization.CultureInfo.InvariantCulture)).ToArray();
    var renderTimes = traces.Where(line => line.StartsWith("\"render-return\",", StringComparison.Ordinal))
        .Select(line => long.Parse(line.Split(',')[1], System.Globalization.CultureInfo.InvariantCulture)).ToArray();
    var serialLatencyMs = new List<double>();
    var burstLatencyMs = new List<double>();
    var serialDispatchLatencyMs = new List<double>();
    var burstDispatchLatencyMs = new List<double>();
    var proofRows = traces.Select(ParseProbeCsvRow)
        .Where(fields => fields[0].StartsWith("successful-present-input-", StringComparison.Ordinal))
        .Select(fields => (Watermark: int.Parse(fields[0]["successful-present-input-".Length..], System.Globalization.CultureInfo.InvariantCulture),
            Qpc: long.Parse(fields[1], System.Globalization.CultureInfo.InvariantCulture),
            Sequence: long.Parse(fields[2], System.Globalization.CultureInfo.InvariantCulture)))
        .Where(proof => proof.Sequence > 0).OrderBy(proof => proof.Qpc).ToArray();
    var scrollRows = traces.Select(ParseProbeCsvRow)
        .Where(fields => fields[0] == "scroll-applied")
        .Select(fields => (Sequence: int.Parse(fields[2], System.Globalization.CultureInfo.InvariantCulture), Qpc: long.Parse(fields[1], System.Globalization.CultureInfo.InvariantCulture)));
    var dispatchRows = traces.Select(ParseProbeCsvRow)
        .Where(fields => fields[0] == "input-dispatched")
        .Select(fields => (Sequence: int.Parse(fields[2], System.Globalization.CultureInfo.InvariantCulture), Qpc: long.Parse(fields[1], System.Globalization.CultureInfo.InvariantCulture)));
    void AccumulateLatency(IEnumerable<(int Sequence, long Qpc)> inputs, List<double> serial, List<double> burst)
    {
        foreach (var input in inputs)
        {
            var proof = proofRows.FirstOrDefault(row => row.Watermark >= input.Sequence && row.Qpc >= input.Qpc);
            if (proof.Sequence <= 0) continue;
            var latency = (proof.Qpc - input.Qpc) * 1000d / Stopwatch.Frequency;
            if (input.Sequence <= 24) serial.Add(latency);
            else burst.Add(latency);
        }
    }
    AccumulateLatency(scrollRows, serialLatencyMs, burstLatencyMs);
    AccumulateLatency(dispatchRows, serialDispatchLatencyMs, burstDispatchLatencyMs);
    var nonzeroPresentStatuses = traces.Select(ParseProbeCsvRow).Count(fields => fields[0].StartsWith("present-nonzero-status-", StringComparison.Ordinal));
    Console.WriteLine($"NativeWindow {driver} {(paced ? "DXGI one-shot" : "SetTimer 16ms")} inputs={inputTimes.Length} returned={renderTimes.Length} successful-present-paths full={fullPresents} incremental={incrementalPresents} scroll={scrollPresents} nonzero-present-statuses={nonzeroPresentStatuses} serial-applied-to-Present n={serialLatencyMs.Count} p50={Percentile(serialLatencyMs.ToArray(), .50):F3}ms p95={Percentile(serialLatencyMs.ToArray(), .95):F3}ms serial-dispatched-to-Present n={serialDispatchLatencyMs.Count} p50={Percentile(serialDispatchLatencyMs.ToArray(), .50):F3}ms p95={Percentile(serialDispatchLatencyMs.ToArray(), .95):F3}ms burst-applied-to-one-Present n={burstLatencyMs.Count} p50={Percentile(burstLatencyMs.ToArray(), .50):F3}ms p95={Percentile(burstLatencyMs.ToArray(), .95):F3}ms burst-dispatched-to-one-Present n={burstDispatchLatencyMs.Count} p50={Percentile(burstDispatchLatencyMs.ToArray(), .50):F3}ms p95={Percentile(burstDispatchLatencyMs.ToArray(), .95):F3}ms trace={output} overflow={Volatile.Read(ref traceOverflow)}");
    Console.WriteLine($"Scroll offsets after serial/burst (diagnostic phase): {offsetPath}");
    Console.WriteLine("Successful Present gate is HRESULT S_OK-only and its sequence must advance after render-start; offscreen host timing is not display scanout.");
}

static Direct2DRenderBackend GetHostDiagnosticBackend(NativeWindow window)
{
    const BindingFlags flags = BindingFlags.Instance | BindingFlags.NonPublic;
    var host = typeof(NativeWindow).GetField("_host", flags)?.GetValue(window)
        ?? throw new InvalidOperationException("NativeWindow has no attached host.");
    var renderer = host.GetType().GetField("_renderer", flags)?.GetValue(host)
        ?? throw new InvalidOperationException("UiDocumentHost has no renderer.");
    return renderer as Direct2DRenderBackend
        ?? throw new InvalidOperationException("Host renderer is not Direct2DRenderBackend.");
}

static nint GetNativeWindowHandle(NativeWindow window) =>
    (nint)(typeof(NativeWindow).GetField("_windowHandle", BindingFlags.Instance | BindingFlags.NonPublic)?.GetValue(window)
        ?? throw new InvalidOperationException("NativeWindow has no window handle field."));

static UiDocumentHostMetrics GetHostMetrics(NativeWindow window)
{
    const BindingFlags flags = BindingFlags.Instance | BindingFlags.NonPublic;
    var host = typeof(NativeWindow).GetField("_host", flags)?.GetValue(window) as UiDocumentHost
        ?? throw new InvalidOperationException("NativeWindow has no attached host.");
    return host.Metrics;
}

static void ValidateProbeCsvRow(string line)
{
    var fields = ParseProbeCsvRow(line);
    if (fields.Length != 9 || string.IsNullOrWhiteSpace(fields[0]))
        throw new InvalidDataException($"Malformed probe CSV row (expected 9 fields): {line}");
    var culture = System.Globalization.CultureInfo.InvariantCulture;
    _ = long.Parse(fields[1], System.Globalization.NumberStyles.Integer, culture);
    _ = long.Parse(fields[2], System.Globalization.NumberStyles.Integer, culture);
    _ = long.Parse(fields[3], System.Globalization.NumberStyles.Integer, culture);
    _ = long.Parse(fields[4], System.Globalization.NumberStyles.Integer, culture);
    _ = long.Parse(fields[5], System.Globalization.NumberStyles.Integer, culture);
    _ = long.Parse(fields[6], System.Globalization.NumberStyles.Integer, culture);
    _ = int.Parse(fields[7], System.Globalization.NumberStyles.Integer, culture);
    _ = uint.Parse(fields[8], System.Globalization.NumberStyles.Integer, culture);
}

static string NormalizeProbeCsvRow(string line)
{
    var parts = line.Split(',');
    if (parts.Length < 9) throw new InvalidDataException($"Malformed probe row (expected at least 9 fields): {line}");
    var eventName = string.Join(',', parts.Take(parts.Length - 8));
    var escapedEvent = '"' + eventName.Replace("\"", "\"\"", StringComparison.Ordinal) + '"';
    return string.Join(',', new[] { escapedEvent }.Concat(parts.Skip(parts.Length - 8)));
}

static string[] ParseProbeCsvRow(string line)
{
    var fields = new List<string>(9);
    var i = 0;
    if (line.Length == 0 || line[0] != '"') throw new InvalidDataException("Probe CSV event field must be quoted.");
    i++;
    var eventName = new System.Text.StringBuilder();
    while (i < line.Length)
    {
        var c = line[i++];
        if (c != '"') { eventName.Append(c); continue; }
        if (i < line.Length && line[i] == '"') { eventName.Append('"'); i++; continue; }
        if (i >= line.Length || line[i++] != ',') throw new InvalidDataException("Malformed quoted probe CSV event field.");
        fields.Add(eventName.ToString());
        break;
    }
    var rest = line[i..].Split(',');
    fields.AddRange(rest);
    return fields.ToArray();
}

static string GetHostScrollOffset(NativeWindow window)
{
    const BindingFlags flags = BindingFlags.Instance | BindingFlags.NonPublic;
    var host = typeof(NativeWindow).GetField("_host", flags)?.GetValue(window) as UiDocumentHost
        ?? throw new InvalidOperationException("NativeWindow has no attached host.");
    var document = host.Document ?? throw new InvalidOperationException("Scroll fixture has no document.");
    var scroller = Descendants(document).FirstOrDefault(element => element.TagName == "div")
        ?? throw new InvalidOperationException("Scroll fixture has no scroll container.");
    var offset = host.GetScrollOffset(scroller);
    var culture = System.Globalization.CultureInfo.InvariantCulture;
    return $"{offset.X.ToString("F1", culture)},{offset.Y.ToString("F1", culture)}";
}

static IEnumerable<ElementNode> Descendants(Node node)
{
    if (node is ElementNode element) yield return element;
    foreach (var child in node.Children)
        foreach (var descendant in Descendants(child)) yield return descendant;
}

static string driverName(bool forceWarp, bool forceHardware) => forceWarp ? "WARP" : forceHardware ? "hardware" : "default";

static void RunWin32CloseSmoke()
{
    var instance = NativeMethods.GetModuleHandleW(null);
    var className = $"AetherUI.CloseSmoke.{Environment.ProcessId}";
    var closed = new ManualResetEventSlim(false);
    NativeMethods.WindowProcedure procedure = (hwnd, message, wParam, lParam) =>
    {
        if (message == NativeMethods.WmClose)
        {
            Console.WriteLine($"smoke close-enter qpc={Stopwatch.GetTimestamp()} managed={Environment.CurrentManagedThreadId} native={NativeMethods.GetCurrentThreadId()}");
            _ = NativeMethods.DestroyWindow(hwnd);
            Console.WriteLine($"smoke close-return qpc={Stopwatch.GetTimestamp()} managed={Environment.CurrentManagedThreadId} native={NativeMethods.GetCurrentThreadId()}");
            return nint.Zero;
        }
        if (message == NativeMethods.WmDestroy)
        {
            Console.WriteLine($"smoke destroy qpc={Stopwatch.GetTimestamp()} managed={Environment.CurrentManagedThreadId} native={NativeMethods.GetCurrentThreadId()}");
            NativeMethods.PostQuitMessage(0);
            var peeked = NativeMethods.PeekMessageW(out var filtered, hwnd, NativeMethods.WmFramePacingWake,
                NativeMethods.WmFramePacingWake, NativeMethods.PmRemove);
            Console.WriteLine($"smoke filtered-peek returned={peeked} msg=0x{filtered.Value:X} qpc={Stopwatch.GetTimestamp()}");
            if (peeked && filtered.Value == NativeMethods.WmQuit) NativeMethods.PostQuitMessage(unchecked((int)filtered.WParam));
            return nint.Zero;
        }
        if (message == NativeMethods.WmNcDestroy) closed.Set();
        return NativeMethods.DefWindowProcW(hwnd, message, wParam, lParam);
    };
    var windowClass = new NativeMethods.WindowClassEx
    {
        Size = (uint)Marshal.SizeOf<NativeMethods.WindowClassEx>(),
        WindowProcedure = Marshal.GetFunctionPointerForDelegate(procedure),
        Instance = instance,
        ClassName = className,
    };
    if (NativeMethods.RegisterClassExW(ref windowClass) == 0)
        throw new InvalidOperationException($"RegisterClassExW failed: {Marshal.GetLastWin32Error()}");
    var hwnd = NativeMethods.CreateWindowExW(0, className, "AetherUI close smoke", 0,
        -30000, -30000, 800, 600, nint.Zero, nint.Zero, instance, nint.Zero);
    if (hwnd == nint.Zero) throw new InvalidOperationException($"CreateWindowExW failed: {Marshal.GetLastWin32Error()}");
    var poster = Task.Run(async () =>
    {
        await Task.Delay(100);
        if (!NativeMethods.PostMessageW(hwnd, NativeMethods.WmClose, 0, nint.Zero))
            throw new InvalidOperationException("Could not post smoke close command.");
    });
    Console.WriteLine($"smoke created hwnd=0x{hwnd.ToInt64():X} qpc={Stopwatch.GetTimestamp()} managed={Environment.CurrentManagedThreadId} native={NativeMethods.GetCurrentThreadId()}");
    while (true)
    {
        var result = NativeMethods.GetMessageW(out var message, nint.Zero, 0, 0);
        Console.WriteLine($"smoke getmessage result={result} msg=0x{message.Value:X} qpc={Stopwatch.GetTimestamp()} managed={Environment.CurrentManagedThreadId} native={NativeMethods.GetCurrentThreadId()}");
        if (result <= 0) break;
        NativeMethods.TranslateMessage(ref message);
        _ = NativeMethods.DispatchMessageW(ref message);
    }
    if (!closed.IsSet) throw new InvalidOperationException("Smoke window quit before WM_NCDESTROY.");
    poster.GetAwaiter().GetResult();
    Console.WriteLine("smoke close passed");
}

static void RunVisualComparison(string driver)
{
    var forceWarp = driver == "warp";
    var forceHardware = driver == "hardware";
    var hwnd = Win32.CreateWindowExW(0, "STATIC", "AetherUI visual diagnostic", 0,
        -30000, -30000, 800, 600, nint.Zero, nint.Zero, nint.Zero, nint.Zero);
    if (hwnd == nint.Zero) throw new InvalidOperationException($"CreateWindowExW failed: {Marshal.GetLastWin32Error()}");
    var commands = new PaintCommand[]
    {
        new FillRoundedRectangleCommand(new RectF(0, 0, 800, 600), CornerRadii.Zero,
            new ColorRgba(.08f, .12f, .18f, 1f)),
        new FillRoundedRectangleCommand(new RectF(20, 20, 300, 180), CornerRadii.Uniform(14),
            new ColorRgba(.2f, .6f, .9f, 1f)),
    };
    var displayList = new DisplayList(commands);
    var clear = new ColorRgba(.01f, .01f, .015f, 1f);
    var captures = new Dictionary<string, CapturedFrame>(StringComparer.Ordinal);
    var outputDirectory = Path.Combine(Environment.CurrentDirectory, "artifacts", "visible-login-trace");
    Directory.CreateDirectory(outputDirectory);
    try
    {
        foreach (var paced in new[] { false, true })
        {
            using var backend = new WindowsDirect2DRenderModule(enableFramePacing: paced,
                forceWarp: forceWarp, forceHardware: forceHardware).Create(
                    new WindowsRenderTarget(hwnd), new RenderViewport(800, 600, 1f));
            var concrete = backend as Direct2DRenderBackend
                ?? throw new InvalidOperationException("Diagnostic backend is not Direct2DRenderBackend.");
            if (paced)
            {
                var gate = (IFramePresentGate)backend;
                using var waitSource = new EventWaitHandle(false, EventResetMode.AutoReset);
                waitSource.SafeWaitHandle = new SafeWaitHandle(gate.FrameLatencyWaitableObject, ownsHandle: false);
                if (!waitSource.WaitOne(TimeSpan.FromSeconds(5))) throw new TimeoutException("No DXGI visual capture permit.");
                gate.AuthorizeFrame(1, gate.SwapChainGeneration, 1);
            }
            concrete.BeginDiagnosticCapture(new CaptureRequest(1, 800, 600, 1f));
            backend.Render(displayList, clear);
            captures[paced ? "dxgiWait" : "timer16"] = concrete.TakeDiagnosticCapture(1);
        }

        var baseline = captures["timer16"];
        var pacedFrame = captures["dxgiWait"];
        var equal = baseline.BgraPremultiplied.AsSpan().SequenceEqual(pacedFrame.BgraPremultiplied);
        foreach (var (mode, frame) in captures)
        {
            var path = Path.Combine(outputDirectory, $"visual-{driver}-{mode}-800x600-dpi1-offset0.bgra");
            File.WriteAllBytes(path, frame.BgraPremultiplied);
            Console.WriteLine($"{mode} {driver}: {frame.PixelWidth}x{frame.PixelHeight} dpi={frame.DpiScale} offset=0 bytes={frame.BgraPremultiplied.Length} sha256={Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(frame.BgraPremultiplied))} readback_qpc={frame.ReadbackStartTicks}..{frame.ReadbackEndTicks} path={path}");
        }
        Console.WriteLine($"visual byte comparison {driver}: {(equal ? "PASS" : "FAIL")} baseline-vs-dxgiWait");
        if (!equal) throw new InvalidOperationException("Diagnostic backbuffer bytes differ between pacing modes.");
    }
    finally { _ = Win32.DestroyWindow(hwnd); }
}

static void Report(List<string> csv, string path, string driver)
{
    foreach (var mode in new[] { "timer16", "dxgiWait" })
    {
        var values = csv.Skip(1).Where(row => row.StartsWith(mode + ",", StringComparison.Ordinal))
            .Select(row => double.Parse(row.Split(',')[6], System.Globalization.CultureInfo.InvariantCulture)).Order().ToArray();
        if (values.Length == 0) continue;
        Console.WriteLine($"{mode} {driver}: n={values.Length} host-to-Present-return p50={Percentile(values, .50):F3}ms p95={Percentile(values, .95):F3}ms p99={Percentile(values, .99):F3}ms");
    }
    Console.WriteLine($"QPC event/wait/render/Present-return rows: {path}");
    Console.WriteLine("Hidden HWND probe only; it does not measure DWM composition or display scanout.");
}

static double Percentile(double[] values, double p)
{
    if (values.Length == 0) return double.NaN;
    Array.Sort(values);
    return values[Math.Min(values.Length - 1, (int)Math.Ceiling(p * values.Length) - 1)];
}

sealed class ScrollProbeComponent : UiComponent
{
    protected override void BuildRenderTree(MarkupWriter writer)
    {
        writer.WriteLiteral("<div style=\"width:760px;height:540px;overflow:auto;border:1px solid #444\">");
        for (var i = 0; i < 80; i++)
            writer.WriteLiteral($"<div style=\"height:48px;padding:8px;border-bottom:1px solid #ddd\">Scroll pacing fixture row {i:D2}</div>");
        writer.WriteLiteral("</div>");
    }
}

internal static class Win32
{
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    internal static extern nint CreateWindowExW(uint exStyle, string className, string windowName, uint style,
        int x, int y, int width, int height, nint parent, nint menu, nint instance, nint parameter);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    internal static extern bool DestroyWindow(nint hwnd);
}
