// Sombra de caja con radios (T4.2): las tablas de rounded_shadow.h.
//  1. El trabajo que cobra el plan (Work::entries) es exactamente el numero de
//     evaluaciones de Phi o de Psi que hace el pintado, en 120 figuras al azar.
//  2. La cache de filas de las subceldas no cambia ningun numero: recorrer
//     cada fila al reves da los mismos bits.
//  3. Contra una verdad independiente (el arco de cada muesca integrado por
//     angulo, no por la particion en partes u y v del nucleo), en pixeles de
//     muesca, de arco de B y del rectangulo de B.
#define RS_COUNT
#include "rendering/software/rounded_shadow.h"
#include "rendering/software/shadow_math.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <random>
#include <vector>

namespace rs = aether::rendering::software::rounded_shadow;
namespace sm = aether::rendering::software::shadow_math;
using rs::Box;
using rs::Radii;

namespace {
int failures = 0;
void check(bool ok, const char* what, int t) {
    if (!ok) { std::fprintf(stderr, "FALLA caso %d: %s\n", t, what); ++failures; }
}

struct Figure {
    Box s{}, b{}, r{};
    Radii sr{}, br{};
    double sigma{};
    int x0{}, x1{}, y0{}, y1{};
};

Figure random_figure(std::mt19937& rng, int t) {
    std::uniform_real_distribution<double> U(0, 1);
    Figure f;
    const double sigmas[] = {0, 0.5, 1, 2.5, 6, 12, 20};
    f.sigma = sigmas[t % 7];
    const double w = 8 + U(rng) * 160, h = 6 + U(rng) * 90;
    const double ox = std::floor(U(rng) * 8) / 8 + 20, oy = U(rng) * 3 + 17;
    f.b = {ox, oy, ox + w, oy + h};
    const int kind = t % 4;
    for (int k = 0; k < 4; ++k) {
        if (kind == 0) { f.br.x[k] = f.br.y[k] = std::min(w, h) * 0.5; }
        else if (kind == 1) { f.br.x[k] = w * 0.5; f.br.y[k] = h * 0.5; }
        else { f.br.x[k] = U(rng) * w * 0.5; f.br.y[k] = U(rng) * h * 0.5; }
    }
    if (kind == 3) f.br.x[t % 4] = 0;
    const double spreads[] = {0, 3, -2.5, 7, 0.5};
    double spread = spreads[t % 5];
    const double dx = (t % 3) * 1.25, dy = ((t + 1) % 4) * 0.75;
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

Tables make(const Figure& f) {
    Tables tab({}, {}, {}, {}, {}, {});
    tab.shape(f.s, f.sr, f.b, f.br, f.sigma, f.r, f.x0, f.x1, f.y0, f.y1);
    return tab;
}

struct Axes { double ca, ce, ra, re; };
Axes axes(const Figure& f, int x, int y) {
    const double lo = std::max(double(x), f.r.l), hi = std::min(double(x) + 1, f.r.r);
    const double tl = std::max(double(y), f.r.t), th = std::min(double(y) + 1, f.r.b);
    return {sm::integral(lo, hi, f.s.l, f.s.r, f.sigma), sm::integral(std::max(lo, f.b.l), std::min(hi, f.b.r), f.s.l, f.s.r, f.sigma),
            sm::integral(tl, th, f.s.t, f.s.b, f.sigma), sm::integral(std::max(tl, f.b.t), std::min(th, f.b.b), f.s.t, f.s.b, f.sigma)};
}
double cover(Tables& tab, const Figure& f, int x, int y) {
    const Axes a = axes(f, x, y);
    return tab.cover(x, y, sm::cover(a.ca, a.ra, a.ce, a.re), a.ca, a.ra);
}

// Verdad: la muesca de una esquina sobre un rectangulo, integrando el arco por
// angulo con Gauss-Legendre de 8 puntos en 200 tramos.
double notch_rect(const rs::Corner& c, Box q, double s) {
    if (!(q.r > q.l && q.b > q.t)) return 0;
    if (q.r < c.zone.l || q.l > c.zone.r || q.b < c.zone.t || q.t > c.zone.b) return 0;
    double x0, x1, y0, y1;
    rs::canon(q.l, q.r, c.fx, x0, x1);
    rs::canon(q.t, q.b, c.fy, y0, y1);
    const int M = 200;
    const double h = (std::numbers::pi / 2) / M;
    double sum = 0;
    for (int i = 0; i < M; ++i) for (int k = 0; k < 8; ++k) for (int sd = 0; sd < 2; ++sd) {
        const double th = (i + .5) * h + (sd ? 1 : -1) * h / 2 * rs::gl_x[k];
        const double v = c.cy - c.ry * std::cos(th), l = c.cx - c.rx * std::sin(th);
        sum += h / 2 * rs::gl_w[k] * c.ry * std::sin(th) * rs::bump(y0, y1, v, s) * rs::band(x0, x1, c.vx, l, s);
    }
    return sum;
}
double shape_rect(Box S, const rs::Corner* cs, Box q, double s) {
    if (!(q.r > q.l && q.b > q.t)) return 0;
    double d = rs::band(q.l, q.r, S.l, S.r, s) * rs::band(q.t, q.b, S.t, S.b, s);
    for (int k = 0; k < 4; ++k) if (cs[k].present) d -= notch_rect(cs[k], q, s);
    return d;
}
} // namespace

int main() {
    std::mt19937 rng(20261215);
    // 1 y 2: cobro igual a lo hecho, y la cache de filas no cambia los bits.
    // Como el pintado, los pixeles enteros dentro de B (inside_hole) no llaman a
    // cover y valen 0; la pasada al reves si llama a cover en ellos y tiene que
    // dar ese 0 exacto. Los terminos por pixel hechos (mas los cobrados a pixeles
    // que fueron por subceldas) son los cobrados.
    std::uint64_t pixels = 0, evaluations = 0, inside_pixels = 0, missed = 0, terms = 0;
    for (int t = 0; t < 120; ++t) {
        const Figure f = random_figure(rng, t);
        Tables tab = make(f);
        const rs::Work w = tab.work();
        rs::rs_calls = 0;
        rs::rs_terms = 0;
        rs::rs_terms_unused = 0;
        tab.fill();
        std::vector<double> got;
        for (int y = f.y0; y < f.y1; ++y) {
            if (!tab.special_row(y)) continue;
            const auto in = tab.inside_hole(y);
            for (int x = f.x0; x < f.x1; ++x) {
                const double lo = std::max(double(x), f.r.l), hi = std::min(double(x) + 1, f.r.r);
                const double tl = std::max(double(y), f.r.t), th = std::min(double(y) + 1, f.r.b);
                const bool four = rs::shape_in(f.b, f.br, lo, tl) && rs::shape_in(f.b, f.br, hi, tl) &&
                                  rs::shape_in(f.b, f.br, lo, th) && rs::shape_in(f.b, f.br, hi, th);
                if (x >= in.first && x < in.second) {
                    check(f.sigma > 0 && four, "inside_hole da un pixel que no esta entero dentro de B", t);
                    got.push_back(0.0);
                    ++inside_pixels;
                } else {
                    if (f.sigma > 0 && four) ++missed;
                    got.push_back(cover(tab, f, x, y));
                }
            }
        }
        check(rs::rs_calls == w.entries, "las evaluaciones cobradas no son las hechas", t);
        check(rs::rs_terms + rs::rs_terms_unused == w.pixel_terms, "los terminos por pixel cobrados no son los hechos", t);
        terms += rs::rs_terms;
        evaluations += rs::rs_calls;
        Tables back = make(f);
        back.fill();
        std::size_t i = 0;
        bool same = true;
        for (int y = f.y0; y < f.y1; ++y) {
            if (!back.special_row(y)) continue;
            const std::size_t row = i;
            for (int x = f.x1 - 1; x >= f.x0; --x) {
                const double v = cover(back, f, x, y);
                const double u = got[row + std::size_t(x - f.x0)];
                if (std::memcmp(&u, &v, sizeof u) != 0) same = false;
            }
            i += std::size_t(f.x1 - f.x0);
        }
        pixels += i;
        check(same, "recorrer la fila al reves cambia la cobertura", t);
    }
    std::printf("cobro: 120 figuras, %llu pixeles de filas especiales, %llu evaluaciones, todas cobradas; %llu terminos por pixel\n",
                (unsigned long long)pixels, (unsigned long long)evaluations, (unsigned long long)terms);
    std::printf("dentro de B: %llu pixeles sin cover, 0 exacto al llamarla; %llu enteros dentro que siguen por cover (pegados al arco)\n",
                (unsigned long long)inside_pixels, (unsigned long long)missed);
    check(inside_pixels > 0, "ningun pixel entero dentro de B", 0);

    // 3: contra la verdad. Unos pocos pixeles por figura, de cada clase.
    double worst[3]{0, 0, 0};
    long count[3]{0, 0, 0};
    for (int t = 0; t < 12; ++t) {
        Figure f = random_figure(rng, t);
        if (f.sigma == 0) f.sigma = 1.5;
        const double m = 4 * f.sigma;
        f.r = {f.s.l - m, f.s.t - m, f.s.r + m, f.s.b + m};
        f.x0 = int(std::floor(f.r.l)); f.x1 = int(std::ceil(f.r.r));
        f.y0 = int(std::floor(f.r.t)); f.y1 = int(std::ceil(f.r.b));
        Tables tab = make(f);
        tab.fill();
        rs::Corner cs[4];
        for (int k = 0; k < 4; ++k) cs[k] = rs::corner_of(f.s, f.sr, k, f.sigma);
        int taken[3]{0, 0, 0};
        const int limit[3]{6, 6, 4};
        for (int y = f.y0; y < f.y1; ++y) for (int x = f.x0; x < f.x1; ++x) {
            const double lo = std::max(double(x), f.r.l), hi = std::min(double(x) + 1, f.r.r);
            const double tl = std::max(double(y), f.r.t), th = std::min(double(y) + 1, f.r.b);
            const Box p{lo, tl, hi, th};
            const rs::Hole hole = rs::any_radius(f.br) ? rs::hole_of(p, f.b, f.br) : rs::Hole::rect;
            const int cl = int(hole);
            bool near = hole != rs::Hole::rect;
            for (int k = 0; k < 4; ++k)
                if (cs[k].present && hi > cs[k].zone.l && lo < cs[k].zone.r && th > cs[k].zone.t && tl < cs[k].zone.b) near = true;
            if (!near || taken[cl] >= limit[cl] || (x * 7 + y * 13) % 5 != 0) continue;
            ++taken[cl];
            double want;
            if (hole == rs::Hole::sampled) {
                want = 0;
                for (int a = 0; a < 16; ++a) for (int b = 0; b < 16; ++b) {
                    const double xl = lo + a * (hi - lo) / 16, xr = a == 15 ? hi : lo + (a + 1) * (hi - lo) / 16;
                    const double yt = tl + b * (th - tl) / 16, yb = b == 15 ? th : tl + (b + 1) * (th - tl) / 16;
                    if (rs::shape_in(f.b, f.br, lo + (a + .5) * (hi - lo) / 16, tl + (b + .5) * (th - tl) / 16)) continue;
                    want += shape_rect(f.s, cs, {xl, yt, xr, yb}, f.sigma);
                }
            } else {
                want = shape_rect(f.s, cs, p, f.sigma);
                if (hole == rs::Hole::rect)
                    want -= shape_rect(f.s, cs, {std::max(lo, f.b.l), std::max(tl, f.b.t), std::min(hi, f.b.r), std::min(th, f.b.b)}, f.sigma);
            }
            const double got = cover(tab, f, x, y);
            worst[cl] = std::max(worst[cl], std::abs(got - want));
            ++count[cl];
        }
    }
    std::printf("verdad: rectangulo de B %ld pixeles, error max %.2g; muesca sin hueco %ld, %.2g; arco de B %ld, %.2g\n",
                count[0], worst[0], count[1], worst[1], count[2], worst[2]);
    check(count[0] > 20 && count[2] > 10, "pocos pixeles comparados con la verdad", -1);
    for (int c = 0; c < 3; ++c) check(worst[c] < 2e-6, "error frente a la verdad mayor de 2e-6", c);
    if (failures) return 1;
    std::puts("ok");
    return 0;
}
