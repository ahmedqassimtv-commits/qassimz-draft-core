#!/usr/bin/env python3
"""Turn the FilmDraft Pro 2027 design boards (*.dc.html) into DraftUI drawing lists.

    extract_boards.py <boards folder> <out folder> [Board ...]

Each board is laid out by Chrome (headless, Playwright) exactly as the designer saw it, then every visible element
becomes a primitive in out/<Board>.json:
  {"t":"box", x,y,w,h, fill, radius:[tl,tr,br,bl], ring:[width,color], border:[top,right,bottom,left widths, color],
   opacity}
  {"t":"text", x,y,w,h, s:text, size, weight, color, align, mono, lineHeight}
  {"t":"img", x,y,w,h, src:"assets/<sha1>.png"}   artwork, gradients, photos and icons, rendered at 2x by Chrome
Coordinates are CSS px of the board (design px). DraftUI draws boxes and text natively (text in Barlow and Azeret Mono) and the
images from the PNGs, so a board on screen is the board in the file. Images are de-duplicated by content.
"""
import hashlib
import json
import sys
from pathlib import Path

from playwright.sync_api import sync_playwright

WALK = r"""
() => {
  const out = [], imgs = [];
  const px = v => parseFloat(v) || 0;
  const visible = (el, cs) => cs.display !== 'none' && cs.visibility !== 'hidden' && parseFloat(cs.opacity) > 0.01;
  const rgba = c => {           // "rgb(a, b, c)" / "rgba(a, b, c, d)" -> "#RRGGBBAA"
    const m = c && c.match(/rgba?\(([^)]+)\)/); if (!m) return null;
    const p = m[1].split(/[ ,\/]+/).filter(Boolean).map(Number);
    const a = p.length > 3 ? p[3] : 1; if (a === 0) return null;
    const h = n => Math.round(n).toString(16).padStart(2, '0');
    return '#' + h(p[0]) + h(p[1]) + h(p[2]) + h(a * 255);
  };
  const inset = s => {          // "rgb(..) 0px 0px 0px 1.5px inset" -> [1.5, color]
    if (!s || s === 'none') return null;
    const m = s.match(/(rgba?\([^)]+\))\s+0px\s+0px\s+0px\s+([\d.]+)px\s+inset/);
    return m ? [parseFloat(m[2]), rgba(m[1])] : null;
  };
  const opacityOf = el => { let o = 1; for (let e = el; e && e !== document.documentElement; e = e.parentElement) o *= parseFloat(getComputedStyle(e).opacity); return o; };
  // The board's frame: the first element given a fixed width and height in px (every board starts with one).
  const sized = [...document.querySelectorAll('x-dc *')].find(e => /(^|;)\s*width:\s*[\d.]+px/.test(e.getAttribute('style') || '') &&
                                                                  /(^|;)\s*height:\s*[\d.]+px/.test(e.getAttribute('style') || ''));
  const root = sized || document.querySelector('x-dc > div, x-dc > *') || document.body.firstElementChild || document.body;
  const rr = root.getBoundingClientRect();
  const all = root.querySelectorAll('*');
  const visit = [root, ...all];
  for (const el of visit) {
    const cs = getComputedStyle(el); if (!visible(el, cs)) continue;
    const r = el.getBoundingClientRect(); if (r.width < 0.5 || r.height < 0.5) continue;
    const x = r.left - rr.left, y = r.top - rr.top;
    const tag = el.tagName.toLowerCase();
    // Anything Chrome must paint itself (svg icons, images, gradients, filters, transforms) is captured as a picture.
    const bgImg = cs.backgroundImage && cs.backgroundImage !== 'none';
    const complex = tag === 'svg' || tag === 'img' || tag === 'canvas' || bgImg || (cs.filter && cs.filter !== 'none') ||
                    (cs.transform && cs.transform !== 'none' && tag !== 'span') || (cs.clipPath && cs.clipPath !== 'none');
    if (complex) {
      if (el.closest('svg') && tag !== 'svg') continue;
      el.setAttribute('data-dui', String(imgs.length));
      imgs.push(el.getAttribute('data-dui'));
      out.push({t: 'img', x, y, w: r.width, h: r.height, id: imgs.length - 1, opacity: opacityOf(el)});
      continue;
    }
    if (el.closest('svg')) continue;
    const fill = rgba(cs.backgroundColor);
    const ring = inset(cs.boxShadow);
    const bw = [px(cs.borderTopWidth), px(cs.borderRightWidth), px(cs.borderBottomWidth), px(cs.borderLeftWidth)];
    // The colour of a side that is drawn (a side of width 0 still has a colour: usually the text colour).
    const sides = [[bw[0], cs.borderTopColor], [bw[1], cs.borderRightColor], [bw[2], cs.borderBottomColor], [bw[3], cs.borderLeftColor]];
    const drawn = sides.find(([w, c]) => w > 0 && rgba(c));
    const bc = drawn ? rgba(drawn[1]) : null;
    const hasBorder = !!bc;
    if (fill || ring || hasBorder) {
      out.push({t: 'box', x, y, w: r.width, h: r.height, fill,
                radius: [px(cs.borderTopLeftRadius), px(cs.borderTopRightRadius), px(cs.borderBottomRightRadius), px(cs.borderBottomLeftRadius)],
                ring, border: hasBorder ? [...bw, bc] : null, opacity: opacityOf(el)});
    }
    // Text: each direct text node, at the boxes Chrome laid its lines in.
    for (const n of el.childNodes) {
      if (n.nodeType !== 3 || !n.textContent.trim()) continue;
      const range = document.createRange(); range.selectNodeContents(n);
      const rects = [...range.getClientRects()];
      if (!rects.length) continue;
      const fam = cs.fontFamily.toLowerCase();
      const lines = rects.length;
      const u = rects.reduce((a, b) => ({l: Math.min(a.l, b.left), t: Math.min(a.t, b.top), r: Math.max(a.r, b.right), b: Math.max(a.b, b.bottom)}),
                             {l: 1e9, t: 1e9, r: -1e9, b: -1e9});
      out.push({t: 'text', x: u.l - rr.left, y: u.t - rr.top, w: u.r - u.l, h: u.b - u.t, s: n.textContent.replace(/\s+/g, ' ').trim(),
                size: px(cs.fontSize), weight: parseInt(cs.fontWeight) || 400, color: rgba(cs.color), lines,
                mono: fam.includes('mono'), align: cs.textAlign, dir: cs.direction, opacity: opacityOf(el)});
    }
  }
  return {w: rr.width, h: rr.height, items: out};
}
"""


def prepare(page, src: Path):
    """Board runtime, icons, photos and fonts for `page` (boards in `src`)."""
    # The canvas runtime the boards expect (support.js) is ours; icons and photos come from the package.
    pack = src.parent
    icons = {}
    for folder in (pack / "icons" / "FilmDraftPro-Icons" / "effects", pack / "icons" / "FilmDraftPro-Icons" / "svg"):
        for f in sorted(folder.glob("*.svg")):
            icons[f.stem] = f.read_text()
    photos = (pack / "assets" / "photos").resolve().as_uri() + "/"
    page.add_init_script(f"window.__duiIcons = {json.dumps(icons)}; window.__duiPhotos = {json.dumps(photos)};")
    # The boards are drawn in Barlow / Azeret Mono, and so is the program (owner, 20 Dec 2026: the same fonts in every
    # EffectDraft program). Chrome lays the boards out in the very files the program ships, so every line break and
    # text width is the one the program will draw.
    fonts = (Path(__file__).resolve().parents[2] / "draftui" / "fonts").resolve()
    faces = []
    for weight, file in ((400, "Regular"), (500, "Medium"), (600, "SemiBold"), (700, "Bold")):
        faces.append(f"@font-face{{font-family:'Barlow';font-weight:{weight};src:url('{(fonts / f'Barlow-{file}.ttf').as_uri()}')}}")
        faces.append(f"@font-face{{font-family:'ZT Nature';font-weight:{weight};src:url('{(fonts / f'ZTNature-{file}.ttf').as_uri()}')}}")
    faces.append(f"@font-face{{font-family:'Azeret Mono';font-weight:100 900;src:url('{(fonts / 'AzeretMono[wght].ttf').as_uri()}')}}")
    for weight, file in ((400, "Regular"), (500, "Medium"), (600, "SemiBold"), (700, "Bold")):
        faces.append(f"@font-face{{font-family:'Vazirmatn';font-weight:{weight};src:url('{(fonts / f'Vazirmatn-{file}.ttf').as_uri()}')}}")
    css = json.dumps("".join(faces))
    page.add_init_script("document.addEventListener('DOMContentLoaded', () => { const s = document.createElement('style'); "
                         "s.textContent = " + css + "; document.head.appendChild(s); });")
    page.route("https://fonts.googleapis.com/**", lambda route: route.fulfill(body="", content_type="text/css"))
    runtime = (Path(__file__).parent / "support.js").read_text()
    page.route("**/support.js", lambda route: route.fulfill(body=runtime, content_type="application/javascript"))


# The boards were drawn with Adobe's name for the colour panel and the scopes; ours are these (owner, 24 Dec 2026).
OWN_NAMES = (("ألوان Lumetri", "Draft Color"), ("مقاييس Lumetri", "Draft Scopes"), ("Lumetri Scopes", "Draft Scopes"),
             ("Lumetri Presets", "Draft Color Presets"), ("Lumetri Color", "Draft Color"), ("Lumetri", "Draft Color"))


def own_names(text):
    for theirs, ours in OWN_NAMES:
        text = text.replace(theirs, ours)
    return text


def main(argv):
    src, dst = Path(argv[0]), Path(argv[1])
    reverse = "--reverse" in argv
    only = set(a for a in argv[2:] if not a.startswith("--"))
    (dst / "assets").mkdir(parents=True, exist_ok=True)
    boards = sorted((p for p in src.glob("*.dc.html") if not only or p.name.split(".")[0] in only), reverse=reverse)
    index = {}
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path="/usr/bin/google-chrome", args=["--no-sandbox"])
        page = browser.new_page(viewport={"width": 2600, "height": 1800}, device_scale_factor=2)
        prepare(page, src)
        for board in boards:
            name = board.name.split(".")[0]
            if reverse and (dst / f"{name}.json").exists():
                break  # met the run going the other way
            page.goto(board.resolve().as_uri())
            page.wait_for_function("window.__duiReady === true", timeout=10000)
            page.evaluate("() => document.fonts.ready")
            page.wait_for_timeout(250)  # photos settle
            data = page.evaluate(WALK)
            for item in data["items"]:
                if item["t"] != "img":
                    continue
                key = item.pop("id")
                el = page.query_selector(f'[data-dui="{key}"]')
                # Only this element and what is inside it: everything else hidden, the page transparent.
                page.evaluate("""k => { const st = document.createElement('style'); st.id = 'dui-solo';
                    st.textContent = `html,body{background:transparent!important} *{visibility:hidden!important}
                    [data-dui="${k}"], [data-dui="${k}"] *{visibility:visible!important}`;
                    document.head.appendChild(st); }""", str(key))
                png = el.screenshot(omit_background=True, animations="disabled") if el else b""
                page.evaluate("() => document.getElementById('dui-solo').remove()")
                sha = hashlib.sha1(png).hexdigest()[:16]
                (dst / "assets" / f"{sha}.png").write_bytes(png)
                item["src"] = f"assets/{sha}.png"
            # The board is what its parts cover (the page around it is wider).
            # (the largest part placed at the board's corner is the board itself).
            corner = [i for i in data["items"] if abs(i["x"]) < 0.5 and abs(i["y"]) < 0.5]
            frame = max(corner, key=lambda i: i["w"] * i["h"], default={"w": 0, "h": 0})
            data["w"], data["h"] = frame["w"], frame["h"]
            for item in data["items"]:  # round to 0.01 px: smaller files, same pixels
                for k in ("x", "y", "w", "h"):
                    item[k] = round(item[k], 2)
            (dst / f"{name}.json").write_text(own_names(json.dumps(data, separators=(",", ":"), ensure_ascii=False)))
            index[name] = {"w": round(data["w"]), "h": round(data["h"]), "items": len(data["items"])}
            print(f"{name}: {len(data['items'])} items")
        browser.close()
    (dst / "index.json").write_text(json.dumps(index, indent=1))
    shrink_photos(dst)


def shrink_photos(dst: Path):
    """Pictures over 60 KB (the photos standing in for video frames, artwork) become WebP: transparency kept, about a
    fifteenth of the PNG. Windows decodes WebP itself (WIC)."""
    from PIL import Image
    renamed = {}
    for png in (dst / "assets").glob("*.png"):
        if png.stat().st_size < 60_000:
            continue
        with Image.open(png) as im:
            im.save(png.with_suffix(".webp"), quality=88, method=4)
        png.unlink()
        renamed[f"assets/{png.name}"] = f"assets/{png.stem}.webp"
    if not renamed:
        return
    for board in dst.glob("*.json"):
        if board.name == "index.json":
            continue
        text = board.read_text()
        for old, new in renamed.items():
            text = text.replace(f'"{old}"', f'"{new}"')
        board.write_text(text)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--shrink"]:
        shrink_photos(Path(sys.argv[2]))
    else:
        main(sys.argv[1:])
