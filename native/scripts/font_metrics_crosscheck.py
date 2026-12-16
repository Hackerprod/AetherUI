"""Compara las metricas que lee el render propio (font_tables.h) con las de fontTools, campo a campo (T3.2).

No forma parte de la CI: sirve para comprobar familias que no estan en el repositorio. Necesita fontTools.

    python3 native/scripts/font_metrics_crosscheck.py <aether_font_tables_test> <fuente.ttf>...

Devuelve 1 si algun campo difiere. Una fuente que el lector rechaza se informa y no cuenta como diferencia si fontTools
tampoco la puede leer.
"""
import json
import subprocess
import sys

from fontTools.ttLib import TTFont


def expected(path):
    f = TTFont(path, lazy=True)
    head, hhea = f["head"], f["hhea"]
    out = {"units_per_em": head.unitsPerEm, "mac_style": head.macStyle,
           "hhea": [hhea.ascent, hhea.descent, hhea.lineGap], "caret": [hhea.caretSlopeRise, hhea.caretSlopeRun],
           "has_os2": int("OS/2" in f), "has_post": int("post" in f)}
    if "OS/2" in f:
        o = f["OS/2"]
        out.update({"os2_version": o.version, "weight": o.usWeightClass, "width": o.usWidthClass,
                    "fs_selection": o.fsSelection, "typo": [o.sTypoAscender, o.sTypoDescender, o.sTypoLineGap],
                    "win": [o.usWinAscent, o.usWinDescent],
                    "sub": [o.ySubscriptXSize, o.ySubscriptYSize, o.ySubscriptXOffset, o.ySubscriptYOffset],
                    "sup": [o.ySuperscriptXSize, o.ySuperscriptYSize, o.ySuperscriptXOffset, o.ySuperscriptYOffset],
                    "strike": [o.yStrikeoutSize, o.yStrikeoutPosition],
                    "x_height": o.sxHeight if o.version >= 2 and o.sxHeight > 0 else -1,
                    "cap_height": o.sCapHeight if o.version >= 2 and o.sCapHeight > 0 else -1})
    if "post" in f:
        p = f["post"]
        out.update({"underline": [p.underlinePosition, p.underlineThickness],
                    "italic_angle": round(p.italicAngle * 65536), "fixed_pitch": int(p.isFixedPitch != 0)})
    return out


def main():
    tool, fonts = sys.argv[1], sys.argv[2:]
    lines = subprocess.run([tool, "--dump", *fonts], check=True, capture_output=True, text=True).stdout.splitlines()
    bad = 0
    for line in lines:
        got = json.loads(line)
        path = got.pop("path")
        if "error" in got:
            print(f"{path}: el lector la rechaza (error {got['error']})")
            continue
        want = expected(path)
        diffs = [f"{k}: {got.get(k)} != {v}" for k, v in want.items() if got.get(k) != v]
        print(f"{path}: {'igual' if not diffs else '; '.join(diffs)} (linea {got['vertical']})")
        bad += bool(diffs)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
