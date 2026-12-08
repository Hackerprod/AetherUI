#!/usr/bin/env python3
"""Generate native/src/css/unicode_case_tables.inc (TT: full Unicode case mapping for CSS text-transform).

Usage:
    python -I gen_unicode_case_tables.py > ../src/css/unicode_case_tables.inc
    python -I gen_unicode_case_tables.py --verify [path-to-committed.inc]

Self-contained: NO Unicode Character Database files and no network. Everything is derived from CPython's own
`str.upper / str.lower / str.title` (full mappings: UnicodeData simple + unconditional SpecialCasing) and `unicodedata`
(both Unicode 15.1.0 in Python 3.13). The committed .inc is the build input; Python is NOT needed to build the engine.

Tables (all sorted, deterministic, no timestamps):
  upper_ranges / lower_ranges  {first,last,stride,delta}: single code point mappings; cp maps iff first<=cp<=last and
                               (cp-first)%stride==0 (stride 2 captures the alternating Latin Extended-A pairs).
  upper_special / lower_special {cp, n, out[3]}: unconditional multi code point mappings (SpecialCasing: sharp s => SS,
                               ligatures, U+0130 => i U+0307, ...). Checked BEFORE the ranges.
  title_override               {cp, n, out[3]}: every code point whose titlecase differs from its uppercase
                               (DZ digraphs, sharp s => Ss, ligatures => Fi, Greek iota-subscript forms ...).
  cased_ranges / ignorable_ranges  {first,last}: Unicode Cased and Case_Ignorable, for the context-sensitive Final_Sigma
                               rule (applied in code, Unicode 3.13). Cased is derived as Lowercase|Uppercase|Lt, and
                               Case_Ignorable by probing the Final_Sigma behaviour of str.lower().
`--verify` regenerates the tables, diffs them against the committed .inc, and cross-checks EVERY code point (except the
surrogates) of an independent re-implementation of the lookups against Python.
"""
import os
import sys
import unicodedata

assert sys.version_info >= (3, 13), "Python >= 3.13 required (unicodedata 15.1.0)"
assert unicodedata.unidata_version == "15.1.0", unicodedata.unidata_version

DEFAULT_INC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "css", "unicode_case_tables.inc")
SIGMA = "Σ"
FINAL_SIGMA = "ς"
FNV_OFFSET = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
MASK64 = (1 << 64) - 1


def code_points():
    for cp in range(0x110000):
        if 0xD800 <= cp <= 0xDFFF:
            continue
        yield cp


def build(fn):
    simple, special = {}, {}
    for cp in code_points():
        src = chr(cp)
        out = fn(src)
        if out == src:
            continue
        if len(out) == 1:
            simple[cp] = ord(out)
        else:
            assert len(out) <= 3, hex(cp)
            special[cp] = [ord(c) for c in out]
    return simple, special


def stride_runs(simple):
    runs = []
    for cp in sorted(simple):
        delta = simple[cp] - cp
        if runs:
            first, last, stride, d = runs[-1]
            if d == delta:
                if first == last and cp - last in (1, 2):
                    runs[-1] = (first, cp, cp - last, d)
                    continue
                if first != last and cp - last == stride:
                    runs[-1] = (first, cp, stride, d)
                    continue
        runs.append((cp, cp, 1, delta))
    return runs


def ranges(cps):
    out = []
    for cp in cps:
        if out and out[-1][1] + 1 == cp:
            out[-1][1] = cp
        else:
            out.append([cp, cp])
    return [tuple(r) for r in out]


def is_cased(cp):
    s = chr(cp)
    return s.islower() or s.isupper() or unicodedata.category(s) == "Lt"


def is_case_ignorable(cp):
    # Sigma preceded by 'A' + c is final if c is skipped (Case_Ignorable) OR c itself is a Cased letter; sigma preceded
    # by '1' + c is final only for a Cased c that is not skipped. So: Case_Ignorable = first and not second.
    s = chr(cp)
    return ("A" + s + SIGMA).lower()[-1] == FINAL_SIGMA and ("1" + s + SIGMA).lower()[-1] != FINAL_SIGMA


def derive():
    up_s, up_x = build(str.upper)
    lo_s, lo_x = build(str.lower)
    ti_s, ti_x = build(str.title)
    title = {}
    for cp in code_points():
        t = ti_s.get(cp, ti_x.get(cp, cp))
        u = up_s.get(cp, up_x.get(cp, cp))
        if isinstance(t, int):
            t = [t]
        if isinstance(u, int):
            u = [u]
        if t != u:
            title[cp] = t
    return {
        "upper_ranges": stride_runs(up_s), "upper_special": sorted(up_x.items()),
        "lower_ranges": stride_runs(lo_s), "lower_special": sorted(lo_x.items()),
        "title_override": sorted(title.items()),
        "cased_ranges": ranges([cp for cp in code_points() if is_cased(cp)]),
        "ignorable_ranges": ranges([cp for cp in code_points() if is_case_ignorable(cp)]),
    }


def fnv_update(h, value):
    h = ((h ^ (value & 0xFFFFFFFF)) * FNV_PRIME) & MASK64
    return h


def checksum(fn_upper, fn_lower, fn_title, fn_cased, fn_ignorable):
    """FNV-1a (64, over 32-bit words) of every mapping; the C++ table test recomputes it through the lookups."""
    h = FNV_OFFSET
    for cp in code_points():
        for fn in (fn_upper, fn_lower, fn_title):
            for c in fn(cp):
                h = fnv_update(h, c)
            h = fnv_update(h, 0xFFFFFFFF)
        h = fnv_update(h, (1 if fn_cased(cp) else 0) | (2 if fn_ignorable(cp) else 0))
    return h


def make_lookups(t):
    """Independent re-implementation of the lookup semantics used by unicode_case.h (for --verify and the checksum)."""
    def in_ranges(rows, cp):
        for first, last, stride, delta in rows:
            if first <= cp <= last and (cp - first) % stride == 0:
                return cp + delta
        return None

    up_x, lo_x, ti_x = dict(t["upper_special"]), dict(t["lower_special"]), dict(t["title_override"])
    up_idx, lo_idx = indexed(t["upper_ranges"]), indexed(t["lower_ranges"])

    def upper(cp):
        if cp in up_x:
            return list(up_x[cp])
        r = lookup_indexed(up_idx, cp)
        return [cp if r is None else r]

    def lower(cp):
        if cp in lo_x:
            return list(lo_x[cp])
        r = lookup_indexed(lo_idx, cp)
        return [cp if r is None else r]

    def title(cp):
        return list(ti_x[cp]) if cp in ti_x else upper(cp)

    cased = flags(t["cased_ranges"])
    ign = flags(t["ignorable_ranges"])
    return upper, lower, title, (lambda cp: cp in cased), (lambda cp: cp in ign)


def indexed(rows):
    out = {}
    for first, last, stride, delta in rows:
        for cp in range(first, last + 1, stride):
            out[cp] = cp + delta
    return out


def lookup_indexed(idx, cp):
    return idx.get(cp)


def flags(rows):
    out = set()
    for first, last in rows:
        out.update(range(first, last + 1))
    return out


def emit(t, digest):
    lines = []
    w = lines.append
    w("// Generated by native/scripts/gen_unicode_case_tables.py. Do not edit; regenerate with")
    w("//   python -I native/scripts/gen_unicode_case_tables.py > native/src/css/unicode_case_tables.inc")
    w("// and check with `--verify`.")
    w("//")
    w("// Provenance: Unicode 15.1.0 character data as exposed by CPython 3.13 (`unicodedata.unidata_version`, `str.upper`,")
    w("// `str.lower`, `str.title`, `str.islower/isupper`): UnicodeData.txt simple case mappings plus the unconditional")
    w("// entries of SpecialCasing.txt; Final_Sigma is applied in code. No external data files were used.")
    w("//")
    w("// Unicode data files and any related documentation are Copyright (c) Unicode, Inc., distributed under the Unicode")
    w("// License v3 (https://www.unicode.org/license.txt): permission is granted, free of charge, to use, copy, modify and")
    w("// distribute the data files and associated documentation (the \"Data Files\") and derived works, provided the above")
    w("// copyright notice and this permission notice appear in all copies and in associated documentation. THE DATA FILES")
    w("// ARE PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND.")
    w("")
    w("inline constexpr unsigned long long table_checksum = 0x%016XULL;" % digest)
    w("")
    for name in ("upper_ranges", "lower_ranges"):
        rows = t[name]
        w("inline constexpr range_row %s[] = {  // %d rows" % (name, len(rows)))
        for first, last, stride, delta in rows:
            w("    {0x%X, 0x%X, %d, %d}," % (first, last, stride, delta))
        w("};")
        w("")
    for name in ("upper_special", "lower_special", "title_override"):
        rows = t[name]
        w("inline constexpr multi_row %s[] = {  // %d rows" % (name, len(rows)))
        for cp, out in rows:
            padded = list(out) + [0] * (3 - len(out))
            w("    {0x%X, %d, {0x%X, 0x%X, 0x%X}}," % (cp, len(out), padded[0], padded[1], padded[2]))
        w("};")
        w("")
    for name in ("cased_ranges", "ignorable_ranges"):
        rows = t[name]
        w("inline constexpr span_row %s[] = {  // %d rows" % (name, len(rows)))
        for first, last in rows:
            w("    {0x%X, 0x%X}," % (first, last))
        w("};")
        w("")
    return "\n".join(lines)


def generate():
    t = derive()
    up, lo, ti, ca, ig = make_lookups(t)
    digest = checksum(up, lo, ti, ca, ig)
    return t, digest, emit(t, digest)


def verify(path):
    t, digest, text = generate()
    # 1. cross-check EVERY code point of the independent lookup against Python.
    up, lo, ti, ca, ig = make_lookups(t)
    bad = 0
    for cp in code_points():
        s = chr(cp)
        want = ([ord(c) for c in s.upper()], [ord(c) for c in s.lower()], [ord(c) for c in s.title()],
                is_cased(cp), is_case_ignorable(cp))
        got = (up(cp), lo(cp), ti(cp), ca(cp), ig(cp))
        if want != got:
            bad += 1
            if bad < 10:
                print("MISMATCH U+%04X: want %r got %r" % (cp, want, got))
    if bad:
        print("verify: %d code points differ from Python" % bad)
        return 1
    # 2. diff against the committed file (line ending agnostic).
    with open(path, "rb") as f:
        committed = f.read().replace(b"\r\n", b"\n")
    if committed != (text + "\n").encode("ascii"):
        print("verify: %s differs from the regenerated output" % path)
        return 1
    print("verify: OK (%d rows, checksum 0x%016X)" % (sum(len(v) for v in t.values()), digest))
    return 0


def main():
    if len(sys.argv) >= 2 and sys.argv[1] == "--verify":
        sys.exit(verify(sys.argv[2] if len(sys.argv) > 2 else DEFAULT_INC))
    _, _, text = generate()
    sys.stdout.buffer.write((text + "\n").encode("ascii"))


main()
