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
    return std::max(0.f, cursor_y - content.y);
}
