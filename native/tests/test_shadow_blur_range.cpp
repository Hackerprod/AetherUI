// Sombra de caja fuera del rango que la CPU admitia hasta T4.2: desenfoque
// menor que 1 px (blur en (0,1), sigma en (0,1/2)) y, desde T4.3, mayor que
// 64 px. Antes el plan rechazaba las dos (estricto) o las pintaba sin
// desenfoque o con 64 (diagnostico). Por debajo de sigma 1/2,
// shadow_math::integral va en forma cerrada; por encima nada cambia en el
// calculo, solo el tope. Las tablas de rounded_shadow.h escalan sus tramos con
// sigma.
//  1. La integral por eje contra una verdad independiente (Simpson en long
//     double, 20000 tramos), con sigma de 0.005 a 0.4999. integral_deep da los
//     mismos bits. Con sigma >= 1/2 la integral es bit a bit la cuadratura de
//     antes, asi que las sombras con blur >= 1 no cambian.
//  2. El renderizador, sombras rectangulares con blur menor que 1 y con blur de
//     65 a 400, cantos fraccionarios, extension, desplazamiento y recorte:
//     cobertura frente a la verdad separable de test_software_shadow (aqui con
//     Simpson) con 256 y 512 tramos. Umbral fijado antes de correrlo: 1/255.
//  3. Las tablas de las sombras con radios, sigma de 0.03 a 0.45 y de 33 a
//     150, contra la verdad de test_rounded_shadow (el arco integrado por
//     angulo) con un paso fino y sin los tramos donde la gaussiana ya no llega.
//     Umbral: el mismo 2e-6 de test_rounded_shadow.
#define RS_COUNT
#include "rendering/software/rounded_shadow.h"
#include "rendering/software/shadow_math.h"
#include "../src/rendering/software/software_renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <random>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;
namespace rs = aether::rendering::software::rounded_shadow;
namespace sm = aether::rendering::software::shadow_math;
using rs::Box;
using rs::Radii;

namespace {
int failures = 0;
void check(bool ok, const char* what, int t) {
    if (!ok) { std::fprintf(stderr, "FALLA caso %d: %s\n", t, what); ++failures; }
}

// ---- 1. La integral por eje ------------------------------------------------
long double truth_axis(long double lo, long double hi, long double a, long double b, long double sigma, int n) {
    if (hi <= lo || b <= a) return 0;
    const long double k = 1 / (sigma * std::sqrt(2.L));
    // Simpson compuesto con n tramos (n par).
    const long double step = (hi - lo) / n;
    long double sum = 0;
    for (int i = 0; i <= n; ++i) {
        const long double x = i == n ? hi : lo + i * step;
        const long double w = (i == 0 || i == n) ? 1 : (i % 2 ? 4 : 2);
        sum += w * (std::erf((x - a) * k) - std::erf((x - b) * k)) / 2;
    }
    return sum * step / 3;
}
// La cuadratura de 16 nodos tal como estaba antes de la forma cerrada.
double gl16(double lo, double hi, double a, double b, double sigma) {
    if (hi <= lo || b <= a) return 0;
    constexpr double nodes[]{.095012509837637440185,.28160355077925891323,.45801677765722738634,.61787624440264374845,.75540440835500303390,.86563120238783174388,.94457502307323257608,.98940093499164993260};
    constexpr double weights[]{.18945061045506849629,.18260341504492358887,.16915651939500253819,.14959598881657673208,.12462897125553387205,.09515851168249278481,.06225352393864789286,.02715245941175409485};
    const double mid = (lo + hi) / 2, half = (hi - lo) / 2, den = sigma * std::sqrt(2.0);
    const auto value = [&](double x) {
        const double u = (x - a) / den, v = (x - b) / den;
        if (v >= 0) return .5 * (std::erfc(v) - std::erfc(u));
        if (u <= 0) return .5 * (std::erfc(-u) - std::erfc(-v));
        return 1 - .5 * (std::erfc(u) + std::erfc(-v));
    };
    double sum = 0;
    for (int i = 0; i < 8; ++i) sum += weights[i] * (value(mid - half * nodes[i]) + value(mid + half * nodes[i]));
    return half * sum;
}
bool same_bits(double x, double y) { return std::memcmp(&x, &y, sizeof x) == 0; }

void axis_part() {
    std::mt19937 rng(20261220);
    std::uniform_real_distribution<double> U(0, 1);
    const double sigmas[] = {.005, .02, .03125, .0625, .1, .125, .2, .25, .3, .375, .4, .4999};
    double worst = 0;
    int cases = 0, deep = 0;
    for (double sigma : sigmas) {
        for (int i = 0; i < 80; ++i) {
            // Pixel o trozo de pixel, y una figura que lo corta, lo cubre o queda cerca.
            const double x = std::floor(U(rng) * 40);
            double lo = x, hi = x + 1;
            if (i % 4 == 1) { lo = x + U(rng) * .5; hi = lo + U(rng) * .5; }
            double a, b;
            switch (i % 5) {
            case 0: a = x + U(rng); b = a + 3 + U(rng) * 20; break;             // canto izquierdo dentro
            case 1: b = x + U(rng); a = b - 3 - U(rng) * 20; break;             // canto derecho dentro
            case 2: a = x - 5; b = x + 6; break;                                // pixel entero dentro
            case 3: a = x + U(rng) * .5; b = a + U(rng) * .5; break;            // figura mas estrecha que el pixel
            default: a = x + 1 + U(rng) * 4 * sigma; b = a + 4; break;          // figura fuera, a menos de 4 sigma
            }
            if (i % 16 == 7) { a = x + std::floor(U(rng) * 16) / 16; b = a + 2; }  // canto en una dieciseisava
            const double got = sm::integral(lo, hi, a, b, sigma);
            const double want = double(truth_axis(lo, hi, a, b, sigma, 20000));
            worst = std::max(worst, std::abs(got - want));
            check(sm::bounded(got, hi - lo), "integral fuera de [0, ancho]", cases);
            const double d = sm::integral_deep(lo, hi, a, b, sigma);
            check(same_bits(d, got), "integral_deep no da los mismos bits que integral", cases);
            ++deep;
            ++cases;
        }
    }
    // Con sigma >= 1/2 nada cambia: la integral es la cuadratura de antes.
    int unchanged = 0;
    for (int i = 0; i < 20000; ++i) {
        const double sigma = .5 + U(rng) * 32, x = std::floor(U(rng) * 40), lo = x + (i % 3 ? 0 : U(rng) * .5), hi = x + 1;
        const double a = x - 20 * U(rng) * sigma, b = x + 20 * U(rng) * sigma + .01;
        check(same_bits(sm::integral(lo, hi, a, b, sigma), gl16(lo, hi, a, b, sigma)), "con sigma >= 1/2 cambia la integral", i);
        ++unchanged;
    }
    std::printf("integral por eje: %d casos con sigma de 0.005 a 0.4999, error max %.2g frente a la verdad; "
                "%d iguales bit a bit en integral_deep; %d con sigma >= 1/2 iguales a la cuadratura anterior\n",
                cases, worst, deep, unchanged);
    check(worst < 1e-9, "error de la integral por eje mayor de 1e-9", -1);
}

// ---- 2. Sombras rectangulares en el renderizador ---------------------------
p::PreparedFrame prep(std::vector<p::Command> c) {
    auto r = p::prepare({std::move(c)});
    if (!std::holds_alternative<p::PreparedFrame>(r)) { std::fprintf(stderr, "prepare fallo\n"); std::exit(1); }
    return std::move(std::get<p::PreparedFrame>(r));
}
struct Case { p::Rect box; float blur, spread, dx, dy; p::Rect clip; };
double truth_pixel(const Case& c, int x, int y, int n) {
    const long double l = std::max(double(x), double(c.clip.x)), r = std::min(double(x + 1), double(c.clip.x) + c.clip.width);
    const long double t = std::max(double(y), double(c.clip.y)), b = std::min(double(y + 1), double(c.clip.y) + c.clip.height);
    if (!(r > l && b > t)) return 0;
    const long double sl = double(c.box.x) - c.spread + c.dx, sr = double(c.box.x) + c.box.width + c.spread + c.dx;
    const long double st = double(c.box.y) - c.spread + c.dy, sb = double(c.box.y) + c.box.height + c.spread + c.dy, sigma = c.blur / 2.L;
    const long double bl = c.box.x, br = double(c.box.x) + c.box.width, bt = c.box.y, bb = double(c.box.y) + c.box.height;
    return double(truth_axis(l, r, sl, sr, sigma, n) * truth_axis(t, b, st, sb, sigma, n) -
                  truth_axis(std::max(l, bl), std::min(r, br), sl, sr, sigma, n) * truth_axis(std::max(t, bt), std::min(b, bb), st, sb, sigma, n));
}
const Case small_cases[] = {
        {{4, 4, 8, 8}, .5f, 0, 1, 2, {0, 0, 20, 20}},
        {{4.25f, 4.5f, 7, 8}, .25f, .25f, .5f, -.5f, {1.25f, 1.5f, 16, 16}},
        {{3.3f, 2.75f, 9.5f, 6.0625f}, .125f, 1, -1.5f, 2.25f, {0, 0, 20, 20}},
        {{5, 5, 6, 6}, .0625f, -1, .3f, .7f, {0, 0, 20, 20}},
        {{2.5f, 3.5f, 10, 10}, .75f, 2.5f, 1.25f, 1.25f, {.5f, .25f, 19, 19}},
        {{8, 8, 1, 1}, .99f, -.25f, .25f, .25f, {0, 0, 20, 20}},
        {{6.0625f, 4.3f, 5.5f, 9.25f}, .3f, .5f, -2, 3, {2.3f, 1.7f, 14, 15}},
        {{1, 1, 16, 16}, .01f, 0, .5f, .5f, {0, 0, 20, 20}},
};
// Blur de 65 a 400: soporte de 4 sigma, de 130 a 800 px por lado.
const Case large_cases[] = {
    {{120, 100, 40, 30}, 65, 0, 2, 3, {0, 0, 300, 240}},
    {{110.25f, 90.5f, 60, 50}, 100, 4.5f, -6.5f, 2.25f, {20.25f, 10.5f, 260, 210}},
    {{140, 115, 12, 8}, 160, -2, 0, 0, {0, 0, 300, 240}},
    {{60.3f, 40.75f, 180, 150}, 257.5f, 10, 15, -8, {0, 0, 300, 240}},
    {{149, 119, 2, 2}, 400, 0, 0.5f, 0.5f, {0, 0, 300, 240}},
};
struct Corpus { const Case* cases; int count; int w, h, every; const char* label; };
void renderer_part(const Corpus& corpus_set) {
    const Case* corpus = corpus_set.cases;
    FrameStore store;
    if (store.resize({corpus_set.w, corpus_set.h, 1}) != FrameStatus::ok) { std::fprintf(stderr, "resize fallo\n"); std::exit(1); }
    double worst = 0, convergence = 0;
    int k = 0, compared = 0;
    for (int ci = 0; ci < corpus_set.count; ++ci) {
        const Case& c = corpus[ci];
        const p::BoxShadow sh{c.box, {}, {c.dx, c.dy, c.blur, c.spread, {1, 1, 1, 1}, AETHER_FALSE}};
        const auto r = s::render(store, prep({p::PushClip{c.clip, {}}, sh, p::PopClip{}}));
        check(r.status == s::Status::ok, "sombra no pintada", k);
        std::optional<Frame> f;
        check(store.copy_confirmed(f) == FrameStatus::ok && f, "sin frame", k);
        if (!f) { ++k; continue; }
        for (int y = 0; y < corpus_set.h; ++y) for (int x = 0; x < corpus_set.w; ++x) {
            if ((x * 7 + y * 13) % corpus_set.every != 0) continue;
            ++compared;
            const double a = truth_pixel(c, x, y, 256), b = truth_pixel(c, x, y, 512);
            convergence = std::max(convergence, std::abs(a - b));
            worst = std::max(worst, std::abs(f->pixels[std::size_t(y) * f->stride + 4 * std::size_t(x) + 3] / 255. - b));
        }
        ++k;
    }
    std::printf("renderizador: %d sombras rectangulares con %s, %d pixeles, error max %.3f niveles de 255; "
                "convergencia de la verdad %.2g\n", k, corpus_set.label, compared, worst * 255, convergence);
    check(convergence < .01 / 255, "la verdad no converge", -2);
    check(worst <= 1. / 255, "cobertura a mas de 1/255 de la verdad", -2);
}

// ---- 3. Tablas de las sombras con radios ----------------------------------
struct Figure { Box s{}, b{}, r{}; Radii sr{}, br{}; double sigma{}; int x0{}, x1{}, y0{}, y1{}; };
Figure figure(std::mt19937& rng, int t, const double* sigmas, int sigma_count, double scale) {
    std::uniform_real_distribution<double> U(0, 1);
    Figure f;
    f.sigma = sigmas[t % sigma_count];
    const double w = (6 + U(rng) * 20) * scale, h = (5 + U(rng) * 16) * scale;
    const double ox = std::floor(U(rng) * 16) / 16 + 6, oy = U(rng) * 3 + 6;
    f.b = {ox, oy, ox + w, oy + h};
    const int kind = t % 4;
    for (int k = 0; k < 4; ++k) {
        if (kind == 0) { f.br.x[k] = f.br.y[k] = std::min(w, h) * .5; }
        else if (kind == 1) { f.br.x[k] = w * .5; f.br.y[k] = h * .5; }
        else { f.br.x[k] = U(rng) * std::min(w * .5, 10 * scale); f.br.y[k] = U(rng) * std::min(h * .5, 10 * scale); }
    }
    if (kind == 3) f.br.x[t % 4] = 0;
    const double spreads[] = {0, 1.5, -1.25, 3, .5};
    double spread = spreads[t % 5];
    const double dx = (t % 3) * 1.25 - .5, dy = ((t + 1) % 4) * .75 - .25;
    f.s = {f.b.l - spread + dx, f.b.t - spread + dy, f.b.r + spread + dx, f.b.b + spread + dy};
    if (!(f.s.r > f.s.l && f.s.b > f.s.t)) { spread = 0; f.s = {f.b.l + dx, f.b.t + dy, f.b.r + dx, f.b.b + dy}; }
    f.sr = rs::spread_radii(f.br, spread, f.s.r - f.s.l, f.s.b - f.s.t);
    const double m = 4 * f.sigma;
    f.r = {f.s.l - m, f.s.t - m, f.s.r + m, f.s.b + m};
    f.x0 = int(std::floor(f.r.l)); f.x1 = int(std::ceil(f.r.r));
    f.y0 = int(std::floor(f.r.t)); f.y1 = int(std::ceil(f.r.b));
    return f;
}
using Tables = rs::Tables<std::vector<double>, std::vector<int>>;
double cover(Tables& tab, const Figure& f, int x, int y) {
    const double lo = std::max(double(x), f.r.l), hi = std::min(double(x) + 1, f.r.r);
    const double tl = std::max(double(y), f.r.t), th = std::min(double(y) + 1, f.r.b);
    const double ca = sm::integral(lo, hi, f.s.l, f.s.r, f.sigma), ce = sm::integral(std::max(lo, f.b.l), std::min(hi, f.b.r), f.s.l, f.s.r, f.sigma);
    const double ra = sm::integral(tl, th, f.s.t, f.s.b, f.sigma), re = sm::integral(std::max(tl, f.b.t), std::min(th, f.b.b), f.s.t, f.s.b, f.sigma);
    return tab.cover(x, y, sm::cover(ca, ra, ce, re), ca, ra);
}
// La verdad de test_rounded_shadow (la muesca integrada por angulo, 8 nodos de
// Gauss-Legendre por tramo) con m tramos; los tramos cuyo arco queda a mas de
// 12 sigma de las filas del pixel valen menos de 1e-32 y se saltan.
double notch_rect(const rs::Corner& c, Box q, double s, int m) {
    if (!(q.r > q.l && q.b > q.t)) return 0;
    if (q.r < c.zone.l || q.l > c.zone.r || q.b < c.zone.t || q.t > c.zone.b) return 0;
    double x0, x1, y0, y1;
    rs::canon(q.l, q.r, c.fx, x0, x1);
    rs::canon(q.t, q.b, c.fy, y0, y1);
    const double h = (std::numbers::pi / 2) / m;
    double sum = 0;
    for (int i = 0; i < m; ++i) {
        const double ta = i * h, tb = (i + 1) * h;
        const double va = c.cy - c.ry * std::cos(ta), vb = c.cy - c.ry * std::cos(tb);
        if (std::max(va, vb) < y0 - 12 * s || std::min(va, vb) > y1 + 12 * s) continue;
        for (int k = 0; k < 8; ++k) for (int sd = 0; sd < 2; ++sd) {
            const double th = (i + .5) * h + (sd ? 1 : -1) * h / 2 * rs::gl_x[k];
            const double v = c.cy - c.ry * std::cos(th), l = c.cx - c.rx * std::sin(th);
            sum += h / 2 * rs::gl_w[k] * c.ry * std::sin(th) * rs::bump(y0, y1, v, s) * rs::band(x0, x1, c.vx, l, s);
        }
    }
    return sum;
}
double shape_rect(Box S, const rs::Corner* cs, Box q, double s, int m) {
    if (!(q.r > q.l && q.b > q.t)) return 0;
    double d = rs::band(q.l, q.r, S.l, S.r, s) * rs::band(q.t, q.b, S.t, S.b, s);
    for (int k = 0; k < 4; ++k) if (cs[k].present) d -= notch_rect(cs[k], q, s, m);
    return d;
}
double truth(const Figure& f, const rs::Corner* cs, rs::Hole hole, Box p, int m) {
    if (hole == rs::Hole::sampled) {
        double want = 0;
        for (int a = 0; a < 16; ++a) for (int b = 0; b < 16; ++b) {
            const double xl = p.l + a * (p.r - p.l) / 16, xr = a == 15 ? p.r : p.l + (a + 1) * (p.r - p.l) / 16;
            const double yt = p.t + b * (p.b - p.t) / 16, yb = b == 15 ? p.b : p.t + (b + 1) * (p.b - p.t) / 16;
            if (rs::shape_in(f.b, f.br, p.l + (a + .5) * (p.r - p.l) / 16, p.t + (b + .5) * (p.b - p.t) / 16)) continue;
            want += shape_rect(f.s, cs, {xl, yt, xr, yb}, f.sigma, m);
        }
        return want;
    }
    double want = shape_rect(f.s, cs, p, f.sigma, m);
    if (hole == rs::Hole::rect)
        want -= shape_rect(f.s, cs, {std::max(p.l, f.b.l), std::max(p.t, f.b.t), std::min(p.r, f.b.r), std::min(p.b, f.b.b)}, f.sigma, m);
    return want;
}
struct RoundedSet { std::uint32_t seed; const double* sigmas; int sigma_count; int figures; int m_sampled, m_plain; int every; const char* label; double scale = 1; };
void rounded_part(const RoundedSet& set) {
    std::mt19937 rng(set.seed);
    double worst[3]{0, 0, 0}, convergence = 0;
    long count[3]{0, 0, 0};
    int figures = 0;
    std::size_t max_doubles_seen = 0;
    for (int t = 0; t < set.figures; ++t) {
        const Figure f = figure(rng, t, set.sigmas, set.sigma_count, set.scale);
        if (!rs::shape_fits(f.sr, f.sigma)) { check(false, "las tablas no caben", t); continue; }
        Tables tab({}, {}, {}, {}, {}, {});
        tab.shape(f.s, f.sr, f.b, f.br, f.sigma, f.r, f.x0, f.x1, f.y0, f.y1);
        // T4.3: con figuras grandes y poco desenfoque, la cache de columnas solo
        // guarda las ventanas que piden sus pixeles; el plan debe caber en el
        // tope y cubrir todos los pixeles (si no, work() pide memoria infinita).
        const std::size_t doubles = tab.work().doubles;
        check(doubles <= rs::max_doubles, "las tablas pasan del tope", t);
        max_doubles_seen = std::max(max_doubles_seen, doubles);
        tab.fill();
        rs::Corner cs[4];
        for (int k = 0; k < 4; ++k) cs[k] = rs::corner_of(f.s, f.sr, k, f.sigma);
        int taken[3]{0, 0, 0};
        const int limit[3]{5, 5, 2};
        for (int y = f.y0; y < f.y1; ++y) for (int x = f.x0; x < f.x1; ++x) {
            const double lo = std::max(double(x), f.r.l), hi = std::min(double(x) + 1, f.r.r);
            const double tl = std::max(double(y), f.r.t), th = std::min(double(y) + 1, f.r.b);
            const Box p{lo, tl, hi, th};
            const rs::Hole hole = rs::any_radius(f.br) ? rs::hole_of(p, f.b, f.br) : rs::Hole::rect;
            const int cl = int(hole);
            bool near = hole != rs::Hole::rect;
            for (int k = 0; k < 4; ++k)
                if (cs[k].present && hi > cs[k].zone.l && lo < cs[k].zone.r && th > cs[k].zone.t && tl < cs[k].zone.b) near = true;
            if (!near || taken[cl] >= limit[cl] || (x * 7 + y * 13) % set.every != 0) continue;
            ++taken[cl];
            const int m = hole == rs::Hole::sampled ? set.m_sampled : set.m_plain;
            const double want = truth(f, cs, hole, p, m);
            if (taken[cl] == 1 && hole != rs::Hole::sampled) convergence = std::max(convergence, std::abs(want - truth(f, cs, hole, p, 2 * m)));
            const double got = (tab.special_row(y) && x >= tab.inside_hole(y).first && x < tab.inside_hole(y).second) ? 0.0 : cover(tab, f, x, y);
            worst[cl] = std::max(worst[cl], std::abs(got - want));
            ++count[cl];
        }
        ++figures;
    }
    std::printf("sombras con radios: %d figuras con %s; rectangulo de B %ld pixeles, error max %.2g; "
                "muesca sin hueco %ld, %.2g; arco de B %ld, %.2g; convergencia de la verdad %.2g; tablas hasta %zu doubles\n",
                figures, set.label, count[0], worst[0], count[1], worst[1], count[2], worst[2], convergence, max_doubles_seen);
    check(count[0] > 20 && count[1] > 20 && count[2] > 10, "pocos pixeles comparados con la verdad", -3);
    check(convergence < 2e-7, "la verdad de las muescas no converge", -3);
    for (int c = 0; c < 3; ++c) check(worst[c] < 2e-6, "error frente a la verdad mayor de 2e-6", c);
}
} // namespace

int main() {
    axis_part();
    renderer_part({small_cases, int(sizeof small_cases / sizeof small_cases[0]), 20, 20, 1, "blur de 0.01 a 0.99"});
    renderer_part({large_cases, int(sizeof large_cases / sizeof large_cases[0]), 300, 240, 29, "blur de 65 a 400"});
    static const double small_sigmas[] = {.03, .0625, .125, .2, .3, .45};
    static const double large_sigmas[] = {33, 50, 80, 150};
    rounded_part({20261221, small_sigmas, 6, 24, 600, 2000, 3, "sigma de 0.03 a 0.45"});
    rounded_part({20261222, large_sigmas, 4, 16, 200, 400, 7, "sigma de 33 a 150"});
    // T4.3: figuras de 60 a 260 px con radios grandes y sigma de 0.25 a 1; antes
    // de guardar la cache de columnas por ventanas, varias pasaban del tope.
    static const double big_sigmas[] = {.25, .5, 1};
    rounded_part({20261223, big_sigmas, 3, 12, 600, 2000, 37, "figuras de 60 a 260 px y sigma de 0.25 a 1", 10});
    if (failures) return 1;
    std::puts("ok");
    return 0;
}
