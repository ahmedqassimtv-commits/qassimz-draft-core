#!/usr/bin/env python3
"""FotoDraft beside Photoshop: every .psd Photoshop saves holds the picture it made itself of the layers in it. This opens
each document with the engine, lets it put the same layers together, and says how far the two pictures are apart.

  python3 tools/fotodraft/match.py <folder> [--sheet out.png] [--worst 40] [--only name] [--json out.json]

Good documents to try: tests/psd_files of github.com/psd-tools/psd-tools (MIT), which hold one thing each. None are kept
in this repository. Documents another program wrote, and those whose picture was not kept up, are left out.
"""
import argparse, json, pathlib, struct, subprocess, sys, tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]


class NotOurs(Exception):
    pass


def packbits(b, at, n, size):
    out, end = bytearray(), at + n
    while at < end and len(out) < size:
        c = b[at]; at += 1
        if c < 128: out += b[at:at + c + 1]; at += c + 1
        elif c > 128: out += bytes([b[at]]) * (257 - c); at += 1
    return bytes(out[:size]).ljust(size, b'\0')


def theirs(path):
    """The picture Photoshop left: colours already over white, and how much is there (None: all of it)."""
    b = path.read_bytes()
    if b[:4] != b'8BPS': raise NotOurs('not a document')
    v, = struct.unpack('>H', b[4:6]); ch, h, w, depth, mode = struct.unpack('>HIIHH', b[12:26])
    if mode != 3 or depth != 8: raise NotOurs(f'mode {mode}, {depth} bits')
    p = 26
    n, = struct.unpack('>I', b[p:p + 4]); p += 4 + n
    n, = struct.unpack('>I', b[p:p + 4]); res = b[p + 4:p + 4 + n]; p += 4 + n
    i = res.find(b'8BIM\x04\x21')
    if i < 0: raise NotOurs('does not say who wrote it')
    q = i + 6; q += 2 if res[q] == 0 else (res[q] + 2) // 2 * 2; q += 4
    real = res[q + 4]; k, = struct.unpack('>I', res[q + 5:q + 9]); who = res[q + 9:q + 9 + 2 * k].decode('utf-16-be', 'replace').strip('\0')
    if who != 'Adobe Photoshop' or not real: raise NotOurs(f'written by {who}, own picture: {real}')
    size = '>Q' if v == 2 else '>I'; z = struct.calcsize(size)
    n, = struct.unpack(size, b[p:p + z]); lm = b[p + z:p + z + n]; p += z + n
    clear = False
    if len(lm) > z + 2: clear = struct.unpack('>h', lm[z:z + 2])[0] < 0
    comp, = struct.unpack('>H', b[p:p + 2]); p += 2
    planes = np.zeros((ch, h, w), np.uint8)
    if comp == 0: planes[:] = np.frombuffer(b, np.uint8, ch * h * w, p).reshape(ch, h, w)
    elif comp == 1:
        cs = 4 if v == 2 else 2
        counts = struct.unpack(f'>{ch * h}{"I" if v == 2 else "H"}', b[p:p + ch * h * cs]); p += ch * h * cs
        for y, c in enumerate(counts):
            planes[y // h, y % h] = np.frombuffer(packbits(b, p, c, w), np.uint8); p += c
    else: raise NotOurs(f'packed by {comp}')
    return np.moveaxis(planes[:3], 0, 2), planes[3] if clear and ch > 3 else None


def main():
    a = argparse.ArgumentParser(); a.add_argument('folder', type=pathlib.Path); a.add_argument('--sheet'); a.add_argument('--json')
    a.add_argument('--worst', type=int, default=40); a.add_argument('--only', default='')
    a.add_argument('--program', default=str(ROOT / 'build/apps/fotodraft-2027/foto-flat'))
    a = a.parse_args()
    files = [a.folder] if a.folder.is_file() else sorted(f for f in a.folder.rglob('*') if f.suffix.lower() in ('.psd', '.psb') and a.only in str(f))
    want, out = {}, 0
    for f in files:
        try: want[str(f)] = theirs(f)
        except (NotOurs, struct.error, IndexError, ValueError): out += 1
    rows = []
    with tempfile.TemporaryDirectory() as t:
        names = {f: f'{t}/{i}' for i, f in enumerate(want)}
        r = subprocess.run([a.program], input=''.join(f'{f}\t{o}\n' for f, o in names.items()), capture_output=True, text=True)
        for line in r.stdout.splitlines():
            if not line.startswith('MATCH\t'): continue
            _, f, ok, *rest = line.split('\t')
            name = str(pathlib.Path(f).relative_to(a.folder)) if a.folder.is_dir() else f
            if ok != 'OK': rows.append((name, 999, 255, 1, [ok], None)); continue
            w, h = int(rest[0]), int(rest[1])
            mine = np.fromfile(names[f], np.uint8).reshape(h, w, 4).astype(np.float32)
            rgb, alpha = want[f]
            k = mine[..., 3:] / 255
            over = np.floor(mine[..., :3] * k + 255 * (1 - k) + .5)
            d = np.abs(over - rgb).max(2)
            if alpha is not None: d = np.maximum(d, np.abs(mine[..., 3] - alpha))
            else: d = np.maximum(d, 0)
            rows.append((name, float(d.mean()), int(d.max()), float((d > 3).mean()), rest[2:], (over.astype(np.uint8), rgb, d)))
        if len(rows) < len(want): print(f'{len(want) - len(rows)} were never answered for: the program ended early', file=sys.stderr)
    rows.sort(key=lambda r: -r[3])
    same = sum(r[2] <= 3 for r in rows); near = sum(r[2] > 3 and r[3] <= .01 for r in rows)
    print(f'{len(rows)} documents by Photoshop ({out} left out): {same} the same to 3 of 255, {near} in all but 1% of the picture, {len(rows) - same - near} differ')
    for n, mean, most, part, notes, _ in rows[:a.worst]: print(f'{part * 100:6.2f}% off  mean {mean:6.2f}  most {most:3d}  {n}  {"; ".join(notes)[:110]}')
    if a.json: json.dump([[n, mean, most, part, notes] for n, mean, most, part, notes, _ in rows], open(a.json, 'w'), indent=1, ensure_ascii=False)
    if a.sheet:
        from PIL import Image, ImageDraw
        shown = [r for r in rows[:a.worst] if r[5]]
        sheet = Image.new('RGB', (3 * 250 + 20, 190 * max(1, len(shown))), (40, 40, 40)); draw = ImageDraw.Draw(sheet)
        for i, (n, *_, pics) in enumerate(shown):
            draw.text((6, i * 190 + 2), f'{n}   Photoshop | FotoDraft | apart', (255, 255, 255))
            for j, p in enumerate((pics[1], pics[0], np.repeat(np.clip(pics[2] * 4, 0, 255).astype(np.uint8)[..., None], 3, 2))):
                im = Image.fromarray(p); k = min(240 / im.width, 168 / im.height); im = im.resize((max(1, int(im.width * k)), max(1, int(im.height * k))), Image.NEAREST if k > 1 else Image.BILINEAR)
                sheet.paste(im, (6 + j * 250, i * 190 + 16))
        sheet.save(a.sheet)


if __name__ == '__main__':
    main()
