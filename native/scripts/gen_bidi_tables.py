#!/usr/bin/env python3
"""Genera las tablas del algoritmo bidireccional (UAX #9, T7.2) y el subconjunto de pruebas.

Uso:
    python -I gen_bidi_tables.py UCD_DIR > ../src/rendering/text/bidi/bidi_tables.inc
    python -I gen_bidi_tables.py UCD_DIR --fixtures ../tests/fixtures/bidi

UCD_DIR es la carpeta de la Unicode Character Database 15.1 (UnicodeData.txt, BidiBrackets.txt,
BidiMirroring.txt, extracted/DerivedBidiClass.txt y, para --fixtures, BidiTest.txt y BidiCharacterTest.txt).
El .inc versionado es la entrada de la compilacion: Python NO hace falta para compilar el motor.

Tablas (ordenadas, sin solapes, deterministas, sin fechas):
  bidi_class_ranges   {first, last, clase}: Bidi_Class de TODO el espacio de codigos. Se parte de los valores
                      por defecto (@missing de DerivedBidiClass.txt: L en general, R/AL/ET en los bloques que
                      dice la cabecera) y encima los valores explicitos del fichero. Se comprueba contra el campo 4
                      de UnicodeData.txt para todo codigo asignado. Los tramos con clase L no se emiten: L es lo
                      que devuelve la busqueda cuando no encuentra tramo.
  bidi_bracket_table  {cp, pareja, tipo}: Bidi_Paired_Bracket y Bidi_Paired_Bracket_Type (o/c) de BidiBrackets.txt.
  bidi_bracket_canon  {cp, equivalente}: parentesis con descomposicion canonica de un solo codigo (U+2329 -> U+3008,
                      U+232A -> U+3009), que BD16 obliga a tratar como iguales al emparejar.
  bidi_mirror_table   {cp, espejo}: Bidi_Mirroring_Glyph de BidiMirroring.txt (ayuda para L4).

--fixtures escribe un subconjunto determinista (1 de cada N casos) de BidiTest.txt y BidiCharacterTest.txt para la
bateria (native/tests/fixtures/bidi). Los ficheros oficiales completos no se versionan.
"""
import os
import sys

CLASS_NAMES = {
    "Left_To_Right": "L", "Right_To_Left": "R", "Arabic_Letter": "AL", "European_Number": "EN",
    "European_Separator": "ES", "European_Terminator": "ET", "Arabic_Number": "AN", "Common_Separator": "CS",
    "Nonspacing_Mark": "NSM", "Boundary_Neutral": "BN", "Paragraph_Separator": "B", "Segment_Separator": "S",
    "White_Space": "WS", "Other_Neutral": "ON", "Left_To_Right_Embedding": "LRE",
    "Left_To_Right_Override": "LRO", "Right_To_Left_Embedding": "RLE", "Right_To_Left_Override": "RLO",
    "Pop_Directional_Format": "PDF", "Left_To_Right_Isolate": "LRI", "Right_To_Left_Isolate": "RLI",
    "First_Strong_Isolate": "FSI", "Pop_Directional_Isolate": "PDI",
}
SHORT = set(CLASS_NAMES.values())
MAX_CP = 0x10FFFF

# Paso del subconjunto: 1 de cada N lineas de datos (deterministas). Con estos pasos cada fichero queda por debajo de 180 KB.
BIDITEST_STEP = 50
BIDICHARTEST_STEP = 45


def data_lines(path):
    for raw in open(path, encoding="utf-8"):
        line = raw.split("#", 1)[0].strip()
        if line:
            yield line


def parse_range(text):
    lo, _, hi = text.strip().partition("..")
    lo = int(lo, 16)
    return lo, (int(hi, 16) if hi else lo)


def bidi_classes(ucd):
    path = os.path.join(ucd, "extracted", "DerivedBidiClass.txt")
    cls = bytearray(b"\x00" * (MAX_CP + 1))
    names = sorted(SHORT)
    index = {n: i for i, n in enumerate(names)}
    # Valores por defecto: las lineas @missing en orden (la primera cubre todo el espacio con L).
    for raw in open(path, encoding="utf-8"):
        if raw.startswith("# @missing:"):
            rng, val = raw[len("# @missing:"):].split(";")
            lo, hi = parse_range(rng)
            val = CLASS_NAMES[val.strip()]
            for cp in range(lo, hi + 1):
                cls[cp] = index[val]
    for line in data_lines(path):
        rng, val = line.split(";")[:2]
        lo, hi = parse_range(rng)
        val = val.strip()
        assert val in SHORT, val
        for cp in range(lo, hi + 1):
            cls[cp] = index[val]
    # Comprobacion cruzada con UnicodeData.txt (codigos asignados, incluidos los tramos First/Last).
    pending = None
    for line in data_lines(os.path.join(ucd, "UnicodeData.txt")):
        f = line.split(";")
        cp = int(f[0], 16)
        if f[1].endswith(", First>"):
            pending = cp
            continue
        lo = pending if f[1].endswith(", Last>") else cp
        pending = None
        for c in range(lo, cp + 1):
            assert names[cls[c]] == f[4], (hex(c), names[cls[c]], f[4])
    return [names[c] for c in cls]


def ranges_of(values):
    out = []
    start = 0
    for cp in range(1, MAX_CP + 2):
        if cp > MAX_CP or values[cp] != values[start]:
            out.append((start, cp - 1, values[start]))
            start = cp
    return out


def canonical_singletons(ucd):
    out = {}
    for line in data_lines(os.path.join(ucd, "UnicodeData.txt")):
        f = line.split(";")
        dec = f[5].strip()
        if dec and not dec.startswith("<") and len(dec.split()) == 1:
            out[int(f[0], 16)] = int(dec, 16)
    return out


def write_tables(ucd, out):
    classes = bidi_classes(ucd)
    rng = [r for r in ranges_of(classes) if r[2] != "L"]
    brackets = []
    for line in data_lines(os.path.join(ucd, "BidiBrackets.txt")):
        cp, pair, kind = [p.strip() for p in line.split(";")[:3]]
        assert kind in ("o", "c")
        brackets.append((int(cp, 16), int(pair, 16), kind))
    brackets.sort()
    singles = canonical_singletons(ucd)
    canon = sorted((cp, singles[cp]) for cp, _, _ in brackets if cp in singles)
    for cp, eq in canon:
        assert any(b[0] == eq for b in brackets), hex(cp)
    mirrors = []
    for line in data_lines(os.path.join(ucd, "BidiMirroring.txt")):
        cp, mir = [p.strip() for p in line.split(";")[:2]]
        mirrors.append((int(cp, 16), int(mir, 16)))
    mirrors.sort()
    assert len({m[0] for m in mirrors}) == len(mirrors)

    w = out.write
    w("// Generado por native/scripts/gen_bidi_tables.py a partir de la Unicode Character Database 15.1\n")
    w("// (extracted/DerivedBidiClass.txt comprobado contra UnicodeData.txt, BidiBrackets.txt, BidiMirroring.txt).\n")
    w("// No editar. Todas las tablas ordenadas y sin solapes. Ver native/THIRD_PARTY_UNICODE.txt.\n\n")
    w("// Bidi_Class: {first, last, clase}. Lo que no cae en ningun tramo es L.\n")
    w("inline constexpr class_range bidi_class_ranges[] = {\n")
    for lo, hi, c in rng:
        w("    {0x%X, 0x%X, bidi_class::%s},\n" % (lo, hi, c))
    w("};\n\n")
    w("// Bidi_Paired_Bracket y Bidi_Paired_Bracket_Type: {cp, pareja, tipo}.\n")
    w("inline constexpr bracket_entry bidi_bracket_table[] = {\n")
    for cp, pair, kind in brackets:
        w("    {0x%04X, 0x%04X, bracket_type::%s},\n" % (cp, pair, "open" if kind == "o" else "close"))
    w("};\n\n")
    w("// Equivalentes canonicos de un solo codigo entre parentesis (BD16).\n")
    w("inline constexpr mirror_entry bidi_bracket_canon[] = {\n")
    for cp, eq in canon:
        w("    {0x%04X, 0x%04X},\n" % (cp, eq))
    w("};\n\n")
    w("// Bidi_Mirroring_Glyph: {cp, espejo}.\n")
    w("inline constexpr mirror_entry bidi_mirror_table[] = {\n")
    for cp, mir in mirrors:
        w("    {0x%04X, 0x%04X},\n" % (cp, mir))
    w("};\n")


def write_fixtures(ucd, outdir):
    os.makedirs(outdir, exist_ok=True)
    # BidiTest: se conservan las lineas @Levels/@Reorder vigentes para cada caso elegido.
    src = os.path.join(ucd, "BidiTest.txt")
    with open(os.path.join(outdir, "BidiTest-subset.txt"), "w", encoding="utf-8", newline="\n") as out:
        out.write("# Subconjunto determinista de BidiTest-15.1.0.txt (Unicode, Inc.): 1 de cada %d lineas de datos.\n"
                  % BIDITEST_STEP)
        out.write("# Generado por native/scripts/gen_bidi_tables.py --fixtures. Ver native/THIRD_PARTY_UNICODE.txt.\n")
        levels = reorder = None
        written_levels = written_reorder = None
        count = 0
        for line in data_lines(src):
            if line.startswith("@Levels:"):
                levels = line
                continue
            if line.startswith("@Reorder:"):
                reorder = line
                continue
            if line.startswith("@"):
                continue
            count += 1
            if (count - 1) % BIDITEST_STEP:
                continue
            if levels != written_levels:
                out.write(levels + "\n")
                written_levels = levels
            if reorder != written_reorder:
                out.write(reorder + "\n")
                written_reorder = reorder
            out.write(line + "\n")
    src = os.path.join(ucd, "BidiCharacterTest.txt")
    with open(os.path.join(outdir, "BidiCharacterTest-subset.txt"), "w", encoding="utf-8", newline="\n") as out:
        out.write("# Subconjunto determinista de BidiCharacterTest-15.1.0.txt (Unicode, Inc.): 1 de cada %d lineas.\n"
                  % BIDICHARTEST_STEP)
        out.write("# Generado por native/scripts/gen_bidi_tables.py --fixtures. Ver native/THIRD_PARTY_UNICODE.txt.\n")
        for count, line in enumerate(data_lines(src)):
            if count % BIDICHARTEST_STEP == 0:
                out.write(line + "\n")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    ucd = sys.argv[1]
    if len(sys.argv) >= 4 and sys.argv[2] == "--fixtures":
        write_fixtures(ucd, sys.argv[3])
    else:
        write_tables(ucd, sys.stdout)


main()
