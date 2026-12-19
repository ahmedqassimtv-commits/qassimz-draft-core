#!/usr/bin/env python3
"""Windows icons (.ico, 16-256 px) for FilmDraft Pro's file types, from the design boards FileIcons and FxFileIcons.

    make_file_icons.py <handoff boards folder> <out folder>

The Windows variant of each icon is found on its board by the label under it ("Windows" for .fdproj; the Windows
row for .fdfx / .fdfxp / .fdlook / .fdgt), captured alone at 4x by Chrome and written as one .ico with the sizes
Explorer asks for. .fdkeys and .fdpreset use the dark icons of the board's folder view.
"""
import io
import json
import sys
from pathlib import Path

from PIL import Image
from playwright.sync_api import sync_playwright

sys.path.insert(0, str(Path(__file__).parent))
import extract_boards  # noqa: E402  (the board runtime and fonts set-up)

SIZES = [(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (24, 24), (16, 16)]

# board, label text, how to pick the picture relative to the label
WANTED = [
    ("FileIcons", "fdproj", "Windows", "above"),
    ("FileIcons", "fdkeys", "My Edit Keys.fdkeys", "above"),
    ("FileIcons", "fdpreset", "YouTube 4K HEVC.fdpreset", "above"),
    ("FxFileIcons", "fdfx", 0, "windows-row"),
    ("FxFileIcons", "fdfxp", 1, "windows-row"),
    ("FxFileIcons", "fdlook", 2, "windows-row"),
    ("FxFileIcons", "fdgt", 3, "windows-row"),
]

PICK = r"""
([how, key]) => {
  const root = [...document.querySelectorAll('x-dc *')].find(e => /width:\s*[\d.]+px/.test(e.getAttribute('style') || ''));
  const R = root.getBoundingClientRect();
  const pics = [...document.querySelectorAll('svg, img, [style*="background"]')].filter(e => {
    const r = e.getBoundingClientRect(); return r.width >= 12 && r.height >= 12 && r.width < 300 && !e.closest('svg:not(:scope)') ;
  });
  const textOf = (t) => [...document.querySelectorAll('x-dc *')].find(e => [...e.childNodes].some(n => n.nodeType === 3 && n.textContent.trim() === t));
  let chosen = null;
  if (how === 'above') {
    const label = textOf(key); if (!label) return null;
    const L = label.getBoundingClientRect(), cx = L.left + L.width / 2;
    // The icon: the largest picture above the label, centred on it.
    let best = 0;
    for (const e of pics) {
      const r = e.getBoundingClientRect();
      if (r.bottom > L.top + 2 || L.top - r.bottom > 80 || Math.abs(r.left + r.width / 2 - cx) > 40) continue;
      const a = r.width * r.height; if (a > best) { best = a; chosen = e; }
    }
  } else {
    const label = textOf('Windows'); if (!label) return null;
    const L = label.getBoundingClientRect();
    const row = pics.filter(e => { const r = e.getBoundingClientRect(); return r.top > L.bottom && r.top - L.bottom < 40 && r.left >= L.left - 4 && r.width >= 30; })
                    .sort((a, b) => a.getBoundingClientRect().left - b.getBoundingClientRect().left);
    // One outer picture per icon: drop pictures inside another picture of the row.
    const outer = row.filter(e => !row.some(o => o !== e && o.contains(e)));
    chosen = outer[key] || null;
  }
  if (!chosen) return null;
  chosen.setAttribute('data-icon', '1');
  const r = chosen.getBoundingClientRect();
  return [r.left - R.left, r.top - R.top, r.width, r.height];
}
"""


def main(argv):
    src, dst = Path(argv[0]), Path(argv[1])
    dst.mkdir(parents=True, exist_ok=True)
    report = {}
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path="/usr/bin/google-chrome", args=["--no-sandbox"])
        page = browser.new_page(viewport={"width": 1600, "height": 1000}, device_scale_factor=4)
        extract_boards.prepare(page, src)
        for board, ext, key, how in WANTED:
            page.goto((src / f"{board}.dc.html").resolve().as_uri())
            page.wait_for_function("window.__duiReady === true", timeout=10000)
            page.evaluate("() => document.fonts.ready")
            page.wait_for_timeout(200)
            box = page.evaluate(PICK, [how, key])
            el = page.query_selector('[data-icon="1"]')
            if not box or not el:
                print(f"{ext}: icon not found on {board}", file=sys.stderr)
                continue
            page.evaluate("""() => { const st = document.createElement('style'); st.id = 'solo';
                st.textContent = 'html,body{background:transparent!important} *{visibility:hidden!important} [data-icon="1"], [data-icon="1"] *{visibility:visible!important} [data-icon="1"]{background:transparent!important;box-shadow:none!important;border-color:transparent!important}';
                document.head.appendChild(st); }""")
            png = el.screenshot(omit_background=True)
            img = Image.open(io.BytesIO(png)).convert("RGBA")
            # The board shows each icon on a display card: only the icon (what is left without the card) is kept.
            if img.getbbox():
                img = img.crop(img.getbbox())
            side = max(img.size)  # centred on a square, transparent around
            square = Image.new("RGBA", (side, side), (0, 0, 0, 0))
            square.paste(img, ((side - img.width) // 2, (side - img.height) // 2))
            square.save(dst / f"{ext}.ico", sizes=SIZES)
            square.resize((256, 256), Image.LANCZOS).save(dst / f"{ext}-256.png")
            report[ext] = {"board": board, "design_px": [round(v, 1) for v in box[2:]], "captured_px": list(img.size)}
            print(f"{ext}: {report[ext]}")
        browser.close()
    (dst / "icons.json").write_text(json.dumps(report, indent=1))


if __name__ == "__main__":
    main(sys.argv[1:])
