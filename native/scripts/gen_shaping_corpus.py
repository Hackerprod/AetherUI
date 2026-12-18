#!/usr/bin/env python3
"""Corpus de referencia del modelador OpenType propio (T7.1).

Genera casos de modelado (fuente, direccion, escritura, texto) y guarda la salida de un
modelador externo usado solo como oraculo (HarfBuzz por medio de uharfbuzz; no forma parte
del motor). La prueba native/tests/test_text_shaping.cpp lee el fichero y exige el mismo
resultado glifo a glifo: glifo, grupo, avance y desplazamiento en unidades de diseno.

Uso:
  python3 native/scripts/gen_shaping_corpus.py [--cases-per-font N] [--seed S] [salida]

Por defecto escribe native/tests/fixtures/shaping/corpus.txt. Con --cases-per-font mayor sirve
para pasadas largas locales (AETHER_SHAPING_CORPUS apunta la prueba a otro fichero).

Formato (una linea por caso, campos separados por tabuladores):
  fuente  direccion(L|R)  escritura(etiqueta OpenType)  caracteres(hex)  glifos
donde glifos es una lista separada por espacios de glifo,grupo,avance_x,avance_y,desp_x,desp_y
(los campos finales a cero se omiten; siempre quedan glifo, grupo y avance_x).
"""
import argparse
import os
import random
import sys

import uharfbuzz as hb

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS_DIR = os.path.join(HERE, "..", "tests", "fixtures", "fonts")
DEFAULT_OUT = os.path.join(HERE, "..", "tests", "fixtures", "shaping", "corpus.txt")

FONTS = [
    "DejaVuSans.ttf",
    "DejaVuSans-Bold.ttf",
    "aethertypo-400.ttf",
    "aethertypo-400i.ttf",
    "aethertypo-700.ttf",
    "aethertypo-legacy.ttf",
    "aetherfallback-400.ttf",
    "aethercomplex-400.ttf",
]


# Fuentes con ajuste por pares (GPOS o `kern`): reciben ademas todos los pares de letras.
PAIR_FONTS = {"DejaVuSans.ttf", "DejaVuSans-Bold.ttf", "aethertypo-400.ttf", "aethertypo-legacy.ttf", "aethercomplex-400.ttf"}


def rng_range(a, b):
    return list(range(a, b + 1))


LATIN = rng_range(0x41, 0x5A) + rng_range(0x61, 0x7A) + rng_range(0xC0, 0x24F) + rng_range(0x1E00, 0x1EFF)
GREEK = rng_range(0x370, 0x3FF) + rng_range(0x1F00, 0x1FFF)
CYRILLIC = rng_range(0x400, 0x52F)
DIGITS = rng_range(0x30, 0x39)
PUNCT = [ord(c) for c in " !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~"] + rng_range(0x2010, 0x2027) + rng_range(0x2030, 0x205E) + [0xA0, 0xAB, 0xBB, 0xBF, 0xA1]
SPACES = [0x20, 0xA0, 0x2000, 0x2001, 0x2002, 0x2003, 0x2004, 0x2005, 0x2006, 0x2007, 0x2008, 0x2009, 0x200A, 0x202F, 0x205F, 0x3000]
MARKS = rng_range(0x300, 0x36F) + rng_range(0x1AB0, 0x1ABE) + rng_range(0x1DC0, 0x1DFF) + rng_range(0x20D0, 0x20F0) + rng_range(0x483, 0x489)
IGNORABLES = [0xAD, 0x34F, 0x200B, 0x200C, 0x200D, 0x200E, 0x200F, 0x2060, 0x2061, 0x2062, 0x2063, 0x2064, 0xFEFF] + rng_range(0xFE00, 0xFE0F) + [0x180B, 0xE0020, 0xE0041, 0xE007F, 0x1D173]
SPECIAL = [0x2011, 0x2044, 0x2215, 0x1F1E6, 0x1F1E8, 0x1F3FB, 0x1F600, 0x2764, 0xFF9E, 0x0, 0x9, 0xA, 0xFFFD, 0x10FFFD, 0xE000]

# Escrituras complejas (T7.3). Solo caracteres de Unicode 15.1 o anteriores (las tablas del
# motor salen de ese UCD).
ARABIC = rng_range(0x621, 0x64A) + rng_range(0x66E, 0x66F) + rng_range(0x671, 0x6D3) + [0x6D5, 0x6EE, 0x6EF] + rng_range(0x6FA, 0x6FC) + rng_range(0x750, 0x77F)
ARABIC_MARKS = rng_range(0x64B, 0x65F) + [0x670] + rng_range(0x6D6, 0x6DC) + rng_range(0x6DF, 0x6E4) + [0x6E7, 0x6E8] + rng_range(0x6EA, 0x6ED) + [0x8D3, 0x8F3, 0x8CA, 0x8CB]
ARABIC_OTHER = [0x640, 0x60C, 0x61B, 0x61F, 0x6D4] + rng_range(0x660, 0x669) + rng_range(0x6F0, 0x6F9) + [0x200C, 0x200D, 0x34F, 0x200F, 0x200E]
SYRIAC = rng_range(0x710, 0x72F) + rng_range(0x74D, 0x74F)
SYRIAC_MARKS = rng_range(0x730, 0x74A)
HEBREW = rng_range(0x5D0, 0x5EA) + rng_range(0x5F0, 0x5F2) + [0xFB1D, 0xFB1F, 0xFB2A, 0xFB2B, 0xFB2E, 0xFB2F, 0xFB30, 0xFB31, 0xFB49, 0xFB4B]
HEBREW_MARKS = rng_range(0x591, 0x5BD) + [0x5BF, 0x5C1, 0x5C2, 0x5C4, 0x5C5, 0x5C7]
HEBREW_OTHER = [0x5BE, 0x5C0, 0x5C3, 0x5C6, 0x5F3, 0x5F4, 0x20AA]
THAI = rng_range(0xE01, 0xE30) + [0xE32, 0xE33] + rng_range(0xE40, 0xE46) + rng_range(0xE4F, 0xE5B)
THAI_MARKS = [0xE31] + rng_range(0xE34, 0xE3A) + rng_range(0xE47, 0xE4E)
LAO = [0xE81, 0xE82, 0xE84, 0xE87, 0xE88, 0xE8A, 0xE8D] + rng_range(0xE94, 0xE97) + rng_range(0xE99, 0xE9F) + [0xEA1, 0xEA2, 0xEA3, 0xEA5, 0xEA7, 0xEAA, 0xEAB, 0xEAD, 0xEAE, 0xEAF, 0xEB0, 0xEB2, 0xEB3, 0xEBD] + rng_range(0xEC0, 0xEC4) + [0xEC6] + rng_range(0xED0, 0xED9) + [0xEDC, 0xEDD]
LAO_MARKS = [0xEB1] + rng_range(0xEB4, 0xEBC) + rng_range(0xEC8, 0xECD)

SENTENCES = {
    "latn": [
        "AVATAR WAVE To Ty Yo LT Fa P. V. Wa ffi ffl fi fl ff",
        "office affluent shuffle waffle efficient fjord",
        "L’été à Zürich, naïve façade, coöperate, Øresund",
        "Dvořák Łódź Şişli Ğ İstanbul Ægir œuvre ĳ ǅ ǈ ǋ",
        "Quizdeltagerne spiste jordbær med fløde, mens cirkusklovnen Wolther spillede på xylofon.",
        "Příliš žluťoučký kůň úpěl ďábelské ódy.",
        "Ŧ ŧ Ŋ ŋ ı ȷ ŉ ſ ẞ ß Ʒ ǯ",
        "1/2 3⁄4 12⁄345 ½ ¼ 0⁄0 7⁄ ⁄7",
        "x\u0302\u0301 a\u0323\u0302 e\u0300\u0301\u0302 q\u0307\u0323 n\u0303\u0304",
        "A\u030A Å e\u0301 é i\u0308 ï o\u0328\u0304 ǭ u\u031B\u0309 ử",
        "tab\tnew\nline soft\u00ADhyphen no\u2011break zero\u200Bwidth",
        "word\u200Cbreak word\u200Djoin \u2060joiner \uFEFFbom",
        "a\uFE00 b\uFE01 \u2764\uFE0F \u2764\uFE0E 0\uFE0F",
        "«Bonjour» ‹oui› „Hallo“ “quote” ‘single’ … — – ‐ ‑ ‒",
        "WAW AWA YAY VAV TAT FAF LYL PAP",
    ],
    "grek": [
        "Ξεσκεπάζω την ψυχοφθόρα βδελυγμία.",
        "Γαζέες καὶ μυρτιὲς δὲν θὰ βρῶ πιὰ στὸ χρυσαφὶ ξέφωτο",
        "ἄλφα ᾄδω ὦ ᾠ ᾧ ῥ ῤ ΐ ΰ ϊ ϋ",
        "α\u0313\u0301 ε\u0314\u0342 ω\u0345\u0313 Α\u0301 ι\u0308\u0301",
        "ΑΥΤΟ ΤΑΥΤΟ ΓΑΛΑ ΛΑΓΟΣ ΑΓΑΠΗ",
    ],
    "cyrl": [
        "Съешь же ещё этих мягких французьких булок да выпей чаю.",
        "Чуєш їх, доцю, га? Кумедна ж ти, прощайся без ґольфів!",
        "Ѓ ѓ Ќ ќ Ї ї Ў ў Ӑ ӑ Ӓ ӓ Ә ә Ӛ ӛ",
        "и\u0306 й е\u0308 ё а\u0301 о\u0301\u0300 у\u0304",
        "ГА ГЬ ТА ТЬ УА ЛА ЯА ФА",
    ],
    "arab": [
        "السلام عليكم ورحمة الله",
        "بِسْمِ ٱللَّٰهِ ٱلرَّحْمَٰنِ ٱلرَّحِيمِ",
        "لا إله إلا الله لأ لإ لآ",
        "مرحبا بالعالم 123 ١٢٣ ۴۵۶",
        "ـبـ ـلـ بـ ـب ب ـ ه ـهـ",
        "كتاب\u200cخانه می\u200cخواهم ب\u200dب \u200dب ب\u200d",
        "پ چ ژ گ ک ی ۀ ے ڈ ٹ ڑ ں",
        "\u0627\u0654\u064E \u0627\u064E\u0654 \u0628\u0655\u0650 \u0628\u0650\u0655 \u0648\u0654",
        "\u0628\u0651\u064E\u0670 \u0644\u0652\u0627 \u0646\u06DC\u0652 \u0633\u06E3\u0650",
        "أَ إِ آ ؤ ئ ة ى ﻻ",
    ],
    "syrc": [
        "ܐܒܓܕ ܫܠܡܐ ܡܪܝܐ",
        "ܐ ܒܐ ܕܐ ܪܐ ܐܐ ܒܐܐ ܕܪܐ",
        "ܡܫܝܚܐ ܐܠܗܐ ܥܠܡܐ",
        "ܒ\u0730ܪ\u0741ܐ ܟ\u0733ܠ",
    ],
    "hebr": [
        "שָׁלוֹם עוֹלָם",
        "בְּרֵאשִׁית בָּרָא אֱלֹהִים אֵת הַשָּׁמַיִם",
        "\u05D1\u05B7\u05B0\u05BD \u05D1\u05B8\u05B4\u05BD \u05D1\u05B7\u05B0\u0591 \u05D1\u05B8\u05BD\u05B0",
        "\u05D9\u05B4 \u05D0\u05B7 \u05D0\u05B8 \u05D5\u05B9 \u05D1\u05BC \u05E9\u05C1 \u05E9\u05C2 \u05E9\u05BC\u05C1 \u05E9\u05C1\u05BC",
        "\u05F2\u05B7 \u05D1\u05BF \u05DB\u05BF \u05E4\u05BF \u05D7\u05BC \u05DD\u05BC \u05DA\u05BC",
        "עִבְרִית (123) ₪ 4.5 ״א״ ׳",
    ],
    "thai": [
        "สวัสดีครับ ภาษาไทย",
        "น้ำ ทำ กำ ดำ",
        "\u0E14\u0E4B\u0E33 \u0E14\u0E48\u0E33 \u0E14\u0E34\u0E49\u0E33 \u0E33 \u0E01\u0E33\u0E33",
        "กิ่ง ปู่ ฟ้า ญู ฐุ ปั้น ปั่น",
        "\u0E01\u0E38\u0E3A \u0E01\u0E3A\u0E38 \u0E01\u0E4D\u0E48 \u0E01\u0E48\u0E4D",
    ],
    "lao ": [
        "ສະບາຍດີ ພາສາລາວ",
        "ນ້ຳ ຄຳ ກຳ ດ່ຳ ດ້ຳ",
        "\u0E81\u0EB4\u0EC9\u0EB3 \u0EB3",
    ],
}

SCRIPT_POOLS = {
    "latn": LATIN,
    "grek": GREEK,
    "cyrl": CYRILLIC,
}

# Escrituras complejas: letras, marcas propias y otros caracteres de la escritura.
COMPLEX_POOLS = {
    "arab": (ARABIC, ARABIC_MARKS, ARABIC_OTHER),
    "syrc": (SYRIAC, SYRIAC_MARKS + ARABIC_MARKS[:11], [0x700, 0x701, 0x70F, 0x640, 0x200C, 0x200D]),
    "hebr": (HEBREW, HEBREW_MARKS, HEBREW_OTHER),
    "thai": (THAI, THAI_MARKS, rng_range(0xE50, 0xE59) + [0x200B]),
    "lao ": (LAO, LAO_MARKS, rng_range(0xED0, 0xED9)),
}

HB_SCRIPTS = {"latn": "Latn", "grek": "Grek", "cyrl": "Cyrl", "arab": "Arab", "syrc": "Syrc", "hebr": "Hebr",
              "thai": "Thai", "lao ": "Laoo"}
RTL_SCRIPTS = {"arab", "syrc", "hebr"}


def shape(font, direction, script, cps):
    buf = hb.Buffer()
    buf.add_codepoints(cps)
    buf.direction = "ltr" if direction == "L" else "rtl"
    buf.script = HB_SCRIPTS[script]
    hb.shape(font, buf, {})
    out = []
    for info, pos in zip(buf.glyph_infos, buf.glyph_positions):
        fields = [info.codepoint, info.cluster, pos.x_advance, pos.y_advance, pos.x_offset, pos.y_offset]
        while len(fields) > 3 and fields[-1] == 0:
            fields.pop()
        out.append(",".join(str(v) for v in fields))
    return " ".join(out)


def random_text(r, script):
    pool = SCRIPT_POOLS[script]
    n = r.randint(1, 14)
    cps = []
    for _ in range(n):
        k = r.random()
        if k < 0.50:
            cps.append(r.choice(pool))
        elif k < 0.62:
            cps.append(r.choice(MARKS))
        elif k < 0.70:
            cps.append(r.choice(SPACES))
        elif k < 0.78:
            cps.append(r.choice(PUNCT))
        elif k < 0.84:
            cps.append(r.choice(DIGITS))
        elif k < 0.90:
            cps.append(r.choice(IGNORABLES))
        elif k < 0.94:
            cps.append(r.choice(SPECIAL))
        else:
            cps.append(r.choice(LATIN + GREEK + CYRILLIC))
    return cps


def complex_text(r, script):
    letters, marks, other = COMPLEX_POOLS[script]
    n = r.randint(1, 16)
    cps = []
    for _ in range(n):
        k = r.random()
        if k < 0.55:
            cps.append(r.choice(letters))
        elif k < 0.75:
            cps.append(r.choice(marks))
        elif k < 0.83:
            cps.append(r.choice(other))
        elif k < 0.89:
            cps.append(0x20)
        elif k < 0.93:
            cps.append(r.choice(IGNORABLES))
        elif k < 0.96:
            cps.append(r.choice(MARKS))
        else:
            cps.append(r.choice(LATIN + DIGITS + PUNCT))
    return cps


def pair_texts(script):
    """Pares de letras basicas: cubren el ajuste por pares y por clases."""
    if script == "latn":
        letters = [chr(c) for c in range(0x41, 0x5B)] + [chr(c) for c in range(0x61, 0x7B)] + list(".,-'\"")
    elif script == "arab":
        letters = [chr(c) for c in range(0x621, 0x64B)] + [chr(c) for c in (0x67E, 0x686, 0x698, 0x6A9, 0x6AF, 0x6CC, 0x640)]
    elif script == "hebr":
        letters = [chr(c) for c in range(0x5D0, 0x5EB)]
    elif script in ("thai", "lao ", "syrc"):
        letters = [chr(c) for c in COMPLEX_POOLS[script][0][:40]]
    elif script == "grek":
        letters = [chr(c) for c in range(0x391, 0x3AA) if c != 0x3A2] + [chr(c) for c in range(0x3B1, 0x3CA)]
    else:
        letters = [chr(c) for c in range(0x410, 0x450)]
    texts = []
    # Un texto por letra inicial con todas las segundas: grupos de 3 caracteres separados por
    # nada (letra inicial repetida) para que cada par aparezca con contexto real.
    for a in letters:
        texts.append("".join(a + b for b in letters))
    return texts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out", nargs="?", default=DEFAULT_OUT)
    ap.add_argument("--cases-per-font", type=int, default=200)
    ap.add_argument("--seed", type=int, default=7121)
    ap.add_argument("--fonts-dir", default=FONTS_DIR, help="carpeta de las fuentes (pasadas locales con otras fuentes)")
    ap.add_argument("--font", action="append", default=None, help="fuente a usar (se repite); por defecto las del repositorio")
    args = ap.parse_args()

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    lines = [
        "# Corpus de modelado T7.1 generado por native/scripts/gen_shaping_corpus.py",
        "# Oraculo externo: HarfBuzz %s (uharfbuzz %s), solo para generar este fichero." % (hb.version_string(), hb.__version__),
        "# fuente\tdireccion\tescritura\tcaracteres\tglifo,grupo,avance_x,avance_y,desp_x,desp_y ...",
    ]
    for name in args.font or FONTS:
        path = os.path.join(args.fonts_dir, name)
        with open(path, "rb") as f:
            data = f.read()
        face = hb.Face(data)
        font = hb.Font(face)
        r = random.Random("%d:%s" % (args.seed, name))
        cases = []
        for script in SCRIPT_POOLS:
            for s in SENTENCES[script]:
                cases.append(("L", script, [ord(c) for c in s]))
                cases.append(("R", script, [ord(c) for c in s]))
            if name in PAIR_FONTS:
                for t in pair_texts(script):
                    cases.append(("L", script, [ord(c) for c in t]))
        # Cada marca combinatoria sobre varias bases y en pareja con otra.
        for m in MARKS:
            base = r.choice([0x61, 0x65, 0x6F, 0x41, 0x69, 0x3B1, 0x430, 0x75])
            other = r.choice(MARKS)
            cases.append(("L", "latn", [base, m, other, 0x20, 0x69, m]))
        for i in range(args.cases_per_font):
            script = r.choice(list(SCRIPT_POOLS))
            direction = "R" if r.random() < 0.15 else "L"
            cases.append((direction, script, random_text(r, script)))
        # Escrituras complejas, solo en fuentes que tienen glifos de la escritura.
        cmap = set(face.unicodes)
        for script, (letters, marks, other) in COMPLEX_POOLS.items():
            if sum(1 for c in letters if c in cmap) < 8:
                continue
            native = "R" if script in RTL_SCRIPTS else "L"
            other_dir = "L" if native == "R" else "R"
            for s in SENTENCES[script]:
                cases.append((native, script, [ord(c) for c in s]))
                cases.append((other_dir, script, [ord(c) for c in s]))
            if name in PAIR_FONTS:
                for t in pair_texts(script):
                    cases.append((native, script, [ord(c) for c in t]))
            for i in range(args.cases_per_font):
                direction = native if r.random() < 0.85 else other_dir
                cases.append((direction, script, complex_text(r, script)))
        for direction, script, cps in cases:
            glyphs = shape(font, direction, script, cps)
            lines.append("%s\t%s\t%s\t%s\t%s" % (name, direction, script, " ".join("%X" % c for c in cps), glyphs))
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("%d casos en %s" % (len(lines) - 3, args.out), file=sys.stderr)


if __name__ == "__main__":
    main()
