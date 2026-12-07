using System.Globalization;
using AetherUI.Css;
using AetherUI.Dom;
using AetherUI.Layout;
using AetherUI.Primitives;
using AetherUI.Runtime;

namespace AetherUI.Validator.VisCapture;

/// <summary>
/// GOLDEN-01 `--dump-tree`: every element of the document in Chrome's order (element-only DFS from html, skipping
/// script/style/link/meta/title/head/noscript/base/template with their subtrees), including elements without a layout box.
/// Read-only: it only reads the layout result and the managed ComputedStyle, nothing in the engine is touched.
/// Boxes are viewport coordinates at the current scroll (like getBoundingClientRect), NOT transformed; the transform operations
/// are emitted so the comparator can apply them.
/// </summary>
internal static class TreeDump
{
    private static readonly HashSet<string> Skip = ["script", "style", "link", "meta", "title", "head", "noscript", "base", "template"];

    private sealed class Rec
    {
        public int Index, Parent;
        public ElementNode Node = null!;
        public LayoutBox? Box;
        public List<float[]> TextRects = [];
        public List<string> TextStrings = [];
    }

    public static (object Tree, int Count) Build(UiDocumentHost host, LayoutResult layout, DocumentNode doc)
    {
        var recs = new List<Rec>();
        var byNode = new Dictionary<ElementNode, Rec>();
        var root = doc.DocumentElement;
        if (root is not null) Collect(root, -1, layout, recs, byNode);

        var seenBoxes = new HashSet<LayoutBox>(ReferenceEqualityComparer.Instance);
        foreach (var box in layout.Root.DescendantsAndSelf().Concat(layout.PaintOrder))
        {
            if (box.Text is null || !seenBoxes.Add(box)) continue;
            if (!byNode.TryGetValue(box.Element, out var rec)) continue;
            var b = box.BorderBox;
            var (tx, ty) = Shift(host, layout, box.Element, true);
            rec.TextRects.Add([R(b.X - tx), R(b.Y - ty), R(b.Width), R(b.Height)]);
            rec.TextStrings.Add(box.Text);
        }

        // inline union (elements without a layout box): union of the text pieces and inline-level atomic boxes of the subtree
        var union = new float[recs.Count][];
        // propagate children's unions / atomic boxes to no-box parents (children have larger indices, so go backwards)
        var sub = new float[recs.Count][];
        for (var i = recs.Count - 1; i >= 0; i--)
        {
            var r = recs[i];
            float[]? u = null;
            foreach (var t in r.TextRects) u = Union(u, t);
            u = Union(u, sub[i]);
            if (r.Box is null)
            {
                if (u is not null) union[i] = u;
                if (r.Parent >= 0 && u is not null) sub[r.Parent] = Union(sub[r.Parent], u);
            }
            else if (r.Box.Style.Display is DisplayKind.InlineBlock or DisplayKind.InlineFlex && r.Parent >= 0)
            {
                var (sx, sy) = Shift(host, layout, r.Node.Parent as ElementNode, true);
                var b = r.Box.BorderBox;
                sub[r.Parent] = Union(sub[r.Parent], [R(b.X - sx), R(b.Y - sy), R(b.Width), R(b.Height)]);
            }
        }

        var elements = new List<object>(recs.Count);
        foreach (var r in recs)
        {
            var e = r.Node;
            var box = r.Box;
            var cls = e.GetAttribute("class") ?? "";
            if (box is null)
            {
                elements.Add(new
                {
                    i = r.Index, tag = e.TagName, parent = r.Parent, id = e.Id ?? "", cls, hasBox = false,
                    inlineUnion = union[r.Index], text = r.TextRects, textStr = r.TextStrings,
                });
                continue;
            }
            var s = box.Style;
            var (sx, sy) = s.Position == PositionKind.Fixed ? (0f, 0f) : Shift(host, layout, e.Parent as ElementNode, true);
            float[] Rect(RectF rc) => [R(rc.X - sx), R(rc.Y - sy), R(rc.Width), R(rc.Height)];
            var off = host.GetScrollOffset(e);
            var pb = box.PaddingBox;
            elements.Add(new
            {
                i = r.Index, tag = e.TagName, parent = r.Parent, id = e.Id ?? "", cls, hasBox = true,
                border = Rect(box.BorderBox), margin = Rect(box.MarginBox), padding = Rect(box.PaddingBox), content = Rect(box.ContentBox),
                sw = R(pb.Width + box.ScrollableOverflowX), sh = R(pb.Height + box.ScrollableOverflowY), cw = R(pb.Width), ch = R(pb.Height),
                scrollTop = R(off.Y), scrollLeft = R(off.X),
                text = r.TextRects, textStr = r.TextStrings,
                transforms = s.Transforms.Select(t => new
                {
                    kind = t.Kind.ToString().ToLowerInvariant(), x = Len(t.X), y = Len(t.Y), sx = t.ScalarX, sy = t.ScalarY, angle = t.AngleRadians,
                    m = new[] { t.MatrixA, t.MatrixB, t.MatrixC, t.MatrixD, t.MatrixE, t.MatrixF },
                }).ToArray(),
                origin = new[] { Len(s.TransformOrigin.X), Len(s.TransformOrigin.Y) },
                style = StyleOf(s),
            });
        }

        var scrollbars = new List<object>();
        foreach (var r in recs)
        {
            if (r.Box is null) continue;
            var bar = host.GetScrollbarGeometry(r.Node);
            foreach (var (visible, rect) in new[] { (bar.HorizontalVisible, bar.HorizontalTrack), (bar.VerticalVisible, bar.VerticalTrack) })
                if (visible) scrollbars.Add(new { x = rect.X, y = rect.Y, w = rect.Width, h = rect.Height });
            if (bar.Corner.Width > 0 && bar.Corner.Height > 0) scrollbars.Add(new { x = bar.Corner.X, y = bar.Corner.Y, w = bar.Corner.Width, h = bar.Corner.Height });
        }

        var body = doc.Body;
        var rootBox = body is null ? null : layout.FindPrimaryBox(body);
        var w = layout.Viewport.Width; var h = layout.Viewport.Height;
        return (new
        {
            n = elements.Count, elements, scrollbars,
            doc = new
            {
                sw = Math.Max(w, (rootBox?.PaddingBox.Width ?? w) + (rootBox?.ScrollableOverflowX ?? 0f)),
                sh = Math.Max(h, h + (rootBox?.ScrollableOverflowY ?? 0f)),
            },
        }, elements.Count);
    }

    private static void Collect(ElementNode e, int parent, LayoutResult layout, List<Rec> recs, Dictionary<ElementNode, Rec> byNode)
    {
        if (Skip.Contains(e.TagName.ToLowerInvariant())) return;
        var rec = new Rec { Index = recs.Count, Parent = parent, Node = e, Box = layout.FindPrimaryBox(e) };
        recs.Add(rec);
        byNode[e] = rec;
        foreach (var c in e.Children)
            if (c is ElementNode ce) Collect(ce, rec.Index, layout, recs, byNode);
    }

    private static float[]? Union(float[]? a, float[]? b)
    {
        if (a is null) return b;
        if (b is null) return a;
        var x0 = Math.Min(a[0], b[0]); var y0 = Math.Min(a[1], b[1]);
        var x1 = Math.Max(a[0] + a[2], b[0] + b[2]); var y1 = Math.Max(a[1] + a[3], b[1] + b[3]);
        return [R(x0), R(y0), R(x1 - x0), R(y1 - y0)];
    }

    private static float R(float v) => MathF.Round(v, 3);

    // same rule as Program.ScrollShift: sum of the scroll offsets of the element chain, stopping below a position:fixed box
    private static (float X, float Y) Shift(UiDocumentHost host, LayoutResult layout, ElementNode? from, bool includeSelf)
    {
        float x = 0, y = 0;
        for (var cur = from; cur is not null; cur = cur.Parent as ElementNode)
        {
            var offset = host.GetScrollOffset(cur);
            x += offset.X; y += offset.Y;
            if (layout.FindPrimaryBox(cur)?.Style.Position == PositionKind.Fixed) break;
        }
        return (x, y);
    }

    private static object Len(CssLength l)
    {
        var unit = l.Unit switch
        {
            CssUnit.Auto => "auto", CssUnit.Pixels => "px", CssUnit.Percent => "%", CssUnit.Em => "em", CssUnit.Rem => "rem",
            CssUnit.ViewportWidth => "vw", CssUnit.ViewportHeight => "vh", CssUnit.ViewportMin => "vmin", CssUnit.ViewportMax => "vmax",
            _ => "linear",
        };
        return l.Unit == CssUnit.Linear
            ? new object[] { MathF.Round(l.Value, 4), unit, l.LinearPercent, l.LinearEm, l.LinearRem, l.LinearViewportWidth, l.LinearViewportHeight }
            : new object[] { MathF.Round(l.Value, 4), unit };
    }

    private static double[] Rgba(ColorRgba c) =>
        [Math.Round(c.R * 255.0, 3), Math.Round(c.G * 255.0, 3), Math.Round(c.B * 255.0, 3), Math.Round(c.A, 4)];

    private static object Corner(CssCornerRadius c) => new[] { Len(c.Horizontal), Len(c.Vertical) };

    private static object StyleOf(ComputedStyle s) => new
    {
        display = Program.DisplayNameOf(s.Display), position = s.Position.ToString().ToLowerInvariant(),
        overflowX = s.OverflowX.ToString().ToLowerInvariant(), overflowY = s.OverflowY.ToString().ToLowerInvariant(),
        opacity = s.Opacity, color = Rgba(s.Color), backgroundColor = Rgba(s.BackgroundColor),
        backgroundImage = s.BackgroundGradient is not null ? "linear" : "none",
        textGradient = s.TextGradient is not null,
        borderColors = new[] { Rgba(s.BorderColors.Left), Rgba(s.BorderColors.Top), Rgba(s.BorderColors.Right), Rgba(s.BorderColors.Bottom) },
        borderStyles = new[] { s.BorderStyles.Left.ToString().ToLowerInvariant(), s.BorderStyles.Top.ToString().ToLowerInvariant(),
            s.BorderStyles.Right.ToString().ToLowerInvariant(), s.BorderStyles.Bottom.ToString().ToLowerInvariant() },
        borderRadii = new[] { Corner(s.BorderRadii.TopLeft), Corner(s.BorderRadii.TopRight), Corner(s.BorderRadii.BottomRight), Corner(s.BorderRadii.BottomLeft) },
        borderRadius = Len(s.BorderRadius),
        fontSize = s.FontSize, fontWeight = (int)s.FontWeight, fontFamily = s.FontFamily, fontUsedFamily = s.FontUsedFamily,
        lineHeight = s.LineHeight,
        textAlign = s.TextAlign.ToString().ToLowerInvariant(), textTransform = s.TextTransform.ToString().ToLowerInvariant(),
        cursor = s.Cursor.ToString().ToLowerInvariant(), pointerEvents = s.PointerEvents.ToString().ToLowerInvariant(), visible = s.Visible,
        flexDirection = s.FlexDirection.ToString(), flexWrap = s.FlexWrap, flexGrow = s.FlexGrow, flexShrink = s.FlexShrink,
        flexBasis = new object[] { s.FlexBasis.Kind.ToString().ToLowerInvariant(), Len(s.FlexBasis.Length) },
        alignItems = s.AlignItems.ToString(), alignSelf = s.AlignSelf.ToString(), justifyContent = s.JustifyContent.ToString(),
        gap = s.Gap,
        inset = new[] { Len(s.Inset.Left), Len(s.Inset.Top), Len(s.Inset.Right), Len(s.Inset.Bottom) },
        boxSizing = s.BoxSizing.ToString().ToLowerInvariant(),
        boxShadows = s.BoxShadows.Select(b => new { b.OffsetX, b.OffsetY, blur = b.BlurRadius, spread = b.SpreadRadius, color = Rgba(b.Color), b.Inset }).ToArray(),
        transition = new { props = s.TransitionProperties, duration = s.TransitionDuration, delay = s.TransitionDelay },
    };
}
