// G4: border-*-width initial is `medium`. A width that is not explicitly resolved (undeclared, initial, unset, failed
// or css-wide var()) is 3px when the side's border-style occupies space and 0 otherwise. Explicit widths are never
// touched. Numbers are Chrome 159 measurements (fixtures tests/visual/fixtures/G4).
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include "../src/css/computed_style_handle.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
static void require(bool ok, const char* message) { if (!ok) { std::fprintf(stderr,"FAIL %s\n",message); std::exit(1); } }
static bool near(float a, float b) { return std::abs(a-b) < .001f; }
struct Fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{};
    std::map<aether_node_t,aether_computed_style_handle_t> styles;
    Fixture(const char* css, const char* html = "<html><body><div id='p'><div id='c'></div></div></body></html>") {
        require(aether_doc_create(&doc)==AETHER_OK,"doc");
        require(aether_doc_parse_html(doc,html)==AETHER_OK,"html");
        aether_style_runtime_options_t options{};
        aether_style_environment_t env{800,600,1,16,0,0,0};
        require(aether_style_runtime_create(&options,&env,nullptr,nullptr,&runtime)==AETHER_OK,"runtime");
        int64_t id{}; require(aether_style_runtime_add_stylesheet(runtime,css,0,"g4",&id,nullptr)==AETHER_OK,"css");
        resolve();
    }
    void resolve() {
        aether_style_update_t* updates{};
        int n=aether_style_runtime_resolve_subtree(runtime,aether_doc_get_document_element(doc),&updates);
        require(n>=0,"resolve");
        for (int i=0;i<n;++i) { aether_node_t node{}; aether_computed_style_handle_t h{}; uint32_t impact{};
            require(aether_style_runtime_get_update(updates[i],&node,&h,&impact)==AETHER_OK,"update");
            if(styles.count(node)) aether_computed_style_handle_destroy(styles[node]); styles[node]=h;
        } aether_style_updates_free(updates,n);
    }
    aether_computed_style_handle_t at(const char* id) { auto n=aether_doc_get_element_by_id(doc,id); require(styles.count(n),"node style"); return styles[n]; }
    ~Fixture() { for(auto p:styles) aether_computed_style_handle_destroy(p.second); aether_style_runtime_destroy(runtime);aether_doc_destroy(doc); }
};
static void widths(Fixture& f, const char* id, float t, float r, float b, float l, const char* what) {
    const auto& w = f.at(id)->style.border_width;
    if (!(near(w.top.value,t) && near(w.right.value,r) && near(w.bottom.value,b) && near(w.left.value,l))) {
        std::fprintf(stderr,"FAIL %s: got %g %g %g %g expected %g %g %g %g\n",what,w.top.value,w.right.value,w.bottom.value,w.left.value,t,r,b,l);
        std::exit(1);
    }
}
int main() {
    { Fixture f("#c{border-style:solid}"); widths(f,"c",3,3,3,3,"style only"); }
    { Fixture f("#c{border-style:dashed}"); widths(f,"c",3,3,3,3,"dashed"); }
    { Fixture f("#c{border-style:solid none}"); widths(f,"c",3,0,3,0,"solid none"); }
    { Fixture f("#c{border-style:hidden}"); widths(f,"c",0,0,0,0,"hidden"); }
    { Fixture f("#c{border-right-style:solid}"); widths(f,"c",0,3,0,0,"one side"); }
    { Fixture f("#c{border-top-width:7px}"); widths(f,"c",7,0,0,0,"explicit width under style none is kept"); }
    { Fixture f("#c{border-width:8px;border-style:none}"); widths(f,"c",8,8,8,8,"explicit 8px under none stays in the struct"); }
    { Fixture f("#c{border-width:8px;border-top-style:solid}"); widths(f,"c",8,8,8,8,"explicit widths"); }
    { Fixture f("#c{border-style:solid;border-width:thin thick}"); widths(f,"c",1,5,1,5,"keywords"); }
    { Fixture f("#c{border-style:solid;border-width:0}"); widths(f,"c",0,0,0,0,"explicit 0"); }
    { Fixture f("#c{border-style:solid;border-top-width:1px}"); widths(f,"c",1,3,3,3,"mixed explicit and initial"); }
    { Fixture f("#c{border-style:solid;border-width:initial}"); widths(f,"c",3,3,3,3,"initial + solid"); }
    { Fixture f("#c{border-width:initial}"); widths(f,"c",0,0,0,0,"initial + none is 0"); }
    { Fixture f("#c{border-style:solid;border-width:unset}"); widths(f,"c",3,3,3,3,"unset + solid"); }
    { Fixture f("#c{border-style:solid;border-width:var(--missing)}"); widths(f,"c",3,3,3,3,"failed var() + solid"); }
    { Fixture f("#c{border-width:var(--missing)}"); widths(f,"c",0,0,0,0,"failed var() + none is 0 in the struct"); }
    { Fixture f("#c{--w:initial;border-style:solid;border-width:var(--w)}"); widths(f,"c",3,3,3,3,"var() resolving to initial + solid"); }
    { Fixture f("#c{--w:5px;border-style:solid;border-width:var(--w)}"); widths(f,"c",5,5,5,5,"var() resolving to a length stays explicit"); }
    { Fixture f("#c{--s:solid;border-style:var(--s)}"); widths(f,"c",3,3,3,3,"style from var()"); }
    { Fixture f("#p{border-width:7px;border-style:solid}#c{border-style:solid;border-width:inherit}"); widths(f,"c",7,7,7,7,"inherit is explicit"); }
    { Fixture f("#p{border-width:7px;border-style:none}#c{border-style:solid;border-width:inherit}"); widths(f,"c",7,7,7,7,"inherit copies the raw parent width (Chrome 44x24)"); }
    // border-style:inherit is not implemented for the style longhands (no inherit hook): pre-existing gap, see G4 report.
    { Fixture f("#c{border-style:solid;border-top-width:initial;border-left-width:1px}"); widths(f,"c",3,3,3,1,"longhand initial"); }
    { Fixture f("#c{border-style:solid;border-style:unset}"); widths(f,"c",0,0,0,0,"style unset"); }
    { Fixture f("#c{border-style:dotted;border-left:none}"); widths(f,"c",3,3,3,3,"border-left:none (the shorthand writes medium + style none; the used width is 0, see fixture j_left_none)"); }
    { Fixture f("*{border-width:0;border-style:solid}"); widths(f,"c",0,0,0,0,"tailwind preflight keeps 0"); }
    { Fixture f("#c{border:solid}"); widths(f,"c",3,3,3,3,"shorthand unchanged"); }
    { Fixture f("#c{border-top:solid}"); widths(f,"c",3,0,0,0,"side shorthand unchanged"); }
    { Fixture f("#c{border:1px solid red}"); widths(f,"c",1,1,1,1,"shorthand with width"); }
    { // class toggle: style none -> solid re-resolves the width
        Fixture f(".k{border-style:solid}.n{border-style:none}","<html><body><div id='c' class='n'></div></body></html>");
        widths(f,"c",0,0,0,0,"before toggle");
        aether_node_t n=aether_doc_get_element_by_id(f.doc,"c");
        require(aether_element_set_attribute(n,"class","k")==AETHER_OK,"set class");
        f.resolve();
        widths(f,"c",3,3,3,3,"after toggle");
    }
    std::puts("OK");
    return 0;
}
