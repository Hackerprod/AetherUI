# Threading model and the client lock contract

**One rule: everything on `UiDocumentHost` (Render, SetViewport, input, layout, the native engine)
belongs to the thread that constructed it, the UI thread.** Other threads never touch it; they
post work to it. This is Blink's model: document state is main-thread-only
(`third_party/blink/renderer/core/dom/document.cc:456` `DCHECK(IsMainThread())`) and other threads use
`PostCrossThreadTask` (`platform/scheduler/public/post_cross_thread_task.h:19-23`).

## What a client may call from any thread

| Call | Behaviour |
|---|---|
| `UiComponent.StateHasChanged()` | Safe from any thread. On the UI thread it invalidates synchronously (as before). From another thread the host marshals the invalidation to the UI thread, coalesced (any number of calls between two drains become one invalidation). It never waits for the UI thread, so calling it under the client's own lock cannot deadlock. After the component is disposed a call from another thread is a silent no-op; on the UI thread it still throws `ObjectDisposedException`. |
| `UiDispatcher.Post(Action)` | Enqueue for the UI thread. Never runs inline, not even on the UI thread (`base/task/task_runner.h:31-32`). Returns `false` when the dispatcher is shut down and the work will never run (`:63-68`). An exception thrown by the action is fatal to the Windows host window (see below). |
| `UiDispatcher.PostAsync(Action)` / `InvokeAsync(Action / Func<T>)` | Task-returning forms. `InvokeAsync` completes inline when already on the UI thread. Exceptions fault the returned task and are never fatal. Work still queued at shutdown is canceled; work posted after shutdown faults with `ObjectDisposedException`. |
| `UiDispatcher.CheckAccess()` / `VerifyAccess()` | `SingleThreadTaskRunner::BelongsToCurrentThread` (`single_thread_task_runner.h:50`). |

Reach the dispatcher with `host.Dispatcher`, or from a component through the protected
`AetherDispatcher` property (named with a prefix on purpose: `UiComponent` is the base class of every
generated component, and a plain `Dispatcher`, `InvokeAsync` or `CheckAccess` member would collide
with client members). There is deliberately **no blocking `Invoke`** in this version: it deadlocks
against a UI thread that waits on the caller (a `Join`, a lock, `.Wait()`), and `Task`-returning
`InvokeAsync` covers the use cases. `SynchronizationContext.Send` from another thread throws
`NotSupportedException`.

## The client lock contract

`BuildRenderTree` always runs on the UI thread and reads the client's state. The engine cannot make
those reads safe. If a background thread mutates state and then calls `StateHasChanged`:

* either take **the same lock inside `BuildRenderTree`**, or
* mutate the state through `AetherDispatcher.InvokeAsync(...)` so only the UI thread ever touches it.

A `StateHasChanged` that arrives while `BuildRenderTree` is running on the UI thread is queued, not
lost (before UI-POST the host overwrote it when it cleared its dirty flag). A `StateHasChanged`
called on the UI thread from inside `BuildRenderTree` is not queued: the dirty flag is cleared when the
build ends, as before (Blazor semantics; unchanged, out of scope).

## Who drains the dispatcher

`UiDocumentHost` owns a `UiDispatcher` created on its constructing thread, or you pass your own
(constructor overload taking a `UiDispatcher`, which must belong to the constructing thread; the host
never shuts a dispatcher it did not create). Wake wiring, in precedence order:

1. **Explicit dispatcher** (what the Windows window host passes): the host wires nothing, the owner of
   the dispatcher does.
2. **Ambient `UiSynchronizationContext` of the constructing thread** (`dispatcher.AsSynchronizationContext()`
   installed): that dispatcher is adopted and nothing is wired. This is what prevents the loop
   wake -> `sc.Post(drain)` -> `dispatcher.Post` -> wake.
3. **Any other ambient `SynchronizationContext` that is not the base class** (WinForms, a test STA
   context): the owned dispatcher's wake is posted to it, so cross-thread invalidations drain on that
   thread with no embedder code. The base `SynchronizationContext` posts to the thread pool and is never
   wired.
4. **Nothing ambient** (headless tools, Linux): the embedder pumps (`WakeRequested` +
   `DrainPostedWork`), **or simply polls**: `NeedsRender` is true while a foreign invalidation is queued
   and `Render()` applies it itself. `NeedsRender` therefore lags an off-thread `StateHasChanged` only
   until the next drain or render, never forever.

On Windows, `WindowsUiApplication.Run` creates the dispatcher and its wake window before the component
factory runs and installs `dispatcher.AsSynchronizationContext()` as `SynchronizationContext.Current`
only when there is none (or only the base one); it never overrides WinForms/WPF, and restores the
previous context when `Run` returns. `await` in a component constructor therefore resumes on the UI
thread, and **blocking the UI thread on `.Result`/`.Wait()` of an awaited task can now deadlock** where it
previously resumed on the pool.

## Windows mechanics

* A hidden message-only window (`AetherUI.Dispatcher.1`) receives one `WM_APP + 1` per wake, deduplicated
  by an atomic flag, and drains the queue from its window procedure (so also inside modal and resize
  loops started from window messages).
* Chromium mapping (`base/message_loop/message_pump_win.cc`): this is an **adaptation**. Chromium posts to
  its message-only window only while in a native nested loop (`ScheduleWork`, `:113-144`; the normal path
  is `event_.Signal()` `:117` and `MsgWaitForMultipleObjectsEx` `:343-350`). Aether's loop is a plain
  `GetMessageW` loop, so that path is used for the whole lifetime. Ported as written: dedup flag and its
  reset on a failed post (`:121-125`, `:132-143`), the flag cleared before dequeue (`:690-700`), and
  `ProcessPumpReplacementMessage` (`:667-745`), which dispatches one pending message per wake so a
  continuously re-posted wake cannot starve `WM_TIMER`, `WM_PAINT` and input (`GetMessage` returns posted
  messages first; measured with 2 000 000 self-reposts and zero timers delivered).
* Not ported / host-own: `WM_APP + 1` instead of `WM_USER + 1` (`:71`); work also runs when the pump is
  nested outside a run loop (`HandleWorkMessage` `:426-430` clears the flag and returns); a task that
  itself pumps a nested loop is guarded (the nested drain returns at once, the outer drain re-arms when the
  task returns); Chromium's native timer (`:420-444`) is replaced by a fallback `SetTimer` on the window
  armed only when `PostMessage` fails (queue full), so stranded work is still drained.
* **Exceptions.** An exception thrown by a `Post`ed action is collected, the rest of the batch still runs,
  and the drain rethrows it (several as `AggregateException`). The dispatcher window procedure catches it
  (an exception must never cross a native frame) and hands it to `NativeWindow`, which stores it, posts
  `WM_QUIT(1)`, and makes `RunMessageLoop` throw it: the same policy as any other unhandled UI-thread
  exception. Use `PostAsync`/`InvokeAsync` when a failure must stay local.
* Shutdown: `NativeWindow.Dispose` (and the loop's exit) shuts the dispatcher down before any native
  resource is freed: new `Post` returns `false`, queued work is canceled unrun. `UiDocumentHost.Dispose`
  shuts down a dispatcher it created itself. `Dispose` is not given a thread check: native
  `aether_style_runtime_destroy` has no affinity check and existing tools (`ValidatorForm`) dispose
  off-thread; only the Linux Pango layout objects require the owner thread.

## Native thread-affinity list (all of it stays UI-thread-only)

| Where | Rule |
|---|---|
| `native/src/style_runtime/style_runtime_core.cpp:196` | `owner_thread` = the thread that created the runtime (`UiDocumentHost` constructor); checks at `:1512,1577,1605,1618,1704,1983,2103,2145,2235,2242` return `AETHER_ERROR_INVALID_STATE`. `aether_style_runtime_destroy` (`:1505`) is not checked. |
| `native/src/abi/aether_b0_source.cpp:13,150,159,170` | render / copy_frame / destroy return INVALID_STATE off-thread. |
| `native/src/abi/aether_interaction.cpp:20,44` | `AETHER_ERROR_WRONG_THREAD`. |
| `native/src/layout/native_text_transaction.h:46,136` | text transaction policy owner thread. |
| `native/src/layout/layout_engine.cpp:1666`, `layout_types.h:355` | `thread_local` atom memo and hit-order metrics: not an error, but per-thread state; layout must stay on one thread or caches silently diverge. |
| `AetherUI.Linux/Graphics/PangoTextLayout.cs:15,114,170` | managed owner-thread checks. |

Layout, DOM and render-plan handles are used in one call sequence with the above and are treated as
UI-thread-only too.

## Not ported (deliberate)

Per-`TaskType` queues, priorities, throttling/freezing by `FrameScheduler`/`PageScheduler`, delayed
tasks, `PostTaskAndReply`: they exist for page-lifecycle policy (background tab throttling, bfcache)
that this host does not have. One FIFO queue at one priority is the degenerate case of the same model.
