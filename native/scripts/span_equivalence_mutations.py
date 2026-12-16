#!/usr/bin/env python3
"""Prueba de mutacion del rasterizado por tramos del render propio (roadmap T0.6).

Rompe cada ruta rapida de src/rendering/software/ por separado, recompila y
ejecuta aether.native-surface-span-equivalence. Una mutacion esta DETECTADA si
la prueba falla; si la prueba pasa, la mutacion esta VIVA y la ruta no tiene un
caso que la vigile. El codigo fuente queda restaurado al terminar, tambien si se
interrumpe.

Uso:
    python3 native/scripts/span_equivalence_mutations.py <dir-de-build> [filtro]

El directorio de build tiene que estar configurado con AETHER_BUILD_TESTS. El
filtro opcional es un texto que debe aparecer en el nombre de la mutacion.
Sale con 0 si todas las mutaciones se detectan y con 1 si alguna sigue viva o
no se puede aplicar (el codigo cambio y hay que actualizar esta lista).
"""
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
KERNEL = "src/rendering/software/render_kernel.h"
SHADOW = "src/rendering/software/shadow_math.h"
TARGET = "aether_native_surface_span_equivalence_test"
FONTS = [str(ROOT / "tests/fixtures/fonts/DejaVuSans.ttf"), str(ROOT / "tests/fixtures/fonts/DejaVuSans-Bold.ttf")]

# (nombre, archivo, texto original, texto mutado, numero de apariciones esperado)
MUTATIONS = [
    ("sombra bajo recorte redondeado: los tramos no suman celdas", KERNEL,
     "if(off&&!round) {", "if(false&&off&&!round) {", 1),
    ("sombra con radio bajo recorte redondeado: los tramos no suman subceldas", KERNEL,
     "if(round&&off) {", "if(false&&round&&off) {", 1),
    ("sombra con radio: los tramos dan 0 a un pixel antes de los enteros dentro de B", KERNEL,
     "in_a=std::max(inside.first,central_clip.a)", "in_a=std::max(inside.first-1,central_clip.a)", 1),
    ("sombra con radio: la rama por pixel da 0 a un pixel antes de los enteros dentro de B", KERNEL,
     "if(x>=inside.first&&x<inside.second) covered=0;", "if(x>=inside.first-1&&x<inside.second) covered=0;", 1),
    ("relleno: el tramo solido pierde su ultimo pixel", KERNEL,
     "segments[k].b-segments[k].a,full[0]", "segments[k].b-segments[k].a-1,full[0]", 1),
    ("trazo: el hueco se pinta", KERNEL, "add(hole,false);", "add(hole,true);", 1),
    ("trazo: canto izquierdo del hueco", KERNEL,
     "add(meet(f,double(f.a),std::floor(in.l)),true);", "add(meet(f,double(f.a),std::floor(in.l)+1),true);", 1),
    ("trazo: canto derecho del hueco", KERNEL,
     "add(meet(f,std::ceil(in.r),double(f.b)),true);", "add(meet(f,std::ceil(in.r)-1,double(f.b)),true);", 1),
    ("trazo: fila que el hueco toca a medias", KERNEL,
     "in.b>double(y) && in.t<double(y)+1)) add(f,true);", "in.b>double(y) && in.t<double(y))) add(f,true);", 1),
    ("esquinas: una fila de mas en la banda central", KERNEL,
     "if(double(y)>=o.t+radius && double(y)+1<=o.b-radius)return within;",
     "if(double(y)>=o.t+radius-1 && double(y)+1<=o.b-radius)return within;", 1),
    ("esquinas: una columna de mas en la banda central", KERNEL,
     "return meet(within,std::ceil(o.l+radius),std::floor(o.r-radius));",
     "return meet(within,std::ceil(o.l+radius)-1,std::floor(o.r-radius));", 1),
    ("glifos: se pierde la cobertura tenue", KERNEL, "if(!mask)continue;", "if(mask<8)continue;", 1),
    ("glifos: la tinta de otro color se reutiliza", KERNEL,
     "for(auto& k:inks)if(k.ready&&k.key==key)return k;", "for(auto& k:inks)if(k.ready)return k;", 1),
    ("glifos: alfa del pixel mezclado con otro canal", KERNEL,
     "p[3]=std::uint8_t(sa+mul(p[3],inv));\n        }", "p[3]=std::uint8_t(sa+mul(p[2],inv));\n        }", 1),
    ("sombra: se pierde la cobertura tenue", KERNEL, "if(!(covered>0))continue;", "if(!(covered>0.02))continue;", 1),
    ("sombra: el tramo excluido se salta en cualquier fila", KERNEL,
     "const bool plain_skip=!special&&!clip_row&&row_excluded==row_all;",
     "const bool plain_skip=!special&&!clip_row;", 1),
    ("sombra con radios: la fila de esquina salta lo que queda bajo la caja", KERNEL,
     "const bool plain_skip=!special&&!clip_row&&row_excluded==row_all;",
     "const bool plain_skip=!clip_row&&row_excluded==row_all;", 1),
    ("sombra con radios: el tramo pinta la esquina como rectangulo", KERNEL,
     "         covered=round->cover(x,y,covered,scratch[std::size_t(x-x0)],row_all);",
     "         (void)row_all;", 1),
    ("sombra: el tramo excluido se ensancha una columna", KERNEL,
     "skip[1]=x0+int(j);}", "skip[1]=x0+int(j)+1;}", 1),
    ("sombra: alfa del pixel mezclado con otro canal", KERNEL,
     "ink.c2[u]+mul(p[2],inv));p[3]=std::uint8_t(sa+mul(p[3],inv));", "ink.c2[u]+mul(p[2],inv));p[3]=std::uint8_t(sa+mul(p[2],inv));", 1),
    ("sombra: umbral de la integral profunda", SHADOW,
     "if(!((lo-a)/den>=6 && (hi-b)/den<=-6)) return integral(lo,hi,a,b,sigma);",
     "if(!((lo-a)/den>=1 && (hi-b)/den<=-1)) return integral(lo,hi,a,b,sigma);", 1),
    ("gradiente: esquinas del recorte redondeado tratadas como interior", KERNEL,
     "if(some(s)&&rounded(clip))s=clip_central_pixels(clip,y,s);", "", 1),
    ("relleno: esquinas del recorte redondeado tratadas como interior", KERNEL,
     "if(some(f)&&rounded(draw.clip))f=clip_central_pixels(draw.clip,y,f);\n       if(some(f)&&draw.radius>0)",
     "if(some(f)&&draw.radius>0)", 1),
    ("glifos: esquinas del recorte redondeado tratadas como interior", KERNEL,
     "if(some(f)&&rounded(draw.clip))f=clip_central_pixels(draw.clip,y,f);\n       if(some(f)&&until(f.a)) {",
     "if(some(f)&&until(f.a)) {", 1),
    ("gradiente vertical: el tramo pierde su ultimo pixel", KERNEL,
     "run.b-run.a,c[0],c[1],c[2],c[3]);", "run.b-run.a-1,c[0],c[1],c[2],c[3]);", 1),
    ("gradiente horizontal: color de la columna vecina", KERNEL,
     "std::memcpy(out,column_color[slot],sizeof column_color[slot]);return;}",
     "std::memcpy(out,column_color[slot?slot-1:slot],sizeof column_color[slot]);return;}", 1),
    ("gradiente: parada dentro del pixel tratada como interior", KERNEL,
     "from=blocked[k].b;", "from=blocked[k].a;", 1),
    ("gradiente: muestra de la subfila vecina en el borde", KERNEL,
     "sample=row_sample[sy];", "sample=row_sample[sy?sy-1:sy];", 1),
    ("gradiente: muestra de la subcolumna vecina en el borde", KERNEL,
     "sample=column_sample[sx];", "sample=column_sample[sx?sx-1:sx];", 1),
    ("gradiente: recuento de trabajo por tramos", KERNEL,
     "interior+=row;border+=columns-row;", "interior+=row+1;border+=columns-row;", 1),
    ("bordes por lado: el salto del hueco se pasa un pixel", KERNEL,
     "if(some(hole)&&x>=hole.a&&x<hole.b){x=hole.b;continue;}", "if(some(hole)&&x>=hole.a&&x<hole.b){x=hole.b+1;continue;}", 1),
    ("bordes por lado: el salto del hueco empieza un pixel antes", KERNEL,
     "if(some(hole)&&x>=hole.a&&x<hole.b){x=hole.b;continue;}", "if(some(hole)&&x>=hole.a-1&&x<hole.b){x=hole.b;continue;}", 1),
    ("bordes por lado: pixel mixto tratado como vacio", KERNEL, "if(!all_out)return -2;", "if(!all_out)return -1;", 1),
    ("bordes por lado: lado equivocado", KERNEL, "if(all_in)return s;", "if(all_in)return (s+1)%4;", 1),
    ("estilos de borde (T4.4): el tramo pinta punteado, doble, groove, ridge, inset y outset como solidos", KERNEL,
     "           on=dash_columns(*draw.border,draw.dash,side,x,y,draw.displacement_x,draw.displacement_y);\n          else side=-2;",
     "           on=dash_columns(*draw.border,draw.dash,side,x,y,draw.displacement_x,draw.displacement_y);\n          else if(draw.border->sides[side].style==AETHER_BORDER_STYLE_DASHED) side=-2;", 1),
    ("bordes bajo recorte redondeado: el tramo ignora el recorte", KERNEL,
     "const Span inside=rounded(draw.clip)?clip_central_pixels(draw.clip,y,f):f;", "const Span inside=f;", 1),
    ("recortes anidados: la banda central solo mira el recorte propio", KERNEL,
     "for(const CurvedClip* k=&c;k&&some(within);k=k->outer)", "for(const CurvedClip* k=&c;k&&some(within);k=nullptr)", 1),
]

# Mutaciones que esta prueba no puede detectar, con su motivo. Se ejecutan igual
# para que se vea si dejan de serlo, pero no cuentan como vivas.
UNDETECTABLE = [
    ("trazo: hueco redondeado tratado como recto", KERNEL,
     "if(some(hole)&&draw.inner_radius>0)hole=central_pixels(draw.inner_original,draw.inner_radius,y,hole);", "", 1,
     "equivalente: el hueco es concentrico con el contorno (radio interior = radio exterior - grosor), asi que su banda central coincide con la del contorno, que ya recorto el tramo"),
    ("gradiente: esquinas propias tratadas como interior", KERNEL,
     "if(some(s)&&rounded(shape))s=clip_central_pixels(shape,y,s);", "", 1,
     "inalcanzable desde la lista publica: el motor emite los gradientes con radio 0 dentro de un recorte redondeado; hace falta una prueba interna del nucleo (tambien para las cajas de capa de opacidad)"),
]


def run(command, **kwargs):
    return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **kwargs)


def build_and_test(build):
    built = run(["cmake", "--build", str(build), "--target", TARGET])
    if built.returncode != 0:
        return "no compila", built.stdout[-400:]
    try:
        tested = run([str(build / TARGET)] + FONTS, timeout=600)
    except subprocess.TimeoutExpired:
        return "se cuelga", ""
    last = tested.stdout.strip().splitlines()[-1][:160] if tested.stdout.strip() else ""
    return ("pasa" if tested.returncode == 0 else "falla"), last


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    build = pathlib.Path(sys.argv[1]).resolve()
    only = sys.argv[2] if len(sys.argv) > 2 else ""
    originals = {name: (ROOT / name).read_text(encoding="utf-8") for name in (KERNEL, SHADOW)}
    state, detail = build_and_test(build)
    if state != "pasa":
        print(f"sin mutar, la prueba {state}: {detail}")
        return 1
    alive = []
    try:
        for name, file, before, after, expected in MUTATIONS:
            if only not in name:
                continue
            source = originals[file]
            if source.count(before) != expected:
                print(f"NO APLICABLE  {name} (el texto aparece {source.count(before)} veces, se esperaban {expected})")
                alive.append(name)
                continue
            (ROOT / file).write_text(source.replace(before, after), encoding="utf-8")
            state, detail = build_and_test(build)
            (ROOT / file).write_text(source, encoding="utf-8")
            if state == "pasa":
                alive.append(name)
            print(f"{'VIVA     ' if state == 'pasa' else 'DETECTADA'}  {name}  [{state}] {detail}", flush=True)
        for name, file, before, after, expected, why in UNDETECTABLE:
            if only not in name:
                continue
            source = originals[file]
            if source.count(before) != expected:
                print(f"NO APLICABLE  {name}")
                alive.append(name)
                continue
            (ROOT / file).write_text(source.replace(before, after), encoding="utf-8")
            state, detail = build_and_test(build)
            (ROOT / file).write_text(source, encoding="utf-8")
            print(f"{'NO DETECTABLE' if state == 'pasa' else 'DETECTADA'}  {name}  [{state}] {why}", flush=True)
    finally:
        for name, text in originals.items():
            (ROOT / name).write_text(text, encoding="utf-8")
        run(["cmake", "--build", str(build), "--target", TARGET])
    print(f"{len(alive)} mutaciones vivas o no aplicables" if alive else "todas las mutaciones detectadas")
    return 1 if alive else 0


if __name__ == "__main__":
    sys.exit(main())
