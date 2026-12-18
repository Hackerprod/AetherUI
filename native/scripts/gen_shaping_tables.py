#!/usr/bin/env python3
"""Genera las tablas Unicode del modelado OpenType propio (T7.1).

Uso:
    python -I gen_shaping_tables.py UCD_DIR > ../src/rendering/text/shaping/shaping_unicode.inc

UCD_DIR es la carpeta de la Unicode Character Database 15.1 (UnicodeData.txt,
DerivedNormalizationProps.txt y emoji/emoji-data.txt). El .inc versionado es la entrada de la
compilacion: Python NO hace falta para compilar el motor.

Tablas (ordenadas, sin solapes, deterministas, sin fechas):
  shaping_gc_runs        {inicio, categoria}: General_Category de todo el espacio de codigos como
                         tramos consecutivos (un tramo empieza donde cambia la categoria). Los codigos
                         sin asignar son Cn. La numeracion es la de la enumeracion GeneralCategory.
  shaping_ccc_ranges     {primero, ultimo, ccc}: Canonical_Combining_Class distinta de cero.
  shaping_decompositions {cp, a, b}: descomposicion canonica de un paso (b = 0 si es de un solo codigo).
                         Hangul se resuelve por algoritmo y no aparece.
  shaping_compositions   {a, b, ab}: pares de descomposicion canonica de dos codigos cuya composicion no
                         esta excluida (Full_Composition_Exclusion), ordenados por (a, b).
  shaping_ext_pict       {primero, ultimo}: Extended_Pictographic (para las secuencias ZWJ de emoji).
"""
import os
import sys

GC = ["Cc", "Cf", "Cn", "Co", "Cs", "Ll", "Lm", "Lo", "Lt", "Lu", "Mc", "Me", "Mn", "Nd", "Nl", "No",
      "Pc", "Pd", "Pe", "Pf", "Pi", "Po", "Ps", "Sc", "Sk", "Sm", "So", "Zl", "Zp", "Zs"]
GC_INDEX = {n: i for i, n in enumerate(GC)}
MAX_CP = 0x10FFFF


def ranges_of(path, prop):
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            fields = [x.strip() for x in line.split(";")]
            if fields[1] != prop:
                continue
            r = fields[0].split("..")
            a = int(r[0], 16)
            b = int(r[-1], 16)
            out.append((a, b))
    return out


def main():
    if len(sys.argv) != 2:
        sys.stderr.write(__doc__)
        return 2
    ucd = sys.argv[1]
    gc = [GC_INDEX["Cn"]] * (MAX_CP + 1)
    ccc = {}
    decomp = {}
    first = None
    with open(os.path.join(ucd, "UnicodeData.txt"), encoding="utf-8") as f:
        for line in f:
            p = line.rstrip("\n").split(";")
            cp = int(p[0], 16)
            name = p[1]
            cat = GC_INDEX[p[2]]
            if name.endswith(", First>"):
                first = cp
                continue
            if name.endswith(", Last>"):
                for c in range(first, cp + 1):
                    gc[c] = cat
                    if int(p[3]):
                        ccc[c] = int(p[3])
                first = None
                continue
            gc[cp] = cat
            if int(p[3]):
                ccc[cp] = int(p[3])
            if p[5] and not p[5].startswith("<"):
                parts = [int(x, 16) for x in p[5].split()]
                assert 1 <= len(parts) <= 2, line
                decomp[cp] = (parts[0], parts[1] if len(parts) == 2 else 0)

    fce = set()
    for a, b in ranges_of(os.path.join(ucd, "DerivedNormalizationProps.txt"), "Full_Composition_Exclusion"):
        fce.update(range(a, b + 1))
    comps = sorted((a, b, cp) for cp, (a, b) in decomp.items() if b and cp not in fce)
    pict = ranges_of(os.path.join(ucd, "emoji", "emoji-data.txt"), "Extended_Pictographic")
    pict.sort()
    merged = []
    for a, b in pict:
        if merged and merged[-1][1] + 1 >= a:
            merged[-1] = (merged[-1][0], max(merged[-1][1], b))
        else:
            merged.append((a, b))

    w = sys.stdout.write
    w("// Generado por native/scripts/gen_shaping_tables.py desde la UCD 15.1. No editar a mano.\n")
    w("// Tablas Unicode del modelado OpenType propio (T7.1).\n\n")
    runs = []
    for cp in range(MAX_CP + 1):
        if not runs or runs[-1][1] != gc[cp]:
            runs.append((cp, gc[cp]))
    w("inline constexpr GcRun shaping_gc_runs[] = {\n")
    for i in range(0, len(runs), 6):
        w(" " + "".join("{0x%X,%d}," % r for r in runs[i:i + 6]) + "\n")
    w("};\n\n")
    cr = []
    for cp in sorted(ccc):
        if cr and cr[-1][1] + 1 == cp and cr[-1][2] == ccc[cp]:
            cr[-1][1] = cp
        else:
            cr.append([cp, cp, ccc[cp]])
    w("inline constexpr CccRange shaping_ccc_ranges[] = {\n")
    for i in range(0, len(cr), 5):
        w(" " + "".join("{0x%X,0x%X,%d}," % tuple(r) for r in cr[i:i + 5]) + "\n")
    w("};\n\n")
    w("inline constexpr Decomposition shaping_decompositions[] = {\n")
    items = sorted(decomp.items())
    for i in range(0, len(items), 5):
        w(" " + "".join("{0x%X,0x%X,0x%X}," % (cp, a, b) for cp, (a, b) in items[i:i + 5]) + "\n")
    w("};\n\n")
    w("inline constexpr Composition shaping_compositions[] = {\n")
    for i in range(0, len(comps), 5):
        w(" " + "".join("{0x%X,0x%X,0x%X}," % c for c in comps[i:i + 5]) + "\n")
    w("};\n\n")
    w("inline constexpr CodeRange shaping_ext_pict[] = {\n")
    for i in range(0, len(merged), 6):
        w(" " + "".join("{0x%X,0x%X}," % r for r in merged[i:i + 6]) + "\n")
    w("};\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
