using AetherUI.Css;
using AetherUI.Dom;
using AetherUI.Primitives;

namespace AetherUI.Layout;

public enum LayoutBoxKind : byte
{
    Element,
    Text,
}

/// <summary>Independent scroll ranges and offsets for a layout box.</summary>
public readonly record struct ScrollMetrics(
    float ScrollableOverflowX,
    float ScrollableOverflowY,
    float ScrollOffsetX,
    float ScrollOffsetY);

/// <summary>Host-owned offsets supplied to native layout for one scroll container.</summary>
public readonly record struct ScrollOffset(float X, float Y);

/// <summary>Resolved native scrollbar chrome geometry for one layout box.</summary>
public readonly record struct ScrollbarGeometry(
    bool HorizontalVisible,
    bool VerticalVisible,
    RectF HorizontalTrack,
    RectF HorizontalThumb,
    RectF VerticalTrack,
    RectF VerticalThumb,
    RectF Corner);

/// <summary>INL-01b (ABI 0.49): flags of an <see cref="InlineBoxFragment"/> (Blink box fragment of a non-atomic inline element).</summary>
[Flags]
public enum InlineBoxFragmentFlags : uint
{
    None = 0,
    /// <summary>The first fragment of the element (it carries the start edge).</summary>
    First = 1,
    /// <summary>The last fragment of the element (it carries the end edge).</summary>
    Last = 2,
    /// <summary>Blink creates a box fragment (own font box + border / padding); otherwise the rectangle is the union of the children.</summary>
    Boxed = 4,
    /// <summary>The zero-width control item of a &lt;br&gt;.</summary>
    LineBreak = 8,
}

/// <summary>One line's rectangle of a non-atomic inline element (what <c>getClientRects()</c> reports for a boxed inline), in the coordinate space of the layout.
/// Border and padding are already sliced: the start side only on the first fragment, the end side only on the last.</summary>
public readonly record struct InlineBoxFragment(RectF BorderBox, ThicknessF Border, ThicknessF Padding, InlineBoxFragmentFlags Flags, int Line);

/// <summary>Host-facing projection of a native layout box.</summary>
public sealed class LayoutBox
{
    private readonly List<LayoutBox> _children = [];

    internal LayoutBox(LayoutBoxKind kind, ElementNode element, ComputedStyle style)
    {
        Kind = kind;
        Element = element;
        Style = style;
    }

    public LayoutBoxKind Kind { get; }
    public ElementNode Element { get; }
    public ComputedStyle Style { get; internal set; }
    public IReadOnlyList<LayoutBox> Children => _children;
    public string? Text { get; internal set; }
    public RectF MarginBox { get; internal set; }
    public RectF BorderBox { get; internal set; }
    public RectF PaddingBox { get; internal set; }
    public RectF ContentBox { get; internal set; }
    public bool IsAtomicControl { get; internal set; }
    public ScrollMetrics Scroll { get; internal set; }
    public ScrollbarGeometry Scrollbar { get; internal set; }
    public float ScrollableOverflowX => Scroll.ScrollableOverflowX;
    public float ScrollableOverflowY => Scroll.ScrollableOverflowY;
    public float ScrollOffsetX => Scroll.ScrollOffsetX;
    public float ScrollOffsetY => Scroll.ScrollOffsetY;
    internal IntPtr NativeHandle { get; init; }
    internal long StyleNodeId { get; init; }

    internal void AddChild(LayoutBox child) => _children.Add(child);

    public IEnumerable<LayoutBox> DescendantsAndSelf()
    {
        yield return this;
        foreach (var child in _children)
        {
            foreach (var descendant in child.DescendantsAndSelf()) yield return descendant;
        }
    }
}

/// <summary>Host-facing projection of a native layout result.</summary>
public sealed class LayoutResult
{
    private readonly IReadOnlyDictionary<ElementNode, LayoutBox> _primaryBoxes;
    private readonly IReadOnlyList<LayoutBox> _paintOrder;
    private readonly Dictionary<ElementNode, IReadOnlyList<LayoutBox>> _paintBoxesByElement;

    internal LayoutResult(LayoutBox root, IReadOnlyDictionary<ElementNode, LayoutBox> primaryBoxes,
        IReadOnlyList<LayoutBox> paintOrder, SizeF viewport, OverflowKind viewportOverflowX,
        OverflowKind viewportOverflowY)
    {
        Root = root;
        _primaryBoxes = primaryBoxes;
        _paintOrder = paintOrder;
        ViewportOverflowX = viewportOverflowX;
        ViewportOverflowY = viewportOverflowY;
        var paintBoxesByElement = new Dictionary<ElementNode, List<LayoutBox>>();
        foreach (var box in paintOrder)
        {
            if (!paintBoxesByElement.TryGetValue(box.Element, out var boxes))
            {
                boxes = [];
                paintBoxesByElement[box.Element] = boxes;
            }

            boxes.Add(box);
        }

        var indexed = new Dictionary<ElementNode, IReadOnlyList<LayoutBox>>(paintBoxesByElement.Count);
        foreach (var (element, boxes) in paintBoxesByElement)
            indexed[element] = boxes;
        _paintBoxesByElement = indexed;
        Viewport = viewport;
    }

    public LayoutBox Root { get; }
    public SizeF Viewport { get; }
    /// <summary>CSS Overflow 3.3: the viewport's used overflow, propagated from the root element
    /// (or its first body child). The root box's scroll-container semantics follow these while its
    /// own style keeps its used value for paint.</summary>
    public OverflowKind ViewportOverflowX { get; }
    public OverflowKind ViewportOverflowY { get; }
    public IReadOnlyList<LayoutBox> PaintOrder => _paintOrder;

    public LayoutBox? FindPrimaryBox(ElementNode element) =>
        _primaryBoxes.TryGetValue(element, out var box) ? box : null;

    public IReadOnlyList<LayoutBox> FindPaintBoxes(ElementNode element) =>
        _paintBoxesByElement.TryGetValue(element, out var boxes) ? boxes : Array.Empty<LayoutBox>();

    /// <summary>Simplified paint-order query of inclusive BorderBox areas, including border and padding
    /// and excluding margins. This does not reproduce native clipping, pointer eligibility or local stacking.</summary>
    /// <remarks>Logical input coordinates are not clamped or rejected at viewport bounds;
    /// an outside box can be returned. This is not a browser elementFromPoint query.</remarks>
    public ElementNode? HitTest(PointF point)
    {
        for (var index = _paintOrder.Count - 1; index >= 0; index--)
        {
            var box = _paintOrder[index];
            if (box.Style.Visible && box.Style.Display != DisplayKind.None && box.BorderBox.Contains(point))
            {
                return box.Element;
            }
        }

        return null;
    }

    /// <summary>Simplified paint-order query of inclusive BorderBox areas, including border and padding
    /// and excluding margins. Applies the supplied ancestor scroll offsets. This does not reproduce native clipping, pointer eligibility or local stacking.</summary>
    /// <remarks>Logical input coordinates are not clamped or rejected at viewport bounds;
    /// an outside box can be returned. This is not a browser elementFromPoint query.</remarks>
    public ElementNode? HitTest(PointF point, Func<ElementNode, ScrollOffset> offsetFor)
    {
        for (var index = _paintOrder.Count - 1; index >= 0; index--)
        {
            var box = _paintOrder[index];
            var local = point;
            for (var ancestor = box.Element.Parent as ElementNode; ancestor is not null; ancestor = ancestor.Parent as ElementNode)
            {
                var offset = offsetFor(ancestor);
                local = new PointF(local.X + offset.X, local.Y + offset.Y);
            }
            if (box.Style.Visible && box.Style.Display != DisplayKind.None && box.BorderBox.Contains(local)) return box.Element;
        }
        return null;
    }
}
