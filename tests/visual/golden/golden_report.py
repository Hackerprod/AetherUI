"""GOLDEN-01 reports: per case JSON (written by run_golden), summary.json, summary.md, baseline tracking."""
from __future__ import annotations

import json
from collections import Counter, defaultdict
from pathlib import Path

REGRESSION_POINTS = 0.5


def _top_shot(r: dict):
    return next((s for s in r.get("pixels") or [] if s.get("shot") == "top" and "close_pct" in s), None)


def rates(r: dict) -> dict | None:
    top = _top_shot(r)
    if r.get("status") != "ok":
        return {"close_pct": top["close_pct"]} if top else None
    out = {"matched_pct": r["structure"]["matched_pct"], "geo_abs": r["geometry"]["abs_pct"], "geo_rel": r["geometry"]["rel_pct"],
           "text": r["text"]["pct"], "style": r["style"]["all_props_pct"]}
    if top:
        out["close_pct"] = top["close_pct"]
    return out


def case_line(r: dict) -> str:
    st = r.get("status")
    if st != "ok":
        top = _top_shot(r)
        px = f" close={top['close_pct']}" if top else ""
        return f"{st.upper():9} {r['key']}{px} {str(r.get('detail', ''))[:160]}"
    g, s = r["geometry"], r["style"]
    px = _top_shot(r)
    return (f"OK        {r['key']}  struct={'ok' if r['structure']['ok'] else 'MISMATCH(%s%%)' % r['structure']['matched_pct']} "
            f"geo_abs={g['abs_pct']} geo_rel={g['rel_pct']} text={r['text']['pct']} style={s['all_props_pct']} "
            f"close={px['close_pct'] if px else '-'} ssim={px['ssim'] if px else '-'} [{r.get('seconds')}s]")


def _mean(xs):
    xs = [x for x in xs if x is not None]
    return round(sum(xs) / len(xs), 2) if xs else None


def write_reports(out: Path, results: list[dict], meta: dict, top: int) -> None:
    out.mkdir(parents=True, exist_ok=True)
    (out / "summary.json").write_text(json.dumps({"meta": meta, "cases": [slim(r) for r in results]}, indent=1), "utf-8")
    (out / "summary.md").write_text(markdown(results, meta, top), "utf-8")


def slim(r: dict) -> dict:
    r = dict(r)
    if r.get("geometry"):
        r["geometry"] = {k: v for k, v in r["geometry"].items() if k != "worst"}
    if r.get("style"):
        r["style"] = {"all_props_pct": r["style"]["all_props_pct"], "boxed_elements": r["style"]["boxed_elements"],
                      "no_box_elements": r["style"]["no_box_elements"],
                      "props": [{k: p[k] for k in ("prop", "fail", "of", "na")} for p in r["style"]["props"] if p["fail"]]}
    r["rates"] = rates(r)
    return r


def markdown(results: list[dict], meta: dict, top: int) -> str:
    L: list[str] = []
    ok = [r for r in results if r.get("status") == "ok"]
    other = Counter(r.get("status") for r in results if r.get("status") != "ok")
    L.append("# GOLDEN-01 summary\n")
    L.append(f"- cases: {len(results)} ({len(ok)} compared; " + ", ".join(f"{k}: {v}" for k, v in sorted(other.items())) + ")")
    L.append(f"- native DLL: `{meta['dll']['path']}` abi {meta['dll']['abi']} sha256 {meta['dll']['sha256'][:16]} mtime {meta['dll']['mtime']}")
    L.append(f"- reference: `{meta['golden']}`; html: `{meta['html']}`; run {meta['seconds']} s; compared properties: {len(meta['props'])}")
    for n in meta["notes"][:20]:
        L.append(f"- note: {n}")
    L.append("")
    # --- per case
    L.append("## Per case\n")
    L.append("| set/page | lang | W | struct | matched % | geo abs % | geo rel % | geo <=1px % | text % | style % | pixels close % | ssim | status |")
    L.append("|---|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---|")
    for r in sorted(results, key=lambda r: (r["set"], r["page"], r["lang"], r["width"])):
        t = _top_shot(r)
        if r.get("status") != "ok":
            L.append(f"| {r['set']}/{r['page']} | {r['lang']} | {r['width']} | - | - | - | - | - | - | - | {t['close_pct'] if t else '-'} | {t['ssim'] if t else '-'} | {r.get('status')} |")
            continue
        g, s, tx = r["geometry"], r["style"], r["text"]
        L.append(f"| {r['set']}/{r['page']} | {r['lang']} | {r['width']} | {'ok' if r['structure']['ok'] else 'MISMATCH'} | {r['structure']['matched_pct']} | "
                 f"{g['abs_pct']} | {g['rel_pct']} | {g['within']['1.0']} | {tx['pct']} | {s['all_props_pct']} | "
                 f"{t['close_pct'] if t else '-'} | {t['ssim'] if t else '-'} | ok |")
    # --- per page means
    L.append("\n## Per page (mean over the compared widths/languages)\n")
    L.append("| set/page | cases | matched % | geo abs % | geo rel % | text % | style % | close % (top shots) | introducers (sum) |")
    L.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    by_page = defaultdict(list)
    for r in ok:
        by_page[(r["set"], r["page"])].append(r)
    for (s, p), rs in sorted(by_page.items()):
        close = [(_top_shot(r) or {}).get("close_pct") for r in rs]
        L.append(f"| {s}/{p} | {len(rs)} | {_mean([r['structure']['matched_pct'] for r in rs])} | {_mean([r['geometry']['abs_pct'] for r in rs])} | "
                 f"{_mean([r['geometry']['rel_pct'] for r in rs])} | {_mean([r['text']['pct'] for r in rs])} | "
                 f"{_mean([r['style']['all_props_pct'] for r in rs])} | {_mean(close)} | {sum(r['geometry']['introducers'] for r in rs)} |")
    # --- property ranking
    L.append("\n## Failing properties over the whole run (tier A, boxed elements)\n")
    agg: dict[str, dict] = {}
    for r in ok:
        for p in r["style"]["props"]:
            if not p["fail"]:
                continue
            a = agg.setdefault(p["prop"], {"fail": 0, "of": 0, "pages": set(), "ex": [], "classes": Counter()})
            a["fail"] += p["fail"]
            a["of"] += p["of"]
            a["pages"].add(r["page"])
            for e in p["examples"]:
                if len(a["ex"]) < 3:
                    a["ex"].append(e)
            a["classes"].update(p.get("classes", {}))
    L.append("| property | failing elements | of compared | pages | examples (tag.class: chrome -> aether) | top classes |")
    L.append("|---|---:|---:|---:|---|---|")
    for name, a in sorted(agg.items(), key=lambda kv: -kv[1]["fail"])[:top]:
        ex = "<br>".join(f"`{e['tag']}.{e['cls'][:40]}`: {e['chrome']} -> {e['aether']}" for e in a["ex"])
        cls = ", ".join(f"{k}({v})" for k, v in a["classes"].most_common(4))
        L.append(f"| {name} | {a['fail']} | {a['of']} | {len(a['pages'])} | {ex} | {cls} |")
    # --- text observability
    un = sum(r["text"].get("unobservable_no_aether_text", 0) for r in ok)
    tot = sum(r["text"]["owners"] + r["text"].get("unobservable_no_aether_text", 0) for r in ok)
    L.append("\n## Text\n")
    L.append(f"Text owners with Chrome text but no text in the managed layout projection (anonymous flex-item content; excluded from text %): "
             f"{un} of {tot} owner-occurrences.")
    # --- not comparable
    nc = Counter()
    for r in ok:
        for x in r["not_comparable"]:
            nc[x["prop"]] += x["elements_non_initial"]
    L.append("\n## Not comparable in tier A (pages use them; no engine value exposed)\n")
    L.append(", ".join(f"`{k}` ({v} element-occurrences non-initial)" for k, v in nc.most_common() if v))
    # --- classes
    cl = Counter()
    for r in ok:
        cl.update(r["classes"])
    L.append("\n## Classification of failing elements (geometry)\n")
    L.append(", ".join(f"`{k}`: {v}" for k, v in cl.most_common()))
    # --- introducer classes
    ic: dict[str, list[int]] = defaultdict(lambda: [0, 0, 0])
    for r in ok:
        for k, (n, sub) in r["geometry"]["introducer_classes"].items():
            ic[k][0] += n
            ic[k][1] += sub
            ic[k][2] += 1
    L.append("\n## Introducers by tag.class (elements where an error is born; weight = failing descendants)\n")
    L.append("| tag.class | introducer elements | downstream failing elements | cases |")
    L.append("|---|---:|---:|---:|")
    for k, (n, sub, c) in sorted(ic.items(), key=lambda kv: -kv[1][1])[:top]:
        L.append(f"| `{k}` | {n} | {sub} | {c} |")
    # --- structure mismatches
    bad = [r for r in ok if not r["structure"]["ok"]]
    L.append(f"\n## Structural mismatches ({len(bad)})\n")
    for r in bad[:30]:
        fm = r["structure"]["first_mismatch"]
        L.append(f"- {r['key']}: chrome n={r['structure']['n_chrome']} aether n={r['structure']['n_aether']} matched {r['structure']['matched_pct']}%; "
                 f"first at {fm['index']}: chrome `{fm['chrome']['path']}` vs aether `{fm['aether']['path']}`")
    # --- worst elements
    L.append("\n## Worst elements (introducers first; en, widths 375 and 1280)\n")
    for r in ok:
        if r["width"] not in (1280, 375) or r["lang"] != "en":
            continue
        L.append(f"\n### {r['key']}\n")
        for w in (r["geometry"].get("worst") or [])[:5]:
            L.append(f"- #{w['i']} `{w['path'][-70:]}` cls=`{w['cls'][:60]}` chrome={w['chrome']} aether={w['aether']} delta={w['delta']} "
                     f"{'INTRODUCER ' if w['introducer'] else ''}subtree_fail={w['subtree_fail']} {w['tags']}")
    # --- pixels
    L.append("\n## Pixel similarity per shot\n")
    L.append("| case | shot | close % | close % no text | mae | ssim | worst tile (x,y) | status |")
    L.append("|---|---|---:|---:|---:|---:|---|---|")
    for r in results:
        for s in r.get("pixels") or []:
            if "close_pct" in s:
                wt = s.get("worst_tile", {})
                L.append(f"| {r['key']} | {s['shot']} | {s['close_pct']} | {s.get('close_pct_notext', '-')} | {s['mae']} | {s['ssim']} | "
                         f"{wt.get('x', '-')},{wt.get('y', '-')} | {s['status']} |")
            else:
                L.append(f"| {r['key']} | {s['shot']} | - | - | - | - | - | {s.get('status')} |")
    miss = [r for r in results if r.get("status") != "ok"]
    if miss:
        L.append("\n## Cases without a comparison\n")
        for r in miss:
            L.append(f"- {r['key']}: {r.get('status')} {str(r.get('detail', ''))[:200]}")
    return "\n".join(L) + "\n"


def baseline_check(path: Path, results: list[dict], update: bool, fail: bool) -> int:
    cur = {r["key"]: rates(r) for r in results if rates(r)}
    if update:
        path.write_text(json.dumps(cur, indent=1, sort_keys=True), "utf-8")
        print(f"baseline written: {path} ({len(cur)} cases)")
        return 0
    if not path.is_file():
        print(f"baseline {path} does not exist (use --update-baseline)")
        return 2
    base = json.loads(path.read_text("utf-8"))
    bad = []
    for k, b in base.items():
        c = cur.get(k)
        if c is None:
            continue
        for m, v in b.items():
            if m in c and c[m] < v - REGRESSION_POINTS:
                bad.append(f"{k}: {m} {v} -> {c[m]}")
    for line in bad:
        print("REGRESSION", line)
    print(f"baseline: {len(bad)} regression(s) in {len(base)} cases")
    return 1 if (bad and fail) else 0
