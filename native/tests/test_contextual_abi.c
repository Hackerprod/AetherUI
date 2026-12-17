#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_contextual_transitions.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#define REQUIRE(x) do { if (!(x)) { fprintf(stderr,"FAIL contextual C ABI: %s line %d\n",#x,__LINE__);return 1; } } while(0)
#if UINTPTR_MAX == UINT64_MAX
/* ABI 0.42 appended font_used_family[64] after transition_timing: 1352 -> 1416, existing offsets unchanged.
   ABI 0.46 (TYP-01) appended float letter_spacing at 1416: 1416 -> 1424 (alignment 8); the three text paint payloads
   gained a trailing float at command offsets 128/140/148 and the command size is unchanged. */
_Static_assert(sizeof(aether_computed_style_t)==1424,"flat style size baseline");
_Static_assert(offsetof(aether_computed_style_t,letter_spacing)==1416,"letter_spacing offset");
/* ABI 0.47 (SCROLL-GUTTER) is purely additive: aether_scrollbar_model_t + aether_layout_set_scrollbar_model, capability bit 11.
   ABI 0.48 (V1a) is purely additive too: aether_font_metrics_t (16 bytes) + aether_layout_set_font_metrics, capability bit 12. */
_Static_assert(AETHER_ABI_VERSION_MINOR>=48u,"ABI 0.48 or newer (>= on purpose: 0.49 only appends)");
/* ABI 0.49 (INL-01b) is purely additive: aether_inline_fragment_t (60 bytes) + the per-element accessors, capability bit 13. */
_Static_assert(AETHER_ABI_VERSION_MINOR>=49u,"ABI 0.49 or newer (>= on purpose: 0.50 only appends, TEXT-EDIT P1)");
_Static_assert(sizeof(aether_inline_fragment_t)==60,"inline fragment size");
_Static_assert(offsetof(aether_inline_fragment_t,flags)==52,"inline fragment flags offset");
_Static_assert(AETHER_CAPABILITY_INLINE_FRAGMENTS==(UINT64_C(1)<<13),"inline fragments capability bit");
_Static_assert(sizeof(aether_font_metrics_t)==16,"font metrics size");
_Static_assert(offsetof(aether_font_metrics_t,x_height)==12,"font metrics x_height offset");
_Static_assert(AETHER_CAPABILITY_FONT_METRICS==(UINT64_C(1)<<12),"font metrics capability bit");
_Static_assert(sizeof(aether_scrollbar_model_t)==16,"scrollbar model size");
_Static_assert(AETHER_CAPABILITY_SCROLLBAR_MODEL==(UINT64_C(1)<<11),"scrollbar model capability bit");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text.letter_spacing)==128,"text letter-spacing offset");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text_gradient.letter_spacing)==140,"text gradient letter-spacing offset");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text_shadow.letter_spacing)==148,"text shadow letter-spacing offset");
_Static_assert(_Alignof(aether_computed_style_t)==8,"flat style alignment baseline");
_Static_assert(sizeof(aether_css_length)==28,"flat length size baseline");
_Static_assert(_Alignof(aether_css_length)==4,"flat length alignment baseline");
/* ABI 0.51 (T3.5, T3.6): font_style y aether_text_decoration al final de los tres
   payloads de texto, despues de letter_spacing. El comando sigue en 200 bytes
   (lo fija draw_background_image) y ningun campo anterior se mueve. */
_Static_assert(sizeof(aether_text_decoration)==28,"text decoration size");
_Static_assert(offsetof(aether_text_decoration,color)==8&&offsetof(aether_text_decoration,thickness)==24,"text decoration layout");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text.font_style)==132,"text font-style offset");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text.decoration)==136,"text decoration offset");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text_gradient.font_style)==144,"text gradient font-style offset");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text_gradient.decoration)==148,"text gradient decoration offset");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text_shadow.font_style)==152,"text shadow font-style offset");
_Static_assert(offsetof(aether_paint_command_t,data.draw_text_shadow.decoration)==156,"text shadow decoration offset");
_Static_assert(AETHER_TEXT_DECORATION_UNDERLINE==1&&AETHER_TEXT_DECORATION_OVERLINE==2&&AETHER_TEXT_DECORATION_LINE_THROUGH==4,"decoration lines");
_Static_assert(AETHER_TEXT_DECORATION_STYLE_SOLID==0&&AETHER_TEXT_DECORATION_STYLE_WAVY==4,"decoration styles");
_Static_assert(sizeof(aether_paint_command_t)==200,"paint size baseline");
_Static_assert(offsetof(aether_computed_style_t,gap)==64,"gap offset baseline");
_Static_assert(offsetof(aether_computed_style_t,width)==184,"width offset baseline");
_Static_assert(offsetof(aether_computed_style_t,font_size)==1284,"font offset baseline");
_Static_assert(offsetof(aether_computed_style_t,line_height)==1292,"line-height offset baseline");
_Static_assert(offsetof(aether_computed_style_t,transforms)==888,"transform offset baseline");
_Static_assert(offsetof(aether_computed_style_t,transform_origin)==904,"origin offset baseline");
_Static_assert(offsetof(aether_computed_style_t,backdrop_filters)==744,"filter offset baseline");
_Static_assert(offsetof(aether_computed_style_t,z_index)==1328,"z-index offset baseline");
_Static_assert(offsetof(aether_computed_style_t,transition_timing)==1348,"transition offset baseline");
_Static_assert(offsetof(aether_computed_style_t,font_used_family)==1352,"used family offset baseline");
#endif
int main(void) {
    aether_doc_t doc=NULL; aether_style_runtime_t runtime=NULL;
    aether_style_transaction_t transaction=NULL; aether_style_revision_t revision=NULL;
    aether_style_environment_t environment={800,600,1,16,0,0,0};
    REQUIRE(aether_contextual_style_version()==1);
    REQUIRE(aether_contextual_transition_version()==1);
    REQUIRE((aether_abi_capabilities()&AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS)==AETHER_CAPABILITY_TEXT_MEASURE_OPTIONS);
    REQUIRE(AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE==1u);
    aether_layout_set_text_measure_options(NULL,AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
    REQUIRE(aether_doc_create(&doc)==AETHER_OK);
    REQUIRE(aether_doc_parse_html(doc,"<html><body><div id='x' style='row-gap:30px;column-gap:10px;font-size:20px;line-height:2em'></div></body></html>")==AETHER_OK);
    aether_node_t node=aether_doc_get_element_by_id(doc,"x");
    REQUIRE(aether_style_runtime_create(NULL,&environment,NULL,NULL,&runtime)==AETHER_OK);
    REQUIRE(aether_style_runtime_prepare_revision(runtime,aether_doc_get_document_element(doc),NULL,&transaction)==AETHER_OK);
    REQUIRE(aether_style_runtime_commit_revision(runtime,transaction,&revision)==AETHER_OK);
    aether_style_transaction_destroy(transaction);
    aether_style_map_t map=NULL;
    REQUIRE(aether_style_revision_create_map(revision,&map)==AETHER_OK);
    aether_computed_style_handle_t style=aether_style_map_get(map,node);
    REQUIRE(style!=NULL);
    float line=0; aether_css_length row={0},column={0}; uint64_t generation=0,document=0,identity=0;
    REQUIRE(aether_computed_style_contextual_metrics(style,&line,&row,&column,&generation,&document,&identity)==AETHER_OK);
    REQUIRE(row.value==30&&column.value==10&&line==40&&generation&&document&&identity);
    aether_computed_style_t flat={0};
    REQUIRE(aether_computed_style_copy(style,&flat)==AETHER_OK);
    REQUIRE(flat.gap==column.value); /* Compatibility scalar cannot encode both axes. */
    aether_computed_style_free(&flat);
    for(int i=0;i<100;++i) {
        aether_style_revision_t retained=NULL; aether_computed_style_handle_t copy=NULL;
        REQUIRE(aether_style_revision_clone(revision,&retained)==AETHER_OK);
        REQUIRE(aether_computed_style_handle_clone(style,&copy)==AETHER_OK);
        REQUIRE(aether_style_revision_generation(retained)==generation);
        aether_style_revision_destroy(retained);aether_computed_style_handle_destroy(copy);
    }
    aether_style_runtime_destroy(runtime);aether_style_map_destroy(map);aether_style_revision_destroy(revision);
    REQUIRE(aether_computed_style_contextual_metrics(style,&line,&row,&column,NULL,NULL,NULL)==AETHER_OK&&line==40);
    aether_computed_style_handle_destroy(style);aether_doc_destroy(doc);
    puts("contextual C ABI: flat offsets and complete handle lifetimes PASS");return 0;
}
