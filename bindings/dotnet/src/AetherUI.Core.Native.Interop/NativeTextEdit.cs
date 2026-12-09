using System.Runtime.InteropServices;

namespace AetherUI.Core.Native;

// TEXT-EDIT P1 (ABI 0.50): managed mirrors of aether_text_edit.h. Sizes (64-bit): command 56, result 48, options 24, view 72.

/// <summary>aether_text_edit_command_t.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct NativeTextEditCommand
{
    public uint Size, Kind, Key, Modifiers;
    public IntPtr Text;
    public nuint TextLength;
    public int Anchor, Focus;
    public uint Reserved0, Reserved1, Reserved2, Reserved3;
}

/// <summary>aether_text_edit_options_t.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct NativeTextEditOptions
{
    public uint Size;
    public int MaxLength;
    public uint Reserved0, Reserved1, Reserved2, Reserved3;
}

/// <summary>aether_text_edit_result_t.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct NativeTextEditResult
{
    public uint Size, Flags, InputType;
    public int ReplaceStart, ReplaceEnd;
    public uint ReplacementLength;
    public int Anchor, Focus;
    public uint Reserved0, Reserved1, Reserved2, Reserved3;
}

/// <summary>aether_text_edit_view_t.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct NativeTextEditView
{
    public uint Size, Flags;
    public IntPtr Value;
    public nuint ValueLength;
    public int Anchor, Focus;
    public float ScrollX;
    public IntPtr FontMetrics;
    public IntPtr FontMetricsUserData;
    public uint Reserved0, Reserved1, Reserved2, Reserved3;
}

public enum NativeTextEditKey : uint { None = 0, Left = 1, Right = 2, Home = 3, End = 4, Backspace = 5, Delete = 6 }
public enum NativeTextEditCommandKind : uint { KeyDown = 1, InsertText = 2, SetSelection = 3 }

/// <summary>Blink InputEvent::InputType of an edit (aether_text_edit_input_type_t).</summary>
public enum NativeTextEditInputType : uint { None = 0, InsertText = 1, DeleteContentBackward = 2, DeleteContentForward = 3 }

[Flags]
public enum NativeTextEditModifiers : uint { None = 0, Shift = 1, Ctrl = 2, Alt = 4, Meta = 8 }

/// <summary>The splice and the selection <see cref="NativeTextEdit.Apply"/> returns; offsets are UTF-16 units of the value passed in.</summary>
public readonly record struct NativeTextEditOutcome(
    bool Consumed, bool ValueChanged, bool SelectionChanged, NativeTextEditInputType InputType,
    int ReplaceStart, int ReplaceEnd, string Replacement, int Anchor, int Focus)
{
    /// <summary>The value after the edit: <c>value[..ReplaceStart] + Replacement + value[ReplaceEnd..]</c>.</summary>
    public string ApplyTo(string value) =>
        string.Concat(value.AsSpan(0, Math.Min(ReplaceStart, value.Length)), Replacement, value.AsSpan(Math.Min(ReplaceEnd, value.Length)));
}

/// <summary>Document-independent single-line text editing (aether_text_edit_apply): the host owns the value and the selection.</summary>
public static class NativeTextEdit
{
    private const uint ResultConsumed = 1, ResultValueChanged = 2, ResultSelectionChanged = 4;

    public static NativeTextEditOutcome KeyDown(string value, int anchor, int focus, NativeTextEditKey key, NativeTextEditModifiers modifiers, int maxLength = -1) =>
        Apply(value, anchor, focus, new NativeTextEditCommand { Kind = (uint)NativeTextEditCommandKind.KeyDown, Key = (uint)key, Modifiers = (uint)modifiers }, ReadOnlySpan<char>.Empty, maxLength);

    public static NativeTextEditOutcome InsertText(string value, int anchor, int focus, string text, int maxLength = -1) =>
        Apply(value, anchor, focus, new NativeTextEditCommand { Kind = (uint)NativeTextEditCommandKind.InsertText }, text, maxLength);

    public static NativeTextEditOutcome SetSelection(string value, int anchor, int focus, int newAnchor, int newFocus) =>
        Apply(value, anchor, focus, new NativeTextEditCommand { Kind = (uint)NativeTextEditCommandKind.SetSelection, Anchor = newAnchor, Focus = newFocus }, ReadOnlySpan<char>.Empty, -1);

    private static unsafe NativeTextEditOutcome Apply(string value, int anchor, int focus, NativeTextEditCommand command, ReadOnlySpan<char> text, int maxLength)
    {
        ArgumentNullException.ThrowIfNull(value);
        _ = NativeAbiContract.EnsureCompatible();
        command.Size = (uint)sizeof(NativeTextEditCommand);
        command.TextLength = (nuint)text.Length;
        var options = new NativeTextEditOptions { Size = (uint)sizeof(NativeTextEditOptions), MaxLength = maxLength };
        var result = new NativeTextEditResult { Size = (uint)sizeof(NativeTextEditResult) };
        var buffer = new char[Math.Max(1, text.Length)];
        fixed (char* textPointer = text)
        fixed (char* valuePointer = value)
        fixed (char* bufferPointer = buffer)
        {
            command.Text = (IntPtr)textPointer;
            var status = NativeMethods.TextEditApply(in command, in options, (ushort*)valuePointer, (nuint)value.Length, anchor, focus,
                (ushort*)bufferPointer, (nuint)text.Length, ref result);
            if (status != 0) throw new InvalidOperationException($"aether_text_edit_apply failed with status {status}.");
        }

        return new NativeTextEditOutcome((result.Flags & ResultConsumed) != 0, (result.Flags & ResultValueChanged) != 0, (result.Flags & ResultSelectionChanged) != 0,
            (NativeTextEditInputType)result.InputType, result.ReplaceStart, result.ReplaceEnd, new string(buffer, 0, (int)result.ReplacementLength), result.Anchor, result.Focus);
    }
}
