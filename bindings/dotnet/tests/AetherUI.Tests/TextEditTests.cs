using AetherUI.Core.Native;
using AetherUI.Dom;
using AetherUI.Events;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Rendering;
using AetherUI.Runtime;

namespace AetherUI.Tests;

/// <summary>
/// TEXT-EDIT P1 (native ABI 0.50): caret-aware single-line editing through the host. Blink references are in UiDocumentHost.TextEdit.cs and
/// native/src/editing; the grapheme / backspace tables are pinned natively against Chrome 159 (aether.text-edit-boundaries), these tests pin the
/// host wiring: UTF-16 pairs, event order, rebuilds, click placement, scroll, blink.
/// </summary>
internal static class TextEditTests
{
    private const string Smile = "\U0001F600";
    private const string ZwjFamily = "\U0001F468‍\U0001F469‍\U0001F467";

    internal static void Run()
    {
        NativeTransformer();
        TypingAtTheCaret();
        SurrogatePairsAndGraphemes();
        BackspaceVersusDelete();
        MaxLengthAndReadOnly();
        EventOrderAndVeto();
        ControlledInputSurvivesRebuild();
        ClickPlacesTheCaret();
        LegacyAppendBehaviourWithTabFocus();
        LongValueScrollsAndPaintsTheCaret();
        CaretBlink();
        RangeReplacedByTyping();
    }

    // ------------------------------------------------------------------------------------------------ the ABI wrapper
    private static void NativeTransformer()
    {
        var insert = NativeTextEdit.InsertText("abcd", 2, 2, "X");
        Expect.True(insert.Consumed && insert.ValueChanged, "insert consumed");
        Expect.Equal("abXcd", insert.ApplyTo("abcd"), "splice");
        Expect.Equal(3, insert.Focus, "caret after the inserted text");
        Expect.Equal(NativeTextEditInputType.InsertText, insert.InputType, "input type");
        var backspace = NativeTextEdit.KeyDown("é", 2, 2, NativeTextEditKey.Backspace, NativeTextEditModifiers.None);
        Expect.Equal("e", backspace.ApplyTo("é"), "Backspace removes only the combining mark (Chrome 159)");
        var forward = NativeTextEdit.KeyDown("é", 0, 0, NativeTextEditKey.Delete, NativeTextEditModifiers.None);
        Expect.Equal("", forward.ApplyTo("é"), "Delete removes the whole grapheme (Chrome 159)");
        var shiftLeft = NativeTextEdit.KeyDown("abc", 2, 2, NativeTextEditKey.Left, NativeTextEditModifiers.Shift);
        Expect.False(shiftLeft.Consumed, "Shift+Left is not handled in P1");
        var limited = NativeTextEdit.InsertText("ab", 2, 2, Smile, maxLength: 3);
        Expect.False(limited.ValueChanged, "a surrogate pair does not fit into one remaining unit");
        var empty = NativeTextEdit.KeyDown("", 0, 0, NativeTextEditKey.Backspace, NativeTextEditModifiers.None);
        Expect.True(empty.Consumed && !empty.ValueChanged, "empty value");
    }

    // ------------------------------------------------------------------------------------------------ host: typing, caret
    private static void TypingAtTheCaret()
    {
        using var t = Open("<input id='i'>");
        foreach (var ch in "abcd") t.Host.TextInput(ch);
        Expect.Equal("abcd", t.Value, "typed");
        t.Host.KeyPressed(UiKey.Left);
        t.Host.KeyPressed(UiKey.Left);
        Expect.Equal((2, 2), t.Selection, "two lefts");
        t.Host.TextInput('X');
        Expect.Equal("abXcd", t.Value, "insert in the middle (the P1 done criterion)");
        Expect.Equal((3, 3), t.Selection, "caret after X");
        t.Host.KeyPressed(UiKey.Home);
        Expect.Equal((0, 0), t.Selection, "Home");
        t.Host.TextInput('<');
        Expect.Equal("<abXcd", t.Value, "insert at the start");
        t.Host.KeyPressed(UiKey.End);
        t.Host.TextInput('>');
        Expect.Equal("<abXcd>", t.Value, "insert at the end");
        t.Host.KeyPressed(UiKey.Left, UiModifiers.Shift);
        Expect.Equal((7, 7), t.Selection, "Shift+Left is not handled yet: the caret stays");
        Expect.Equal("<abXcd>", t.Value, "and the value too");
    }

    private static void SurrogatePairsAndGraphemes()
    {
        using var t = Open("<input id='i'>");
        // WM_CHAR delivers a surrogate pair as two units.
        t.Host.TextInput('a');
        t.Host.TextInput(Smile[0]);
        Expect.Equal("a", t.Value, "a high surrogate alone waits for its low half");
        t.Host.TextInput(Smile[1]);
        Expect.Equal("a" + Smile, t.Value, "the pair is inserted whole");
        Expect.Equal((3, 3), t.Selection, "caret after the pair");
        t.Host.KeyPressed(UiKey.Left);
        Expect.Equal((1, 1), t.Selection, "Left jumps over the pair");
        t.Host.KeyPressed(UiKey.Right);
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("a", t.Value, "Backspace removes the whole pair (the old host left a lone surrogate)");
        t.Host.TextInput("x" + ZwjFamily + "y");
        t.Host.KeyPressed(UiKey.Left);
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("ax" + "y", t.Value, "Backspace removes a whole ZWJ family sequence (Chrome 159)");
        // Combining mark: Backspace removes the mark only, Delete the whole grapheme.
        t.Host.TextInput("é");
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("axey", t.Value, "Backspace removed only the combining mark (Chrome 159)");
    }

    private static void BackspaceVersusDelete()
    {
        using var t = Open("<input id='i' value='abc'>");
        t.Host.KeyPressed(UiKey.Left);
        t.Host.KeyPressed(UiKey.Delete);
        Expect.Equal("ab", t.Value, "Delete removes the character after the caret (the old host removed the last one)");
        Expect.Equal((2, 2), t.Selection, "caret stays");
        t.Host.KeyPressed(UiKey.Delete);
        Expect.Equal("ab", t.Value, "Delete at the end does nothing");
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("a", t.Value, "Backspace");
        t.Host.KeyPressed(UiKey.Home);
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("a", t.Value, "Backspace at the start does nothing");
    }

    private static void MaxLengthAndReadOnly()
    {
        using var t = Open("<input id='i' value='abc' maxlength='4'>");
        t.Host.TextInput('d');
        Expect.Equal("abcd", t.Value, "up to maxlength");
        t.Host.TextInput('e');
        Expect.Equal("abcd", t.Value, "maxlength counts UTF-16 units");
        t.Host.KeyPressed(UiKey.Backspace);
        t.Host.TextInput(Smile);
        Expect.Equal("abc", t.Value, "a surrogate pair never splits at the limit");
        using var ro = Open("<input id='i' value='abc' readonly>");
        ro.Host.TextInput('x');
        ro.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("abc", ro.Value, "read-only: no edits");
        ro.Host.KeyPressed(UiKey.Left);
        Expect.Equal((2, 2), ro.Selection, "read-only: the caret still moves");
    }

    private static void EventOrderAndVeto()
    {
        var log = new List<string>();
        var veto = false;
        using var t = Open(w =>
        {
            w.WriteLiteral("<input id='i' value='ab'");
            w.WriteEventAttribute("onkeydown", e => log.Add($"keydown:{e.Key}:{e.Modifiers}"));
            w.WriteEventAttribute("onbeforeinput", e => { log.Add($"beforeinput:{e.InputType}:{e.Data}:{e.Value}"); if (veto) e.PreventDefault(); });
            w.WriteEventAttribute("oninput", e => log.Add($"input:{e.InputType}:{e.Data}:{e.Value}"));
            w.WriteLiteral(">");
        });
        t.Host.TextInput('c');
        Expect.Equal("abc", t.Value, "typed");
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("ab", t.Value, "deleted");
        Expect.Equal("beforeinput:insertText:c:ab|input:insertText:c:abc|keydown:Backspace:None|beforeinput:deleteContentBackward::abc|input:deleteContentBackward::ab",
            string.Join('|', log), "keydown, then the cancelable beforeinput with the OLD value, then the write, then input with the new value");
        log.Clear();
        veto = true;
        t.Host.TextInput('z');
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("ab", t.Value, "a prevented beforeinput changes nothing");
        Expect.Equal((2, 2), t.Selection, "nor the selection");
        Expect.True(!log.Any(entry => entry.StartsWith("input:", StringComparison.Ordinal)), "no input event after a veto");
        log.Clear();
        t.Host.KeyPressed(UiKey.Left, UiModifiers.Shift | UiModifiers.Control);
        Expect.Equal("keydown:Left:Shift, Control", string.Join('|', log), "keydown carries the modifiers");
    }

    private sealed class ControlledPage : UiComponent
    {
        public string Value = "";
        public int Renders;
        public void NotifyForTest() => StateHasChanged();
        protected override void BuildRenderTree(MarkupWriter w)
        {
            Renders++;
            w.WriteLiteral($"<style>body{{margin:0}}input{{width:200px}}</style><body><input id='i' value='{Value}'");
            w.WriteEventAttribute("oninput", e => { Value = e.Value ?? ""; StateHasChanged(); });
            w.WriteLiteral("></body>");
        }
    }

    private static void ControlledInputSurvivesRebuild()
    {
        // The host rebuilds (and disposes) its native DOM on every StateHasChanged: selection and value must survive it.
        var page = new ControlledPage();
        using var t = Open(page);
        foreach (var ch in "abcd") t.Host.TextInput(ch);
        t.Host.KeyPressed(UiKey.Left);
        t.Host.KeyPressed(UiKey.Left);
        t.Host.TextInput('X');
        Expect.True(page.Renders > 4, "the component re-rendered on every input");
        Expect.Equal("abXcd", page.Value, "controlled value");
        Expect.Equal("abXcd", t.Value, "value after the rebuild");
        Expect.Equal((3, 3), t.Selection, "caret after the rebuild");
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("abcd", t.Value, "editing continues in the middle");
        Expect.Equal((2, 2), t.Selection, "caret");
        // A value the app sets behind the editor moves the caret to the end (Blink SetValue).
        page.Value = "reset";
        page.NotifyForTest();
        t.Host.Render();
        Expect.Equal("reset", t.Value, "external value");
        Expect.Equal((5, 5), t.Selection, "caret at the end");
    }

    private static void ClickPlacesTheCaret()
    {
        using var t = Open("<input id='i' value='abcdef'>");
        var box = t.Host.Layout!.FindPrimaryBox(t.Input)!;
        var content = box.ContentBox;
        // ApproximateTextMeasurer: 0.56 em per character; clicking left of everything lands at 0, past the text at the end.
        var cell = 0.56f * t.Host.GetComputedStyle(t.Input)!.FontSize;
        t.Host.PointerPressed(new PointF(content.X + 1, content.Y + 2));
        Expect.Equal((0, 0), t.Selection, "click at the left edge");
        t.Host.TextInput('X');
        Expect.Equal("Xabcdef", t.Value, "typing goes where the caret was clicked");
        t.Host.PointerPressed(new PointF(content.X + 150, content.Y + 2));
        Expect.Equal((7, 7), t.Selection, "click right of the text");
        t.Host.PointerPressed(new PointF(content.X + 3 * cell + 1, content.Y + 2));
        Expect.Equal((3, 3), t.Selection, "click between the 3rd and 4th character");
        t.Host.PointerPressed(new PointF(content.X + 3 * cell - 3, content.Y + 2));
        Expect.Equal((3, 3), t.Selection, "click on the right half of the 3rd character rounds to its end");
        t.Host.PointerPressed(new PointF(content.X + 2 * cell + 1, content.Y + 2));
        Expect.Equal((2, 2), t.Selection, "click on the left half of the 3rd character");
    }

    private static void LegacyAppendBehaviourWithTabFocus()
    {
        // Tab focus keeps the pre-0.50 caret at the end of the value (select-all on Tab focus is P2); typing appends.
        using var t = Open("<input id='i' value='seed'><input id='j'>", focus: false);
        t.Host.KeyPressed(UiKey.Tab);
        Expect.Equal((4, 4), t.Selection, "caret at the end after Tab");
        t.Host.TextInput('x');
        Expect.Equal("seedx", t.Value, "append");
        t.Host.KeyPressed(UiKey.Tab);
        t.Host.TextInput('b');
        Expect.Equal("b", t.Host.Document!.GetElementById("j")!.RuntimeValue, "second input");
    }

    private static void LongValueScrollsAndPaintsTheCaret()
    {
        using var t = Open("<input id='i'>", "input{width:100px;box-sizing:border-box;padding:0 4px;border:1px solid #888}");
        t.Host.TextInput(new string('w', 30));
        Expect.True(t.Host.TextScrollOffset > 0f, $"a value wider than the box scrolls (offset {t.Host.TextScrollOffset})");
        t.Host.Render();
        var content = t.Host.Layout!.FindPrimaryBox(t.Input)!.ContentBox;
        var caret = CaretCommand(t);
        Expect.True(caret is not null, "the caret is painted");
        Expect.True(caret!.Rectangle.X >= content.X && caret.Rectangle.X <= content.Right + 1.01f, $"the caret stays inside the content box (x {caret.Rectangle.X}, box {content.X}..{content.Right})");
        var text = t.Renderer.Last!.Commands.OfType<DrawTextCommand>().First(c => c.Text.StartsWith("www", StringComparison.Ordinal));
        Expect.True(text.Rectangle.X < content.X, "the text is shifted left by the scroll");
        t.Host.KeyPressed(UiKey.Home);
        Expect.Equal(0f, t.Host.TextScrollOffset, "Home scrolls back to the start");
    }

    private static void CaretBlink()
    {
        using var t = Open("<input id='i' value='ab'>", focus: false);
        var restarts = 0;
        t.Host.CaretBlinkChanged += (_, _) => restarts++;
        Expect.False(t.Host.CaretBlinkActive, "no blink without an interval (fixtures and tests)");
        t.Host.CaretBlinkInterval = TimeSpan.FromMilliseconds(500);
        Expect.False(t.Host.CaretBlinkActive, "no focused input yet");
        t.Host.KeyPressed(UiKey.Tab);
        t.Host.Render();
        Expect.True(t.Host.CaretBlinkActive, "blink while a text input has the focus");
        Expect.True(CaretCommand(t) is not null, "the caret starts visible");
        t.Host.CaretBlinkTick();
        t.Host.Render();
        Expect.True(CaretCommand(t) is null, "hidden half of the blink");
        t.Host.CaretBlinkTick();
        t.Host.Render();
        Expect.True(CaretCommand(t) is not null, "visible again");
        t.Host.CaretBlinkTick();
        var before = restarts;
        t.Host.TextInput('c');
        Expect.True(restarts > before, "an edit restarts the timer");
        t.Host.Render();
        Expect.True(CaretCommand(t) is not null, "an edit shows the caret (Blink restarts the phase)");
        t.Host.SetWindowActive(false);
        t.Host.Render();
        Expect.True(CaretCommand(t) is null && !t.Host.CaretBlinkActive, "an inactive window shows no caret");
        t.Host.SetWindowActive(true);
        t.Host.Render();
        Expect.True(CaretCommand(t) is not null, "active again");
    }

    private static void RangeReplacedByTyping()
    {
        using var t = Open("<input id='i' value='hello'>");
        t.Host.KeyPressed(UiKey.Tab);
        Expect.True(t.Host.SetTextSelection(1, 4), "set selection");
        Expect.Equal((1, 4), t.Selection, "range");
        t.Host.TextInput('E');
        Expect.Equal("hEo", t.Value, "typing replaces the selection");
        t.Host.SetTextSelection(0, 3);
        t.Host.KeyPressed(UiKey.Backspace);
        Expect.Equal("", t.Value, "Backspace deletes the range");
        t.Host.TextInput("abc");
        t.Host.SetTextSelection(3, 1);
        t.Host.KeyPressed(UiKey.Left);
        Expect.Equal((1, 1), t.Selection, "Left collapses a range to its start");
    }

    // ------------------------------------------------------------------------------------------------ helpers
    private sealed class Capture : IRenderBackend
    {
        public DisplayList? Last;
        public void Resize(int width, int height, float dpi) { }
        public void Render(DisplayList list, ColorRgba clear) => Last = list;
        public void Dispose() { }
    }

    private sealed class Markup(Action<MarkupWriter> build) : UiComponent
    {
        protected override void BuildRenderTree(MarkupWriter w) => build(w);
    }

    private sealed class Session : IDisposable
    {
        public required UiDocumentHost Host;
        public required Capture Renderer;
        public ElementNode Input => Host.Document!.GetElementById("i")!;
        public string Value => Input.RuntimeValue ?? Input.GetAttribute("value") ?? "";
        public (int Anchor, int Focus) Selection => Host.GetTextSelection() ?? (-1, -1);
        public void Dispose() => Host.Dispose();
    }

    private static Session Open(string body, string css = "", bool focus = true) =>
        Open(new Markup(w => w.WriteLiteral("<style>body{margin:0}input{width:200px}" + css + "</style><body>" + body + "</body>")), focus);

    private static Session Open(Action<MarkupWriter> build) =>
        Open(new Markup(w => { w.WriteLiteral("<style>body{margin:0}input{width:200px}</style><body>"); build(w); w.WriteLiteral("</body>"); }));

    private static Session Open(UiComponent component, bool focus = true)
    {
        var renderer = new Capture();
        var host = new UiDocumentHost(component, new ApproximateTextMeasurer(), renderer, new UiHostOptions());
        host.SetViewport(400, 200, 1);
        host.Render();
        var session = new Session { Host = host, Renderer = renderer };
        // Focus the input like a click would, but without moving the caret from the end (the historic Tab behaviour).
        var input = host.Document!.GetElementById("i");
        if (focus && input is not null) host.FocusElement(input);
        return session;
    }

    private static FillRoundedRectangleCommand? CaretCommand(Session t)
    {
        t.Host.Render();
        return t.Renderer.Last?.Commands.OfType<FillRoundedRectangleCommand>()
            .FirstOrDefault(c => c.Rectangle.Width <= 1.01f && c.Rectangle.Height > 4f && c.Rectangle.Width > 0f);
    }
}
