// T4.3: sombra de caja interior (DRAW_BOX_SHADOW con inset) en la CPU.
// Contrato: rect es la caja donde se pinta (la de relleno) y la figura H es esa
// caja recortada por la extension y movida por el desplazamiento. La cobertura
// de un pixel p dentro de la caja P es area(p ∩ P) menos la integral en p ∩ P
// de H convolucionada con la gaussiana (sigma = blur/2); fuera de P, 0.
//  1. Cobertura frente a una verdad aparte (Simpson en long double con 256 y
//     512 tramos, el producto de dos integrales por eje), con blur de 0 a 100,
//     extension positiva, negativa y que vacia H, desplazamiento, cantos
//     fraccionarios y recorte rectangular. Umbral fijado antes: 1/255.
//  2. Bajo recorte redondeado, la verdad suma las 256 celdas de 1/16 de pixel
//     con centro dentro del recorte (la misma regla que la sombra exterior).
//  3. El rasterizado por tramos da los mismos bytes que el oraculo pixel a
//     pixel, con y sin recorte redondeado.
//  4. Con radios en la caja (P recorta como un recorte redondeado y H lleva
//     los radios de CSS para una extension -spread), la verdad suma las celdas
//     de 1/16 con centro dentro de P y del recorte en los pixeles que cruzan su
//     borde, y el pixel entero en los demas. La integral de H en cada celda se
//     calcula por filas de H (Gauss-Legendre por tramos, cerrada en x), sin las
//     tablas del nucleo.
#include "../src/rendering/software/software_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <optional>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;

namespace {
int failures = 0;
void check(bool ok, const char* what, int t) {
    if (!ok) { std::fprintf(stderr, "FALLA caso %d: %s\n", t, what); ++failures; }
}

long double truth_axis(long double lo, long double hi, long double a, long double b, long double sigma, int n) {
    if (hi <= lo || b <= a) return 0;
    if (sigma == 0) return std::max(0.L, std::min(hi, b) - std::max(lo, a));
    const long double k = 1 / (sigma * std::sqrt(2.L));
    const long double step = (hi - lo) / n;
    long double sum = 0;
    for (int i = 0; i <= n; ++i) {
        const long double x = i == n ? hi : lo + i * step;
        const long double w = (i == 0 || i == n) ? 1 : (i % 2 ? 4 : 2);
        sum += w * (std::erf((x - a) * k) - std::erf((x - b) * k)) / 2;
    }
    return sum * step / 3;
}

p::PreparedFrame prep(std::vector<p::Command> c) {
    auto r = p::prepare({std::move(c)});
    if (!std::holds_alternative<p::PreparedFrame>(r)) { std::fprintf(stderr, "prepare fallo\n"); std::exit(1); }
    return std::move(std::get<p::PreparedFrame>(r));
}

struct Case { p::Rect box; float blur, spread, dx, dy; p::Rect clip; float clip_radius; };
struct Hole { long double l, t, r, b; };
Hole hole_of(const Case& c) {
    Hole h{double(c.box.x) + c.spread + c.dx, double(c.box.y) + c.spread + c.dy,
           double(c.box.x) + c.box.width - c.spread + c.dx, double(c.box.y) + c.box.height - c.spread + c.dy};
    h.r = std::max(h.l, h.r); h.b = std::max(h.t, h.b);
    return h;
}
// Rectangulo [l,r]x[t,b] interseccion de P y del recorte rectangular.
bool inside_rounded(const Case& c, double x, double y) {
    const double l = c.clip.x, t = c.clip.y, r = l + c.clip.width, b = t + c.clip.height, q = c.clip_radius;
    if (x < l || x > r || y < t || y > b) return false;
    const double cx = std::clamp(x, l + q, r - q), cy = std::clamp(y, t + q, b - q);
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= q * q;
}
double truth_pixel(const Case& c, int x, int y, int n) {
    const long double pl = c.box.x, pr = double(c.box.x) + c.box.width, pt = c.box.y, pb = double(c.box.y) + c.box.height;
    const long double cl = c.clip.x, cr = double(c.clip.x) + c.clip.width, ct = c.clip.y, cb = double(c.clip.y) + c.clip.height;
    const long double l = std::max({(long double)x, pl, cl}), r = std::min({(long double)x + 1, pr, cr});
    const long double t = std::max({(long double)y, pt, ct}), b = std::min({(long double)y + 1, pb, cb});
    if (!(r > l && b > t)) return 0;
    const Hole h = hole_of(c);
    const long double sigma = c.blur / 2.L;
    if (c.clip_radius == 0)
        return double((r - l) * (b - t) - truth_axis(l, r, h.l, h.r, sigma, n) * truth_axis(t, b, h.t, h.b, sigma, n));
    // Recorte redondeado: celdas de 1/16 con centro dentro del recorte.
    long double sum = 0;
    for (int j = 0; j < 16; ++j) for (int i = 0; i < 16; ++i) {
        const long double xl = std::max((long double)x + i / 16.L, l), xr = std::min((long double)x + (i + 1) / 16.L, r);
        const long double yt = std::max((long double)y + j / 16.L, t), yb = std::min((long double)y + (j + 1) / 16.L, b);
        if (!(xr > xl && yb > yt)) continue;
        if (!inside_rounded(c, x + (i + .5) / 16, y + (j + .5) / 16)) continue;
        sum += (xr - xl) * (yb - yt) - truth_axis(xl, xr, h.l, h.r, sigma, n / 8) * truth_axis(yt, yb, h.t, h.b, sigma, n / 8);
    }
    return double(sum);
}

const Case cases[] = {
    {{10, 8, 60, 40}, 8, 0, 0, 0, {0, 0, 80, 64}, 0},
    {{10.25f, 8.5f, 59.5f, 41.75f}, 12, 3, 4, -2.5f, {0, 0, 80, 64}, 0},
    {{6, 6, 50, 50}, 0, 4, 2, 2, {0, 0, 80, 64}, 0},               // sin desenfoque
    {{6, 6, 50, 50}, .5f, 4.25f, 1.5f, 0, {0, 0, 80, 64}, 0},         // blur menor que 1
    {{4, 4, 70, 30}, 20, 18, 0, 0, {0, 0, 80, 64}, 0},                 // la extension vacia H
    {{4, 4, 70, 50}, 100, -6, 10, 6, {0, 0, 80, 64}, 0},               // blur grande, extension negativa
    {{12.3f, 9.7f, 55.4f, 38.2f}, 6, 2, -3, 5, {20.5f, 3.25f, 40, 50}, 0},  // recorte rectangular que corta la caja
    {{2, 2, 76, 60}, 3, 1, 30, 0, {0, 0, 80, 64}, 0},                  // desplazamiento casi del ancho
    {{8, 6, 64, 50}, 10, 2, 3, 3, {8, 6, 64, 50}, 14},                // recorte redondeado (border-radius del padre)
    {{10.5f, 7.25f, 60, 46}, 4, 0, -2, 4, {12, 9, 56, 40}, 9.5f},
};

std::optional<Frame> paint(const Case& c, bool reference, int t) {
    FrameStore store;
    if (store.resize({80, 64, 1}) != FrameStatus::ok) { std::fprintf(stderr, "resize fallo\n"); std::exit(1); }
    p::Radii clip_radii{};
    if (c.clip_radius > 0)
        clip_radii = {c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius};
    const p::BoxShadow sh{c.box, {}, {c.dx, c.dy, c.blur, c.spread, {1, 1, 1, 1}, AETHER_TRUE}};
    const auto frame = prep({p::PushClip{c.clip, clip_radii}, sh, p::PopClip{}});
    const auto r = s::render_general(store, frame, {}, nullptr, reference);
    check(r.status == s::Status::ok, "sombra interior no pintada", t);
    std::optional<Frame> f;
    check(store.copy_confirmed(f) == FrameStatus::ok && f, "sin frame", t);
    return f;
}
// ---- Caja con radios -------------------------------------------------------
struct RCase { p::Rect box; float r[8]; float blur, spread, dx, dy; p::Rect clip; float clip_radius; };
struct Shape { long double l, t, r, b; long double rx[4], ry[4]; };  // esquinas: arriba izq., arriba der., abajo der., abajo izq.
long double css_spread(long double r, long double e) {
    if (r <= 0) return 0;
    if (e > 0 && r < e) { const long double q = r / e - 1; return r + e * (1 + q * q * q); }
    return std::max(0.L, r + e);
}
Shape figure_of(const RCase& c) {
    Shape h{double(c.box.x) + c.spread + c.dx, double(c.box.y) + c.spread + c.dy,
            double(c.box.x) + c.box.width - c.spread + c.dx, double(c.box.y) + c.box.height - c.spread + c.dy, {}, {}};
    h.r = std::max(h.l, h.r); h.b = std::max(h.t, h.b);
    for (int k = 0; k < 4; ++k) {
        h.rx[k] = css_spread(c.r[2 * k], -c.spread); h.ry[k] = css_spread(c.r[2 * k + 1], -c.spread);
        if (h.rx[k] <= 0 || h.ry[k] <= 0) h.rx[k] = h.ry[k] = 0;
    }
    long double f = 1;
    const auto fit = [&](long double side, long double a, long double b) { if (a + b > side && a + b > 0) f = std::min(f, side / (a + b)); };
    fit(h.r - h.l, h.rx[0], h.rx[1]); fit(h.r - h.l, h.rx[3], h.rx[2]); fit(h.b - h.t, h.ry[0], h.ry[3]); fit(h.b - h.t, h.ry[1], h.ry[2]);
    for (int k = 0; k < 4; ++k) { h.rx[k] *= f; h.ry[k] *= f; }
    return h;
}
Shape box_of(const RCase& c) {
    Shape b{c.box.x, c.box.y, double(c.box.x) + c.box.width, double(c.box.y) + c.box.height, {}, {}};
    for (int k = 0; k < 4; ++k) { b.rx[k] = c.r[2 * k]; b.ry[k] = c.r[2 * k + 1]; }
    return b;
}
// Tramo [l,r] de la figura en la fila y (vacio si l>=r).
void row_span(const Shape& h, long double y, long double& l, long double& r) {
    l = h.l; r = h.r;
    if (y < h.t || y > h.b) { l = r = 0; return; }
    const auto inset = [&](long double rx, long double ry, long double d) {  // d: distancia al centro de la esquina en y
        const long double u = std::min(1.L, d / ry);
        return rx * (1 - std::sqrt(std::max(0.L, 1 - u * u)));
    };
    if (h.rx[0] > 0 && y < h.t + h.ry[0]) l = std::max(l, h.l + inset(h.rx[0], h.ry[0], h.t + h.ry[0] - y));
    if (h.rx[3] > 0 && y > h.b - h.ry[3]) l = std::max(l, h.l + inset(h.rx[3], h.ry[3], y - (h.b - h.ry[3])));
    if (h.rx[1] > 0 && y < h.t + h.ry[1]) r = std::min(r, h.r - inset(h.rx[1], h.ry[1], h.t + h.ry[1] - y));
    if (h.rx[2] > 0 && y > h.b - h.ry[2]) r = std::min(r, h.r - inset(h.rx[2], h.ry[2], y - (h.b - h.ry[2])));
}
bool inside_shape(const Shape& h, long double x, long double y) {
    long double l, r; row_span(h, y, l, r);
    return l < r && x >= l && x <= r;
}
long double Phi(long double u) { return std::erfc(-u / std::sqrt(2.L)) / 2; }
long double prim(long double u) { return u * Phi(u) + std::exp(-u * u / 2) / std::sqrt(2 * std::numbers::pi_v<long double>); }  // integral de Phi
// Integral en la celda [x0,x1]x[y0,y1] de H convolucionada con la gaussiana.
long double cell_integral(const Shape& h, long double x0, long double x1, long double y0, long double y1, long double s, int m) {
    if (!(h.r > h.l && h.b > h.t)) return 0;
    static const long double gx[8] = {.095012509837637440185L, .28160355077925891323L, .45801677765722738634L, .61787624440264374845L,
                                      .75540440835500303390L, .86563120238783174388L, .94457502307323257608L, .98940093499164993260L};
    static const long double gw[8] = {.18945061045506849629L, .18260341504492358887L, .16915651939500253819L, .14959598881657673208L,
                                      .12462897125553387205L, .09515851168249278481L, .06225352393864789286L, .02715245941175409485L};
    std::vector<long double> cut{std::max(h.t, y0 - 12 * s), std::min(h.b, y1 + 12 * s)};
    if (!(cut[1] > cut[0])) return 0;
    for (long double v : {h.t + h.ry[0], h.t + h.ry[1], h.b - h.ry[2], h.b - h.ry[3]}) if (v > cut[0] && v < cut[1]) cut.push_back(v);
    std::sort(cut.begin(), cut.end());
    long double sum = 0;
    for (std::size_t a = 0; a + 1 < cut.size(); ++a) {
        const long double step = (cut[a + 1] - cut[a]) / m;
        for (int i = 0; i < m; ++i) {
            const long double mid = cut[a] + (i + .5L) * step, half = step / 2;
            for (int k = 0; k < 8; ++k) for (int sd = -1; sd <= 1; sd += 2) {
                const long double y = mid + sd * half * gx[k];
                long double l, r; row_span(h, y, l, r);
                if (!(r > l)) continue;
                const long double wy = Phi((y1 - y) / s) - Phi((y0 - y) / s);
                const long double wx = s * (prim((x1 - l) / s) - prim((x0 - l) / s) - prim((x1 - r) / s) + prim((x0 - r) / s));
                sum += half * gw[k] * wy * wx;
            }
        }
    }
    return sum;
}
double truth_round(const RCase& c, int x, int y, int m) {
    const Shape P = box_of(c), H = figure_of(c);
    const long double s = c.blur / 2.L;
    const Case clip_only{{}, 0, 0, 0, 0, c.clip, c.clip_radius};
    const auto in = [&](long double px, long double py) { return inside_shape(P, px, py) && inside_rounded(clip_only, double(px), double(py)); };
    const long double l = std::max({(long double)x, P.l, (long double)c.clip.x}), r = std::min({(long double)x + 1, P.r, (long double)c.clip.x + c.clip.width});
    const long double t = std::max({(long double)y, P.t, (long double)c.clip.y}), b = std::min({(long double)y + 1, P.b, (long double)c.clip.y + c.clip.height});
    if (!(r > l && b > t)) return 0;
    if (in(l, t) && in(r, t) && in(l, b) && in(r, b)) return double((r - l) * (b - t) - cell_integral(H, l, r, t, b, s, m));
    // Celdas de 1/16 del pixel recortado (las del nucleo), con centro dentro.
    long double sum = 0;
    for (int j = 0; j < 16; ++j) for (int i = 0; i < 16; ++i) {
        const long double xl = l + i * (r - l) / 16, xr = l + (i + 1) * (r - l) / 16, yt = t + j * (b - t) / 16, yb = t + (j + 1) * (b - t) / 16;
        if (!in((xl + xr) / 2, (yt + yb) / 2)) continue;
        sum += (xr - xl) * (yb - yt) - cell_integral(H, xl, xr, yt, yb, s, std::max(2, m / 16));
    }
    return double(sum);
}
const RCase round_cases[] = {
    {{8, 6, 64, 50}, {12, 12, 12, 12, 12, 12, 12, 12}, 10, 0, 0, 0, {0, 0, 80, 64}, 0},
    {{8.5f, 6.25f, 62, 48}, {16, 10, 6, 6, 20, 14, 0, 0}, 6, 3, 4, -2, {0, 0, 80, 64}, 0},     // elipticas, una esquina recta
    {{10, 8, 56, 44}, {8, 8, 8, 8, 8, 8, 8, 8}, 16, -4, -3, 5, {0, 0, 80, 64}, 0},             // extension negativa: H crece
    {{6, 6, 60, 50}, {25, 25, 25, 25, 25, 25, 25, 25}, 4, 10, 0, 0, {0, 0, 80, 64}, 0},       // radios grandes
    {{6, 4, 66, 54}, {14, 14, 14, 14, 14, 14, 14, 14}, 8, 2, 2, 2, {2, 2, 74, 58}, 18},        // dentro de otro recorte redondeado
    {{4, 4, 40, 30}, {10, 10, 10, 10, 10, 10, 10, 10}, 3, 30, 0, 0, {0, 0, 80, 64}, 0},       // la extension vacia H
};
std::optional<Frame> paint_round(const RCase& c, bool reference, int t) {
    FrameStore store;
    if (store.resize({80, 64, 1}) != FrameStatus::ok) { std::fprintf(stderr, "resize fallo\n"); std::exit(1); }
    p::Radii clip_radii{};
    if (c.clip_radius > 0) clip_radii = {c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius, c.clip_radius};
    const p::Radii radii{c.r[0], c.r[1], c.r[2], c.r[3], c.r[4], c.r[5], c.r[6], c.r[7]};
    const p::BoxShadow sh{c.box, radii, {c.dx, c.dy, c.blur, c.spread, {1, 1, 1, 1}, AETHER_TRUE}};
    const auto frame = prep({p::PushClip{c.clip, clip_radii}, sh, p::PopClip{}});
    const auto r = s::render_general(store, frame, {}, nullptr, reference);
    check(r.status == s::Status::ok, "sombra interior con radios no pintada", 100 + t);
    std::optional<Frame> f;
    check(store.copy_confirmed(f) == FrameStatus::ok && f, "sin frame", 100 + t);
    return f;
}
} // namespace

int main() {
    double worst = 0, worst_round = 0, convergence = 0;
    long compared = 0, compared_round = 0, same = 0;
    for (int t = 0; t < int(sizeof cases / sizeof cases[0]); ++t) {
        const Case& c = cases[t];
        const auto spans = paint(c, false, t), ref = paint(c, true, t);
        if (!spans || !ref) continue;
        bool equal = true;
        for (int y = 0; y < 64; ++y)
            equal = equal && std::memcmp(spans->pixels.data() + std::size_t(y) * spans->stride, ref->pixels.data() + std::size_t(y) * ref->stride, 4 * 80) == 0;
        check(equal, "los tramos no dan los mismos bytes que el oraculo", t);
        same += equal;
        const int every = c.clip_radius > 0 ? 3 : 1;
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 80; ++x) {
            if ((x * 7 + y * 13) % every != 0) continue;
            const double a = truth_pixel(c, x, y, 256), b = truth_pixel(c, x, y, 512);
            convergence = std::max(convergence, std::abs(a - b));
            const double got = spans->pixels[std::size_t(y) * spans->stride + 4 * std::size_t(x) + 3] / 255.;
            if (c.clip_radius > 0) { worst_round = std::max(worst_round, std::abs(got - b)); ++compared_round; }
            else { worst = std::max(worst, std::abs(got - b)); ++compared; }
        }
    }
    double worst_r = 0, conv_r = 0;
    long compared_r = 0, same_r = 0;
    for (int t = 0; t < int(sizeof round_cases / sizeof round_cases[0]); ++t) {
        const RCase& c = round_cases[t];
        const auto spans = paint_round(c, false, t), ref = paint_round(c, true, t);
        if (!spans || !ref) continue;
        bool equal = true;
        for (int y = 0; y < 64; ++y)
            equal = equal && std::memcmp(spans->pixels.data() + std::size_t(y) * spans->stride, ref->pixels.data() + std::size_t(y) * ref->stride, 4 * 80) == 0;
        check(equal, "con radios, los tramos no dan los mismos bytes que el oraculo", 100 + t);
        same_r += equal;
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 80; ++x) {
            if ((x * 7 + y * 13) % 5 != 0) continue;
            const double a = truth_round(c, x, y, 32), b = truth_round(c, x, y, 64);
            conv_r = std::max(conv_r, std::abs(a - b));
            const double got = spans->pixels[std::size_t(y) * spans->stride + 4 * std::size_t(x) + 3] / 255.;
            worst_r = std::max(worst_r, std::abs(got - b));
            ++compared_r;
        }
    }
    std::printf("sombra interior con radios: %zu casos, %ld pixeles, error max %.3f niveles de 255; tramos iguales al oraculo en %ld; "
                "convergencia de la verdad %.2g\n", sizeof round_cases / sizeof round_cases[0], compared_r, worst_r * 255, same_r, conv_r);
    check(compared_r > 2000, "pocos pixeles con radios comparados", -3);
    check(conv_r < .01 / 255, "la verdad con radios no converge", -3);
    check(worst_r <= 1. / 255, "con radios, cobertura a mas de 1/255 de la verdad", -3);
    std::printf("sombra interior: %zu casos; %ld pixeles con recorte rectangular, error max %.3f niveles de 255; "
                "%ld con recorte redondeado, %.3f; tramos iguales al oraculo en %ld; convergencia de la verdad %.2g\n",
                sizeof cases / sizeof cases[0], compared, worst * 255, compared_round, worst_round * 255, same, convergence);
    check(compared > 1000 && compared_round > 500, "pocos pixeles comparados", -2);
    check(convergence < .01 / 255, "la verdad no converge", -2);
    check(worst <= 1. / 255 && worst_round <= 1. / 255, "cobertura a mas de 1/255 de la verdad", -2);
    if (failures) { std::fprintf(stderr, "%d fallas\n", failures); return 1; }
    std::puts("ok");
    return 0;
}
