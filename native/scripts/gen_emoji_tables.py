#!/usr/bin/env python3
"""Genera native/src/rendering/text/emoji_tables.inc desde emoji-data.txt de la UCD.

Uso: python3 native/scripts/gen_emoji_tables.py <emoji-data.txt> <salida.inc>

Dos propiedades, como rangos [primero, ultimo] ordenados y fundidos:
  Emoji_Presentation    se pinta como emoji (en color) sin selector de variacion.
  Extended_Pictographic unidad de las secuencias con ZWJ (UAX #29, GB11).
"""
import re
import sys

def ranges(path, prop):
    out = []
    for line in open(path, encoding="utf-8"):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        cps, name = [x.strip() for x in line.split(";")]
        if name != prop:
            continue
        a, _, b = cps.partition("..")
        out.append((int(a, 16), int(b or a, 16)))
    out.sort()
    merged = []
    for a, b in out:
        if merged and a <= merged[-1][1] + 1:
            merged[-1] = (merged[-1][0], max(b, merged[-1][1]))
        else:
            merged.append((a, b))
    return merged

def main():
    src, dst = sys.argv[1], sys.argv[2]
    version = "?"
    for line in open(src, encoding="utf-8"):
        m = re.match(r"# Used with Emoji Version (\S+)", line)
        if m:
            version = m.group(1)
            break
    with open(dst, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"// Generado por native/scripts/gen_emoji_tables.py desde emoji-data.txt ({version}). No editar.\n")
        for prop, var in (("Emoji_Presentation", "emoji_presentation_ranges"),
                          ("Extended_Pictographic", "extended_pictographic_ranges")):
            rs = ranges(src, prop)
            f.write(f"inline constexpr EmojiRange {var}[] = {{\n")
            for i in range(0, len(rs), 6):
                f.write(" " + "".join(f"{{0x{a:X},0x{b:X}}}," for a, b in rs[i:i + 6]) + "\n")
            f.write("};\n")

if __name__ == "__main__":
    main()
