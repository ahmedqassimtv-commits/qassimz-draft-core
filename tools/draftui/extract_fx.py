"""All 83 FX-* boards share one template: header (name, Folder › Category, GPU / 32-bit / YUV badges), a before /
after picture, a description, how to apply, and the effect's rows as Effect Controls shows them. This reads them all
into one file (draftui/fx/fx_specs.json) that the program uses for every effect - no board is built by hand - and
compares each with the engine's effect of the same name (effects.list), writing docs/FX_COVERAGE.md.

python3 tools/draftui/extract_fx.py [effects_list.json]
"""
import glob, json, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BOARDS = os.path.join(ROOT, 'draftui', 'boards')


def specs():
    out = []
    for f in sorted(glob.glob(os.path.join(BOARDS, 'FX-*.json'))):
        b = json.load(open(f, encoding='utf-8'))
        items = b['items']
        texts = [i for i in items if i['t'] == 'text']
        boxes = [i for i in items if i['t'] == 'box']
        name = next(t['s'] for t in texts if t.get('size') == 18)
        path = next(t['s'] for t in texts if abs(t['y'] - 50) < 2 and t['x'] < 200)
        badges = {}
        for t in texts:
            if t['s'] in ('GPU accelerated', '32-bit colour', 'YUV'):
                badges[t['s']] = t.get('color', '').lower().startswith('#f0a34a')
        desc = next((t['s'] for t in texts if t.get('size') == 12.5 and t['x'] < 470), '')
        apply = next((t['s'] for t in texts if t['x'] >= 110 and t['x'] < 120 and t.get('size') == 11.5), '')
        section = next((t['s'] for t in texts if t['x'] > 480 and t.get('weight') == 600 and t.get('size') == 10.5), '')
        # Effect Controls rows: labels at x ~526, values / controls from x 684
        rows = []
        # A section heading ("Basic Correction", "Curves") is drawn at 522 and semibold; a parameter row at 526 and
        # regular. A heading is not a parameter and must never be read as one: it is a label over the rows under it.
        labels = sorted([t for t in texts if 515 <= t['x'] <= 540 and t['y'] > 205], key=lambda t: t['y'])
        for lab in labels:
            if lab.get('weight') == 600:
                rows.append({'label': lab['s'], 'kind': 'heading', 'value': '', 'indent': False})
                continue
            # A sentence is a note, not a parameter: "This effect has no settings. Use Opacity and blend in Effect
            # Controls to mix it." is the board telling the reader something, and it must not become a disabled control.
            words = lab['s'].split()
            if len(words) > 3 and lab['s'].rstrip().endswith(('.', '\u2026')):
                rows.append({'label': lab['s'], 'kind': 'note', 'value': '', 'indent': False})
                continue
            y = lab['y']
            same = [t for t in texts if t['x'] >= 680 and abs(t['y'] - y) < 3]
            ctl = [x for x in boxes if x['x'] >= 680 and y - 8 <= x['y'] <= y + 10]
            kind, value = 'value', ' '.join(t['s'] for t in sorted(same, key=lambda t: t['x']))
            if any(abs(x['h'] - 3) < 0.6 for x in ctl):
                kind = 'slider'
            elif any(abs(x['h'] - 24) < 0.6 for x in ctl):
                kind = 'choice'
            elif any(abs(x['w'] - 14) < 0.6 and abs(x['h'] - 14) < 0.6 for x in ctl):
                kind = 'checkbox'
                box = next(x for x in ctl if abs(x['w'] - 14) < 0.6)
                value = 'on' if (box.get('fill') or '').lower().startswith('#f0a34a') else 'off'
            rows.append({'label': lab['s'], 'kind': kind, 'value': value, 'indent': round(lab['x']) > 530})
        slug = os.path.basename(f)[3:-5]
        out.append({'slug': slug, 'name': name, 'path': path, 'section': section, 'badges': badges,
                    'description': desc, 'apply': apply, 'icon': 'effects/' + slug, 'rows': rows})
    return out


def norm(s):
    return re.sub(r'[^a-z0-9]', '', s.lower().replace('colour', 'color'))


# A board whose effect the engine has under another name (the engine's name or the Adobe one it replaces).
ALIASES = {'Draft Color': 'Lumetri Color', 'DeHum': 'Hum Remover', 'Horizontal Flip': 'Flip', 'Vertical Flip': 'Flip', 'Colour Balance (RGB)': 'Color Balance'}


def check():
    """The committed table against the boards, row for row. A board that changes and a table that does not is a
    program that draws a row the board no longer has - or misses one it gained - and nothing else would say so."""
    fresh = specs()
    path = os.path.join(ROOT, 'draftui', 'fx', 'fx_specs.json')
    try:
        have = json.load(open(path, encoding='utf-8'))
    except OSError as e:
        print(f'fx table: cannot read {path}: {e}')
        return 1
    # The engine mapping is not on the boards: it comes from effects.list, which this check does not read. Everything
    # the boards own - the name, the folder, the badges, the description and every row - is compared.
    for s in have:
        s.pop('engine', None)
    if fresh == have:
        print(f'fx table: {len(fresh)} effects and {sum(len(s["rows"]) for s in fresh)} rows match the boards')
        return 0
    by = {s['slug']: s for s in have}
    for s in fresh:
        was = by.pop(s['slug'], None)
        if was is None:
            print(f'fx table: {s["slug"]} is on a board and not in the table')
        elif was != s:
            for key in s:
                if was.get(key) != s[key]:
                    print(f'fx table: {s["slug"]}.{key}: table {was.get(key)!r} / boards {s[key]!r}')
    for slug in by:
        print(f'fx table: {slug} is in the table and on no board')
    print('fx table: run python3 tools/draftui/extract_fx.py <effects_list.json> to write it again')
    return 1


def main():
    if len(sys.argv) > 1 and sys.argv[1] == '--check':
        return check()
    data = specs()
    os.makedirs(os.path.join(ROOT, 'draftui', 'fx'), exist_ok=True)
    engine = None
    if len(sys.argv) > 1:
        engine = json.load(open(sys.argv[1]))['result']
    if engine:
        allfx = [dict(e, group='video') for e in engine['video']] + [dict(e, group='audio') for e in engine['audio']]
        for s in data:
            hit = None
            for e in allfx:
                names = {norm(e['name']), norm(e.get('replaces') or '')} - {''}
                wanted = {norm(s['name']), norm(ALIASES.get(s['name'], ''))} - {''}
                if names & wanted:
                    hit = e
                    break
            s['engine'] = hit['type'] if hit else None
    json.dump(data, open(os.path.join(ROOT, 'draftui', 'fx', 'fx_specs.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
    if engine:
        have = [s for s in data if s.get('engine')]
        miss = [s for s in data if not s.get('engine')]
        lines = ['# FX boards and the engine', '',
                 'Made by `tools/draftui/extract_fx.py` from the 83 FX-* boards (one template) and the engine\'s `effects.list`.', '',
                 f'- In the engine: **{len(have)}** of {len(data)}', f'- Not in the engine yet: **{len(miss)}**', '',
                 '## In the engine', '', '| Board | Engine type | Board rows |', '|---|---|---|']
        lines += [f"| {s['name']} ({s['path']}) | `{s['engine']}` | {', '.join(r['label'] for r in s['rows'])} |" for s in have]
        lines += ['', '## Not in the engine yet', '', '| Board | Folder | Board rows |', '|---|---|---|']
        lines += [f"| {s['name']} | {s['path']} | {', '.join(r['label'] for r in s['rows'])} |" for s in miss]
        open(os.path.join(ROOT, 'docs', 'FX_COVERAGE.md'), 'w', encoding='utf-8').write('\n'.join(lines) + '\n')
        print(len(data), 'boards;', len(have), 'in the engine;', len(miss), 'missing')
    else:
        print(len(data), 'boards')


if __name__ == '__main__':
    sys.exit(main() or 0)
