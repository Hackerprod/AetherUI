// P0-03: Tailwind --tw-* custom-property chains. Locks the substitution
// behaviour for the compiled forms Tailwind 3.x emits (transform, backdrop
// filter, ring/shadow, space-*/divide-*, gradient stops) through the public ABI.
// KNOWN DIVERGENCES from Chrome are pinned and labelled "KNOWN DIVERGENCE".
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>

namespace {
unsigned checks = 0, cases = 0;
void need(bool b, const char* m) {
    ++checks;
    if (!b) { std::fprintf(stderr, "FAIL tailwind-var-chains case %u: %s\n", cases, m); std::exit(1); }
}
void ok(aether_status_t s, const char* m) { need(s == AETHER_OK, m); }
bool near_(double a, double b, double tol = 0.01) { return std::fabs(a - b) <= tol; }

struct Diagnostics { int count = 0; std::string code, property; };
void diagnostic(const char* code, const char* property, const char*, const char*, void* p) {
    auto& d = *static_cast<Diagnostics*>(p);
    if (!d.count) { d.code = code ? code : ""; d.property = property ? property : ""; }
    ++d.count;
}
struct Flat {
    aether_computed_style_t s{};
    ~Flat() { aether_computed_style_free(&s); }
    Flat() = default;
    Flat(const Flat&) = delete;
};

float px(const aether_css_length& l, float reference = 0.f) {
    return aether_css_length_resolve(l, reference, 16, 16, 800, 600);
}

const char* const kDefaultHtml = "<html><body><div id='p'><div id='x'></div></div></body></html>";

struct Fixture {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_node_t root{};
    aether_style_revision_t revision{}; int64_t sheet{}; Diagnostics diagnostics;
    aether_style_environment_t env{800, 600, 1, 16, 0, 0, 0};
    explicit Fixture(const char* html = kDefaultHtml) {
        ++cases;
        ok(aether_doc_create(&doc), "doc");
        ok(aether_doc_parse_html(doc, html), "html");
        root = aether_doc_get_document_element(doc);
        need(root != nullptr, "root");
        ok(aether_style_runtime_create(nullptr, &env, diagnostic, &diagnostics, &runtime), "runtime");
    }
    ~Fixture() {
        aether_style_revision_destroy(revision);
        aether_style_runtime_destroy(runtime);
        aether_doc_destroy(doc);
    }
    Fixture(const Fixture&) = delete;
    aether_node_t id(const char* name) {
        auto n = aether_doc_get_element_by_id(doc, name);
        need(n != nullptr, "element by id");
        return n;
    }
    void css(const std::string& text) {
        if (sheet) need(aether_style_runtime_remove_stylesheet(runtime, sheet) == AETHER_TRUE, "remove sheet");
        int32_t rules = 0;
        ok(aether_style_runtime_add_stylesheet(runtime, text.c_str(), 0, "tw.css", &sheet, &rules), "sheet");
        // A rule whose only declaration is rejected at compile time (e.g. unsupported
        // backdrop functions) legitimately yields zero rules; no assertion on `rules`.
        (void)rules;
    }
    void inline_style(const char* name, const std::string& text) {
        ok(aether_element_set_attribute(id(name), "style", text.c_str()), "inline");
    }
    void resolve() {
        aether_style_transaction_t tx{};
        ok(aether_style_runtime_prepare_revision(runtime, root, &env, &tx), "prepare");
        aether_style_revision_t next{};
        ok(aether_style_runtime_commit_revision(runtime, tx, &next), "commit");
        aether_style_transaction_destroy(tx);
        aether_style_revision_destroy(revision);
        revision = next;
    }
    void read(Flat& out, const char* name = "x") {
        const aether_node_t n = id(name);
        unsigned found = 0;
        for (int i = 0; i < aether_style_revision_style_count(revision); ++i) {
            aether_node_t current{}; aether_computed_style_handle_t h{}; uint32_t im{};
            ok(aether_style_revision_get_style(revision, i, &current, &h, &im), "read revision");
            if (current == n) { ++found; ok(aether_computed_style_copy(h, &out.s), "copy style"); }
            aether_computed_style_handle_destroy(h);
        }
        need(found == 1, "node exactly once");
    }
    // One-shot: stylesheet -> resolve -> style of #name.
    void run(const std::string& sheet_text, Flat& out, const char* name = "x") {
        css(sheet_text); resolve(); read(out, name);
    }
};

// Composes a transform list on a w x h box with CSS semantics (M = op1 * op2 * ...).
struct Matrix { double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0; };
Matrix mul(const Matrix& l, const Matrix& r) {
    return {l.a * r.a + l.c * r.b, l.b * r.a + l.d * r.b, l.a * r.c + l.c * r.d, l.b * r.c + l.d * r.d,
            l.a * r.e + l.c * r.f + l.e, l.b * r.e + l.d * r.f + l.f};
}
Matrix matrix_of(const aether_transform_list& list, float w, float h) {
    Matrix m;
    for (int i = 0; i < list.count; ++i) {
        const auto& op = list.items[i];
        Matrix o;
        switch (op.kind) {
        case AETHER_TRANSFORM_TRANSLATE: o.e = px(op.x, w); o.f = px(op.y, h); break;
        case AETHER_TRANSFORM_SCALE: o.a = op.scalar_x; o.d = op.scalar_y; break;
        case AETHER_TRANSFORM_ROTATE:
            o.a = std::cos(op.angle_radians); o.b = std::sin(op.angle_radians);
            o.c = -o.b; o.d = o.a; break;
        case AETHER_TRANSFORM_SKEW_X: o.c = std::tan(op.angle_radians); break;
        case AETHER_TRANSFORM_SKEW_Y: o.b = std::tan(op.angle_radians); break;
        default: o = {op.matrix_a, op.matrix_b, op.matrix_c, op.matrix_d, op.matrix_e, op.matrix_f}; break;
        }
        m = mul(m, o);
    }
    return m;
}
void expect_matrix(const Flat& f, double a, double b, double c, double d, double e, double ff, const char* m) {
    const auto x = matrix_of(f.s.transforms, 100, 40);
    need(near_(x.a, a) && near_(x.b, b) && near_(x.c, c) && near_(x.d, d) && near_(x.e, e) && near_(x.f, ff), m);
}

void expect_shadow(const Flat& f, int i, float ox, float oy, float blur, float spread,
                   float r, float g, float b, float a, bool inset, const char* m) {
    need(i < f.s.box_shadows.count, m);
    const auto& s = f.s.box_shadows.items[i];
    need(near_(s.offset_x, ox) && near_(s.offset_y, oy) && near_(s.blur_radius, blur) &&
         near_(s.spread_radius, spread), m);
    need(near_(s.color.r, r, .006) && near_(s.color.g, g, .006) && near_(s.color.b, b, .006) &&
         near_(s.color.a, a, .006), m);
    need((s.inset != AETHER_FALSE) == inset, m);
}

#define TW_PREFLIGHT \
    "*,::before,::after{--tw-translate-x:0;--tw-translate-y:0;--tw-rotate:0;--tw-skew-x:0;--tw-skew-y:0;" \
    "--tw-scale-x:1;--tw-scale-y:1;--tw-ring-inset: ;--tw-ring-offset-width:0px;--tw-ring-offset-color:#fff;" \
    "--tw-ring-color:rgb(59 130 246 / 0.5);--tw-ring-offset-shadow:0 0 #0000;--tw-ring-shadow:0 0 #0000;" \
    "--tw-shadow:0 0 #0000;--tw-shadow-colored:0 0 #0000;--tw-blur: ;--tw-backdrop-blur: ;" \
    "--tw-backdrop-brightness: ;--tw-backdrop-contrast: ;--tw-backdrop-grayscale: ;--tw-backdrop-hue-rotate: ;" \
    "--tw-backdrop-invert: ;--tw-backdrop-opacity: ;--tw-backdrop-saturate: ;--tw-backdrop-sepia: ;" \
    "--tw-gradient-from-position: ;--tw-gradient-via-position: ;--tw-gradient-to-position: }" \
    "::backdrop{--tw-translate-x:0;--tw-backdrop-blur: }"

#define TW_TRANSFORM \
    "translate(var(--tw-translate-x),var(--tw-translate-y)) rotate(var(--tw-rotate)) skewX(var(--tw-skew-x)) " \
    "skewY(var(--tw-skew-y)) scaleX(var(--tw-scale-x)) scaleY(var(--tw-scale-y))"

#define TW_BACKDROP \
    "var(--tw-backdrop-blur) var(--tw-backdrop-brightness) var(--tw-backdrop-contrast) " \
    "var(--tw-backdrop-grayscale) var(--tw-backdrop-hue-rotate) var(--tw-backdrop-invert) " \
    "var(--tw-backdrop-opacity) var(--tw-backdrop-saturate) var(--tw-backdrop-sepia)"

// ---------------------------------------------------------------- transform
void group_transform() {
    { // T1 roadmap snippet: 6 ops, composed matrix is translate(-50,0) on a 100x40 box.
        Fixture f; Flat s;
        f.run("*{--tw-translate-x:0;--tw-translate-y:0;--tw-rotate:0;--tw-skew-x:0;--tw-skew-y:0;--tw-scale-x:1;--tw-scale-y:1}"
              "#x{--tw-translate-x:-50%;transform:" TW_TRANSFORM "}", s);
        need(s.s.transforms.count == 6, "T1 six ops");
        need(s.s.transforms.items[0].kind == AETHER_TRANSFORM_TRANSLATE &&
             s.s.transforms.items[1].kind == AETHER_TRANSFORM_ROTATE &&
             s.s.transforms.items[2].kind == AETHER_TRANSFORM_SKEW_X &&
             s.s.transforms.items[3].kind == AETHER_TRANSFORM_SKEW_Y &&
             s.s.transforms.items[4].kind == AETHER_TRANSFORM_SCALE &&
             s.s.transforms.items[5].kind == AETHER_TRANSFORM_SCALE, "T1 op order");
        need(s.s.transforms.items[0].x.unit == AETHER_CSS_UNIT_PERCENT && near_(s.s.transforms.items[0].x.value, -50),
             "T1 percent kept symbolic");
        need(near_(px(s.s.transforms.items[0].x, 100), -50) && near_(px(s.s.transforms.items[0].y, 40), 0), "T1 translate");
        expect_matrix(s, 1, 0, 0, 1, -50, 0, "T1 matrix translate(-50,0) on 100x40");
        need(f.diagnostics.count == 0, "T1 no diagnostics");
    }
    { // T1b declaration order: custom property declared AFTER the transform, same result.
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{transform:" TW_TRANSFORM ";--tw-translate-x:-50%}", s);
        expect_matrix(s, 1, 0, 0, 1, -50, 0, "T1b matrix");
        need(f.diagnostics.count == 0, "T1b no diagnostics");
    }
    { // T1c real preflight (with spaces after commas) incl. ::backdrop in the same sheet.
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{--tw-translate-x:-50%;transform:translate(var(--tw-translate-x), var(--tw-translate-y)) "
              "rotate(var(--tw-rotate)) skewX(var(--tw-skew-x)) skewY(var(--tw-skew-y)) scaleX(var(--tw-scale-x)) "
              "scaleY(var(--tw-scale-y))}", s);
        expect_matrix(s, 1, 0, 0, 1, -50, 0, "T1c matrix");
        need(f.diagnostics.count == 0, "T1c no diagnostics");
    }
    { // T2 Tailwind-3 --tw-transform indirection with scale .95.
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{--tw-scale-x:.95;--tw-scale-y:.95;--tw-translate-x:-50%;--tw-rotate:45deg;"
              "--tw-transform:" TW_TRANSFORM ";transform:var(--tw-transform)}", s);
        need(s.s.transforms.count == 6, "T2 ops");
        const double c45 = std::cos(3.14159265358979 / 4) * .95;
        expect_matrix(s, c45, c45, -c45, c45, -50, 0, "T2 matrix");
    }
    { // T3 no defaults: invalid at computed-value time -> unset, even over an earlier valid winner.
        Fixture f; Flat s;
        f.run("#x{transform:scale(2)}#x{transform:translate(var(--a),var(--b))}", s);
        need(s.s.transforms.count == 0, "T3 unset, not previous winner");
        need(f.diagnostics.count == 1 && f.diagnostics.code == "AETHER-CSS-VAR", "T3 one AETHER-CSS-VAR");
    }
    { // T4 fallbacks.
        Fixture f; Flat s;
        f.run("#x{transform:translate(var(--tx,10px),var(--ty,5px)) scale(var(--s,1.5))}", s);
        need(s.s.transforms.count == 2, "T4 ops");
        need(near_(px(s.s.transforms.items[0].x), 10) && near_(px(s.s.transforms.items[0].y), 5) &&
             near_(s.s.transforms.items[1].scalar_x, 1.5), "T4 values");
        Fixture g; Flat t;
        g.run("#x{transform:var(--n,) translate(5px,0)}", t);
        need(t.s.transforms.count == 1, "T4 empty fallback");
        Fixture h; Flat u;
        h.run("#x{transform:var(--n,translate(3px,4px))}", u);
        need(u.s.transforms.count == 1 && near_(px(u.s.transforms.items[0].x), 3) &&
             near_(px(u.s.transforms.items[0].y), 4), "T4 function fallback");
    }
    { // T5 calc around var, var holding a calc, angle units.
        Fixture f; Flat s;
        f.run("#x{--t:-50%;transform:translate(calc(var(--t)*1),0)}", s);
        need(s.s.transforms.count == 1 && near_(px(s.s.transforms.items[0].x, 100), -50), "T5 calc(var*1)");
        Fixture g; Flat t;
        g.run("#x{--t:calc(1em + 2px);transform:translate(var(--t),var(--t))}", t);
        need(t.s.transforms.count == 1 && near_(px(t.s.transforms.items[0].x, 100), 18) &&
             near_(px(t.s.transforms.items[0].y, 40), 18), "T5 var holding calc");
        Fixture h; Flat u;
        h.run("#x{--r:45deg;--k:.1turn;transform:rotate(var(--r)) skewX(var(--k))}", u);
        need(u.s.transforms.count == 2 && near_(u.s.transforms.items[0].angle_radians, .785398, .0005) &&
             near_(u.s.transforms.items[1].angle_radians, .628319, .0005), "T5 angles");
    }
    { // T6 empty var as a function argument -> rejected.
        Fixture f; Flat s;
        f.run("#x{--e: ;transform:translate(-50%,var(--e))}", s);
        need(s.s.transforms.count == 0, "T6 empty argument rejected");
    }
    { // T7 nested calc() in a translate argument (divide/space style arithmetic).
        Fixture f; Flat s;
        f.run("#x{--r:0;transform:translate(calc(10px * calc(1 - var(--r))),calc(2px * calc(2)))}", s);
        need(s.s.transforms.count == 1 && near_(px(s.s.transforms.items[0].x), 10) &&
             near_(px(s.s.transforms.items[0].y), 4), "T7 nested calc in translate");
    }
}

// -------------------------------------------------------------- backdrop
void expect_blur(const Flat& s, float amount, const char* m) {
    need(s.s.backdrop_filters.count == 1 && s.s.backdrop_filters.items[0].kind == AETHER_BACKDROP_FILTER_BLUR &&
         near_(px(s.s.backdrop_filters.items[0].length_amount), amount), m);
}
void group_backdrop() {
    { // B1 roadmap: eight empty vars + blur(4px), for both property spellings, sheet and inline.
        for (const char* prop : {"backdrop-filter", "-webkit-backdrop-filter"}) {
            Fixture f; Flat s;
            f.run(TW_PREFLIGHT "#x{--tw-backdrop-blur:blur(4px);" + std::string(prop) + ":" TW_BACKDROP "}", s);
            expect_blur(s, 4, "B1 sheet");
            need(f.diagnostics.count == 0, "B1 no diagnostics");
            Fixture g; Flat t;
            g.css(TW_PREFLIGHT "#x{--tw-backdrop-blur:blur(4px)}");
            g.inline_style("x", std::string(prop) + ":" TW_BACKDROP);
            g.resolve(); g.read(t);
            expect_blur(t, 4, "B1 inline");
        }
    }
    { // B1b real backdrop-blur-sm: leading-space var value, webkit first then standard.
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{--tw-backdrop-blur: blur(4px);-webkit-backdrop-filter:" TW_BACKDROP
              ";backdrop-filter:" TW_BACKDROP "}", s);
        expect_blur(s, 4, "B1b");
        need(f.diagnostics.count == 0, "B1b no diagnostics");
    }
    { // B1c blur held by another var position (5th).
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{--tw-backdrop-hue-rotate:blur(6px);backdrop-filter:" TW_BACKDROP "}", s);
        expect_blur(s, 6, "B1c blur in a later var slot");
    }
    { // B2 whole list from one var; literal with empty vars around it; later var wins.
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{--b:blur(12px);backdrop-filter:var(--b)}", s);
        expect_blur(s, 12, "B2 whole list var");
        Fixture g; Flat t;
        g.run(TW_PREFLIGHT "#x{backdrop-filter:var(--tw-backdrop-sepia) blur(8px) var(--tw-backdrop-sepia)}", t);
        expect_blur(t, 8, "B2 empty vars around literal");
        Fixture h; Flat u;
        h.run(TW_PREFLIGHT "#x{--tw-backdrop-blur: blur(4px);--tw-backdrop-blur: blur(12px);backdrop-filter:" TW_BACKDROP "}", u);
        expect_blur(u, 12, "B2 later var wins");
        Fixture i; Flat v;
        i.run("#x{backdrop-filter:blur(var(--b,8px))}", v);
        expect_blur(v, 8, "B2 var inside blur()");
    }
    { // B3 everything empty -> declaration invalid -> unset (assert filters only, not diagnostic noise).
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{backdrop-filter:" TW_BACKDROP "}", s);
        need(s.s.backdrop_filters.count == 0, "B3 all empty -> no filters");
    }
    { // B4 KNOWN DIVERGENCE: Chrome applies blur + brightness together; the engine only models blur,
      // so a value containing another function is rejected as a whole (blur is lost too).
        Fixture f; Flat s;
        f.run("#x{backdrop-filter:blur(4px) brightness(.5)}", s);
        need(s.s.backdrop_filters.count == 0, "B4 KNOWN DIVERGENCE literal blur+brightness");
        Fixture g; Flat t;
        g.run(TW_PREFLIGHT "#x{--tw-backdrop-blur: blur(4px);--tw-backdrop-brightness: brightness(.5);backdrop-filter:"
              TW_BACKDROP "}", t);
        need(t.s.backdrop_filters.count == 0, "B4 KNOWN DIVERGENCE via vars");
    }
    { // B5 nested calc in the blur argument.
        Fixture f; Flat s;
        f.run("#x{backdrop-filter:blur(calc(2px * calc(2)))}", s);
        expect_blur(s, 4, "B5 nested calc blur");
    }
}

// ----------------------------------------------------------------- shadow
void group_shadow() {
    { // S1 roadmap: three slots, two undefined vars fall back to transparent.
        Fixture f; Flat s;
        f.run("#x{--tw-shadow:0 25px 50px -12px rgba(0,0,0,.25);"
              "box-shadow:var(--tw-ring-offset-shadow,0 0 #0000),var(--tw-ring-shadow,0 0 #0000),var(--tw-shadow)}", s);
        need(s.s.box_shadows.count == 3, "S1 three shadows");
        expect_shadow(s, 0, 0, 0, 0, 0, 0, 0, 0, 0, false, "S1[0]");
        expect_shadow(s, 1, 0, 0, 0, 0, 0, 0, 0, 0, false, "S1[1]");
        expect_shadow(s, 2, 0, 25, 50, -12, 0, 0, 0, .25f, false, "S1[2]");
        need(f.diagnostics.count == 0, "S1 no diagnostics");
    }
    { // S2 defined-but-transparent defaults.
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{box-shadow:var(--tw-ring-offset-shadow),var(--tw-ring-shadow),var(--tw-shadow)}", s);
        need(s.s.box_shadows.count == 3, "S2 three");
        for (int i = 0; i < 3; ++i) expect_shadow(s, i, 0, 0, 0, 0, 0, 0, 0, 0, false, "S2 transparent");
    }
    const std::string ring_tail =
        "--tw-ring-offset-width:0px;--tw-ring-offset-color:#fff;"
        "--tw-ring-offset-shadow:var(--tw-ring-inset) 0 0 0 var(--tw-ring-offset-width) var(--tw-ring-offset-color);"
        "--tw-ring-shadow:var(--tw-ring-inset) 0 0 0 calc(3px + var(--tw-ring-offset-width)) var(--tw-ring-color);"
        "box-shadow:var(--tw-ring-offset-shadow),var(--tw-ring-shadow),var(--tw-shadow)}";
    for (int modern = 0; modern < 2; ++modern) { // S3 legacy rgba() and (P0-02) modern rgb(R G B / A)
        const std::string ring = modern ? "rgb(59 130 246 / .5)" : "rgba(59,130,246,.5)";
        const std::string soft = modern ? "rgb(0 0 0 / .1)" : "rgba(0,0,0,.1)";
        for (int inset = 0; inset < 2; ++inset) {
            Fixture f; Flat s;
            f.run("#x{--tw-ring-inset:" + std::string(inset ? "inset" : " ") + ";--tw-ring-color:" + ring +
                  ";--tw-shadow:0 1px 3px 0 " + soft + ",0 1px 2px -1px " + soft + ";" + ring_tail, s);
            need(s.s.box_shadows.count == 4, "S3 four shadows");
            expect_shadow(s, 0, 0, 0, 0, 0, 1, 1, 1, 1, inset, "S3[0] offset ring");
            expect_shadow(s, 1, 0, 0, 0, 3, 59 / 255.f, 130 / 255.f, 246 / 255.f, .5f, inset, "S3[1] ring");
            expect_shadow(s, 2, 0, 1, 3, 0, 0, 0, 0, .1f, false, "S3[2]");
            expect_shadow(s, 3, 0, 1, 2, -1, 0, 0, 0, .1f, false, "S3[3]");
            need(f.diagnostics.count == 0, "S3 no diagnostics");
        }
    }
    { // S3b real ring-2 chain with empty --tw-ring-inset at the head and default rgb(.. / .5) colour.
        Fixture f; Flat s;
        f.run(TW_PREFLIGHT "#x{--tw-ring-offset-shadow:var(--tw-ring-inset) 0 0 0 var(--tw-ring-offset-width) var(--tw-ring-offset-color);"
              "--tw-ring-shadow:var(--tw-ring-inset) 0 0 0 calc(2px + var(--tw-ring-offset-width)) var(--tw-ring-color);"
              "box-shadow:var(--tw-ring-offset-shadow), var(--tw-ring-shadow), var(--tw-shadow, 0 0 #0000)}", s);
        need(s.s.box_shadows.count == 3, "S3b three");
        expect_shadow(s, 1, 0, 0, 0, 2, 59 / 255.f, 130 / 255.f, 246 / 255.f, .5f, false, "S3b ring 2px");
        need(f.diagnostics.count == 0, "S3b no diagnostics");
    }
    { // S3c custom property resolved where it is declared (ring offset on the declaring element).
        Fixture f; Flat s;
        f.run("#p{--w:9px;--tw-ring-shadow:0 0 0 calc(2px + var(--w)) #f00}#x{--w:1px;box-shadow:var(--tw-ring-shadow)}", s);
        expect_shadow(s, 0, 0, 0, 0, 11, 1, 0, 0, 1, false, "S3c resolved at declaring element");
    }
    { // S4 lists carried by vars/fallbacks.
        Fixture f; Flat s;
        f.run("#x{--sh:0 0 1px #000,2px 2px 0 #fff;box-shadow:var(--sh)}", s);
        need(s.s.box_shadows.count == 2, "S4 two");
        Fixture g; Flat t;
        g.run("#x{--sh:0 0 1px #000,2px 2px 0 #fff;box-shadow:var(--sh),inset 0 0 0 1px #f00}", t);
        need(t.s.box_shadows.count == 3 && t.s.box_shadows.items[2].inset != AETHER_FALSE, "S4 trailing inset");
        Fixture h; Flat u;
        h.run("#x{box-shadow:var(--nope,0 0 1px #000,0 0 2px #111)}", u);
        need(u.s.box_shadows.count == 2, "S4 comma fallback");
        Fixture i; Flat v;
        i.run("#x{box-shadow:var(--a,var(--b,0 0 3px #000))}", v);
        need(v.s.box_shadows.count == 1, "S4 nested fallback");
        Fixture j; Flat w;
        j.run("#x{--s:none;box-shadow:var(--s)}", w);
        need(w.s.box_shadows.count == 0, "S4 none");
        Fixture k; Flat y;
        k.run("#x{--e:;box-shadow:0 0 1px #000,var(--e)}", y);
        need(y.s.box_shadows.count == 0, "S4 trailing empty list item invalid");
    }
    { // S5 transparent hex forms; calc length with a var; nested calc length; hsl/rgb modern colours.
        Fixture f; Flat s;
        f.run("#x{box-shadow:0 0 #0000,0 0 #00000000}", s);
        need(s.s.box_shadows.count == 2 && s.s.box_shadows.items[0].color.a == 0 && s.s.box_shadows.items[1].color.a == 0, "S5");
        Fixture g; Flat t;
        g.run("#x{--w:2px;box-shadow:0 0 0 calc(1px + var(--w)) #f00}", t);
        expect_shadow(t, 0, 0, 0, 0, 3, 1, 0, 0, 1, false, "S5 calc var length");
        Fixture h; Flat u;
        h.run("#x{--r:0;box-shadow:0 0 0 calc(2px * calc(1 - var(--r))) #f00}", u);
        expect_shadow(u, 0, 0, 0, 0, 2, 1, 0, 0, 1, false, "S5 nested calc length");
        Fixture i; Flat v;
        i.run("#x{box-shadow:0 0 0 2px hsl(0 100% 50% / .5),0 0 0 1px rgb(0 0 255 / 50%)}", v);
        need(v.s.box_shadows.count == 2, "S5 hsl/rgb modern colours");
        expect_shadow(v, 0, 0, 0, 0, 2, 1, 0, 0, .5f, false, "S5 hsl");
        expect_shadow(v, 1, 0, 0, 0, 1, 0, 0, 1, .5f, false, "S5 rgb");
    }
}

// ------------------------------------------------------------------- calc
void group_calc() {
    { // C1 space-x forms, reverse 0 and 1, parenthesised and nested spellings.
        for (int nested = 0; nested < 2; ++nested) for (int rev = 0; rev < 2; ++rev) {
            Fixture f; Flat s;
            const std::string r = rev ? "1" : "0";
            const std::string inner = nested ? "calc(1 - var(--tw-space-x-reverse))" : "(1 - var(--tw-space-x-reverse))";
            f.run("*{--tw-space-x-reverse:" + r + "}#x{margin-right:calc(.5rem*var(--tw-space-x-reverse));"
                  "margin-left:calc(.5rem*" + inner + ");margin-bottom:calc(0.5rem * var(--tw-space-x-reverse));"
                  "margin-top:calc(0.5rem * " + inner + ")}", s);
            need(near_(px(s.s.margin.left), rev ? 0 : 8) && near_(px(s.s.margin.right), rev ? 8 : 0), "C1 x axis");
            need(near_(px(s.s.margin.top), rev ? 0 : 8) && near_(px(s.s.margin.bottom), rev ? 8 : 0), "C1 y axis");
            need(f.diagnostics.count == 0, "C1 no diagnostics");
        }
    }
    { // C2 real DOM: .space-x-2>:not([hidden])~:not([hidden]) with a hidden sibling between.
        Fixture f("<html><body><div id='p' class='space-x-2'><div id='a'></div><div id='x'></div>"
                  "<div id='h' hidden></div><div id='y'></div></div></body></html>");
        f.css(".space-x-2>:not([hidden])~:not([hidden]){--tw-space-x-reverse:0;"
              "margin-right:calc(0.5rem * var(--tw-space-x-reverse));margin-left:calc(0.5rem * calc(1 - var(--tw-space-x-reverse)))}");
        f.resolve();
        Flat a, x, y, h;
        f.read(a, "a"); f.read(x, "x"); f.read(y, "y"); f.read(h, "h");
        need(near_(px(a.s.margin.left), 0), "C2 first child untouched");
        need(near_(px(x.s.margin.left), 8) && near_(px(x.s.margin.right), 0), "C2 second");
        need(near_(px(y.s.margin.left), 8) && near_(px(y.s.margin.right), 0), "C2 third after hidden");
        need(f.diagnostics.count == 0, "C2 no diagnostics");
    }
    { // C3 divide-y / divide-x: REAL nested form and the parenthesised form, reverse 0 and 1, widths 1 and 2.
        for (int nested = 0; nested < 2; ++nested) for (int rev = 0; rev < 2; ++rev) for (int w = 1; w <= 2; ++w) {
            Fixture f; Flat s;
            const std::string px_w = std::to_string(w) + "px";
            const std::string inner = nested ? "calc(1 - var(--tw-divide-y-reverse))" : "(1 - var(--tw-divide-y-reverse))";
            const std::string innerx = nested ? "calc(1 - var(--tw-divide-x-reverse))" : "(1 - var(--tw-divide-x-reverse))";
            f.run("#x{--tw-divide-y-reverse:" + std::to_string(rev) + ";--tw-divide-x-reverse:" + std::to_string(rev) +
                  ";border-style:solid;border-top-width:calc(" + px_w + " * " + inner + ");"
                  "border-bottom-width:calc(" + px_w + " * var(--tw-divide-y-reverse));"
                  "border-right-width:calc(" + px_w + " * var(--tw-divide-x-reverse));"
                  "border-left-width:calc(" + px_w + " * " + innerx + ")}", s);
            need(near_(px(s.s.border_width.top), rev ? 0 : w) && near_(px(s.s.border_width.bottom), rev ? w : 0), "C3 divide-y");
            need(near_(px(s.s.border_width.left), rev ? 0 : w) && near_(px(s.s.border_width.right), rev ? w : 0), "C3 divide-x");
            need(f.diagnostics.count == 0, "C3 no diagnostics");
        }
    }
    { // C3b real DOM divide-y.
        Fixture f("<html><body><div id='p' class='divide-y'><div id='a'></div><div id='x'></div></div></body></html>");
        f.css(".divide-y>:not([hidden])~:not([hidden]){--tw-divide-y-reverse:0;border-top-width:calc(1px * calc(1 - var(--tw-divide-y-reverse)));"
              "border-bottom-width:calc(1px * var(--tw-divide-y-reverse))}.divide-y>*{border-style:solid}");
        f.resolve();
        Flat a, x; f.read(a, "a"); f.read(x, "x");
        // G4: the first child has border-style solid and no declared width, so its width is the CSS initial
        // `medium` (3px, Chrome-verified); this fixture has no Tailwind preflight `*{border-width:0}`. It was 0
        // before G4 only because the engine's initial width was 0. The preflight variant below keeps the 0.
        need(near_(px(a.s.border_width.top), 3), "C3b first child (initial medium without preflight)");
        need(near_(px(x.s.border_width.top), 1) && near_(px(x.s.border_width.bottom), 0), "C3b second child");
    }
    { // C3b-preflight: same DOM with the Tailwind preflight reset, as real pages carry it: first child stays 0.
        Fixture f("<html><body><div id='p' class='divide-y'><div id='a'></div><div id='x'></div></div></body></html>");
        f.css("*{border-width:0;border-style:solid}"
              ".divide-y>:not([hidden])~:not([hidden]){--tw-divide-y-reverse:0;border-top-width:calc(1px * calc(1 - var(--tw-divide-y-reverse)));"
              "border-bottom-width:calc(1px * var(--tw-divide-y-reverse))}.divide-y>*{border-style:solid}");
        f.resolve();
        Flat a, x; f.read(a, "a"); f.read(x, "x");
        need(near_(px(a.s.border_width.top), 0), "C3b-preflight first child");
        need(near_(px(x.s.border_width.top), 1) && near_(px(x.s.border_width.bottom), 0), "C3b-preflight second child");
    }
    { // C4 assorted arithmetic with vars.
        Fixture f; Flat s;
        f.run("#x{--g:4px;margin-left:calc(var(--g) + 10px);margin-right:calc(2*var(--g));margin-top:calc(-1*var(--g));"
              "margin-bottom:calc(var(--r2)*.5rem);--r2:1}", s);
        need(near_(px(s.s.margin.left), 14) && near_(px(s.s.margin.right), 8) && near_(px(s.s.margin.top), -4) &&
             near_(px(s.s.margin.bottom), 8), "C4 basic");
        Fixture g; Flat t;
        g.run("#x{--r:0;--sp:calc(.25rem*2);margin-left:calc(calc(.5rem*2)*(1 - var(--r)));margin-right:calc(var(--sp)*3)}", t);
        need(near_(px(t.s.margin.left), 16) && near_(px(t.s.margin.right), 24), "C4 nested / var holding calc");
        Fixture h; Flat u;
        h.run("#x{--g:10%;margin-left:calc(var(--g) + 5px)}", u);
        need(u.s.margin.left.unit == AETHER_CSS_UNIT_LINEAR && near_(u.s.margin.left.linear_percent, 10) &&
             near_(u.s.margin.left.value, 5), "C4 percent coefficient");
        Fixture i; Flat v;
        i.run("#x{margin-left:calc(.5rem*(1 - var(--r,0)))}", v);
        need(near_(px(v.s.margin.left), 8), "C4 fallback inside calc");
    }
    { // C5 missing var inside calc -> unset, one AETHER-CSS-VAR.
        Fixture f; Flat s;
        f.run("#x{margin-left:3px}#x{margin-left:calc(.5rem*(1 - var(--r)))}", s);
        need(near_(px(s.s.margin.left), 0) && f.diagnostics.count == 1 && f.diagnostics.code == "AETHER-CSS-VAR", "C5");
    }
    { // C6 nested calc regression table across the opt-in consumers.
        Fixture f; Flat s;
        f.run("#x{border-style:solid;border-top-width:calc(1px * calc(1 - 0));border-top-left-radius:calc(2px * calc(2));"
              "font-size:calc(2px * calc(3));margin-left:calc(1px * calc(2));width:calc(10px * calc(2));"
              "padding-left:calc(3px * calc(2));top:calc(1px * calc(5))}", s);
        need(near_(px(s.s.border_width.top), 1), "C6 border-width");
        need(near_(px(s.s.border_radii.top_left.horizontal), 4), "C6 border-radius");
        need(near_(s.s.font_size, 6), "C6 font-size");
        need(near_(px(s.s.margin.left), 2) && near_(px(s.s.width), 20) && near_(px(s.s.padding.left), 6) &&
             near_(px(s.s.inset.top), 5), "C6 margin/width/padding/inset");
        need(f.diagnostics.count == 0, "C6 no diagnostics");
    }
    { // C7 the legacy public parsers keep their defaults (nested calc stays invalid there; pinned elsewhere too).
        aether_css_length l{};
        need(aether_css_length_try_parse("calc(1px * calc(2))", &l) == AETHER_FALSE, "C7 public length parser default");
        need(aether_css_length_try_parse("calc(1px * (2))", &l) == AETHER_TRUE && near_(l.value, 2), "C7 paren form");
        // transform-origin nested calc stays invalid: pinned by test_transform_origin_parser.cpp:134.
    }
}

// ------------------------------------------------------ invalid at computed time
void group_unset() {
    { Fixture f; Flat s; // U1
        f.run("#x{width:50px}#x{width:var(--missing)}", s);
        need(s.s.width.unit == AETHER_CSS_UNIT_AUTO && f.diagnostics.code == "AETHER-CSS-VAR", "U1"); }
    { Fixture f("<html><body><div id='p'><div id='x'></div></div></body></html>"); Flat s; // U2 inherited property
        f.run("#p{color:#f00}#x{color:#00f}#x{color:var(--missing)}", s);
        need(near_(s.s.color.r, 1) && near_(s.s.color.b, 0), "U2 inherits parent"); }
    { Fixture f; Flat s; // U3 font-size inherits
        f.run("#p{font-size:20px}#x{font-size:var(--missing)}", s);
        need(near_(s.s.font_size, 20), "U3 font-size inherits"); }
    { Fixture f; Flat s; // U4 wrong type
        f.run("#x{--c:red;width:var(--c)}", s);
        need(s.s.width.unit == AETHER_CSS_UNIT_AUTO && f.diagnostics.count >= 1, "U4"); }
    { Fixture f; Flat s; // U5 shorthand
        f.run("#x{margin-left:9px;margin:var(--m)}", s);
        need(near_(px(s.s.margin.left), 0) && near_(px(s.s.margin.top), 0), "U5"); }
    { Fixture f; Flat s; // U6 important invalid winner is not resurrected
        f.run("#x{width:var(--m)!important;width:40px}", s);
        need(s.s.width.unit == AETHER_CSS_UNIT_AUTO, "U6"); }
    { for (const char* v : {"--e:;", "--e: ;"}) for (const char* use : {"width:var(--e)", "width:var(--e,7px)"}) {
        Fixture f; Flat s; // U7 empty is a value, not a fallback trigger
        f.run(std::string("#x{") + v + use + "}", s);
        need(s.s.width.unit == AETHER_CSS_UNIT_AUTO, "U7"); } }
    { Fixture f; Flat s; // U8 cycle -> fallback
        f.run("#x{--a:var(--b);--b:var(--a);width:var(--a,11px)}", s);
        need(near_(px(s.s.width), 11), "U8"); }
    { Fixture f; Flat s; // U9 invalid higher-specificity beats valid lower
        f.run("#x{width:50px}div#x{width:var(--m)}", s);
        need(s.s.width.unit == AETHER_CSS_UNIT_AUTO, "U9"); }
    { Fixture f; Flat s; // U10 nested fallbacks
        f.run("#x{width:var(--a,var(--b,33px))}", s);
        need(near_(px(s.s.width), 33), "U10a");
        Fixture g; Flat t;
        g.run("#x{width:var(--c,var(--d,var(--e,7px)))}", t);
        need(near_(px(t.s.width), 7), "U10b"); }
    { Fixture f; Flat s; // U11 later valid declaration in the same rule recovers
        f.run("#x{width:var(--m);width:30px}", s);
        need(near_(px(s.s.width), 30), "U11"); }
}

// ----------------------------------------------------------------- gradients
void group_gradient() {
    const std::string stops_def =
        "--tw-gradient-from-position: ;--tw-gradient-via-position: ;--tw-gradient-to-position: ;";
    { // G1 Tailwind-3 from/to with empty positions, legacy rgba() transparent end.
        Fixture f; Flat s;
        f.run("#x{" + stops_def + "--tw-gradient-from:#3b82f6 var(--tw-gradient-from-position);"
              "--tw-gradient-to:rgba(59,130,246,0) var(--tw-gradient-to-position);"
              "--tw-gradient-stops:var(--tw-gradient-from),var(--tw-gradient-to);"
              "background-image:linear-gradient(to right,var(--tw-gradient-stops))}", s);
        need(s.s.background_layers.count == 1, "G1 layer");
        const auto& g = s.s.background_layers.items[0].gradient;
        need(near_(g.direction_x, 1) && near_(g.direction_y, 0) && g.stop_count == 2, "G1 direction/stops");
        need(near_(g.stops[0].color.r, 59 / 255., .006) && near_(g.stops[0].color.b, 246 / 255., .006) &&
             g.stops[0].has_position == AETHER_FALSE && g.stops[1].has_position == AETHER_FALSE &&
             near_(g.stops[1].color.a, 0, .006), "G1 stops");
    }
    { // G2 via stop, hex8 `from-blue-900/10` and explicit positions.
        Fixture f; Flat s;
        f.run("#x{" + stops_def + "--tw-gradient-from:#1e3a8a1a var(--tw-gradient-from-position);"
              "--tw-gradient-to:#fff0 var(--tw-gradient-to-position);"
              "--tw-gradient-stops:var(--tw-gradient-from),#f00 var(--tw-gradient-via-position),var(--tw-gradient-to);"
              "--tw-gradient-via-position:30%;"
              "background-image:linear-gradient(to bottom,var(--tw-gradient-stops))}", s);
        const auto& g = s.s.background_layers.items[0].gradient;
        need(g.stop_count == 3 && near_(g.direction_x, 0) && near_(g.direction_y, 1), "G2 three stops, to bottom");
        need(near_(g.stops[0].color.a, 26 / 255., .006) && g.stops[0].has_position == AETHER_FALSE, "G2 hex8 alpha");
        need(g.stops[1].has_position != AETHER_FALSE && near_(g.stops[1].position.value, 30) &&
             g.stops[1].position.unit == AETHER_CSS_UNIT_PERCENT, "G2 via position");
    }
    { // G3 explicit 10%/90% positions; direction held in a var.
        Fixture f; Flat s;
        f.run("#x{--d:to right;--tw-gradient-from-position:10%;--tw-gradient-to-position:90%;"
              "--tw-gradient-from:#3b82f6 var(--tw-gradient-from-position);--tw-gradient-to:#ef4444 var(--tw-gradient-to-position);"
              "--tw-gradient-stops:var(--tw-gradient-from),var(--tw-gradient-to);"
              "background-image:linear-gradient(var(--d),var(--tw-gradient-stops))}", s);
        const auto& g = s.s.background_layers.items[0].gradient;
        need(g.stop_count == 2 && near_(g.direction_x, 1) &&
             g.stops[0].has_position != AETHER_FALSE && near_(g.stops[0].position.value, 10) &&
             g.stops[1].has_position != AETHER_FALSE && near_(g.stops[1].position.value, 90), "G3");
    }
    { // G4 (P0-02) modern colour in a gradient stop var, as Tailwind 3.3+ emits it.
        Fixture f; Flat s;
        f.run("#x{" + stops_def + "--tw-gradient-from:#3b82f6 var(--tw-gradient-from-position);"
              "--tw-gradient-to:rgb(59 130 246 / 0) var(--tw-gradient-to-position);"
              "--tw-gradient-stops:var(--tw-gradient-from),var(--tw-gradient-to);"
              "background-image:linear-gradient(to right,var(--tw-gradient-stops))}", s);
        need(s.s.background_layers.count == 1 && s.s.background_layers.items[0].gradient.stop_count == 2 &&
             near_(s.s.background_layers.items[0].gradient.stops[1].color.a, 0, .006), "G4 modern colour stop");
    }
}

// --------------------------------------------------------- misc real-world forms
void group_misc() {
    { // M1 :root / html / body inheritance of custom properties and `*` masking (Tailwind semantics).
        Fixture f; Flat s;
        f.run(":root{--w:11px}#x{width:var(--w)}", s);
        need(near_(px(s.s.width), 11), "M1 :root inheritance");
        Fixture g; Flat t;
        g.run("html{--w:11px}body{--v:12px}#x{width:var(--w);height:var(--v)}", t);
        need(near_(px(t.s.width), 11) && near_(px(t.s.height), 12), "M1 html/body inheritance");
        Fixture h; Flat u;
        h.run(":root{--w:11px}*{--w:5px}#x{width:var(--w)}", u);
        need(near_(px(u.s.width), 5), "M1 `*` default masks inherited value");
    }
    { // M2 custom-property !important beats a later normal one; var() with !important.
        Fixture f; Flat s;
        f.run("#x{--w:3px!important;--w:9px;width:var(--w)}", s);
        need(near_(px(s.s.width), 3), "M2 custom !important");
        Fixture g; Flat t;
        g.run("#x{--w:4px;width:var(--w)!important;width:9px}", t);
        need(near_(px(t.s.width), 4), "M2 var() !important");
    }
    { // M3 shorthands holding vars.
        Fixture f; Flat s;
        f.run("#x{--bw:2px;--bc:#f00;border:var(--bw) solid var(--bc)}", s);
        need(near_(px(s.s.border_width.top), 2) && s.s.border_styles.top != 0, "M3 border");
        Fixture g; Flat t;
        g.run("#x{--c:#0f0;background:var(--c)}", t);
        need(near_(t.s.background_color.g, 1), "M3 background colour");
        Fixture h; Flat u;
        h.run("#x{--e: ;padding:var(--e) 4px}", u);
        need(near_(px(u.s.padding.top), 4) && near_(px(u.s.padding.left), 4), "M3 padding with empty first slot");
    }
    { // M4 var() is not allowed in media queries: the rule must not match.
        Fixture f; Flat s;
        f.run(":root{--bp:100px}@media (min-width: var(--bp)){#x{width:77px}}#x{height:5px}", s);
        need(s.s.width.unit == AETHER_CSS_UNIT_AUTO && near_(px(s.s.height), 5), "M4 media query with var");
    }
    { // M5 KNOWN DIVERGENCE: @property registration is ignored (Chrome would use initial-value 7px).
        Fixture f; Flat s;
        f.run("@property --tw-x{syntax:'<length>';inherits:false;initial-value:7px}#x{width:var(--tw-x,3px)}", s);
        need(near_(px(s.s.width), 3), "M5 KNOWN DIVERGENCE @property ignored");
    }
    { // M6 pseudo-element preflight rules do not leak onto the element.
        Fixture f; Flat s;
        f.run("::before{--w:9px}#x{width:var(--w,4px)}", s);
        need(near_(px(s.s.width), 4), "M6 ::before value does not leak");
    }
    { // M7 (P0-02) modern colours composed with var(): alpha from a var, channels from a var.
        Fixture f; Flat s;
        f.run("#x{--tw-text-opacity:.5;color:rgb(255 0 0 / var(--tw-text-opacity))}", s);
        need(near_(s.s.color.r, 1) && near_(s.s.color.a, .5, .006), "M7 rgb(.. / var(alpha))");
        Fixture g; Flat t;
        g.run("#x{--c:0 0 255;color:rgb(var(--c) / .5)}", t);
        need(near_(t.s.color.b, 1) && near_(t.s.color.a, .5, .006), "M7 rgb(var(channels) / a)");
    }
}
} // namespace

int main() {
    group_transform();
    group_backdrop();
    group_shadow();
    group_calc();
    group_unset();
    group_gradient();
    group_misc();
    std::printf("tailwind var chains: %u cases, %u checks passed\n", cases, checks);
    return 0;
}
