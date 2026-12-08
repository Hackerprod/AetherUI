using AetherUI.Css;
using AetherUI.Core.Native;
using AetherUI.Dom;
using AetherUI.Events;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using System.Diagnostics;

namespace AetherUI.Runtime;

/// <summary>
/// Coordinates a generated component, DOM, style resolution, layout, input routing, and rendering.
/// Platform hosts translate native messages into the methods exposed here.
/// Pointer and cursor methods take logical viewport-relative coordinates. Direct calls do not
/// clamp to viewport bounds and may find outside boxes subject to native clips and input policy;
/// delivery of physical pointer events remains a platform host concern.
/// </summary>
public sealed partial class UiDocumentHost : IDisposable
{
    private readonly UiComponent _component;
    private readonly UiHostOptions _options;
    private readonly IRenderBackend _renderer;
    private readonly LayoutInterop _layoutInterop;
    private readonly RenderingInterop _renderingInterop;
    private readonly StyleRuntimeInterop _nativeStyleRuntime;
    private readonly IImageResourceResolver? _imageResolver;
    private readonly UiDispatcher _dispatcher;
    private readonly bool _ownsDispatcher;
    private readonly Action? _synchronizationContextWake;
    private readonly Action _applyRemoteInvalidations;
    // Invalidations that arrived on a foreign thread and are not applied yet (RemoteComponent / RemoteDisplayList bits). The only host
    // state a foreign thread writes; everything else is owner-thread-only. Consumed by the queued dispatcher item or by Render().
    private int _remoteInvalidation;
    private const int RemoteComponent = 1;
    private const int RemoteDisplayList = 2;

    private DocumentNode? _document;
    private DomInterop? _nativeDom;
    private NativeStyleMap? _nativeLayoutStyleMap;
    private NativeStyleMap? _nativeVisualStyleMap;
    private NativeLayoutResult? _nativeLayout;
    private LayoutResult? _layout;
    private DisplayList? _displayList;
    private StyleMap? _styles;
    private SizeF _viewport;
    private float _dpiScale = 1;
    // Set when the viewport size/dpi changed: the next style pass must be a full resolve (it passes the new environment).
    private bool _styleEnvironmentDirty;
    private bool _markupDirty = true;
    private bool _displayListContainsPatchedChunks;
    private VisualInvalidation _invalidation = VisualInvalidation.Style;
    private long _styleResolutionCount;
    private long _styleUpdatedElementCount;
    private long _layoutBuildCount;
    private long _layoutProjectionCount;
    private long _layoutInteropTimestampTicks;
    private long _layoutProjectionTimestampTicks;
    private long _displayListBuildCount;
    private long _paintChunkBuildCount;
    private long _scrollCompositionCount;
    private long _renderCallCount;
    private long _incrementalRenderCallCount;
    private long _visualStyleMapBuildCount;
    private long _visualStyleMapUpdateCount;
    private long _styleResolutionTimestampTicks;
    private long _displayListBuildTimestampTicks;
    private long _renderTimestampTicks;
    private NativeStyleImpact _lastStyleImpact;
    private volatile bool _disposed;

    /// <summary>
    /// Live CSS transition runtime. Style-resolution passes call observe; the host clock drives
    /// <see cref="TickTransitions"/> while <see cref="HasActiveTransitions"/> is true.
    /// </summary>
    private TransitionRuntimeInterop? _transitionRuntime;

    /// <summary>
    /// Pre-rebuild computed styles keyed by stable element identity. RebuildDocument clears
    /// <see cref="_computedStyles"/> (ElementNode identity does not survive a rebuild), so the
    /// transition runtime still receives the previous style for state-triggered markup changes.
    /// </summary>
    private Dictionary<string, ComputedStyle> _previousStyleSnapshot = [];

    [Flags]
    private enum VisualInvalidation : byte
    {
        None = 0,
        // A style change is the strongest ordinary invalidation: it necessarily
        // produces a new layout and paint command stream.
        Style = 1 << 0,
        // A viewport/metric change reuses computed styles but needs fresh boxes.
        Layout = 1 << 1,
        // A paint-only change (for example an image becoming ready) retains layout.
        DisplayList = 1 << 2,
        PaintChunks = 1 << 3,
        // Scroll is intentionally independent. It is not consumed until the retained
        // scroll-composition path is installed; keeping it distinct now prevents a
        // future input path from accidentally escalating to cascade again.
        Scroll = 1 << 4,
    }

    /// <summary>
    /// Creates a host that owns its own <see cref="UiDispatcher"/> bound to the constructing thread (the UI thread: the native engine
    /// is thread-affine to it). Wake wiring precedence: (1) when the ambient <see cref="SynchronizationContext"/> is a
    /// <see cref="UiDispatcher.AsSynchronizationContext"/> context of this thread, that dispatcher is adopted and nothing is wired (its owner
    /// pumps it; wiring it again would loop wake -> sc.Post(drain) -> dispatcher.Post -> wake); (2) otherwise, when the ambient context is a
    /// real UI context (WinForms, a test STA context; not null and not the base pool-posting <see cref="SynchronizationContext"/>), the
    /// owned dispatcher's wake is posted to it so cross-thread invalidations drain there with no embedder code; (3) otherwise nothing is
    /// wired and the embedder pumps (<see cref="UiDispatcher.WakeRequested"/> + <see cref="UiDispatcher.DrainPostedWork"/>), though
    /// <see cref="Render"/> also applies a queued invalidation itself so a polling host (<see cref="NeedsRender"/> then <see cref="Render"/>)
    /// works without a pump.
    /// </summary>
    public UiDocumentHost(
        UiComponent component,
        ITextMeasurer textMeasurer,
        IRenderBackend renderer,
        UiHostOptions? options = null)
        : this(component, textMeasurer, renderer, options, null, explicitDispatcher: false)
    {
    }

    /// <summary>
    /// Creates a host that uses an explicit <paramref name="dispatcher"/> (an embedder that already runs its own loop, such as
    /// the Windows window host). The dispatcher must belong to the constructing thread; the host never auto-wires the ambient
    /// SynchronizationContext to it and never shuts it down (its creator does), it only stops using it on <see cref="Dispose"/>.
    /// Passed as a constructor argument, not through <see cref="UiHostOptions"/>, because option objects are routinely shared between hosts.
    /// </summary>
    public UiDocumentHost(
        UiComponent component,
        ITextMeasurer textMeasurer,
        IRenderBackend renderer,
        UiHostOptions? options,
        UiDispatcher dispatcher)
        : this(component, textMeasurer, renderer, options, dispatcher ?? throw new ArgumentNullException(nameof(dispatcher)), explicitDispatcher: true)
    {
    }

    private UiDocumentHost(
        UiComponent component,
        ITextMeasurer textMeasurer,
        IRenderBackend renderer,
        UiHostOptions? options,
        UiDispatcher? dispatcher,
        bool explicitDispatcher)
    {
        _component = component ?? throw new ArgumentNullException(nameof(component));
        ArgumentNullException.ThrowIfNull(textMeasurer);
        _renderer = renderer ?? throw new ArgumentNullException(nameof(renderer));
        _options = options ?? new UiHostOptions();
        _applyRemoteInvalidations = () => ApplyRemoteInvalidations(requestRender: true);
        var ambient = SynchronizationContext.Current;
        if (explicitDispatcher)
        {
            // Native affinity: the style runtime below records THIS thread as its owner (style_runtime_core.cpp:196).
            dispatcher!.VerifyAccess();
            _dispatcher = dispatcher;
        }
        else if (ambient is UiSynchronizationContext { Dispatcher: { } adopted } && adopted.CheckAccess() && !adopted.IsShutdown)
        {
            _dispatcher = adopted;
        }
        else
        {
            _dispatcher = UiDispatcher.CreateForCurrentThread();
            _ownsDispatcher = true;
            if (ambient is not null && ambient is not UiSynchronizationContext && ambient.GetType() != typeof(SynchronizationContext))
            {
                var owned = _dispatcher;
                _synchronizationContextWake = () => ambient.Post(static state => ((UiDispatcher)state!).DrainPostedWork(), owned);
                _dispatcher.WakeRequested += _synchronizationContextWake;
            }
        }

        _imageResolver = _options.ImageResolver;
        _layoutInterop = new LayoutInterop(textMeasurer, _options.ClassicScrollbars, _options.ScrollbarThicknessPx, _options.InlineFragments);
        _renderingInterop = new RenderingInterop(textMeasurer, source =>
            _imageResolver?.TryGetDimensions(source, out var dimensions) == true
                ? (dimensions.Width, dimensions.Height) : null);
        _viewport = new SizeF(_options.Width, _options.Height);
        var diagnosticSink = _options.CssDiagnosticSink;
        _nativeStyleRuntime = new StyleRuntimeInterop(_viewport.Width, _viewport.Height, _dpiScale,
            diagnosticSink is null ? null : (code, property, value, message) =>
                diagnosticSink(new CssStyleDiagnostic(code, property, value, message)));
        _transitionRuntime = new TransitionRuntimeInterop();
        _renderingInterop.SetTransitionRuntime(_transitionRuntime.Handle);
        _fontRegistry = renderer as IFontFaceRegistry ?? textMeasurer as IFontFaceRegistry;
        InstallFontProbe();
        _component.AttachDispatcher(_dispatcher);
        _component.Invalidated += OnComponentInvalidated;
        if (_imageResolver is not null) _imageResolver.Changed += OnImageResourceChanged;
    }

    public UiHostOptions Options => _options;
    /// <summary>
    /// The task runner of the UI thread this host lives on. Everything on the host (Render, SetViewport, input) is UI-thread-only; other
    /// threads reach it with <c>Dispatcher.Post</c>/<c>InvokeAsync</c>. See <see cref="UiDispatcher"/>.
    /// </summary>
    public UiDispatcher Dispatcher => _dispatcher;
    public DocumentNode? Document => _document;
    public LayoutResult? Layout => _layout;
    public ElementNode? FocusedElement => _focused;
    /// <summary>
    /// True when a frame is needed. Includes an invalidation raised from another thread that is queued on the dispatcher and not applied
    /// yet, so a poller that never pumps the dispatcher still sees it (and <see cref="Render"/> applies it).
    /// </summary>
    public bool NeedsRender => _markupDirty || _invalidation != VisualInvalidation.None || _hasPendingPointerMove ||
        Volatile.Read(ref _remoteInvalidation) != 0;
    /// <summary>True while the CSS transition runtime is animating one or more properties.</summary>
    public bool HasActiveTransitions => _transitionRuntime?.HasActive == true;

    /// <summary>
    /// Advances the CSS transition runtime to <paramref name="nowMs"/> and schedules a display-list
    /// rebuild so the interpolated opacity/transform overrides reach the renderer. Returns true while
    /// transitions remain active (the clock should keep ticking). The frame on which the last
    /// transition finishes still schedules one final render so the end value is painted exactly once.
    /// </summary>
    public bool TickTransitions(long nowMs)
    {
        if (_transitionRuntime is null || !_transitionRuntime.HasActive)
        {
            return false;
        }

        _transitionRuntime.Tick(nowMs);
        InvalidateDisplayList();
        return _transitionRuntime.HasActive;
    }
    public float DpiScale => _dpiScale;
    /// <summary>DPI-01: the layout/viewport unit is PHYSICAL pixels (the engine applies the dpi). CSS (logical) size = physical / <see cref="DpiScale"/>.</summary>
    public SizeF LogicalViewport => new(_viewport.Width / _dpiScale, _viewport.Height / _dpiScale);
    /// <summary>Pipeline counters for deterministic performance regression tests.</summary>
    public UiDocumentHostMetrics Metrics => new(
        Interlocked.Read(ref _styleResolutionCount),
        Interlocked.Read(ref _styleUpdatedElementCount),
        Interlocked.Read(ref _layoutBuildCount),
        Interlocked.Read(ref _displayListBuildCount),
        Interlocked.Read(ref _paintChunkBuildCount),
        Interlocked.Read(ref _scrollCompositionCount),
        Interlocked.Read(ref _renderCallCount),
        Interlocked.Read(ref _incrementalRenderCallCount),
        Interlocked.Read(ref _visualStyleMapBuildCount),
        Interlocked.Read(ref _visualStyleMapUpdateCount),
        Interlocked.Read(ref _styleResolutionTimestampTicks),
        Interlocked.Read(ref _displayListBuildTimestampTicks),
        Interlocked.Read(ref _renderTimestampTicks),
        _lastStyleImpact)
    {
        LayoutInteropTimestampTicks = Interlocked.Read(ref _layoutInteropTimestampTicks),
        LayoutProjectionTimestampTicks = Interlocked.Read(ref _layoutProjectionTimestampTicks),
        LayoutProjections = Interlocked.Read(ref _layoutProjectionCount)
    };

    public void ResetMetrics()
    {
        Interlocked.Exchange(ref _styleResolutionCount, 0);
        Interlocked.Exchange(ref _styleUpdatedElementCount, 0);
        Interlocked.Exchange(ref _layoutBuildCount, 0);
        Interlocked.Exchange(ref _layoutProjectionCount, 0);
        Interlocked.Exchange(ref _layoutInteropTimestampTicks, 0);
        Interlocked.Exchange(ref _layoutProjectionTimestampTicks, 0);
        Interlocked.Exchange(ref _displayListBuildCount, 0);
        Interlocked.Exchange(ref _paintChunkBuildCount, 0);
        Interlocked.Exchange(ref _scrollCompositionCount, 0);
        Interlocked.Exchange(ref _renderCallCount, 0);
        Interlocked.Exchange(ref _incrementalRenderCallCount, 0);
        Interlocked.Exchange(ref _visualStyleMapBuildCount, 0);
        Interlocked.Exchange(ref _visualStyleMapUpdateCount, 0);
        Interlocked.Exchange(ref _styleResolutionTimestampTicks, 0);
        Interlocked.Exchange(ref _displayListBuildTimestampTicks, 0);
        Interlocked.Exchange(ref _renderTimestampTicks, 0);
        _lastStyleImpact = NativeStyleImpact.None;
    }

    public void SetViewport(int pixelWidth, int pixelHeight, float dpiScale)
    {
        ThrowIfDisposed();
        if (pixelWidth <= 0 || pixelHeight <= 0 || !float.IsFinite(dpiScale) || dpiScale <= 0)
        {
            return;
        }

        CancelScrollbarDrag();
        // DPI-01 (physical contract): the ENGINE owns the device scale. The viewport handed to the style environment is the
        // PHYSICAL pixel size together with the dpi; the engine multiplies CSS px lengths, fonts and rem by the dpi and evaluates
        // media queries against viewport/dpi. Nothing in the host scales again: the renderer draws display-list coordinates 1:1.
        var logical = new SizeF(pixelWidth, pixelHeight);
        // vh/dvh/vw and media queries resolve against the style environment, which is only handed to the engine by a FULL
        // style resolve. Re-resolve when the logical size or the dpi really changed (WM_SIZE repeats the same size).
        var environmentChanged = logical != _viewport || dpiScale != _dpiScale;
        _dpiScale = dpiScale;
        _viewport = logical;
        _renderer.Resize(pixelWidth, pixelHeight, 1f);   // display list is already physical: the backend must not apply the dpi again
        if (environmentChanged)
        {
            _styleEnvironmentDirty = true;
            _invalidation |= VisualInvalidation.Style;
        }
        InvalidateLayout();
    }

    private void EnsureVisualTree()
    {
        if (_markupDirty)
        {
            RebuildDocument();
        }

        if (_invalidation == VisualInvalidation.None && _displayList is not null)
        {
            return;
        }

        SyncNativeRuntimeValues();

        ResolveStyles();

        if (_layoutInterop.PrepareTransitionContext(_transitionRuntime, _nativeVisualStyleMap!, _nativeLayout))
        {
            InvalidateLayout();
            _pendingPointerTarget = null;
            _hasPendingPointerTarget = false;
            if (_hasPointerPosition)
            {
                _pendingPointerMove = _lastPointerPosition;
                _hasPendingPointerMove = true;
            }
        }

        if ((_invalidation & VisualInvalidation.Layout) != 0)
        {
            // Native layout results borrow their resolved style map for layout-only
            // nodes such as anonymous flex items. Destroy the dependent layout
            // before replacing the style map; reversing this order leaves the
            // layout destructor holding a dangling native style-map pointer.
            _nativeLayout?.Dispose();
            _nativeLayout = null;
            _nativeLayoutStyleMap?.Dispose();
            _nativeLayoutStyleMap = _nativeStyleRuntime.CreateResolvedStyleMap(_nativeDom!.Native);
            var layoutInteropStart = Stopwatch.GetTimestamp();
            _nativeLayout = _layoutInterop.CreateNativeLayout(_nativeDom, _nativeLayoutStyleMap, _viewport);
            var layoutInteropEnd = Stopwatch.GetTimestamp();
            Interlocked.Add(ref _layoutInteropTimestampTicks, layoutInteropEnd - layoutInteropStart);
            Interlocked.Increment(ref _layoutBuildCount);
            var layoutProjectionStart = Stopwatch.GetTimestamp();
            _layout = _layoutInterop.Project(_nativeLayout, _nativeDom, _styles!, _viewport);
            var layoutProjectionEnd = Stopwatch.GetTimestamp();
            Interlocked.Add(ref _layoutProjectionTimestampTicks, layoutProjectionEnd - layoutProjectionStart);
            Interlocked.Increment(ref _layoutProjectionCount);
            RebuildScrollBoxIndex();
            _invalidation &= ~VisualInvalidation.Layout;
            _invalidation |= VisualInvalidation.DisplayList;
        }

        // ResolveStyles has consumed and cleared only the previous state changes.
        // Blur can now enqueue :focus changes without losing them to that cleanup.
        if (_focused is not null && !IsEligibleForFocus(_focused))
        {
            Focus(null);
            EnsureVisualTree();
            return;
        }

        if ((_invalidation & VisualInvalidation.PaintChunks) != 0)
        {
            if ((_invalidation & VisualInvalidation.DisplayList) == 0 && !TryPatchPaintChunks())
            {
                _invalidation |= VisualInvalidation.DisplayList;
            }
            _paintChunkDirtyNodes.Clear();
            _invalidation &= ~VisualInvalidation.PaintChunks;
        }

        if (BuildDisplayList())
        {
            EnsureVisualTree();
            return;
        }

        // Scroll currently remains backed by layout coordinates. The retained scroll command
        // cut consumes this bit without entering either branch above.
        _invalidation &= ~VisualInvalidation.Scroll;
    }

    private void RebuildDocument()
    {
        CancelScrollbarDrag();
        var focusedId = _focused?.Id;
        var hoveredId = _hovered?.Id;
        var activeId = _active?.Id;
        var markup = _component.RenderMarkup();
        var nativeDom = DomInterop.Parse(markup);
        var previousNativeDom = _nativeDom;
        _nativeDom = nativeDom;
        _document = nativeDom.Document;
        _styles = null;
        _nativeLayout?.Dispose();
        _nativeLayout = null;
        _nativeLayoutStyleMap?.Dispose();
        _nativeLayoutStyleMap = null;
        _nativeVisualStyleMap?.Dispose();
        _nativeVisualStyleMap = null;
        _layout = null;
        _displayList = null;
        _displayListContainsPatchedChunks = false;

        // The previous tree's ElementNode instances are discarded on every rebuild — this engine
        // has no cross-render node identity yet. Clearing here drops the now-stale ComputedStyle
        // entries for nodes that no longer exist. The styles are snapshotted by stable identity
        // first so state-triggered markup changes can still start CSS transitions.
        _previousStyleSnapshot = BuildStyleSnapshot();
        _computedStyles.Clear();
        _stateDirtyElements.Clear();
        _hoverChain.Clear();
        _scrollOffsets.Clear();
        _scrollOffsetsByStyleNode.Clear();
        _scrollBoxesByStyleNode.Clear();

        var authorCss = string.Join('\n', _document.GetElementsByTagName("style").Select(static element => element.TextContent));
        // The UA defaults sheet is native-owned: the style runtime applies it at the
        // engine-defaults layer on creation, so the host passes no defaults text here.
        _nativeStyleRuntime.Load(nativeDom.Native, string.Empty, authorCss);
        // The builder borrows its runtime. Rebind before releasing old DOM handles.
        var previousTransitions = _transitionRuntime;
        _transitionRuntime = new TransitionRuntimeInterop();
        _renderingInterop.SetTransitionRuntime(_transitionRuntime.Handle);
        previousTransitions?.Dispose();
        previousNativeDom?.Dispose();

        foreach (var input in _document.GetElementsByTagName("input"))
        {
            if (input.GetAttribute("value") is { } controlledValue)
            {
                input.RuntimeValue = controlledValue;
                if (input.Id is { Length: > 0 } controlledId)
                {
                    _uncontrolledInputValues[controlledId] = controlledValue;
                }
            }
            else if (input.Id is { Length: > 0 } id && _uncontrolledInputValues.TryGetValue(id, out var saved))
            {
                input.RuntimeValue = saved;
            }
        }

        _focused = RestoreElement(focusedId, ElementState.Focus);
        _hovered = RestoreElement(hoveredId, ElementState.Hover);
        RestoreHoverChain(_hovered);
        _active = RestoreElement(activeId, ElementState.Active);
        _markupDirty = false;
        _invalidation |= VisualInvalidation.Style;
    }

    private ElementNode? RestoreElement(string? id, ElementState state)
    {
        if (string.IsNullOrEmpty(id))
        {
            return null;
        }

        var element = _document!.GetElementById(id);
        if (element is not null)
        {
            element.State |= state;
        }

        return element;
    }

    private void RestoreHoverChain(ElementNode? target)
    {
        if (target is null)
        {
            return;
        }

        foreach (var element in target.AncestorsAndSelf())
        {
            element.State |= ElementState.Hover;
            _hoverChain.Add(element);
        }
    }

    private static IEnumerable<ElementNode> EnumerateElements(Node node)
    {
        foreach (var child in node.Children)
        {
            if (child is not ElementNode element) continue;
            yield return element;
            foreach (var descendant in EnumerateElements(element)) yield return descendant;
        }
    }

    /// <summary>
    /// <c>UiComponent.StateHasChanged</c> arrives on any thread. On the UI thread the original synchronous body runs. From another thread
    /// NO host state is touched there: the invalidation is recorded in one atomic word and a single dispatcher item applies it on the UI
    /// thread (Blink: state is main-thread-only and other threads PostCrossThreadTask, post_cross_thread_task.h:19-23; the
    /// invalidation then is the coalesced ScheduleAnimation of local_frame_view.cc:4358-4366 -> web_frame_widget_impl.cc:2103-2115).
    /// </summary>
    private void OnComponentInvalidated(object? sender, EventArgs e)
    {
        if (_dispatcher.CheckAccess())
        {
            _markupDirty = true;
            _invalidation |= VisualInvalidation.Style;
            RequestRender();
            return;
        }

        PostRemoteInvalidation(RemoteComponent);
    }

    private void PostRemoteInvalidation(int bit)
    {
        // Late events racing Dispose are ignored (web_frame_widget_impl.cc:2109-2111 returns when the widget is being destroyed).
        if (_disposed) return;
        // Not the first pending bit: an apply is already queued (or Render() will consume it). Coalescing is exact because the markup is
        // rebuilt lazily from the component at Render(), so it observes every state change made before it.
        if (Interlocked.Or(ref _remoteInvalidation, bit) != 0) return;
        if (!_dispatcher.Post(_applyRemoteInvalidations)) Interlocked.Exchange(ref _remoteInvalidation, 0);
    }

    /// <summary>UI thread only. Consumes what <see cref="PostRemoteInvalidation"/> recorded (idempotent: the queued item may find nothing).</summary>
    private void ApplyRemoteInvalidations(bool requestRender)
    {
        var bits = Interlocked.Exchange(ref _remoteInvalidation, 0);
        if (bits == 0 || _disposed) return;
        if ((bits & RemoteComponent) != 0)
        {
            _markupDirty = true;
            _invalidation |= VisualInvalidation.Style;
        }

        if ((bits & RemoteDisplayList) != 0) _invalidation |= VisualInvalidation.DisplayList;
        if (requestRender) RequestRender();
    }

    /// <summary>
    /// Starts a CSS transition for <paramref name="nodeHandle"/> when the new style declares one and
    /// a previous style exists. The native runtime compares the before/after opacity and transform
    /// matrix internally and ignores transitions whose values did not change.
    /// </summary>
    private void ObserveTransition(IntPtr nodeHandle, ComputedStyle before, ComputedStyle after)
    {
        TransitionStyleMarshaler.Observe(_transitionRuntime!, nodeHandle, before, after, Environment.TickCount64);
    }

    /// <summary>Maps the current computed styles to a stable identity so a rebuild can recover the "before" style.</summary>
    private Dictionary<string, ComputedStyle> BuildStyleSnapshot()
    {
        if (_computedStyles.Count == 0)
        {
            return [];
        }

        var snapshot = new Dictionary<string, ComputedStyle>(_computedStyles.Count);
        foreach (var (element, style) in _computedStyles)
        {
            var key = ElementIdentityKey(element);
            if (key is not null)
            {
                snapshot[key] = style;
            }
        }

        return snapshot;
    }

    /// <summary>
    /// Identity that survives a full document rebuild: element id when present, otherwise the
    /// tag+sibling-index path from the document root. ElementNode references themselves are not
    /// stable across a rebuild.
    /// </summary>
    private static string? ElementIdentityKey(ElementNode element)
    {
        if (element.Id is { Length: > 0 } id)
        {
            return "id:" + id;
        }

        var segments = new List<string>();
        for (ElementNode? current = element; current is not null; current = current.Parent as ElementNode)
        {
            var index = 0;
            if (current.Parent is { } parent)
            {
                for (var i = 0; i < parent.Children.Count; i++)
                {
                    if (ReferenceEquals(parent.Children[i], current))
                    {
                        index = i;
                        break;
                    }
                }
            }

            segments.Add($"{current.TagName}[{index}]");
        }

        segments.Reverse();
        return string.Join('/', segments);
    }

    private void InvalidateVisual(bool requestRender = true)
    {
        // Existing callers represent state that can affect selectors, layout, or both.
        // Scroll is deliberately not routed here: retained scroll composition has its own bit.
        _invalidation |= VisualInvalidation.Style;
        if (requestRender) RequestRender();
    }

    private void InvalidateLayout()
    {
        _invalidation |= VisualInvalidation.Layout;
        RequestRender();
    }

    private void ThrowIfDisposed() => ObjectDisposedException.ThrowIf(_disposed, this);

    public void Dispose()
    {
        if (_disposed)
        {
            return;
        }

        _disposed = true;
        _component.Invalidated -= OnComponentInvalidated;
        if (_imageResolver is not null) _imageResolver.Changed -= OnImageResourceChanged;
        // Before any native free: a foreign poster then only ever sees a closed dispatcher (Post returns false). A dispatcher the host did
        // not create is shut down by its creator.
        if (_synchronizationContextWake is not null) _dispatcher.WakeRequested -= _synchronizationContextWake;
        if (_ownsDispatcher) _dispatcher.Shutdown();
        try
        {
            _component.Dispose();
        }
        finally
        {
            _nativeLayout?.Dispose();
            _nativeLayoutStyleMap?.Dispose();
            _nativeVisualStyleMap?.Dispose();
            _nativeStyleRuntime.Dispose();
            _layoutInterop.Dispose();
            _renderingInterop.Dispose();
            _transitionRuntime?.Dispose();
            _nativeDom?.Dispose();
            _renderer.Dispose();
        }

        GC.SuppressFinalize(this);
    }
}
