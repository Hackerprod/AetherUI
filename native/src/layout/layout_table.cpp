/* ── Table layout (phase 1: unspanned automatic columns) ────────────── */
#include "layout_internal.h"

#include <algorithm>
#include <vector>

struct table_row_s {
    aether_node_s* element = nullptr;
    std::vector<aether_node_s*> cells;
};

// A row group (thead / tbody / tfoot element) or an anonymous run of rows that are direct table children.
// Blink: TableGroupedChildren (table_layout_algorithm_types.cc:298) orders the first header first and the first
// footer last; every other group is a body in DOM order. An anonymous group has no element and no box.
enum class table_section_role_e { header, body, footer };
struct table_section_s {
    aether_node_s* element = nullptr;
    table_section_role_e role = table_section_role_e::body;
    std::vector<table_row_s> rows;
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
                    row.cells.push_back(candidate);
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
// Not implemented (T2, no page uses it): colspan / rowspan marking (MarkInnerBordersAsDoNotFill), col / colgroup sources.
struct tb_edge_s {
    bool set = false;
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
    if (style == AETHER_BORDER_STYLE_NONE) return;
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

static std::shared_ptr<table_border_grid_s> tb_build_grid(
    const aether_layout_engine_s* engine, const StyleLookup* styles, aether_node_s* table,
    const std::vector<table_section_s>& sections)
{
    auto grid = std::make_shared<table_border_grid_s>();
    for (const auto& section : sections)
        for (const auto& row : section.rows) {
            ++grid->rows;
            grid->columns = std::max(grid->columns, row.cells.size());
        }
    grid->horizontal.assign((grid->rows + 1) * grid->columns, {});
    grid->vertical.assign(grid->rows * (grid->columns + 1), {});
    const size_t R = grid->rows, C = grid->columns;
    int order = 0;
    size_t row_index = 0;
    for (const auto& section : sections)          // cells, in table order (:135-168)
        for (const auto& row : section.rows) {
            for (size_t c = 0; c < row.cells.size(); ++c) {
                const auto source = tb_source_of(engine, get_style(styles, row.cells[c]));
                ++order;
                tb_merge(grid->h(row_index, c), source, 0, order);
                tb_merge(grid->h(row_index + 1, c), source, 2, order);
                tb_merge(grid->v(row_index, c), source, 3, order);
                tb_merge(grid->v(row_index, c + 1), source, 1, order);
            }
            ++row_index;
        }
    row_index = 0;
    for (const auto& section : sections)          // rows (:200-210)
        for (const auto& row : section.rows) {
            const auto source = tb_source_of(engine, get_style(styles, row.element));
            ++order;
            for (size_t c = 0; c < C; ++c) { tb_merge(grid->h(row_index, c), source, 0, order); tb_merge(grid->h(row_index + 1, c), source, 2, order); }
            tb_merge(grid->v(row_index, 0), source, 3, order);
            tb_merge(grid->v(row_index, C), source, 1, order);
            ++row_index;
        }
    row_index = 0;
    for (const auto& section : sections) {        // row groups (:212-224); an anonymous group has no style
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

// Blink GetCellBorders for a 1x1 cell.
static aether_thicknessf tb_cell_border(const table_border_grid_s& g, size_t row, size_t column) {
    return {tb_width(g.v(row, column)) / 2.f, tb_width(g.h(row, column)) / 2.f,
            tb_width(g.v(row, column + 1)) / 2.f, tb_width(g.h(row + 1, column)) / 2.f};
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
    const auto sections = collect_table_sections(styles, table);
    auto grid = tb_build_grid(engine, styles, table, sections);
    size_t row_index = 0;
    for (const auto& section : sections)
        for (const auto& row : section.rows) {
            for (size_t c = 0; c < row.cells.size(); ++c)
                result->collapsed_borders[row.cells[c]] = tb_cell_border(*grid, row_index, c);
            ++row_index;
        }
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

static std::vector<aether_table_column_contribution_s> measure_table_columns(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    const std::vector<table_section_s>& sections,
    float maximum,
    aether_layout_result_s* result)
{
    size_t column_count = 0;
    for (const auto& section : sections)
        for (const auto& row : section.rows) column_count = std::max(column_count, row.cells.size());
    std::vector<aether_table_column_contribution_s> columns(column_count);
    for (const auto& section : sections) for (const auto& row : section.rows) {
        for (size_t column = 0; column < row.cells.size(); ++column) {
            const auto widths = measure_child_natural_widths(
                engine, styles, row.cells[column], maximum, result,
                {true, true}, child_width_context_e::intrinsic_contribution);
            columns[column].min_content = std::max(columns[column].min_content, widths.min_content);
            columns[column].max_content = std::max(columns[column].max_content, widths.max_content);
        }
    }
    return columns;
}

intrinsic_widths_s measure_intrinsic_table_widths(
    const aether_layout_engine_s* engine,
    const StyleLookup* styles,
    aether_node_s* table,
    float maximum,
    aether_layout_result_s* result)
{
    table_prepare_collapsed_borders(engine, styles, table, result);
    const auto sections = collect_table_sections(styles, table);
    const auto columns = measure_table_columns(engine, styles, sections, maximum, result);
    intrinsic_widths_s widths;
    for (const auto& column : columns) {
        widths.min_content += column.min_content;
        widths.max_content += column.max_content;
    }
    if (!columns.empty()) {
        // Blink table_layout_algorithm.cc:203 ComputeUndistributableTableSpace: (columns + 1) * border-spacing-x.
        const float spacing = table_border_spacing(styles, table).x * static_cast<float>(columns.size() + 1);
        widths.min_content += spacing;
        widths.max_content += spacing;
    }
    return widths;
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
    const auto sections = collect_table_sections(styles, table);
    if (sections.empty()) return 0.f;
    const auto spacing = table_border_spacing(styles, table);

    const auto contributions = measure_table_columns(engine, styles, sections, content.width, result);
    // Blink table_layout_algorithm.cc:203/:254: the columns share the width minus (columns + 1) border-spacing-x.
    const float column_space = std::max(0.f, content.width - spacing.x * static_cast<float>(contributions.size() + 1));
    const auto column_widths = aether_resolve_auto_table_columns(contributions, column_space);
    float grid_width = 0.f;
    for (const float width : column_widths) grid_width += width;
    grid_width += spacing.x * static_cast<float>(column_widths.size() - 1);
    // Blink table_layout_algorithm.cc:1097: sections start at border-spacing-x inside the table content box; every
    // section is preceded by border-spacing-y, and the last one is followed by it (:996, :1385). Rows inside a
    // section are separated by border-spacing-y only (table_section_layout_algorithm.cc).
    const float grid_x = content.x + spacing.x;
    float cursor_y = content.y;
    std::vector<float> row_boundaries;   // collapsed borders: top of every row, then the bottom of the last

    for (const auto& section : sections) {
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
        bool first_row = true;
        for (const auto& row : section.rows) {
            if (!first_row) cursor_y += spacing.y;
            first_row = false;
            row_boundaries.push_back(cursor_y);
            const auto row_style = get_style(styles, row.element);
            auto* row_box = result->create_box();
            row_box->kind = LAYOUT_BOX_ELEMENT;
            row_box->element = row.element;
            row_box->style = row_style;
            row_box->table_part = 2;
            register_box(result, row_box);

            struct cell_completion_s {
                element_completion_s completion;
                size_t flow_begin = 0, flow_end = 0;
                size_t tail_begin = 0, tail_end = 0;
            };
            std::vector<cell_completion_s> cells;
            cells.reserve(row.cells.size());
            const size_t row_flow_begin = result->paint_order.size();
            float cursor_x = grid_x;
            float row_height = 0.f;
            for (size_t column = 0; column < row.cells.size(); ++column) {
                const float column_width = column_widths[column];
                cell_completion_s cell;
                cell.flow_begin = result->paint_order.size();
                auto* cell_box = layout_element(engine, styles, row.cells[column],
                                                {cursor_x, cursor_y, column_width, content.height}, containing_height,
                                                cursor_y, true,
                                                column_width, true, 0.f, forced_height_kind_e::none, true, result,
                                                nullptr, &cell.completion);
                cell.flow_end = result->paint_order.size();
                row_height = std::max(row_height, cell_box->margin_box.height);
                row_box->add_child(cell_box);
                cells.push_back(std::move(cell));
                cursor_x += column_width + spacing.x;
            }

            row_box->content_box = {grid_x, cursor_y, grid_width, row_height};
            row_box->padding_box = row_box->content_box;
            row_box->border_box = row_box->content_box;
            row_box->margin_box = row_box->content_box;
            const size_t tail_begin = result->paint_order.size();
            for (auto& cell : cells) {
                auto* box = cell.completion.box;
                auto allocated = box->border_box;
                const float decorations = aether_thicknessf_vertical(cell.completion.padding) +
                                          aether_thicknessf_vertical(cell.completion.border);
                allocated.height = std::max(decorations, row_height -
                    aether_thicknessf_vertical(cell.completion.margin));
                cell.tail_begin = result->paint_order.size();
                layout_complete_element(engine, styles, cell.completion, allocated, result, true);
                cell.tail_end = result->paint_order.size();
            }
            if (result->records_boxes && result->paint_order.size() != tail_begin) {
                // Restore cell flow + completion registration chronology with one
                // linear scratch copy. Numeric boundaries survive vector growth.
                std::vector<aether_layout_box_s*> ordered;
                ordered.reserve(result->paint_order.size() - row_flow_begin);
                for (const auto& cell : cells) {
                    ordered.insert(ordered.end(), result->paint_order.begin() + cell.flow_begin,
                                   result->paint_order.begin() + cell.flow_end);
                    ordered.insert(ordered.end(), result->paint_order.begin() + cell.tail_begin,
                                   result->paint_order.begin() + cell.tail_end);
                }
                std::copy(ordered.begin(), ordered.end(), result->paint_order.begin() + row_flow_begin);
            }
            row_parent->add_child(row_box);
            cursor_y += row_height;
        }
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
        std::vector<float> xs(column_widths.size() + 1, grid_x);
        for (size_t c = 0; c < column_widths.size(); ++c) xs[c + 1] = xs[c] + column_widths[c];
        row_boundaries.push_back(cursor_y);
        parent_box->collapsed_edges.clear();
        tb_build_edges(*found->second, xs, row_boundaries, content.x, content.y, parent_box->collapsed_edges);
    }
    return std::max(0.f, cursor_y - content.y);
}
