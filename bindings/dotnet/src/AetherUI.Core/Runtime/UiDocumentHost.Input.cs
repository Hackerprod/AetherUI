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
/// Document host region: Input element value synchronization.
/// </summary>
public sealed partial class UiDocumentHost
{
    private readonly Dictionary<string, string> _uncontrolledInputValues = new(StringComparer.Ordinal);

    private bool _runtimeValuesDirty;

    // TextInput / KeyPressed live in UiDocumentHost.TextEdit.cs (TEXT-EDIT P1): caret-aware editing on top of the native edit transformer.

    private void SetInputValue(ElementNode input, string value)
    {
        input.RuntimeValue = value;
        _runtimeValuesDirty = true;
        if (input.Id is { Length: > 0 } id)
        {
            _uncontrolledInputValues[id] = value;
        }

        if (input.IsRequired && !string.IsNullOrWhiteSpace(value))
        {
            if (SetElementState(input, ElementState.Invalid, enabled: false))
                InvalidateVisual(requestRender: false);
        }
    }

    private static int? ParsePositiveInt(string? value) =>
        int.TryParse(value, out var result) && result >= 0 ? result : null;

    private void SyncNativeRuntimeValues()
    {
        if (_runtimeValuesDirty && _nativeDom is not null &&
            (_invalidation & (VisualInvalidation.Style | VisualInvalidation.Layout | VisualInvalidation.DisplayList)) != 0)
        {
            _nativeDom.SyncRuntimeValues();
            _runtimeValuesDirty = false;
        }
    }

}
