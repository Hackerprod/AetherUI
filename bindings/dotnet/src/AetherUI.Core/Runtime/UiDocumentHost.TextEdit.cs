using AetherUI.Core.Native;
using AetherUI.Dom;
using AetherUI.Events;
using AetherUI.Primitives;

namespace AetherUI.Runtime;

/// <summary>
/// Document host region: single-line text editing (TEXT-EDIT P1, native ABI 0.50).
/// The host keeps owning the value (<see cref="ElementNode.RuntimeValue"/>) and the selection; the engine is a pure state transformer
/// (<see cref="NativeTextEdit"/>) plus a geometry service on the display-list builder. Offsets are UTF-16 units, the DOM unit.
/// Blink order for a text edit: <c>keydown</c> (before this code) -> <c>beforeinput</c> (cancelable) -> value written -> <c>input</c>
/// (core/editing/editor_key_bindings.cc:111-128, commands/typing_command.cc:419-466).
/// </summary>
public sealed partial class UiDocumentHost
{
    private sealed class TextEditState
    {
        public ElementNode? Element;
        public string? Id;
        public int Anchor, Focus;
        public float ScrollX;
        public string Value = string.Empty;
    }

    private TextEditState? _edit;
    private char _pendingHighSurrogate;
    private bool _caretVisible = true;
    private bool _windowActive = true;
    private TimeSpan? _caretBlinkInterval;

    /// <summary>
    /// Caret blink period (Blink frame_caret.cc:169-194: the caret starts visible and restarts on every selection / value change; the OS interval
    /// comes from the platform, <c>GetCaretBlinkTime</c> on Windows). Null = no blink: the caret stays visible, which is what fixtures and tests
    /// want (Chrome's flag <c>--disable-blink-features=CaretBlinking</c>).
    /// </summary>
    public TimeSpan? CaretBlinkInterval
    {
        get => _caretBlinkInterval;
        set
        {
            _caretBlinkInterval = value is { } v && v > TimeSpan.Zero ? v : null;
            _caretVisible = true;
            CaretBlinkChanged?.Invoke(this, EventArgs.Empty);
        }
    }

    /// <summary>True while the caret should blink: an interval is set, the window is active and an editable text input has the focus.</summary>
    public bool CaretBlinkActive =>
        _caretBlinkInterval is not null && _windowActive && _focused is { } input && IsTextControl(input) && !input.IsDisabled && !input.HasAttribute("readonly");

    /// <summary>Raised on the owner thread when the blink timer must be (re)started or stopped: after every selection / value / focus change.</summary>
    public event EventHandler? CaretBlinkChanged;

    /// <summary>One blink period elapsed (the window timer calls this): toggles the caret phase and repaints.</summary>
    public void CaretBlinkTick()
    {
        ThrowIfDisposed();
        if (!CaretBlinkActive) return;
        _caretVisible = !_caretVisible;
        InvalidateDisplayList();
    }

    /// <summary>The window lost / regained activation: Blink shows the caret only in the active window (frame_selection.cc:1262 SetCaretEnabled).</summary>
    public void SetWindowActive(bool active)
    {
        ThrowIfDisposed();
        if (_windowActive == active) return;
        _windowActive = active;
        _caretVisible = true;
        CaretBlinkChanged?.Invoke(this, EventArgs.Empty);
        if (_focused is { } input && IsTextControl(input)) InvalidateDisplayList();
    }

    /// <summary>The selection of the focused text input in UTF-16 units (anchor, focus), or null when no text input is focused.</summary>
    public (int Anchor, int Focus)? GetTextSelection()
    {
        ThrowIfDisposed();
        EnsureVisualTree();
        if (_focused is not { } input || !IsTextControl(input) || EnsureEdit(input) is not { } state) return null;
        return (state.Anchor, state.Focus);
    }

    /// <summary>Sets the selection of the focused text input (<c>setSelectionRange</c>, which does not scroll); offsets are clamped to the value. False when no text input is focused.</summary>
    public bool SetTextSelection(int anchor, int focus)
    {
        ThrowIfDisposed();
        EnsureVisualTree();
        if (_focused is not { } input || !IsTextControl(input) || EnsureEdit(input) is not { } state) return false;
        var outcome = NativeTextEdit.SetSelection(state.Value, state.Anchor, state.Focus, Math.Max(0, anchor), Math.Max(0, focus));
        state.Anchor = outcome.Anchor;
        state.Focus = outcome.Focus;
        // Blink's setSelectionRange does not scroll the caret into view (measured in Chrome 159); only user edits and focus do.
        AfterSelectionChange(state, reveal: false);
        return true;
    }

    /// <summary>The horizontal scroll (px) of the focused text input's text.</summary>
    public float TextScrollOffset => _focused is { } input && IsTextControl(input) && EnsureEdit(input) is { } state ? state.ScrollX : 0f;

    /// <summary>Focuses a focusable element (what Tab / a click does). False when it cannot take the focus.</summary>
    public bool FocusElement(ElementNode element)
    {
        ThrowIfDisposed();
        EnsureVisualTree();
        if (!IsEligibleForFocus(element)) return false;
        Focus(element);
        EnsureVisualTree();
        return ReferenceEquals(_focused, element);
    }

    public void KeyPressed(UiKey key) => KeyPressed(key, UiModifiers.None);

    /// <summary>
    /// A key went down while <paramref name="modifiers"/> were held. Text editing follows Blink's key table (editing_behavior.cc:94-181): Left / Right /
    /// Home / End / Backspace / Delete act on the caret by grapheme, with the exact modifier set of the table; other combinations (Shift+arrows,
    /// Ctrl+arrows, Ctrl+A ...) are not handled yet and leave the value alone.
    /// </summary>
    public void KeyPressed(UiKey key, UiModifiers modifiers)
    {
        ThrowIfDisposed();
        EnsureVisualTree();
        _pendingHighSurrogate = '\0';
        var target = _focused;
        if (target is not null)
        {
            var keyEvent = Dispatch("keydown", target, default, key, modifiers: modifiers);
            if (keyEvent.IsDefaultPrevented) return;
            // A handler may hide, disable or replace the focused node before
            // the key's default editing/activation action runs.
            EnsureVisualTree();
        }

        if (key == UiKey.Tab)
        {
            FocusNext();
            return;
        }

        if (target is null || !ReferenceEquals(target, _focused) || !IsEligibleForFocus(target))
            return;

        if (target.TagName != "input" || target.IsDisabled)
        {
            if (key is UiKey.Enter or UiKey.Space && target.TagName == "button")
            {
                var click = Dispatch("click", target, default, key);
                EnsureVisualTree();
                if (!click.IsDefaultPrevented && ReferenceEquals(target, _focused) && IsEligibleForFocus(target) &&
                    !string.Equals(target.GetAttribute("type"), "button", StringComparison.OrdinalIgnoreCase))
                {
                    SubmitClosestForm(target);
                }
            }

            return;
        }

        if (key == UiKey.Enter)
        {
            SubmitClosestForm(target);
            return;
        }

        if (IsTextControl(target)) ApplyTextEditKey(target, key, modifiers);
    }

    public void TextInput(char character)
    {
        ThrowIfDisposed();
        // A WM_CHAR surrogate pair arrives as two units: hold the high half until the low one (Blink inserts the pair as one text).
        if (char.IsHighSurrogate(character))
        {
            FlushPendingSurrogate();
            _pendingHighSurrogate = character;
            return;
        }

        if (char.IsLowSurrogate(character) && _pendingHighSurrogate != '\0')
        {
            var pair = new string([_pendingHighSurrogate, character]);
            _pendingHighSurrogate = '\0';
            InsertText(pair, '\0');
            return;
        }

        FlushPendingSurrogate();
        if (char.IsControl(character)) return;
        InsertText(character.ToString(), character);
    }

    /// <summary>Inserts committed text at the caret of the focused text input (Blink <c>insertText</c>): replaces a selection, honours maxlength by UTF-16 units and the single-line filter.</summary>
    public void TextInput(string text)
    {
        ThrowIfDisposed();
        ArgumentNullException.ThrowIfNull(text);
        _pendingHighSurrogate = '\0';
        if (text.Length == 0) return;
        InsertText(text, text.Length == 1 ? text[0] : '\0');
    }

    private void FlushPendingSurrogate()
    {
        if (_pendingHighSurrogate == '\0') return;
        var lone = _pendingHighSurrogate;
        _pendingHighSurrogate = '\0';
        InsertText(lone.ToString(), lone);
    }

    private void InsertText(string text, char character)
    {
        EnsureVisualTree();
        if (_focused is not { TagName: "input" } input || input.IsDisabled || !IsTextControl(input) || input.HasAttribute("readonly")) return;
        var state = EnsureEdit(input);
        if (state is null) return;
        var outcome = NativeTextEdit.InsertText(state.Value, state.Anchor, state.Focus, text, MaxLengthOf(input));
        if (!outcome.Consumed || !outcome.ValueChanged) return;
        CommitEdit(input, state, outcome, UiKey.None, character, UiModifiers.None, legacyInputRevert: true);
    }

    private void ApplyTextEditKey(ElementNode input, UiKey key, UiModifiers modifiers)
    {
        var native = key switch
        {
            UiKey.Left => NativeTextEditKey.Left,
            UiKey.Right => NativeTextEditKey.Right,
            UiKey.Home => NativeTextEditKey.Home,
            UiKey.End => NativeTextEditKey.End,
            UiKey.Backspace => NativeTextEditKey.Backspace,
            UiKey.Delete => NativeTextEditKey.Delete,
            _ => NativeTextEditKey.None,
        };
        if (native == NativeTextEditKey.None || EnsureEdit(input) is not { } state) return;
        var outcome = NativeTextEdit.KeyDown(state.Value, state.Anchor, state.Focus, native, (NativeTextEditModifiers)(uint)modifiers, MaxLengthOf(input));
        if (!outcome.Consumed) return;
        if (outcome.ValueChanged)
        {
            if (input.HasAttribute("readonly")) return;   // user-modify: read-only; the selection still moves, the value does not
            CommitEdit(input, state, outcome, key, '\0', modifiers, legacyInputRevert: false);
        }
        else if (outcome.SelectionChanged)
        {
            state.Anchor = outcome.Anchor;
            state.Focus = outcome.Focus;
            AfterSelectionChange(state);
        }
    }

    private static string InputTypeName(NativeTextEditInputType type) => type switch
    {
        NativeTextEditInputType.InsertText => "insertText",
        NativeTextEditInputType.DeleteContentBackward => "deleteContentBackward",
        NativeTextEditInputType.DeleteContentForward => "deleteContentForward",
        _ => string.Empty,
    };

    private void CommitEdit(ElementNode input, TextEditState state, NativeTextEditOutcome outcome, UiKey key, char character, UiModifiers modifiers, bool legacyInputRevert)
    {
        var old = state.Value;
        var oldAnchor = state.Anchor;
        var oldFocus = state.Focus;
        var inputType = InputTypeName(outcome.InputType);
        var data = outcome.InputType == NativeTextEditInputType.InsertText ? outcome.Replacement : null;
        // beforeinput is cancelable (Blink DispatchBeforeInputInsertText / DispatchBeforeInputEditorCommand): a veto leaves value and selection alone.
        var before = Dispatch("beforeinput", input, default, key, character, modifiers, inputType, data);
        if (before.IsDefaultPrevented) return;
        EnsureVisualTree();
        if (!ReferenceEquals(_focused, input) || !IsEligibleForFocus(input) || EnsureEdit(input) is not { } current || !ReferenceEquals(current, state) ||
            !string.Equals(state.Value, old, StringComparison.Ordinal))
            return;   // a handler hid, disabled or changed the control: the default action is cancelled

        var next = outcome.ApplyTo(old);
        SetInputValue(input, next);
        state.Value = next;
        state.Anchor = state.Focus = outcome.Focus;
        var inputEvent = Dispatch("input", input, default, key, character, modifiers, inputType, data);
        if (legacyInputRevert && inputEvent.IsDefaultPrevented)
        {
            // Pre-0.50 behaviour kept for typed text: a prevented `input` event reverts the write (not Blink, whose `input` is not cancelable;
            // `beforeinput` is the Blink veto).
            SetInputValue(input, old);
            state.Value = old;
            state.Anchor = oldAnchor;
            state.Focus = oldFocus;
        }

        AfterSelectionChange(state);
        InvalidateLayout();
    }

    private void AfterSelectionChange(TextEditState state, bool reveal = true)
    {
        if (reveal && state.Element is { } element) RevealCaret(element, state);
        RestartCaretBlink();
        InvalidateDisplayList();
    }

    private void RestartCaretBlink()
    {
        _caretVisible = true;
        CaretBlinkChanged?.Invoke(this, EventArgs.Empty);
    }

    private void RevealCaret(ElementNode input, TextEditState state)
    {
        if (_nativeLayout is null || _nativeVisualStyleMap is null || _nativeDom is null) return;
        try
        {
            state.ScrollX = _renderingInterop.TextEditReveal(_nativeLayout, _nativeVisualStyleMap, _nativeDom.GetNativeHandle(input),
                state.Value, state.Anchor, state.Focus, state.ScrollX, state.Focus);
        }
        catch (InvalidOperationException)
        {
            // The control has no layout box (display:none, a document being rebuilt): nothing to scroll.
        }
    }

    // ------------------------------------------------------------------------------------------------- state

    private static bool IsTextControl(ElementNode element)
    {
        if (element.TagName != "input") return false;
        var type = element.GetAttribute("type");
        if (string.IsNullOrEmpty(type)) return true;
        return !(type.Equals("checkbox", StringComparison.OrdinalIgnoreCase) || type.Equals("radio", StringComparison.OrdinalIgnoreCase) ||
                 type.Equals("button", StringComparison.OrdinalIgnoreCase) || type.Equals("submit", StringComparison.OrdinalIgnoreCase) ||
                 type.Equals("reset", StringComparison.OrdinalIgnoreCase) || type.Equals("image", StringComparison.OrdinalIgnoreCase) ||
                 type.Equals("file", StringComparison.OrdinalIgnoreCase) || type.Equals("range", StringComparison.OrdinalIgnoreCase) ||
                 type.Equals("color", StringComparison.OrdinalIgnoreCase) || type.Equals("hidden", StringComparison.OrdinalIgnoreCase) ||
                 type.Equals("date", StringComparison.OrdinalIgnoreCase) || type.Equals("datetime-local", StringComparison.OrdinalIgnoreCase) ||
                 type.Equals("month", StringComparison.OrdinalIgnoreCase) || type.Equals("time", StringComparison.OrdinalIgnoreCase) ||
                 type.Equals("week", StringComparison.OrdinalIgnoreCase));
    }

    private static string CurrentValue(ElementNode input) => input.RuntimeValue ?? input.GetAttribute("value") ?? string.Empty;

    private static int MaxLengthOf(ElementNode input) => ParsePositiveInt(input.GetAttribute("maxlength")) ?? -1;

    /// <summary>The edit state of the focused input; created at the end of the value (the historic caret position, kept for Tab / programmatic focus).</summary>
    private TextEditState? EnsureEdit(ElementNode input)
    {
        if (!IsTextControl(input)) return null;
        var value = CurrentValue(input);
        var state = _edit;
        var same = state is not null &&
                   (ReferenceEquals(state.Element, input) || (state.Id is { Length: > 0 } id && string.Equals(id, input.Id, StringComparison.Ordinal)));
        if (!same)
        {
            _edit = state = new TextEditState { Element = input, Id = input.Id, Anchor = value.Length, Focus = value.Length, Value = value };
        }
        else
        {
            state!.Element = input;   // the node is replaced on every markup rebuild; the id keeps the state
            if (!string.Equals(state.Value, value, StringComparison.Ordinal))
            {
                // The value changed behind the editor (a controlled input, script): Blink's SetValue moves the caret to the end.
                state.Value = value;
                state.Anchor = state.Focus = value.Length;
                state.ScrollX = 0;
            }
            else
            {
                state.Anchor = Math.Min(state.Anchor, value.Length);
                state.Focus = Math.Min(state.Focus, value.Length);
            }
        }

        return state;
    }

    private void ResetTextEdit(ElementNode? focused)
    {
        _edit = null;
        _pendingHighSurrogate = '\0';
        if (focused is not null && IsTextControl(focused)) EnsureEdit(focused);
        RestartCaretBlink();
    }

    // Pushes the focused control's edit state to the display-list builder before it paints (caret, horizontal scroll).
    private void SyncTextEditView()
    {
        if (_nativeDom is not null && _focused is { } input && IsTextControl(input) && EnsureEdit(input) is { } state)
        {
            var visible = _caretVisible && _windowActive && !input.HasAttribute("readonly");
            _renderingInterop.SetTextEditView(_nativeDom.GetNativeHandle(input), state.Value, state.Anchor, state.Focus, state.ScrollX, visible);
        }
        else
        {
            _renderingInterop.ClearTextEditView();
        }
    }

    // A click into a text control places the caret at the clicked boundary (Blink selection_controller.cc HandleMousePressEventSingleClick;
    // double / triple click and drag are P2b).
    private void PlaceCaretFromPointer(ElementNode target, PointF point)
    {
        if (!ReferenceEquals(_focused, target) || !IsTextControl(target) || EnsureEdit(target) is not { } state) return;
        if (_nativeLayout is null || _nativeVisualStyleMap is null || _nativeDom is null) return;
        float scrollX = 0f;
        for (var ancestor = target.Parent as ElementNode; ancestor is not null; ancestor = ancestor.Parent as ElementNode)
            scrollX += ScrollOffsetFor(ancestor).X;
        int offset;
        try
        {
            // The point is a physical client point (DPI-01); layout space is the same unit minus the ancestors' scroll offsets.
            offset = _renderingInterop.TextEditOffsetAtPoint(_nativeLayout, _nativeVisualStyleMap, _nativeDom.GetNativeHandle(target),
                state.Value, state.Anchor, state.Focus, state.ScrollX, point.X + scrollX);
        }
        catch (InvalidOperationException)
        {
            return;
        }

        var outcome = NativeTextEdit.SetSelection(state.Value, state.Anchor, state.Focus, offset, offset);
        state.Anchor = outcome.Anchor;
        state.Focus = outcome.Focus;
        AfterSelectionChange(state);
    }
}
