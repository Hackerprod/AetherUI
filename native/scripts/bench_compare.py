#!/usr/bin/env python3
"""Compara dos salidas de aether_native_surface_render_benchmark.

Uso: python3 native/scripts/bench_compare.py A.json B.json [--limite 5]

Imprime, por escena y tamano, el P50 de cada archivo y su diferencia relativa.
Devuelve 1 si alguna medida comparable difiere mas que el limite (en %), de modo
que sirve tanto para comprobar la repetibilidad de dos pasadas del mismo binario
como para ver el efecto de un cambio. Una medida no es comparable cuando una de
las dos partes no pinto la escena o no lleno el cuadro: se indica y no cuenta.
"""
import json
import sys


def load(path):
    with open(path, encoding="utf-8") as handle:
        data = json.load(handle)
    return data, {(r["escena"], r["tamano"]): r for r in data["resultados"]}


def main(argv):
    limit = 5.0
    paths = []
    i = 1
    while i < len(argv):
        if argv[i] == "--limite":
            limit = float(argv[i + 1])
            i += 2
        else:
            paths.append(argv[i])
            i += 1
    if len(paths) != 2:
        print(__doc__)
        return 2
    (a_meta, a), (b_meta, b) = load(paths[0]), load(paths[1])
    print(f"A: {paths[0]} ({a_meta['commit']}, {a_meta['ruta']})")
    print(f"B: {paths[1]} ({b_meta['commit']}, {b_meta['ruta']})")
    print(f"{'escena':<10}{'tamano':<7}{'P50 A ms':>10}{'P50 B ms':>10}{'dif %':>8}{'A/B':>8}  nota")
    worst = 0.0
    over = 0
    for key in a:
        ra, rb = a[key], b.get(key)
        if rb is None or ra["estado"] != "ok" or rb["estado"] != "ok":
            state = ra["estado"] if ra["estado"] != "ok" else (rb["estado"] if rb else "ausente")
            print(f"{key[0]:<10}{key[1]:<7}{'-':>10}{'-':>10}{'-':>8}{'-':>8}  no comparable: {state[:40]}")
            continue
        pa, pb = ra["p50_ms"], rb["p50_ms"]
        diff = abs(pa - pb) / min(pa, pb) * 100.0 if min(pa, pb) > 0 else 0.0
        notes = []
        comparable = True
        if not (ra.get("llena_el_cuadro", True) and rb.get("llena_el_cuadro", True)):
            notes.append("no comparable: una parte no llena el cuadro")
            comparable = False
        elif ra["suma_control"] != rb["suma_control"]:
            notes.append("imagen distinta")
        if comparable:
            worst = max(worst, diff)
            if diff > limit:
                over += 1
                notes.append(f"supera el {limit:g} %")
        print(f"{key[0]:<10}{key[1]:<7}{pa:>10.3f}{pb:>10.3f}{diff:>8.1f}{pa / pb:>8.2f}  {'; '.join(notes)}")
    print(f"peor diferencia comparable: {worst:.1f} %; medidas por encima del {limit:g} %: {over}")
    return 1 if over else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
