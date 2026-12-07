"""GOLDEN-01 screenshot comparison (numpy + Pillow, the prerequisites of the visual harness; no scipy needed).

Per shot: share of pixels whose max channel delta is <= 8/255 (`close_pct`), mean absolute error (`mae`, 0..1), SSIM on luma
(7x7 uniform window, numpy only), the worst 64x64 tile. The 6 px scrollbar strip of `main` (Chrome image, when the dump says
doc.mainBar == 6) and the engine's own overlay scrollbar rects are masked. Text is NOT masked in the headline number;
`close_pct_notext` additionally masks the dilated Chrome text rects.
"""
from __future__ import annotations

from pathlib import Path

CLOSE_DELTA = 8
SSIM_WIN = 7


def available() -> bool:
    try:
        import numpy  # noqa: F401
        import PIL.Image  # noqa: F401
        return True
    except ImportError:
        return False


def _box_filter(a, k):
    """Mean over k x k windows ('valid'), via cumulative sums."""
    import numpy as np
    c = np.cumsum(np.cumsum(np.pad(a, ((1, 0), (1, 0))), axis=0), axis=1)
    s = c[k:, k:] - c[:-k, k:] - c[k:, :-k] + c[:-k, :-k]
    return s / (k * k)


def ssim_luma(x, y):
    """Mean SSIM of two float luma images (0..255), uniform 7x7 window. Returns the per-window map too."""
    import numpy as np
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    k = SSIM_WIN
    if x.shape[0] < k or x.shape[1] < k:
        return 1.0, None
    mx, my = _box_filter(x, k), _box_filter(y, k)
    sxx = _box_filter(x * x, k) - mx * mx
    syy = _box_filter(y * y, k) - my * my
    sxy = _box_filter(x * y, k) - mx * my
    m = ((2 * mx * my + c1) * (2 * sxy + c2)) / ((mx * mx + my * my + c1) * (sxx + syy + c2))
    return float(m.mean()), m


def luma(rgb):
    import numpy as np
    f = rgb.astype("float64")
    return 0.299 * f[:, :, 0] + 0.587 * f[:, :, 1] + 0.114 * f[:, :, 2]


def build_mask(shape, rects, text_rects=None, dilate=2):
    """Boolean mask (True = excluded) from [x,y,w,h] rects."""
    import numpy as np
    m = np.zeros(shape[:2], dtype=bool)
    for x, y, w, h in rects:
        x0, y0 = max(0, int(x)), max(0, int(y))
        x1, y1 = min(shape[1], int(-(-(x + w) // 1))), min(shape[0], int(-(-(y + h) // 1)))
        if x1 > x0 and y1 > y0:
            m[y0:y1, x0:x1] = True
    return m


def compare_arrays(chrome_rgb, aether_rgb, mask=None, text_mask=None) -> dict:
    """Both HxWx3 uint8. Returns the metrics dict (similarity 0 and size-mismatch when the shapes differ)."""
    import numpy as np
    if chrome_rgb.shape != aether_rgb.shape:
        return {"status": "size-mismatch", "chrome_size": list(chrome_rgb.shape[1::-1]), "aether_size": list(aether_rgb.shape[1::-1]),
                "close_pct": 0.0, "mae": 1.0, "ssim": 0.0}
    c, a = chrome_rgb.astype("int16"), aether_rgb.astype("int16")
    d = np.abs(c - a)
    dmax = d.max(axis=2)
    keep = np.ones(dmax.shape, dtype=bool) if mask is None else ~mask
    n = int(keep.sum()) or 1
    close = (dmax <= CLOSE_DELTA) & keep
    out = {"status": "ok", "close_pct": round(100.0 * float(close.sum()) / n, 3),
           "mae": round(float((d.mean(axis=2) * keep).sum() / n / 255.0), 5), "masked_px": int((~keep).sum())}
    if text_mask is not None:
        keep2 = keep & ~text_mask
        n2 = int(keep2.sum()) or 1
        out["close_pct_notext"] = round(100.0 * float(((dmax <= CLOSE_DELTA) & keep2).sum()) / n2, 3)
    lc, la = luma(chrome_rgb), luma(aether_rgb)
    if mask is not None:
        # masked pixels take the Chrome value on both sides so they contribute no structure difference
        la = np.where(mask, lc, la)
    s, smap = ssim_luma(lc, la)
    out["ssim"] = round(s, 5)
    # worst 64x64 tile by mean abs error
    err = (d.mean(axis=2) * keep)
    th, tw = 64, 64
    H, W = err.shape
    best, where = -1.0, (0, 0)
    for ty in range(0, H, th):
        for tx in range(0, W, tw):
            v = float(err[ty:ty + th, tx:tx + tw].mean())
            if v > best:
                best, where = v, (tx, ty)
    out["worst_tile"] = {"x": where[0], "y": where[1], "mae": round(best / 255.0, 5)}
    return out


def diff_image(chrome_rgb, aether_rgb, mask=None):
    """RGB diff picture: grey = unchanged (darkened chrome), red = delta > 8, amber = 1..8."""
    import numpy as np
    d = np.abs(chrome_rgb.astype("int16") - aether_rgb.astype("int16")).max(axis=2)
    out = (chrome_rgb // 4 + 160).astype("uint8")
    out[d > 0] = (255, 200, 80)
    out[d > CLOSE_DELTA] = (230, 30, 30)
    if mask is not None:
        out[mask] = (120, 120, 255)
    return out


def montage(chrome_path: Path, aether_path: Path, out_path: Path, mask=None) -> None:
    import numpy as np
    from PIL import Image
    c = np.asarray(Image.open(chrome_path).convert("RGB"))
    a = np.asarray(Image.open(aether_path).convert("RGB"))
    h = max(c.shape[0], a.shape[0])
    w = c.shape[1] + a.shape[1] + 8
    parts = [c, a]
    if c.shape == a.shape:
        parts.append(diff_image(c, a, mask))
        w += c.shape[1] + 4
    m = Image.new("RGB", (w, h), (40, 40, 40))
    x = 0
    for p in parts:
        m.paste(Image.fromarray(p), (x, 0))
        x += p.shape[1] + 4
    out_path.parent.mkdir(parents=True, exist_ok=True)
    m.save(out_path)


def compare_files(chrome_png: Path, aether_png: Path, mask_rects=None, text_rects=None) -> dict:
    import numpy as np
    from PIL import Image
    c = np.asarray(Image.open(chrome_png).convert("RGB"))
    a = np.asarray(Image.open(aether_png).convert("RGB"))
    mask = build_mask(c.shape, mask_rects) if mask_rects else None
    tmask = None
    if text_rects:
        tmask = build_mask(c.shape, [(x - 2, y - 2, w + 4, h + 4) for x, y, w, h in text_rects])
    return compare_arrays(c, a, mask, tmask)
