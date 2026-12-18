#!/usr/bin/env python3
"""Cuenta las instrucciones por cuadro del benchmark del render propio.

El tiempo de reloj varía mucho en máquinas compartidas; las instrucciones
ejecutadas no. Este script ejecuta el benchmark bajo callgrind (valgrind) dos
veces por escena, con N y con 3N cuadros, y toma la diferencia dividida por 2N:
así se quitan la carga de fuentes, el primer cuadro y el calentamiento, y queda
el coste de un cuadro de régimen.

Uso:
  bench_instructions.py BENCH_A [BENCH_B] --fonts DIR [--scenes a,b] [--size 1080p] [--frames 10]

Con dos ejecutables compara A (base) con B y da la diferencia en porcentaje.
No sustituye a la medida de tiempo: no ve fallos de caché ni coste de memoria.
Es una herramienta de desarrollo; el render no depende de valgrind.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

SCENES = ["planos", "sombras", "interfaz", "panel", "texto"]


def totals(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("totals:") or line.startswith("summary:"):
                return int(line.split()[1])
    raise RuntimeError(f"{path}: callgrind no dejó total")


def run(bench, fonts, scene, size, frames, tmp):
    out = os.path.join(tmp, f"cg.{os.getpid()}.{scene}.{frames}")
    cmd = ["valgrind", "--tool=callgrind", f"--callgrind-out-file={out}", bench,
           os.path.join(fonts, "DejaVuSans.ttf"), os.path.join(fonts, "DejaVuSans-Bold.ttf"),
           "--frames", str(frames), "--warmup", "2", "--scene", scene, "--size", size]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    value = totals(out)
    os.remove(out)
    return value


def per_frame(bench, fonts, scene, size, frames, tmp):
    low = run(bench, fonts, scene, size, frames, tmp)
    high = run(bench, fonts, scene, size, 3 * frames, tmp)
    return (high - low) / (2 * frames)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("bench", nargs="+", help="uno o dos ejecutables aether_native_surface_render_benchmark")
    p.add_argument("--fonts", required=True, help="carpeta con DejaVuSans.ttf y DejaVuSans-Bold.ttf")
    p.add_argument("--scenes", default=",".join(SCENES))
    p.add_argument("--size", default="1080p")
    p.add_argument("--frames", type=int, default=10)
    a = p.parse_args()
    if len(a.bench) > 2:
        p.error("como mucho dos ejecutables")
    if not shutil.which("valgrind"):
        sys.exit("falta valgrind")
    with tempfile.TemporaryDirectory() as tmp:
        print("escena\t" + "\t".join(f"instr/cuadro {i + 1}" for i in range(len(a.bench))) + ("\tdiferencia" if len(a.bench) == 2 else ""))
        for scene in a.scenes.split(","):
            values = [per_frame(b, a.fonts, scene, a.size, a.frames, tmp) for b in a.bench]
            row = f"{scene}\t" + "\t".join(f"{v:,.0f}" for v in values)
            if len(values) == 2:
                row += f"\t{100 * (values[1] - values[0]) / values[0]:+.2f} %"
            print(row, flush=True)


if __name__ == "__main__":
    main()
