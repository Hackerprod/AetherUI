#pragma once

#include "layout_types.h"

/* Shared by display-list construction and the public layout ABI.  Scrollbar
   geometry is intentionally not reconstructed in a renderer or host. */

/* Ciclo 19 (Cambio 3): geometria de chrome raiz-consciente. La
   matematica exacta de tracks/thumbs vive aqui, parametrizada por el
   rect del area, el overflow por eje, el rango de scroll y el offset;
   aether_resolve_scrollbar_geometry(box[, offset]) es un envoltorio
   fino que pasa los valores de la caja. Los dos sitios de llamada en
   display_list_builder.cpp (box_has_scrollbar_chrome y build_scroll)
   despachan: si la caja es la raiz, area = rect del viewport y
   overflow = viewport_overflow propagado; si no, los valores de la
   caja. Nota de firma: el plan prescribia `aether_overflow_t` para el
   overflow por eje y dos `aether_scroll_offset_t` para el rango; el
   primer tipo no existe (el codigo usa int32_t, como
   scrollbar_is_visible y layout_scroll_overflow_axis) y el rango es
   un unico par (x,y), asi que la firma usa int32_t y un solo
   aether_scroll_offset_t para el rango. */
aether_scrollbar_geometry_t aether_resolve_scrollbar_geometry_for(
    const aether_rectf& area, int32_t overflow_x, int32_t overflow_y,
    aether_scroll_offset_t scrollable_overflow, aether_scroll_offset_t offset);
aether_scrollbar_geometry_t aether_resolve_scrollbar_geometry(const aether_layout_box_s& box);
aether_scrollbar_geometry_t aether_resolve_scrollbar_geometry(
    const aether_layout_box_s& box,
    aether_scroll_offset_t offset);
