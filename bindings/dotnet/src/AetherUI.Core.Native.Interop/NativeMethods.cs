using System.Runtime.InteropServices;

namespace AetherUI.Core.Native;

[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
internal delegate void StyleDiagnosticCallback(
    IntPtr code,
    IntPtr property,
    IntPtr value,
    IntPtr message,
    IntPtr userData);

/// <summary>aether_font_probe_fn: answers whether the host can use a family name. Must not call back into the runtime.</summary>
[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
internal delegate int FontProbeCallback(IntPtr familyUtf8, IntPtr userData);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeTextMetrics(float Width, float Height, float Baseline);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeRect(float X, float Y, float Width, float Height);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeScrollOffset(float X, float Y);

/// <summary>aether_font_metrics_t (ABI 0.48, aether_contextual_layout.h): { uint32 size; float ascent; float descent; float x_height }, 16 bytes. The engine sets Size.</summary>
[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeFontMetrics(uint Size, float Ascent, float Descent, float XHeight);

/// <summary>aether_inline_fragment_t (ABI 0.49, AETHER_CAPABILITY_INLINE_FRAGMENTS): { uint32 size; aether_rectf border_box; aether_thicknessf border; aether_thicknessf padding; uint32 flags; uint32 line }, 60 bytes. The caller sets Size.</summary>
[StructLayout(LayoutKind.Sequential)]
public struct NativeInlineFragment
{
    public uint Size;
    public NativeRect BorderBox;
    public float BorderLeft, BorderTop, BorderRight, BorderBottom;
    public float PaddingLeft, PaddingTop, PaddingRight, PaddingBottom;
    public uint Flags;
    public uint Line;
}

/// <summary>aether_scrollbar_model_t (ABI 0.47, aether_contextual_layout.h): { uint32 size; int32 classic; float auto_px; uint32 reserved }.</summary>
[StructLayout(LayoutKind.Sequential)]
internal readonly record struct NativeScrollbarModel(uint Size, int Classic, float AutoPx, uint Reserved);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeScrollMetrics(
    float ScrollableOverflowX,
    float ScrollableOverflowY,
    float ScrollOffsetX,
    float ScrollOffsetY);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeScrollbarGeometry(
    int HorizontalVisible,
    int VerticalVisible,
    NativeRect HorizontalTrack,
    NativeRect HorizontalThumb,
    NativeRect VerticalTrack,
    NativeRect VerticalThumb,
    NativeRect Corner);

/// <summary>Blittable aether_transform_matrix (row-vector affine: x' = x*m11 + y*m21 + dx).</summary>
[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeTransformMatrix(
    float M11, float M12,
    float M21, float M22,
    float Dx, float Dy);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeRenderPlanInput(
    uint Invalidation,
    int MarkupDirty,
    int HasPendingPointerMove,
    int DisplayListAvailable,
    int DisplayListContainsPatchedChunks,
    int RendererSupportsIncremental);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct NativeRenderPlan(
    uint NormalizedInvalidation,
    int RequiresStyle,
    int RequiresLayout,
    int RequiresDisplayList,
    int RequiresPaintChunks,
    int PointerOnlyRender,
    int ScrollOnlyRender,
    int AllowIncrementalRender,
    int UseScrollComposition);

internal static unsafe partial class NativeMethods
{
    private const string Lib = "aether_core";

    [LibraryImport(Lib, EntryPoint = "aether_abi_version")]
    internal static partial uint AbiVersion();

    [LibraryImport(Lib, EntryPoint = "aether_abi_capabilities")]
    internal static partial ulong AbiCapabilities();

    [LibraryImport(Lib, EntryPoint = "aether_computed_style_size")]
    internal static partial nuint ComputedStyleSize();

    [LibraryImport(Lib, EntryPoint = "aether_paint_command_size")]
    internal static partial nuint PaintCommandSize();

    [LibraryImport(Lib, EntryPoint = "aether_visual_invalidation_from_style_impact")]
    internal static partial uint VisualInvalidationFromStyleImpact(uint impact);

    [LibraryImport(Lib, EntryPoint = "aether_visual_invalidation_for_scroll")]
    internal static partial uint VisualInvalidationForScroll(int displayListContainsPatchedChunks);

    [LibraryImport(Lib, EntryPoint = "aether_render_plan_evaluate")]
    internal static partial int RenderPlanEvaluate(in NativeRenderPlanInput input, out NativeRenderPlan plan);

    // ── Status & Lifecycle ──────────────────────────────────────────

    [LibraryImport(Lib, EntryPoint = "aether_status_message")]
    internal static partial IntPtr GetStatusMessage(int status);

    [LibraryImport(Lib, EntryPoint = "aether_string_free")]
    internal static partial void StringFree(IntPtr str);

    // ── Document ────────────────────────────────────────────────────

    [LibraryImport(Lib, EntryPoint = "aether_doc_create")]
    internal static partial int DocCreate(out IntPtr handle);

    [LibraryImport(Lib, EntryPoint = "aether_doc_destroy")]
    internal static partial void DocDestroy(IntPtr handle);

    [LibraryImport(Lib, EntryPoint = "aether_doc_parse_html")]
    internal static partial int DocParseHtml(IntPtr handle, byte* html);

    [LibraryImport(Lib, EntryPoint = "aether_doc_get_version")]
    internal static partial long DocGetVersion(IntPtr handle);

    [LibraryImport(Lib, EntryPoint = "aether_doc_get_body")]
    internal static partial IntPtr DocGetBody(IntPtr handle);

    [LibraryImport(Lib, EntryPoint = "aether_doc_get_document_element")]
    internal static partial IntPtr DocGetDocumentElement(IntPtr handle);

    [LibraryImport(Lib, EntryPoint = "aether_doc_get_element_by_id")]
    internal static partial IntPtr DocGetElementById(IntPtr handle, byte* id);

    // ── Node ────────────────────────────────────────────────────────

    [LibraryImport(Lib, EntryPoint = "aether_node_get_type")]
    internal static partial int NodeTypeGet(IntPtr node);

    [LibraryImport(Lib, EntryPoint = "aether_node_get_parent")]
    internal static partial IntPtr NodeGetParent(IntPtr node);

    [LibraryImport(Lib, EntryPoint = "aether_node_get_child_count")]
    internal static partial int NodeGetChildCount(IntPtr node);

    [LibraryImport(Lib, EntryPoint = "aether_node_get_child")]
    internal static partial IntPtr NodeGetChild(IntPtr node, int index);

    [LibraryImport(Lib, EntryPoint = "aether_node_get_text_content")]
    internal static partial IntPtr NodeGetTextContent(IntPtr node);
    [LibraryImport(Lib, EntryPoint = "aether_node_get_style_node_id")]
    internal static partial long NodeGetStyleNodeId(IntPtr node);

    // ── Element ─────────────────────────────────────────────────────

    [LibraryImport(Lib, EntryPoint = "aether_element_get_tag_name")]
    internal static partial IntPtr ElementGetTagName(IntPtr element);

    [LibraryImport(Lib, EntryPoint = "aether_element_get_attribute")]
    internal static partial IntPtr ElementGetAttribute(IntPtr element, byte* name);

    [LibraryImport(Lib, EntryPoint = "aether_element_get_attribute_count")]
    internal static partial int ElementGetAttributeCount(IntPtr element);

    [LibraryImport(Lib, EntryPoint = "aether_element_get_attribute_name")]
    internal static partial IntPtr ElementGetAttributeName(IntPtr element, int index);

    [LibraryImport(Lib, EntryPoint = "aether_element_get_attribute_value")]
    internal static partial IntPtr ElementGetAttributeValue(IntPtr element, int index);

    [LibraryImport(Lib, EntryPoint = "aether_element_set_attribute")]
    internal static partial int ElementSetAttribute(IntPtr element, byte* name, byte* value);

    [LibraryImport(Lib, EntryPoint = "aether_element_has_attribute")]
    internal static partial int ElementHasAttribute(IntPtr element, byte* name);

    [LibraryImport(Lib, EntryPoint = "aether_element_has_class")]
    internal static partial int ElementHasClass(IntPtr element, byte* className);

    [LibraryImport(Lib, EntryPoint = "aether_element_is_required")]
    internal static partial int ElementIsRequired(IntPtr element);

    [LibraryImport(Lib, EntryPoint = "aether_element_is_disabled")]
    internal static partial int ElementIsDisabled(IntPtr element);

    [LibraryImport(Lib, EntryPoint = "aether_element_is_focusable")]
    internal static partial int ElementIsFocusable(IntPtr element);

    [LibraryImport(Lib, EntryPoint = "aether_element_get_state")]
    internal static partial int ElementGetState(IntPtr element);

    [LibraryImport(Lib, EntryPoint = "aether_element_set_state")]
    internal static partial void ElementSetState(IntPtr element, int state);

    // ── Tree Mutation ───────────────────────────────────────────────

    [LibraryImport(Lib, EntryPoint = "aether_node_append_child")]
    internal static partial int NodeAppendChild(IntPtr parent, IntPtr child);

    [LibraryImport(Lib, EntryPoint = "aether_node_remove_child")]
    internal static partial int NodeRemoveChild(IntPtr parent, IntPtr child);

    [LibraryImport(Lib, EntryPoint = "aether_layout_create")]
    internal static partial int LayoutCreate(IntPtr measurer, IntPtr data, out IntPtr engine);

    [LibraryImport(Lib, EntryPoint = "aether_layout_set_contextual_text_measurer")]
    internal static partial void LayoutSetContextualTextMeasurer(IntPtr engine, IntPtr callback, IntPtr data);

    [LibraryImport(Lib, EntryPoint = "aether_layout_set_text_measure_options")]
    internal static partial void LayoutSetTextMeasureOptions(IntPtr engine, uint options);

    [LibraryImport(Lib, EntryPoint = "aether_layout_set_scrollbar_model")]
    internal static partial int LayoutSetScrollbarModel(IntPtr engine, in NativeScrollbarModel model);

    [LibraryImport(Lib, EntryPoint = "aether_layout_set_font_metrics")]
    internal static partial int LayoutSetFontMetrics(IntPtr engine, IntPtr callback, IntPtr data);

    [LibraryImport(Lib, EntryPoint = "aether_layout_destroy")]
    internal static partial void LayoutDestroy(IntPtr engine);

    [LibraryImport(Lib, EntryPoint = "aether_layout_prepare_transition_context")]
    internal static partial int LayoutPrepareTransitionContext(IntPtr engine, IntPtr runtime,
        IntPtr styles, IntPtr previousLayout, out int changed);

    [LibraryImport(Lib, EntryPoint = "aether_layout_layout")]
    internal static partial int LayoutLayout(
        IntPtr engine, IntPtr document, IntPtr styles, float width, float height,
        IntPtr scrollCallback, IntPtr scrollData, out IntPtr result);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_destroy")]
    internal static partial void LayoutResultDestroy(IntPtr result);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_get_root")]
    internal static partial IntPtr LayoutResultGetRoot(IntPtr result);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_get_paint_order_count")]
    internal static partial int LayoutResultGetPaintOrderCount(IntPtr result);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_get_paint_order_box")]
    internal static partial IntPtr LayoutResultGetPaintOrderBox(IntPtr result, int index);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_get_viewport_overflow_x")]
    internal static partial int LayoutResultGetViewportOverflowX(IntPtr result);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_get_viewport_overflow_y")]
    internal static partial int LayoutResultGetViewportOverflowY(IntPtr result);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_get_inline_fragment_count")]
    internal static partial int LayoutResultGetInlineFragmentCount(IntPtr result, IntPtr element);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_get_inline_fragment")]
    internal static partial int LayoutResultGetInlineFragment(IntPtr result, IntPtr element, int index, ref NativeInlineFragment fragment);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_hit_test_with_scroll_offsets")]
    internal static partial IntPtr LayoutResultHitTestWithScrollOffsets(
        IntPtr result, float x, float y, IntPtr scrollCallback, IntPtr scrollData);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_hit_test_with_styles_and_scroll_offsets")]
    internal static partial IntPtr LayoutResultHitTestWithStylesAndScrollOffsets(
        IntPtr result, IntPtr styles, float x, float y, IntPtr scrollCallback, IntPtr scrollData);

    [LibraryImport(Lib, EntryPoint = "aether_layout_result_hit_test_input")]
    [UnmanagedCallConv(CallConvs = [typeof(System.Runtime.CompilerServices.CallConvCdecl)])]
    internal static partial int LayoutResultHitTestInput(IntPtr result, IntPtr currentStyles,
        float x, float y, IntPtr scrollCallback, IntPtr scrollData, out NativeInputHitPart part, out IntPtr owner);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_kind")]
    internal static partial int LayoutBoxGetKind(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_margin_box")]
    internal static partial NativeRect LayoutBoxGetMarginBox(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_border_box")]
    internal static partial NativeRect LayoutBoxGetBorderBox(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_padding_box")]
    internal static partial NativeRect LayoutBoxGetPaddingBox(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_content_box")]
    internal static partial NativeRect LayoutBoxGetContentBox(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_is_atomic")]
    internal static partial int LayoutBoxIsAtomic(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_text")]
    internal static partial IntPtr LayoutBoxGetText(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_scroll_metrics")]
    internal static partial NativeScrollMetrics LayoutBoxGetScrollMetrics(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_scrollbar_geometry")]
    internal static partial NativeScrollbarGeometry LayoutBoxGetScrollbarGeometry(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_scrollbar_geometry_at_offset")]
    internal static partial NativeScrollbarGeometry LayoutBoxGetScrollbarGeometryAtOffset(
        IntPtr box, NativeScrollOffset offset);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_scrollable_overflow_x")]
    internal static partial float LayoutBoxGetScrollableOverflowX(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_scrollable_overflow_y")]
    internal static partial float LayoutBoxGetScrollableOverflowY(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_scroll_offset_x")]
    internal static partial float LayoutBoxGetScrollOffsetX(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_scroll_offset_y")]
    internal static partial float LayoutBoxGetScrollOffsetY(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_element")]
    internal static partial IntPtr LayoutBoxGetElement(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_child_count")]
    internal static partial int LayoutBoxGetChildCount(IntPtr box);

    [LibraryImport(Lib, EntryPoint = "aether_layout_box_get_child")]
    internal static partial IntPtr LayoutBoxGetChild(IntPtr box, int index);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_create")]
    internal static partial int DisplayListBuilderCreate(IntPtr measurer, IntPtr data, out IntPtr builder);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_destroy")]
    internal static partial void DisplayListBuilderDestroy(IntPtr builder);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_set_image_dimensions_callback")]
    internal static partial void DisplayListBuilderSetImageDimensionsCallback(IntPtr builder, IntPtr callback, IntPtr data);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_build")]
    internal static partial int DisplayListBuild(IntPtr builder, IntPtr layout, IntPtr focusedElement, out IntPtr displayList);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_build_with_styles")]
    internal static partial int DisplayListBuildWithStyles(
        IntPtr builder, IntPtr layout, IntPtr currentStyles, IntPtr focusedElement, out IntPtr displayList);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_build_node_with_styles")]
    internal static partial int DisplayListBuildNodeWithStyles(
        IntPtr builder, IntPtr layout, IntPtr currentStyles, IntPtr element, IntPtr focusedElement, out IntPtr displayList);

    // TEXT-EDIT P1 (ABI 0.50, AETHER_CAPABILITY_TEXT_EDIT): aether_text_edit.h
    [LibraryImport(Lib, EntryPoint = "aether_text_edit_apply")]
    internal static partial int TextEditApply(
        in NativeTextEditCommand command, in NativeTextEditOptions options, ushort* value, nuint valueLength, int anchor, int focus,
        ushort* replacement, nuint replacementCapacity, ref NativeTextEditResult result);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_set_text_edit_view")]
    internal static partial int DisplayListBuilderSetTextEditView(IntPtr builder, IntPtr element, in NativeTextEditView view);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_set_text_edit_view")]
    internal static partial int DisplayListBuilderClearTextEditView(IntPtr builder, IntPtr element, IntPtr view);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_text_edit_offset_at_point")]
    internal static partial int DisplayListBuilderTextEditOffsetAtPoint(
        IntPtr builder, IntPtr layout, IntPtr styles, IntPtr element, in NativeTextEditView view, float x, out int offset);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_text_edit_caret_rect")]
    internal static partial int DisplayListBuilderTextEditCaretRect(
        IntPtr builder, IntPtr layout, IntPtr styles, IntPtr element, in NativeTextEditView view, int offset, out NativeRect rect);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_text_edit_reveal")]
    internal static partial int DisplayListBuilderTextEditReveal(
        IntPtr builder, IntPtr layout, IntPtr styles, IntPtr element, in NativeTextEditView view, int offset, out float scrollX);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_destroy")]
    internal static partial void DisplayListDestroy(IntPtr displayList);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_get_count")]
    internal static partial int DisplayListGetCount(IntPtr displayList);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_get_command")]
    internal static partial int DisplayListGetCommand(IntPtr displayList, int index, IntPtr command);

    [LibraryImport(Lib, EntryPoint = "aether_paint_command_free")]
    internal static partial void PaintCommandFree(IntPtr command);

    // ── Render propio: lista desde comandos (ABI 0.55), host de texto y superficie con GPU (ABI 0.54) ──

    [LibraryImport(Lib, EntryPoint = "aether_display_list_create")]
    internal static partial int DisplayListCreate(IntPtr commands, nuint count, out IntPtr list);

    [LibraryImport(Lib, EntryPoint = "aether_text_host_create")]
    internal static partial int TextHostCreate(out IntPtr host);

    [LibraryImport(Lib, EntryPoint = "aether_text_host_destroy")]
    internal static partial int TextHostDestroy(IntPtr host);

    [LibraryImport(Lib, EntryPoint = "aether_text_host_add_font", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int TextHostAddFont(IntPtr host, string family, int weight, byte* bytes, nuint size);

    [LibraryImport(Lib, EntryPoint = "aether_text_host_add_alias", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int TextHostAddAlias(IntPtr host, string alias, string family);

    [LibraryImport(Lib, EntryPoint = "aether_text_host_set_fallback_families")]
    internal static partial int TextHostSetFallbackFamilies(IntPtr host, IntPtr* families, nuint count);

    [LibraryImport(Lib, EntryPoint = "aether_text_host_measure_contextual", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial NativeTextMetrics TextHostMeasureContextual(string text, IntPtr style, float usedLineHeight, float maxWidth, IntPtr host);

    [LibraryImport(Lib, EntryPoint = "aether_text_host_measure", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial NativeTextMetrics TextHostMeasure(string text, IntPtr style, float maxWidth, IntPtr host);

    [LibraryImport(Lib, EntryPoint = "aether_text_host_font_metrics")]
    internal static partial int TextHostFontMetrics(IntPtr style, ref NativeFontMetrics metrics, IntPtr host);

    [LibraryImport(Lib, EntryPoint = "aether_image_store_create")]
    internal static partial int ImageStoreCreate(out IntPtr store);

    [LibraryImport(Lib, EntryPoint = "aether_image_store_destroy")]
    internal static partial int ImageStoreDestroy(IntPtr store);

    [LibraryImport(Lib, EntryPoint = "aether_image_store_add_pixels", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int ImageStoreAddPixels(IntPtr store, string source, int width, int height, byte* pixels, nuint stride);

    [LibraryImport(Lib, EntryPoint = "aether_image_store_remove", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int ImageStoreRemove(IntPtr store, string source);

    [LibraryImport(Lib, EntryPoint = "aether_gpu_surface_report_size")]
    internal static partial nuint GpuSurfaceReportSize();

    [LibraryImport(Lib, EntryPoint = "aether_gpu_surface_create")]
    internal static partial int GpuSurfaceCreate(IntPtr nativeWindow, int cssWidth, int cssHeight, uint scaleQuarters, uint flags, out IntPtr surface);

    [LibraryImport(Lib, EntryPoint = "aether_gpu_surface_destroy")]
    internal static partial int GpuSurfaceDestroy(IntPtr surface);

    [LibraryImport(Lib, EntryPoint = "aether_gpu_surface_resize")]
    internal static partial int GpuSurfaceResize(IntPtr surface, int cssWidth, int cssHeight);

    [LibraryImport(Lib, EntryPoint = "aether_gpu_surface_render")]
    internal static partial int GpuSurfaceRender(IntPtr surface, IntPtr list, IntPtr textHost, IntPtr images, uint flags, ref NativeGpuSurfaceReportRaw report);

    // ── StyleRuntime ───────────────────────────────────────────────

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_create")]
    internal static partial int StyleRuntimeCreate(
        IntPtr options,
        IntPtr environment,
        StyleDiagnosticCallback? diagnosticsCallback,
        IntPtr diagnosticsUserData,
        out IntPtr handle);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_destroy")]
    internal static partial void StyleRuntimeDestroy(IntPtr handle);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_defaults_css")]
    internal static partial IntPtr StyleRuntimeDefaultsCss();

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_set_diagnostics_callback")]
    internal static partial void StyleRuntimeSetDiagnosticsCallback(
        IntPtr handle,
        StyleDiagnosticCallback? callback,
        IntPtr userData);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_add_stylesheet")]
    internal static partial int StyleRuntimeAddStyleSheet(
        IntPtr handle, byte* source, int layer, byte* sourceName,
        out long sheetHandle, out int ruleCount);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_remove_stylesheet")]
    internal static partial int StyleRuntimeRemoveStyleSheet(IntPtr handle, long sheetHandle);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_resolve_subtree")]
    internal static partial int StyleRuntimeResolveSubtree(
        IntPtr handle, IntPtr root, out IntPtr updates);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_resolve_state_changes")]
    internal static partial int StyleRuntimeResolveStateChanges(
        IntPtr handle, IntPtr root, IntPtr changedNodes, int changedCount, out IntPtr updates);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_get_update")]
    internal static partial int StyleRuntimeGetUpdate(
        IntPtr update, out IntPtr node, out IntPtr current, out uint impact);

    [LibraryImport(Lib, EntryPoint = "aether_style_updates_free")]
    internal static partial void StyleUpdatesFree(IntPtr updates, int count);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_set_environment")]
    internal static partial int StyleRuntimeSetEnvironment(
        IntPtr handle, IntPtr environment, IntPtr root, out IntPtr updates);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_create_resolved_style_map")]
    internal static partial int StyleRuntimeCreateResolvedStyleMap(IntPtr runtime, IntPtr document, out IntPtr styleMap);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_update_resolved_style_map")]
    internal static partial int StyleRuntimeUpdateResolvedStyleMap(
        IntPtr runtime, IntPtr styleMap, IntPtr nodes, int nodeCount);

    [LibraryImport(Lib, EntryPoint = "aether_style_map_destroy")]
    internal static partial void StyleMapDestroy(IntPtr styleMap);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_clear_cache")]
    internal static partial void StyleRuntimeClearCache(IntPtr handle);

    // ── @font-face (ABI 0.42) ───────────────────────────────────────

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_font_face_table_version")]
    internal static partial uint StyleRuntimeFontFaceTableVersion(IntPtr runtime);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_font_face_count")]
    internal static partial uint StyleRuntimeFontFaceCount(IntPtr runtime);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_font_face_get")]
    internal static partial int StyleRuntimeFontFaceGet(IntPtr runtime, uint index, IntPtr info);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_font_face_get_src")]
    internal static partial int StyleRuntimeFontFaceGetSrc(IntPtr runtime, uint index, uint srcIndex, IntPtr src);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_font_face_set_state")]
    internal static partial int StyleRuntimeFontFaceSetState(IntPtr runtime, uint faceId, uint state);

    [LibraryImport(Lib, EntryPoint = "aether_style_runtime_set_font_probe")]
    internal static partial void StyleRuntimeSetFontProbe(IntPtr runtime, FontProbeCallback? probe, IntPtr userData);

    [LibraryImport(Lib, EntryPoint = "aether_computed_style_copy")]
    internal static partial int ComputedStyleCopy(IntPtr handle, IntPtr destination);

    [LibraryImport(Lib, EntryPoint = "aether_computed_style_free")]
    internal static partial void ComputedStyleFree(IntPtr style);

    [LibraryImport(Lib, EntryPoint = "aether_computed_style_handle_destroy")]
    internal static partial void ComputedStyleHandleDestroy(IntPtr handle);

    // ── Transitions ─────────────────────────────────────────────────
    // Entry points for the native CSS transition runtime. The host clock and
    // ticker wiring arrive in the next slice; these signatures are kept exact
    // against transition_runtime.h.

    [LibraryImport(Lib, EntryPoint = "aether_transition_runtime_create")]
    internal static partial int TransitionRuntimeCreate(out IntPtr handle);

    [LibraryImport(Lib, EntryPoint = "aether_transition_runtime_destroy")]
    internal static partial void TransitionRuntimeDestroy(IntPtr runtime);

    [LibraryImport(Lib, EntryPoint = "aether_transition_runtime_observe")]
    internal static partial int TransitionRuntimeObserve(
        IntPtr runtime, IntPtr node, IntPtr before, IntPtr after, long nowMs);

    [LibraryImport(Lib, EntryPoint = "aether_transition_runtime_tick")]
    internal static partial int TransitionRuntimeTick(IntPtr runtime, long nowMs);

    [LibraryImport(Lib, EntryPoint = "aether_transition_runtime_has_active")]
    internal static partial int TransitionRuntimeHasActive(IntPtr runtime);

    [LibraryImport(Lib, EntryPoint = "aether_transition_runtime_opacity_override")]
    internal static partial int TransitionRuntimeOpacityOverride(
        IntPtr runtime, IntPtr node, out float opacity);

    [LibraryImport(Lib, EntryPoint = "aether_transition_runtime_transform_override")]
    internal static partial int TransitionRuntimeTransformOverride(
        IntPtr runtime, IntPtr node, out NativeTransformMatrix matrix);

    [LibraryImport(Lib, EntryPoint = "aether_display_list_builder_set_transition_runtime")]
    internal static partial void DisplayListBuilderSetTransitionRuntime(IntPtr builder, IntPtr runtime);

    // ── Images ──────────────────────────────────────────────────────

    [LibraryImport(Lib, EntryPoint = "aether_image_decode")]
    internal static partial int ImageDecode(byte* bytes, nuint byteCount, out int width, out int height, out byte* pixels);

    [LibraryImport(Lib, EntryPoint = "aether_image_pixels_free")]
    internal static partial void ImagePixelsFree(byte* pixels);
}
