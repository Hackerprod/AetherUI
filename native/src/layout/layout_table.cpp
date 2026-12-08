/* ── Table layout (TABLES T2: Blink column algorithm, colspan / rowspan, fixed layout) ─────────────────────────────────────── */
#include "layout_internal.h"
#include "table_layout.h"

#include <algorithm>
#include <cmath>
#include <vector>

using table_lu::unit;

// One table cell placed on the grid. Blink: ColspanCellTabulator (table_layout_utils.cc:1645-1680) assigns `column`; the HTML
// span attributes are parsed like HTMLTableCellElement::colSpan/rowSpan (html_table_cell_element.cc:44-62).
struct table_cell_s {
    aether_node_s* node = nullptr;
    size_t row = 0;        // table row index (all sections)
    size_t column = 0;
    size_t colspan = 1;    // as authored, 1..1000 (clipped to the real column count where it is used)
    size_t rowspan = 1;    // effective: the authored value (0 = to the end of the section) clamped to the section's rows
};
struct table_row_s {
    aether_node_s* element = nullptr;
    std::vector<table_cell_s> cells;
};

// A row group (thead / tbody / tfoot element) or an anonymous run of rows that are direct table children.
// Blink: TableGroupedChildren (table_layout_algorithm_types.cc:298) orders the first header first and the first
// footer last; every other group is a body in DOM order. An anonymous group has no element and no box.
enum class table_section_role_e { header, body, footer };
struct table_section_s {
    aether_node_s* element = nullptr;
    table_section_role_e role = table_section_role_e::body;
    std::vector<table_row_s> rows;
    size_t first_row = 0;
    bool has_rowspan = false;   // some cell of this section spans more than one row
};

// The structure of one table (sections, rows, placed cells) plus its column constraints; cached per layout result so a table (and
// every nested table) measures each of its cells once, however many times its widths are asked for (see table_columns()).
struct table_model_s {
    std::vector<table_section_s> sections;
    size_t row_count = 0;
    size_t column_count = 0;
    bool fixed = false;       // table-layout:fixed with a definite width (ComputedStyle::IsFixedTableLayout)
    bool columns_ready = false;
    std::vector<table_column_s> columns;
};

static void collect_table_rows(const StyleLookup* styles, aether_node_s* container,
                               std::vector<table_section_s>& sections, table_section_s* open_run = nullptr)
{
    for (auto* child : container->children) {
        if (child->type != AETHER_NODE_ELEMENT) continue;
        const auto child_style = get_style(styles, child);
        if (child_style.display == AETHER_DISPLAY_NONE) continue;
        if (child_style.display == AETHER_DISPLAY_TABLE_ROW) {
            table_row_s row{};
            row.element = child;
            for (auto* candidate : child->children) {
                if (candidate->type != AETHER_NODE_ELEMENT) continue;
                const auto cell_style = get_style(styles, candidate);
                if (cell_style.display == AETHER_DISPLAY_TABLE_CELL) {
                    table_cell_s cell{};
                    cell.node = candidate;
                    row.cells.push_back(cell);
                }
            }
            if (row.cells.empty()) continue;
            if (open_run) { open_run->rows.push_back(std::move(row)); continue; }
            // Consecutive direct rows share one anonymous group (CSS 2.1 17.2.1 rule 3).
            if (sections.empty() || sections.back().element) sections.push_back({});
            sections.back().rows.push_back(std::move(row));
            continue;
        }
        const bool group = child_style.table_group != 0;   // display is normalised to block in BoxStyleSnapshot
        if (group && !open_run) {
            table_section_s section{};
            section.element = child;
            section.role = child_style.table_group == 2 ? table_section_role_e::header
                : child_style.table_group == 3 ? table_section_role_e::footer
                : table_section_role_e::body;
            collect_table_rows(styles, child, sections, &section);
            if (!section.rows.empty()) sections.push_back(std::move(section));
            continue;
        }
        // Anything else that is not a cell is transparent (phase 1 behaviour), its rows join the enclosing group.
        if (child_style.display != AETHER_DISPLAY_TABLE_CELL) {
            collect_table_rows(styles, child, sections, open_run);
        }
    }
}

// Blink table_layout_algorithm_types.cc:298 TableGroupedChildren: header first, footer last, bodies in DOM order.
// Only the FIRST header / footer keep their role; a second one is laid out as a body.
static std::vector<table_section_s> collect_table_sections(const StyleLookup* styles, aether_node_s* table) {
    std::vector<table_section_s> raw, ordered;
    collect_table_rows(styles, table, raw);
    bool have_header = false, have_footer = false;
    for (auto& section : raw) {
        if (section.role == table_section_role_e::header && !have_header) have_header = true;
        else if (section.role == table_section_role_e::footer && !have_footer) have_footer = true;
        else section.role = table_section_role_e::body;
    }
    for (auto role : {table_section_role_e::header, table_section_role_e::body, table_section_role_e::footer})
        for (auto& section : raw) if (section.role == role) ordered.push_back(std::move(section));
    return ordered;
}

// html_parser_idioms.cc:223 ParseHTMLClampedNonNegativeInteger (leading HTML space, optional '+', digits, trailing garbage allowed).
static size_t parse_span_attribute(const aether_node_s* node, const char* name, size_t minimum, size_t maximum, size_t fallback) {
    const auto found = node->attributes.find(name);
    if (found == node->attributes.end()) return fallback;
    const std::string& text = found->second;
    size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' || text[i] == '\f' || text[i] == '\r')) ++i;
    if (i < text.size() && text[i] == '+') ++i;
    if (i >= text.size() || text[i] < '0' || text[i] > '9') return fallback;
    size_t value = 0;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) {
        value = value * 10 + static_cast<size_t>(text[i] - '0');
        if (value > maximum) return maximum;
    }
    return std::max(minimum, std::min(value, maximum));
}
static bool is_table_cell_element(const aether_node_s* node) { return node->tag_name == "td" || node->tag_name == "th"; }

// table_layout_utils.cc:1645-1680 ColspanCellTabulator: a cell goes to the first column that no earlier rowspan cell of the same
// row group occupies. Blink counts an effective rowspan 0 as "all remaining rows" (layout_table_cell.h:25 ComputedRowSpan).
static void place_table_cells(table_model_s& model) {
    constexpr size_t kMaxColSpan = 1000, kMaxRowSpan = 65534;   // html/table_constants.h
    size_t row_index = 0;
    for (auto& section : model.sections) {
        section.first_row = row_index;
        struct occupied_s { size_t start, span, remaining; };
        std::vector<occupied_s> occupied;
        for (size_t r = 0; r < section.rows.size(); ++r) {
            size_t current = 0;
            for (auto& cell : section.rows[r].cells) {
                for (const auto& o : occupied)                 // FindNextFreeColumn
                    if (o.start <= current && o.start + o.span > current) current = o.start + o.span;
                cell.row = row_index;
                cell.column = current;
                const bool html_cell = is_table_cell_element(cell.node);
                cell.colspan = html_cell ? parse_span_attribute(cell.node, "colspan", 1, kMaxColSpan, 1) : 1;
                size_t rowspan = html_cell ? parse_span_attribute(cell.node, "rowspan", 0, kMaxRowSpan, 1) : 1;
                if (rowspan == 0) rowspan = kMaxRowSpan;
                cell.rowspan = std::min(rowspan, section.rows.size() - r);
                if (rowspan > 1) occupied.push_back({current, cell.colspan, rowspan});
                if (cell.rowspan > 1) section.has_rowspan = true;
                current += cell.colspan;
            }
            for (size_t i = 0; i < occupied.size();) {         // EndRow
                if (--occupied[i].remaining == 0) occupied.erase(occupied.begin() + static_cast<std::ptrdiff_t>(i)); else ++i;
            }
            std::sort(occupied.begin(), occupied.end(), [](const occupied_s& a, const occupied_s& b) { return a.start < b.start; });
            ++row_index;
        }
    }
    model.row_count = row_index;
    // Blink table_borders.cc:130-152 / ComputeMaxColumn: an automatic table has one column per cell START column, a fixed table
    // keeps every spanned column.
    for (const auto& section : model.sections)
        for (const auto& row : section.rows)
            for (const auto& cell : row.cells)
                model.column_count = std::max(model.column_count, model.fixed ? cell.column + cell.colspan : cell.column + 1);
}

static std::shared_ptr<table_model_s> table_structure(const StyleLookup* styles, aether_node_s* table, aether_layout_result_s* result) {
    if (result) {
        const auto found = result->table_models.find(table);
        if (found != result->table_models.end()) return found->second;
    }
    auto model = std::make_shared<table_model_s>();
    const auto style = get_style(styles, table);
    // ComputedStyle::IsFixedTableLayout (computed_style.h:2138): the fixed algorithm applies only to a table with a definite width;
    // a width:auto (or an intrinsic keyword) table-layout:fixed table lays out as automatic (measured w09: 93px).
    const auto measures = layout_measures(styles, table);
    const bool keyword = measures && measures->intrinsic_keyword("width") != aether::css::intrinsic_size_keyword::none;
    model->fixed = style.table_style().table_layout == 1 && style.width.unit != AETHER_CSS_UNIT_AUTO && !keyword;
    model->sections = collect_table_sections(styles, table);
    place_table_cells(*model);
    if (result) result->table_models[table] = model;
    return model;
}

// border-spacing of the SEPARATED border model. Blink: a collapsed table has no spacing (ComputedStyle::TableBorderSpacing
// is only read when !collapsed; table_borders.cc is_collapsed_), so T1a returns 0 for border-collapse:collapse.
struct table_spacing_s { float x = 0.f, y = 0.f; };
static table_spacing_s table_border_spacing(const StyleLookup* styles, aether_node_s* table) {
    const auto style = get_style(styles, table).table_style();
    if (style.border_collapse) return {};
    return {style.border_spacing_x, style.border_spacing_y};
}

// ═══ Collapsed borders (border-collapse:collapse) ═══════════════════════════════════════════════════════════
// Blink core/layout/table/table_borders.cc. An edge grid of (rows + 1) x columns horizontal and rows x (columns + 1) vertical
// edges; every border source (cell, row, row group, table) is merged in the order cell, row, section, table (:135-243) with the
// CSS 2.1 17.6.2.1 / css-tables-3 conflict rule (:24-45): hidden wins, then the wider edge, then the later border-style in the
// order none < hidden < inset < groove < outset < ridge < dotted < dashed < solid < double (with the collapsed mapping
// outset -> groove, inset -> ridge, ComputedStyle::CollapsedBorderStyle); on a full tie the source merged first stays (cells win
// over rows over groups over the table, and the left / upper cell over its neighbour). Layout uses HALF of the winning width on
// each side of the grid line (GetCellBorders :335-386, "/= 2"); the table border is the outer halves (UpdateTableBorder :389).
// T2: spanning cells merge over their whole perimeter and mark the inner edges do-not-fill (MergeBorders :460-503,
// MarkInnerBordersAsDoNotFill :590). Not implemented: col / colgroup sources (no page uses them).
struct tb_edge_s {
    bool set = false;
    bool do_not_fill = false;   // inside a spanning cell: no later source may claim the edge (IsSourceMoreSpecificThanEdge :27)
    int32_t style = AETHER_BORDER_STYLE_NONE;
    float width = 0.f;
    aether_color_rgba color{};
    int order = 0;
    int side = 0;
};
struct tb_source_s { int32_t style[4]; float width[4]; aether_color_rgba color[4]; };   // top, right, bottom, left

struct table_border_grid_s {
    size_t rows = 0, columns = 0;
    std::vector<tb_edge_s> horizontal, vertical;
    tb_edge_s& h(size_t row, size_t column) { return horizontal[row * columns + column]; }
    tb_edge_s& v(size_t row, size_t column) { return vertical[row * (columns + 1) + column]; }
    const tb_edge_s& h(size_t row, size_t column) const { return horizontal[row * columns + column]; }
    const tb_edge_s& v(size_t row, size_t column) const { return vertical[row * (columns + 1) + column]; }
};

static int tb_style_rank(int32_t style) {
    switch (style) {
    case AETHER_BORDER_STYLE_HIDDEN: return 1;
    case AETHER_BORDER_STYLE_INSET: return 5;    // collapsed mapping: inset -> ridge
    case AETHER_BORDER_STYLE_GROOVE: return 3;
    case AETHER_BORDER_STYLE_OUTSET: return 3;   // collapsed mapping: outset -> groove
    case AETHER_BORDER_STYLE_RIDGE: return 5;
    case AETHER_BORDER_STYLE_DOTTED: return 6;
    case AETHER_BORDER_STYLE_DASHED: return 7;
    case AETHER_BORDER_STYLE_SOLID: return 8;
    case AETHER_BORDER_STYLE_DOUBLE: return 9;
    default: return 0;
    }
}
static bool tb_can_paint(const tb_edge_s& e) {
    return e.set && e.style != AETHER_BORDER_STYLE_NONE && e.style != AETHER_BORDER_STYLE_HIDDEN && e.width > 0.f;
}
static float tb_width(const tb_edge_s& e) { return tb_can_paint(e) ? e.width : 0.f; }

static tb_source_s tb_source_of(const aether_layout_engine_s* engine, const BoxStyleSnapshot& style) {
    const auto widths = resolve_border_edges(engine, style, 0.f);
    tb_source_s source{};
    source.style[0] = style.border_styles.top;  source.style[1] = style.border_styles.right;
    source.style[2] = style.border_styles.bottom; source.style[3] = style.border_styles.left;
    source.width[0] = widths.top; source.width[1] = widths.right; source.width[2] = widths.bottom; source.width[3] = widths.left;
    source.color[0] = style.border_colors.top; source.color[1] = style.border_colors.right;
    source.color[2] = style.border_colors.bottom; source.color[3] = style.border_colors.left;
    return source;
}

// table_borders.cc:24 IsSourceMoreSpecificThanEdge + MergeRowAxisBorder / MergeColumnAxisBorder (:505-551).
static void tb_merge(tb_edge_s& edge, const tb_source_s& source, int side, int order) {
    const int32_t style = source.style[side];
    if (style == AETHER_BORDER_STYLE_NONE || edge.do_not_fill) return;
    const float width = source.width[side];
    bool wins;
    if (!edge.set || style == AETHER_BORDER_STYLE_HIDDEN) wins = true;
    else if (edge.style == AETHER_BORDER_STYLE_HIDDEN) wins = false;
    else if (width < edge.width) wins = false;
    else if (width > edge.width) wins = true;
    else wins = tb_style_rank(style) > tb_style_rank(edge.style);
    if (!wins) return;
    edge.set = true; edge.style = style; edge.width = width; edge.color = source.color[side]; edge.order = order; edge.side = side;
}

// table_borders.cc:460-503 MergeBorders for a cell (clamped spans) and :590 MarkInnerBordersAsDoNotFill.
static void tb_merge_cell(table_border_grid_s& g, const tb_source_s& source, size_t row, size_t column, size_t rowspan, size_t colspan,
                          int order) {
    for (size_t k = 0; k < colspan; ++k) {
        tb_merge(g.h(row, column + k), source, 0, order);
        tb_merge(g.h(row + rowspan, column + k), source, 2, order);
    }
    for (size_t k = 0; k < rowspan; ++k) {
        tb_merge(g.v(row + k, column), source, 3, order);
        tb_merge(g.v(row + k, column + colspan), source, 1, order);
    }
    if (rowspan > 1 || colspan > 1) {
        for (size_t k = 0; k < rowspan; ++k)                      // inner vertical lines of every spanned row
            for (size_t c = column + 1; c < column + colspan; ++c)
                if (!g.v(row + k, c).set) g.v(row + k, c).do_not_fill = true;
        for (size_t k = 1; k < rowspan; ++k)                      // inner horizontal lines
            for (size_t c = column; c < column + colspan; ++c)
                if (!g.h(row + k, c).set) g.h(row + k, c).do_not_fill = true;
    }
}

static std::shared_ptr<table_border_grid_s> tb_build_grid(
    const aether_layout_engine_s* engine, const StyleLookup* styles, aether_node_s* table, const table_model_s& model)
{
    auto grid = std::make_shared<table_border_grid_s>();
    grid->rows = model.row_count;
    grid->columns = model.column_count;
    grid->horizontal.assign((grid->rows + 1) * grid->columns, {});
    grid->vertical.assign(grid->rows * (grid->columns + 1), {});
    const size_t R = grid->rows, C = grid->columns;
    int order = 0;
    for (const auto& section : model.sections)    // cells, in table order (:135-168; spans clamped to the column count)
        for (const auto& row : section.rows)
            for (const auto& cell : row.cells) {
                const auto source = tb_source_of(engine, get_style(styles, cell.node));
                ++order;
                tb_merge_cell(*grid, source, cell.row, cell.column, cell.rowspan, std::min(cell.colspan, C - cell.column), order);
            }
    size_t row_index = 0;
    for (const auto& section : model.sections)    // rows (:200-210)
        for (const auto& row : section.rows) {
            const auto source = tb_source_of(engine, get_style(styles, row.element));
            ++order;
            for (size_t c = 0; c < C; ++c) { tb_merge(grid->h(row_index, c), source, 0, order); tb_merge(grid->h(row_index + 1, c), source, 2, order); }
            tb_merge(grid->v(row_index, 0), source, 3, order);
            tb_merge(grid->v(row_index, C), source, 1, order);
            ++row_index;
        }
    row_index = 0;
    for (const auto& section : model.sections) {  // row groups (:212-224); an anonymous group has no style
        const size_t count = section.rows.size();
        if (section.element) {
            const auto source = tb_source_of(engine, get_style(styles, section.element));
            ++order;
            for (size_t c = 0; c < C; ++c) { tb_merge(grid->h(row_index, c), source, 0, order); tb_merge(grid->h(row_index + count, c), source, 2, order); }
            for (size_t r = 0; r < count; ++r) { tb_merge(grid->v(row_index + r, 0), source, 3, order); tb_merge(grid->v(row_index + r, C), source, 1, order); }
        }
        row_index += count;
    }
    {                                             // the table (:240-243)
        const auto source = tb_source_of(engine, get_style(styles, table));
        ++order;
        for (size_t c = 0; c < C; ++c) { tb_merge(grid->h(0, c), source, 0, order); tb_merge(grid->h(R, c), source, 2, order); }
        for (size_t r = 0; r < R; ++r) { tb_merge(grid->v(r, 0), source, 3, order); tb_merge(grid->v(r, C), source, 1, order); }
    }
    return grid;
}

// Blink GetCellBorders (table_borders.cc:335-386): the widest edge on each side of the (spanning) cell, halved.
static aether_thicknessf tb_cell_border(const table_border_grid_s& g, size_t row, size_t column, size_t rowspan, size_t colspan) {
    aether_thicknessf border{};
    for (size_t i = 0; i < rowspan; ++i) {
        border.left = std::max(border.left, tb_width(g.v(row + i, column)));
        border.right = std::max(border.right, tb_width(g.v(row + i, column + colspan)));
    }
    for (size_t i = 0; i < colspan; ++i) {
        border.top = std::max(border.top, tb_width(g.h(row, column + i)));
        border.bottom = std::max(border.bottom, tb_width(g.h(row + rowspan, column + i)));
    }
    return {border.left / 2.f, border.top / 2.f, border.right / 2.f, border.bottom / 2.f};
}
// Blink UpdateTableBorder: the outer halves.
static aether_thicknessf tb_table_border(const table_border_grid_s& g) {
    aether_thicknessf border{};
    for (size_t r = 0; r < g.rows; ++r) {
        border.left = std::max(border.left, tb_width(g.v(r, 0)) / 2.f);
        border.right = std::max(border.right, tb_width(g.v(r, g.columns)) / 2.f);
    }
    for (size_t c = 0; c < g.columns; ++c) {
        border.top = std::max(border.top, tb_width(g.h(0, c)) / 2.f);
        border.bottom = std::max(border.bottom, tb_width(g.h(g.rows, c)) / 2.f);
    }
    return border;
}

void table_prepare_collapsed_borders(const aether_layout_engine_s* engine, const StyleLookup* styles,
                                     aether_node_s* table, aether_layout_result_s* result)
{
    if (!result || result->collapsed_grids.count(table)) return;
    if (!get_style(styles, table).table_style().border_collapse) return;
    const auto model = table_structure(styles, table, result);
    auto grid = tb_build_grid(engine, styles, table, *model);
    for (const auto& section : model->sections)
        for (const auto& row : section.rows)
            for (const auto& cell : row.cells)
                result->collapsed_borders[cell.node] = tb_cell_border(*grid, cell.row, cell.column, cell.rowspan,
                                                                      std::min(cell.colspan, grid->columns - cell.column));
    result->collapsed_borders[table] = tb_table_border(*grid);
    result->collapsed_grids[table] = std::move(grid);
}

bool table_collapsed_border_override(const aether_layout_result_s* result, const aether_node_s* node, aether_thicknessf& border)
{
    if (!result || result->collapsed_borders.empty()) return false;
    const auto found = result->collapsed_borders.find(node);
    if (found == result->collapsed_borders.end()) return false;
    border = found->second;
    return true;
}

// Edge bands for the display list, relative to (origin_x, origin_y) = the table content origin. Joints follow the rule of
// table_painters.cc:243 ComputeEdgeJoints in its common form: every vertex has a square (widest vertical x widest horizontal
// incident edge) painted with the colour of the winning incident edge (width, then style rank, then earliest source); the
// straight bands stop at those squares.
static void tb_build_edges(const table_border_grid_s& g, const std::vector<float>& xs, const std::vector<float>& ys,
                           float origin_x, float origin_y, std::vector<table_collapsed_edge_s>& out)
{
    const size_t R = g.rows, C = g.columns;
    if (R == 0 || C == 0) return;
    const auto at_h = [&](size_t r, size_t c) -> const tb_edge_s* { return c < C ? &g.h(r, c) : nullptr; };
    const auto at_v = [&](size_t r, size_t c) -> const tb_edge_s* { return r < R ? &g.v(r, c) : nullptr; };
    const auto vw = [&](size_t r, size_t c) {   // widest vertical edge meeting vertex (r, c)
        float w = 0.f;
        if (r > 0) w = std::max(w, tb_width(g.v(r - 1, c)));
        if (r < R) w = std::max(w, tb_width(g.v(r, c)));
        return w;
    };
    const auto hw = [&](size_t r, size_t c) {   // widest horizontal edge meeting vertex (r, c)
        float w = 0.f;
        if (c > 0) w = std::max(w, tb_width(g.h(r, c - 1)));
        if (c < C) w = std::max(w, tb_width(g.h(r, c)));
        return w;
    };
    const auto push = [&](float x0, float y0, float x1, float y1, const tb_edge_s& e, bool corner) {
        if (x1 <= x0 || y1 <= y0) return;
        table_collapsed_edge_s edge;
        edge.rect = {x0 - origin_x, y0 - origin_y, x1 - x0, y1 - y0};
        edge.side = e.side; edge.style = corner ? AETHER_BORDER_STYLE_SOLID : e.style; edge.color = e.color;
        out.push_back(edge);
    };
    for (size_t r = 0; r <= R; ++r)
        for (size_t c = 0; c < C; ++c) {
            const auto& e = g.h(r, c);
            if (!tb_can_paint(e)) continue;
            push(xs[c] + vw(r, c) / 2.f, ys[r] - e.width / 2.f, xs[c + 1] - vw(r, c + 1) / 2.f, ys[r] + e.width / 2.f, e, false);
        }
    for (size_t r = 0; r < R; ++r)
        for (size_t c = 0; c <= C; ++c) {
            const auto& e = g.v(r, c);
            if (!tb_can_paint(e)) continue;
            push(xs[c] - e.width / 2.f, ys[r] + hw(r, c) / 2.f, xs[c] + e.width / 2.f, ys[r + 1] - hw(r + 1, c) / 2.f, e, false);
        }
    for (size_t r = 0; r <= R; ++r)
        for (size_t c = 0; c <= C; ++c) {
            const tb_edge_s* winner = nullptr;
            const auto consider = [&](const tb_edge_s* e) {
                if (!e || !tb_can_paint(*e)) return;
                if (!winner || e->width > winner->width ||
                    (e->width == winner->width && (tb_style_rank(e->style) > tb_style_rank(winner->style) ||
                     (tb_style_rank(e->style) == tb_style_rank(winner->style) && e->order < winner->order)))) winner = e;
            };
            if (c > 0) consider(at_h(r, c - 1));
            consider(at_h(r, c));
            if (r > 0) consider(at_v(r - 1, c));
            consider(at_v(r, c));
            if (!winner) continue;
            const float w = vw(r, c), h = hw(r, c);
            push(xs[c] - w / 2.f, ys[r] - h / 2.f, xs[c] + w / 2.f, ys[r] + h / 2.f, *winner, true);
        }
}


// ═══ Column constraints (Blink table_layout_algorithm_types.cc:19-80 InlineSizesFromStyle, :121 CreateCellInlineConstraint) ═══════
static unit lu_round(float value) { return static_cast<unit>(std::lround(value * static_cast<float>(table_lu::kOne))); }

// A px (non-percentage, non-keyword, non-auto) length: Blink Length::IsFixed(). Intrinsic keywords, percentages and auto are not.
static bool table_fixed_length(const aether_layout_engine_s* engine, const std::optional<aether::style::MeasuresReadView>& measures,
                               const BoxStyleSnapshot& style, const char* property, aether_css_length length, float& out) {
    if (length.unit == AETHER_CSS_UNIT_AUTO || length.unit == AETHER_CSS_UNIT_PERCENT) return false;
    if (measures && measures->intrinsic_keyword(property) != aether::css::intrinsic_size_keyword::none) return false;
    if (layout_measure_has_percentage(measures, property, length)) return false;
    const float value = resolve(engine, length, 0.f, style);
    if (!std::isfinite(value)) return false;
    out = value;
    return true;
}

static table_cell_constraint_s table_cell_constraint(const aether_layout_engine_s* engine, const StyleLookup* styles, aether_node_s* node,
                                                     bool fixed_layout, float maximum, aether_layout_result_s* result) {
    const auto style = get_style(styles, node);
    const auto measures = layout_measures(styles, node);
    // The cell border used for measuring is the already halved collapsed border (:121 cell_border).
    aether_thicknessf border;
    if (!table_collapsed_border_override(result, node, border)) border = resolve_border_edges(engine, style, maximum);
    // Blink TableBorders::CellPaddingForMeasure (table_borders.cc:418): while measuring, percentage padding resolves against an
    // INDEFINITE size, i.e. contributes nothing (Chrome 159: td{padding:0 10%} adds 0 to the column constraint).
    const auto padding = resolve_padding_edges(engine, style.padding, maximum, style, padding_resolution_phase_e::intrinsic_cyclic);
    const unit border_padding = lu_round(aether_thicknessf_horizontal(border) + aether_thicknessf_horizontal(padding));
    const bool content_box = style.box_sizing == AETHER_BOX_SIZING_CONTENT_BOX;
    const auto with_border_padding = [&](float px) {
        const unit size = lu_round(px);
        return content_box ? size + border_padding : std::max(size, border_padding);
    };
    float px = 0.f;
    bool has_size = false, has_min = false, has_max = false;
    unit css_size = 0, css_min = 0, css_max = 0;
    if (table_fixed_length(engine, measures, style, "width", style.width, px)) { has_size = true; css_size = with_border_padding(px); }
    if (table_fixed_length(engine, measures, style, "min-width", style.min_width, px)) { has_min = true; css_min = with_border_padding(px); }
    if (table_fixed_length(engine, measures, style, "max-width", style.max_width, px)) {
        has_max = true; css_max = with_border_padding(px);
        if (has_min) css_max = std::max(css_min, css_max);
    }
    table_cell_constraint_s constraint;
    if (style.width.unit == AETHER_CSS_UNIT_PERCENT) {
        constraint.has_percent = true;
        constraint.percent = style.width.value;
        if (style.max_width.unit == AETHER_CSS_UNIT_PERCENT) constraint.percent = std::min(constraint.percent, style.max_width.value);
    }
    // Lazy like Blink: the content sizes are only measured when they are needed.
    intrinsic_widths_s content{};
    const bool need_min = !fixed_layout, need_max = !has_size;
    if (need_min || need_max)
        content = measure_intrinsic_widths(engine, styles, node, style, padding, border, maximum, result, {need_min, need_max});
    unit resolved_min = 0;
    if (!fixed_layout) resolved_min = std::max(table_lu::from_float_ceil(content.min_content), has_min ? css_min : 0);
    unit content_max = has_size ? css_size : table_lu::from_float_ceil(content.max_content);
    if (has_max) {
        content_max = std::min(content_max, css_max);
        resolved_min = std::min(resolved_min, css_max);
    }
    constraint.min = resolved_min;
    constraint.max = std::max(resolved_min, content_max);
    constraint.is_constrained = has_size;
    // Only fixed tables use border + padding in percentage size computations (:200).
    if (fixed_layout && constraint.has_percent && content_box) constraint.percent_border_padding = border_padding;
    return constraint;
}

// table_layout_utils.cc:1453 ComputeColumnConstraints + :400 ComputeSectionInlineConstraints (no <col> / <colgroup> input).
static void table_columns(const aether_layout_engine_s* engine, const StyleLookup* styles, aether_node_s* table, table_model_s& model,
                          float maximum, aether_layout_result_s* result) {
    if (model.columns_ready) return;
    table_prepare_collapsed_borders(engine, styles, table, result);
    std::vector<table_cell_slot_s> slots;
    std::vector<table_colspan_cell_s> colspan_cells;
    bool first_section = true;
    for (const auto& section : model.sections) {
        bool first_row = true;
        for (const auto& row : section.rows) {
            for (const auto& cell : row.cells) {
                const size_t max_column = model.fixed ? cell.column + cell.colspan : cell.column + 1;
                if (slots.size() < max_column) slots.resize(max_column);
                const bool ignore = model.fixed && (!first_section || !first_row);   // fixed layout reads the first row only
                if (ignore) continue;
                const auto constraint = table_cell_constraint(engine, styles, cell.node, model.fixed, maximum, result);
                if (cell.colspan == 1) {
                    auto& slot = slots[cell.column];
                    if (slot.present) table_cell_encompass(slot.constraint, constraint);
                    else { slot.present = true; slot.constraint = constraint; }
                } else {
                    colspan_cells.push_back({constraint, static_cast<uint32_t>(cell.column), static_cast<uint32_t>(cell.colspan)});
                }
            }
            first_row = false;
        }
        first_section = false;
    }
    const auto spacing = table_border_spacing(styles, table);
    model.columns = table_build_columns(slots, std::move(colspan_cells), lu_round(spacing.x), model.fixed);
    model.columns_ready = true;
}

// Blink TableNode::AllowColumnPercentages (table_node.cc:59): while MEASURING (not the layout pass) a table inside a table cell, a
// flex container or a grid container ignores its percentage columns.
static bool table_allow_column_percentages(const StyleLookup* styles, aether_node_s* table, bool layout_pass) {
    const auto measures = layout_measures(styles, table);
    if (measures && measures->intrinsic_keyword("width") == aether::css::intrinsic_size_keyword::max_content) return false;
    if (layout_pass) return true;
    for (auto* ancestor = table->parent; ancestor && ancestor->type == AETHER_NODE_ELEMENT; ancestor = ancestor->parent) {
        const auto style = get_style(styles, ancestor);
        if (style.display == AETHER_DISPLAY_TABLE_CELL || style.display == AETHER_DISPLAY_FLEX || style.grid) return false;
    }
    return true;
}

// GRIDMIN / GRIDMAX of the table, `decoration` (table border + padding) included. layout_pass: Blink's used-width computation
// (ComputeAssignableTableInlineSize) as opposed to a min/max-content contribution.
intrinsic_widths_s measure_table_grid(const aether_layout_engine_s* engine, const StyleLookup* styles, aether_node_s* table,
                                      float maximum, float decoration, bool layout_pass, aether_layout_result_s* result) {
    const auto model = table_structure(styles, table, result);
    if (model->sections.empty()) return {decoration, decoration};
    table_columns(engine, styles, table, *model, maximum, result);
    const auto spacing = table_border_spacing(styles, table);
    bool any_percent = false;
    for (const auto& column : model->columns) any_percent |= column.has_percent;
    const bool allow = !any_percent || table_allow_column_percentages(styles, table, layout_pass);
    const unit undistributable = table_undistributable_space(model->columns, lu_round(decoration), lu_round(spacing.x));
    const auto grid = table_grid_min_max(model->columns, undistributable, model->fixed, allow);
    return {table_lu::to_float(grid.min), table_lu::to_float(grid.max)};
}

intrinsic_widths_s measure_intrinsic_table_widths(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* table,
    float maximum,
    aether_layout_result_s* result)
{
    table_prepare_collapsed_borders(engine, styles, table, result);
    return measure_table_grid(engine, styles, table, maximum, 0.f, false, result);
}


// A cell that is laid out but not completed yet (its row height / rowspan allocation is still open).
struct table_cell_state_s {
    const table_cell_s* cell = nullptr;
    element_completion_s completion;
    size_t flow_begin = 0, flow_end = 0;
    size_t tail_begin = 0, tail_end = 0;
    float provisional_y = 0.f;
    // T3a: vertical alignment of the cell content (Blink FinalizeTableCellLayout, table_layout_utils.cc:1578)
    table_cell_alignment_e alignment = table_cell_alignment_e::start;
    unit natural_height = 0;     // content + padding + border + bars, ignoring css height/min-height (the measure pass size)
    unit baseline = 0;           // first baseline relative to the cell border box top (baseline alignment only)
    bool has_children = false;   // in-flow boxes exist (OOF children are laid out at completion)
};
struct table_row_state_s {
    aether_layout_box_s* box = nullptr;
    std::vector<table_cell_state_s> cells;
    float y = 0.f, height = 0.f;
    size_t order_index = 0;   // paint_order slot of the row box
    unit baseline = 0;        // T3a: row baseline (RowBaselineTabulator::ComputeBaseline) shared by the baseline-aligned cells
};
struct table_rowspan_cell_s { size_t row = 0, count = 1; unit min_block = 0; };

// table_layout_utils.cc: TableTypes::RowspanCell::operator< (the legacy distribution order): cells spanning the same rows, the taller
// first; an enclosed cell before the cell that encloses it; otherwise the lower row first.
static bool rowspan_cell_before(const table_rowspan_cell_s& a, const table_rowspan_cell_s& b) {
    const auto enclosed = [](const table_rowspan_cell_s& c1, const table_rowspan_cell_s& c2) {
        return c1.row >= c2.row && c1.row + c1.count <= c2.row + c2.count;
    };
    if (a.row == b.row && a.count == b.count) return a.min_block > b.min_block;
    if (enclosed(a, b)) return true;
    if (enclosed(b, a)) return false;
    return a.row < b.row;
}

float layout_table_children(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_layout_box_s* parent_box,
    aether_node_s* table,
    aether_rectf content,
    percentage_height_s containing_height,
    aether_layout_result_s* result)
{
    table_prepare_collapsed_borders(engine, styles, table, result);
    const auto model_ptr = table_structure(styles, table, result);
    auto& model = *model_ptr;
    if (model.sections.empty()) return 0.f;
    const auto spacing = table_border_spacing(styles, table);

    // Blink table_layout_algorithm.cc:203 / :254: the columns share the used width minus the undistributable space
    // ((columns + 1) border-spacing-x), and sit at the offsets of ComputeLocationsFromColumns.
    table_columns(engine, styles, table, model, content.width, result);
    const unit spacing_x = lu_round(spacing.x), spacing_y = lu_round(spacing.y);
    const unit undistributable = table_undistributable_space(model.columns, 0, spacing_x);
    const unit assignable = std::max<unit>(0, lu_round(content.width) - undistributable);
    const auto sizes = table_synchronize_columns(assignable, model.fixed, model.columns);
    const auto locations = table_column_locations(model.columns, sizes, spacing_x);
    const size_t column_total = locations.size();
    const auto column_x = [&](size_t column) { return content.x + table_lu::to_float(locations[column].offset); };
    // Blink table_layout_algorithm.cc:1097: sections start at border-spacing-x inside the table content box; every
    // section is preceded by border-spacing-y, and the last one is followed by it (:996, :1385). Rows inside a
    // section are separated by border-spacing-y only (table_section_layout_algorithm.cc).
    const float grid_x = content.x + table_lu::to_float(locations.front().offset);
    const float grid_width = std::max(0.f, table_lu::to_float(locations.back().offset + locations.back().size - locations.front().offset));
    float cursor_y = content.y;
    std::vector<float> row_boundaries;   // collapsed borders: top of every row, then the bottom of the last

    for (const auto& section : model.sections) {
        cursor_y += spacing.y;
        aether_layout_box_s* section_box = nullptr;
        if (section.element) {
            section_box = result->create_box();
            section_box->kind = LAYOUT_BOX_ELEMENT;
            section_box->element = section.element;
            section_box->style = get_style(styles, section.element);
            section_box->table_part = 1;
            register_box(result, section_box);
            parent_box->add_child(section_box);
        }
        aether_layout_box_s* row_parent = section_box ? section_box : parent_box;
        const float section_top = cursor_y;
        // A section with a rowspan cell is finished at its end (the rows that a spanning cell covers are only known then);
        // every other section completes row by row, exactly as before T2.
        const bool deferred = section.has_rowspan;
        const size_t section_order_begin = result->paint_order.size();
        std::vector<table_row_state_s> rows(section.rows.size());
        std::vector<table_row_block_s> blocks(section.rows.size());
        std::vector<table_rowspan_cell_s> spans;

        const auto complete_cells = [&](table_row_state_s& state, const std::vector<float>& allocated_heights) {
            for (size_t i = 0; i < state.cells.size(); ++i) {
                auto& cell = state.cells[i];
                auto* box = cell.completion.box;
                auto allocated = box->border_box;
                const float decorations = aether_thicknessf_vertical(cell.completion.padding) +
                                          aether_thicknessf_vertical(cell.completion.border);
                allocated.height = std::max(decorations, allocated_heights[i] -
                    aether_thicknessf_vertical(cell.completion.margin));
                // T3a (FinalizeTableCellLayout :1624-1640): the content moves by the free space of the cell. The safe
                // alignments also carry the static positions of out-of-flow children (MoveChildrenInDirection) when there
                // are no in-flow children; the baseline branch moves only cells with in-flow children.
                const unit free_space = lu_round(allocated.height) - cell.natural_height;
                const unit shift = table_cell_shift(cell.alignment, free_space, state.baseline, cell.baseline);
                if (shift != 0 && (cell.has_children || cell.alignment != table_cell_alignment_e::baseline)) {
                    const float dy = table_lu::to_float(shift);
                    for (auto* child : box->children) offset_box_filter_fixed(child, 0.f, dy);
                    for (auto& anchor : box->block_static_anchors) anchor.block_offset += dy;
                }
                cell.tail_begin = result->paint_order.size();
                layout_complete_element(engine, styles, cell.completion, allocated, result, true);
                cell.tail_end = result->paint_order.size();
            }
        };
        const auto finish_row_box = [&](table_row_state_s& state, const table_row_s& row) {
            (void)row;
            auto* row_box = state.box;
            row_box->content_box = {grid_x, state.y, grid_width, state.height};
            row_box->padding_box = row_box->content_box;
            row_box->border_box = row_box->content_box;
            row_box->margin_box = row_box->content_box;
        };

        for (size_t r = 0; r < section.rows.size(); ++r) {
            const auto& row = section.rows[r];
            auto& state = rows[r];
            if (r > 0) cursor_y += spacing.y;
            state.y = cursor_y;
            const auto row_style = get_style(styles, row.element);
            auto* row_box = result->create_box();
            row_box->kind = LAYOUT_BOX_ELEMENT;
            row_box->element = row.element;
            row_box->style = row_style;
            row_box->table_part = 2;
            state.order_index = result->paint_order.size();
            register_box(result, row_box);
            state.box = row_box;

            state.cells.reserve(row.cells.size());
            const size_t row_flow_begin = result->paint_order.size();
            float row_height = 0.f;
            row_baseline_tabulator_s tabulator;
            for (const auto& cell : row.cells) {
                const size_t last_column = std::min(cell.column + cell.colspan, column_total) - 1;
                const float cell_x = column_x(cell.column);
                const float cell_width = table_lu::to_float(locations[last_column].offset + locations[last_column].size -
                                                            locations[cell.column].offset);
                table_cell_state_s cell_state;
                cell_state.cell = &cell;
                cell_state.provisional_y = cursor_y;
                cell_state.flow_begin = result->paint_order.size();
                // The percentage basis of a cell is the table's content box (Blink ComputeRows cell_percentage_inline_size,
                // table_layout_algorithm.cc:673), not the width of its column; the used width is forced below.
                auto* cell_box = layout_element(engine, styles, cell.node,
                                                {cell_x, cursor_y, content.width, content.height}, containing_height,
                                                cursor_y, true,
                                                cell_width, true, 0.f, forced_height_kind_e::none, true, result,
                                                nullptr, &cell_state.completion);
                cell_state.flow_end = result->paint_order.size();
                {   // T3a: the measure-pass facts of the cell (Blink ComputeRows feeds RowBaselineTabulator::ProcessCell)
                    const auto& completion = cell_state.completion;
                    cell_state.alignment = table_cell_alignment(cell_box->style.valign_style().kind);
                    cell_state.natural_height = lu_round(cell_box->scroll_flow_height +
                        aether_thicknessf_vertical(completion.padding) + aether_thicknessf_vertical(completion.border) +
                        aether_thicknessf_vertical(completion.scrollbar_inset));
                    cell_state.has_children = !cell_box->children.empty();
                    const unit border_padding_end = lu_round(completion.padding.bottom + completion.border.bottom);
                    const bool baseline_aligned = cell_state.alignment == table_cell_alignment_e::baseline;
                    if (baseline_aligned) {
                        // A baseline cell always has a first baseline: the first line box, else the end of its content edge.
                        float line_y = 0.f;
                        if (cell_state.has_children && layout_table_cell_first_baseline(engine, cell_box, line_y))
                            cell_state.baseline = lu_round(line_y - cell_box->border_box.y);
                        else
                            cell_state.baseline = cell_state.natural_height - lu_round(completion.padding.bottom +
                                completion.border.bottom + completion.scrollbar_inset.bottom);
                    }
                    tabulator.process(baseline_aligned, cell_state.has_children, cell_state.baseline,
                                      cell_state.natural_height, cell.rowspan > 1, border_padding_end);
                }
                if (cell.rowspan == 1) row_height = std::max(row_height, cell_box->margin_box.height);
                else spans.push_back({r, cell.rowspan, lu_round(cell_box->margin_box.height)});
                row_box->add_child(cell_box);
                state.cells.push_back(std::move(cell_state));
            }
            // A fixed css height of the row is a floor (table_layout_utils.cc:292 row_specified_block_length.IsFixed()).
            float row_css_height = 0.f;
            const auto row_measures = layout_measures(styles, row.element);
            const bool row_constrained = table_fixed_length(engine, row_measures, row_style, "height", row_style.height, row_css_height);
            if (row_constrained) row_height = std::max(row_height, row_css_height);
            // T3a: baseline cells grow the row to ascent + descent (RowBaselineTabulator::ComputeRowBlockSize); the row baseline
            // is computed from the row size before the rowspan distribution (table_layout_utils.cc:303-327).
            row_height = std::max(row_height, table_lu::to_float(tabulator.row_size(lu_round(row_height))));
            state.baseline = tabulator.baseline(lu_round(row_height));
            blocks[r].size = lu_round(row_height);
            blocks[r].is_constrained = row_constrained;
            for (const auto& cell : row.cells) if (cell.rowspan > 1) blocks[r].has_rowspan_start = true;

            if (!deferred) {
                state.height = row_height;
                finish_row_box(state, row);
                const size_t tail_begin = result->paint_order.size();
                std::vector<float> heights(state.cells.size(), row_height);
                complete_cells(state, heights);
                if (result->records_boxes && result->paint_order.size() != tail_begin) {
                    // Restore cell flow + completion registration chronology with one
                    // linear scratch copy. Numeric boundaries survive vector growth.
                    std::vector<aether_layout_box_s*> ordered;
                    ordered.reserve(result->paint_order.size() - row_flow_begin);
                    for (const auto& cell : state.cells) {
                        ordered.insert(ordered.end(), result->paint_order.begin() + cell.flow_begin,
                                       result->paint_order.begin() + cell.flow_end);
                        ordered.insert(ordered.end(), result->paint_order.begin() + cell.tail_begin,
                                       result->paint_order.begin() + cell.tail_end);
                    }
                    std::copy(ordered.begin(), ordered.end(), result->paint_order.begin() + row_flow_begin);
                }
                row_parent->add_child(row_box);
                cursor_y += row_height;
            } else {
                row_parent->add_child(row_box);
                cursor_y += row_height;   // provisional: the rows of the cells that follow are placed from this
            }
        }

        if (deferred) {
            // Blink table_layout_utils.cc:1547 + DistributeRowspanCellToRows: spanning cells grow the rows they cover.
            std::stable_sort(spans.begin(), spans.end(), rowspan_cell_before);
            for (const auto& span : spans)
                table_distribute_rowspan(blocks, span.row, span.count, span.min_block, spacing_y);
            float y = section_top;
            for (size_t r = 0; r < rows.size(); ++r) {
                if (r > 0) y += spacing.y;
                rows[r].y = y;
                rows[r].height = table_lu::to_float(blocks[r].size);
                y += rows[r].height;
            }
            // A cell moves with its row (the rows above it may have grown) and spans the rows it covers.
            std::vector<std::vector<float>> allocated(rows.size());
            for (size_t r = 0; r < rows.size(); ++r) {
                for (auto& cell : rows[r].cells) {
                    const float dy = rows[r].y - cell.provisional_y;
                    if (dy != 0.f) offset_box(cell.completion.box, 0.f, dy);
                    float height = 0.f;
                    for (size_t k = 0; k < cell.cell->rowspan; ++k) height += rows[r + k].height + (k ? spacing.y : 0.f);
                    allocated[r].push_back(height);
                }
            }
            for (size_t r = 0; r < rows.size(); ++r) {
                complete_cells(rows[r], allocated[r]);
                finish_row_box(rows[r], section.rows[r]);
            }
            if (result->records_boxes) {
                // Same chronology as the row by row path: row box, then every cell's flow and completion registrations.
                std::vector<aether_layout_box_s*> ordered;
                ordered.reserve(result->paint_order.size() - section_order_begin);
                for (const auto& state : rows) {
                    ordered.push_back(result->paint_order[state.order_index]);
                    for (const auto& cell : state.cells) {
                        ordered.insert(ordered.end(), result->paint_order.begin() + cell.flow_begin,
                                       result->paint_order.begin() + cell.flow_end);
                        ordered.insert(ordered.end(), result->paint_order.begin() + cell.tail_begin,
                                       result->paint_order.begin() + cell.tail_end);
                    }
                }
                if (ordered.size() == result->paint_order.size() - section_order_begin)
                    std::copy(ordered.begin(), ordered.end(), result->paint_order.begin() + section_order_begin);
            }
            cursor_y = y;
        }
        for (const auto& state : rows) row_boundaries.push_back(state.y);
        if (section_box) {
            section_box->content_box = {grid_x, section_top, grid_width, cursor_y - section_top};
            section_box->padding_box = section_box->content_box;
            section_box->border_box = section_box->content_box;
            section_box->margin_box = section_box->content_box;
        }
    }
    cursor_y += spacing.y;
    // Collapsed borders: build the edge bands once the final grid lines are known.
    if (const auto found = result->collapsed_grids.find(table); found != result->collapsed_grids.end()) {
        std::vector<float> xs(column_total + 1, grid_x);
        for (size_t c = 0; c < column_total; ++c) xs[c] = column_x(c);
        xs[column_total] = xs[column_total - 1] + table_lu::to_float(locations.back().size);
        row_boundaries.push_back(cursor_y);
        parent_box->collapsed_edges.clear();
        tb_build_edges(*found->second, xs, row_boundaries, content.x, content.y, parent_box->collapsed_edges);
    }
    return std::max(0.f, cursor_y - content.y);
}
