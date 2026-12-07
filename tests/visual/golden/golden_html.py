"""GOLDEN-01 snapshot loader.

The engine does not fetch `<link rel=stylesheet>`, so the loader writes a render copy of the html snapshot in which every
stylesheet link is replaced, in document position, by an inline `<style>` with the css text:
  * `@import` is resolved recursively (relative to the importing file), `media=` becomes an `@media` wrapper,
  * every `url(...)` is rewritten to an absolute `file:///` URL computed relative to the css file (fonts: the @font-face ttf siblings),
  * `<script>` blocks are dropped (the snapshot is the post-load DOM), relative `src=` of img/source/video is made absolute.
Nothing is written next to the snapshot or into the reference: the copy goes to the caller's output directory.
"""
from __future__ import annotations

import re
from pathlib import Path
from urllib.parse import quote, unquote, urlsplit

_LINK = re.compile(r"<link\b[^>]*>", re.I | re.S)
_SCRIPT = re.compile(r"<script\b[^>]*>.*?</script\s*>|<script\b[^>]*/>", re.I | re.S)
_ATTR = re.compile(r"""([a-zA-Z_:][-a-zA-Z0-9_:.]*)\s*(?:=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'>]+)))?""", re.S)
_URL = re.compile(r"""url\(\s*(?:"([^"]*)"|'([^']*)'|([^)\s'"][^)]*?))\s*\)""", re.I)
_IMPORT = re.compile(r"""@import\s+(?:url\(\s*(?:"([^"]*)"|'([^']*)'|([^)\s'"]+))\s*\)|"([^"]*)"|'([^']*)')\s*([^;]*);""", re.I)
_STYLE_BLOCK = re.compile(r"(<style\b[^>]*>)(.*?)(</style\s*>)", re.I | re.S)
_SRC = re.compile(r"""(\b(?:src|poster)\s*=\s*)("([^"]*)"|'([^']*)')""", re.I)


def file_url(path: Path) -> str:
    """Absolute file:/// URL (percent-encoded) for a local path."""
    p = path.resolve().as_posix()
    if re.match(r"^[A-Za-z]:", p):
        return "file:///" + quote(p, safe="/:")
    return "file://" + quote(p, safe="/")


def _is_external(ref: str) -> bool:
    r = ref.strip().lower()
    return (not r or r.startswith(("data:", "http:", "https:", "//", "#", "about:", "javascript:", "blob:"))
            or r.startswith("file:"))


def _resolve(ref: str, base: Path) -> Path:
    ref = unquote(urlsplit(ref).path)
    return (base / ref)


def rewrite_urls(css: str, base_dir: Path, missing: list[str] | None = None) -> str:
    """Rewrite url() to absolute file URLs relative to base_dir; data:/http:/#fragment urls are kept."""
    def sub(m: re.Match) -> str:
        ref = m.group(1) if m.group(1) is not None else m.group(2) if m.group(2) is not None else m.group(3)
        if ref is None or _is_external(ref):
            return m.group(0)
        target = _resolve(ref, base_dir)
        if missing is not None and not target.exists():
            missing.append(str(target))
        suffix = ""
        sp = urlsplit(ref)
        if sp.query:
            suffix += "?" + sp.query
        if sp.fragment:
            suffix += "#" + sp.fragment
        return 'url("' + file_url(target) + suffix + '")'
    return _URL.sub(sub, css)


def _read(path: Path) -> str | None:
    try:
        return path.read_text("utf-8-sig", errors="replace")
    except OSError:
        return None


def inline_css(path: Path, missing: list[str], seen: tuple[Path, ...] = (), depth: int = 0) -> str:
    """Text of a stylesheet with @import expanded and url()s absolute."""
    text = _read(path)
    if text is None:
        missing.append(str(path))
        return ""
    if depth > 8 or path.resolve() in seen:
        return ""
    base = path.parent

    def imp(m: re.Match) -> str:
        ref = next((g for g in m.group(1, 2, 3, 4, 5) if g is not None), None)
        media = (m.group(6) or "").strip()
        if ref is None or _is_external(ref):
            return m.group(0)
        sub = inline_css(_resolve(ref, base), missing, seen + (path.resolve(),), depth + 1)
        return f"@media {media} {{\n{sub}\n}}\n" if media and media != "all" else sub + "\n"
    # @import must precede other rules, so expanding in place keeps the cascade order of the imports
    text = _IMPORT.sub(imp, text)
    return rewrite_urls(text, base, missing)


def _attrs(tag: str) -> dict[str, str]:
    out: dict[str, str] = {}
    for m in _ATTR.finditer(tag[1:]):
        name = m.group(1).lower()
        val = m.group(2) if m.group(2) is not None else m.group(3) if m.group(3) is not None else m.group(4)
        out.setdefault(name, val if val is not None else "")
    return out


def build_render_copy(html_path: Path, out_path: Path) -> dict:
    """Write the render copy of a snapshot. Returns a report {inlined: [...], missing: [...], scripts_removed: n}."""
    text = html_path.read_text("utf-8-sig", errors="replace")
    base = html_path.parent
    missing: list[str] = []
    inlined: list[str] = []

    text, scripts = _SCRIPT.subn("", text)

    def link(m: re.Match) -> str:
        a = _attrs(m.group(0))
        rel = a.get("rel", "").lower().split()
        if "stylesheet" not in rel or "href" not in a:
            return m.group(0)
        href = a["href"]
        if _is_external(href):
            return m.group(0)
        path = _resolve(href, base)
        css = inline_css(path, missing)
        inlined.append(str(path))
        media = a.get("media", "").strip()
        if media and media.lower() != "all":
            css = f"@media {media} {{\n{css}\n}}"
        return f'<style data-golden-href="{href}">\n{css}\n</style>'
    text = _LINK.sub(link, text)

    # url() inside the snapshot's own <style> blocks and style="" attributes resolve against the html directory
    def style_block(m: re.Match) -> str:
        if "data-golden-href" in m.group(1):
            return m.group(0)
        return m.group(1) + rewrite_urls(m.group(2), base, missing) + m.group(3)
    text = _STYLE_BLOCK.sub(style_block, text)
    text = re.sub(r'(\bstyle\s*=\s*")([^"]*)(")', lambda m: m.group(1) + rewrite_urls(m.group(2), base, missing).replace('"', "'") + m.group(3), text, flags=re.I)

    def src(m: re.Match) -> str:
        ref = m.group(3) if m.group(3) is not None else m.group(4)
        if ref is None or _is_external(ref):
            return m.group(0)
        return f'{m.group(1)}"{file_url(_resolve(ref, base))}"'
    text = _SRC.sub(src, text)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(text, encoding="utf-8", newline="\n")
    return {"source": str(html_path), "render": str(out_path), "inlined": inlined, "missing": sorted(set(missing)), "scripts_removed": scripts}
