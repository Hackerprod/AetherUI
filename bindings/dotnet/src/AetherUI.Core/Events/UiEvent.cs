using AetherUI.Dom;
using AetherUI.Primitives;

namespace AetherUI.Events;

public enum UiKey : ushort
{
    None,
    Backspace,
    Tab,
    Enter,
    Escape,
    Space,
    Left,
    Up,
    Right,
    Down,
    Home,
    End,
    Delete,
}

/// <summary>Modifier keys held while a key event is delivered (TEXT-EDIT P1). Values mirror AETHER_TEXT_EDIT_MOD_*.</summary>
[Flags]
public enum UiModifiers : byte
{
    None = 0,
    Shift = 1,
    Control = 2,
    Alt = 4,
    Meta = 8,
}

public sealed class UiEvent
{
    internal UiEvent(string type, ElementNode target)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(type);
        ArgumentNullException.ThrowIfNull(target);
        Type = type;
        Target = target;
        CurrentTarget = target;
    }

    public string Type { get; }
    public ElementNode Target { get; }
    public ElementNode CurrentTarget { get; internal set; }
    public PointF PointerPosition { get; internal set; }
    public UiKey Key { get; internal set; }
    public char Character { get; internal set; }
    public string? Value { get; internal set; }
    /// <summary>Modifier keys of a <c>keydown</c> (TEXT-EDIT P1).</summary>
    public UiModifiers Modifiers { get; internal set; }
    /// <summary>Blink <c>InputEvent.inputType</c> of a <c>beforeinput</c> / <c>input</c> event (<c>insertText</c>, <c>deleteContentBackward</c>, <c>deleteContentForward</c>).</summary>
    public string? InputType { get; internal set; }
    /// <summary>Blink <c>InputEvent.data</c>: the text a <c>beforeinput</c> / <c>input</c> of <c>insertText</c> inserts (the filtered text); null for deletions.</summary>
    public string? Data { get; internal set; }
    public bool IsDefaultPrevented { get; private set; }
    public bool IsPropagationStopped { get; private set; }

    public void PreventDefault() => IsDefaultPrevented = true;
    public void StopPropagation() => IsPropagationStopped = true;
}

public delegate void UiEventHandler(UiEvent e);
