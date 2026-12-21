"""The board's name for a parameter, and the engine's name for the same one.

Effect Controls matches a board row to an engine parameter by the label, so where the two word it differently the row
is drawn disabled although the engine has the parameter behind it. This reads the audit's own output - the lines
`FXMAP <type> <board label> <engine labels...>` that the audit test prints for every row it could not match - and
writes the pairs it can resolve by rule into apps/filmdraft-2027/ui/FxNames.cpp. Nothing here is typed by hand, and a
row it cannot resolve is left out: a guessed pair is worse than a disabled row, because a disabled row tells the truth.

python3 tools/draftui/gen_fx_names.py <audit-log-lines.txt> [--check]
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'apps', 'filmdraft-2027', 'ui', 'FxNames.cpp')

# Words that carry no meaning in a parameter's name; the two sides use them differently and neither is wrong.
STOP = {'the', 'of', 'a', 'an', 'to', 'with', 'and', 'colour', 'color', 'level', 'levels', 'value'}


def words(s):
    return [w for w in re.findall(r'[a-z0-9]+', s.lower()) if w not in STOP]


def read(lines):
    """(type, board label, [engine labels]) from the audit's FXMAP lines, in the order they were printed."""
    out = []
    for line in lines:
        if not line.startswith('FXMAP\t'):
            continue
        parts = line.rstrip('\n').split('\t')
        if len(parts) < 4:
            continue
        out.append((parts[1], parts[2], [x.strip() for x in parts[3].split(';') if x.strip()]))
    return out


def resolve(board, engine_labels):
    """The engine's name for a board row, by rule, or None. Order-insensitive first, then one word apart, and only
    when exactly one engine label can be meant - two candidates is not a resolution, it is a guess."""
    want = sorted(words(board))
    if not want:
        return None
    exact = [e for e in engine_labels if sorted(words(e)) == want]
    if len(exact) == 1:
        return exact[0]
    if exact:
        return None
    near = []
    for e in engine_labels:
        have = sorted(words(e))
        if abs(len(have) - len(want)) <= 1 and (set(want) <= set(have) or set(have) <= set(want)):
            near.append(e)
    return near[0] if len(near) == 1 else None


def render(pairs):
    lines = ['// FilmDraft Pro 2027 - the board\'s name for a parameter and the engine\'s name for the same one.',
             '//',
             '// Effect Controls matches a board row to an engine parameter by its label, so a row the two sides word',
             '// differently was drawn disabled although the engine had the parameter behind it. These pairs are generated',
             '// by tools/draftui/gen_fx_names.py from the audit\'s own output - the labels the engine really gave each',
             '// effect - and never typed. A row with no pair here stays disabled and says why, which is the truth.',
             '#include "Editor.h"',
             '',
             'namespace fd {',
             'namespace {',
             'struct FxName {',
             '    const char* type;   // the engine\'s effect type',
             '    const char* board;  // the row\'s label on the board',
             '    const char* engine; // the label the engine gives that parameter',
             '};',
             'constexpr FxName kFxNames[] = {']
    for t, b, e in pairs:
        lines.append(f'    {{"{t}", "{b}", "{e}"}},')
    lines += ['};',
              '}  // namespace',
              '',
              '// The engine\'s label for a board row of this effect, or nullptr when the two sides have no pair here.',
              'const char* fxEngineName(const std::string& type, const std::string& board) {',
              '    for (const auto& p : kFxNames)',
              '        if (type == p.type && board == p.board) return p.engine;',
              '    return nullptr;',
              '}',
              '}  // namespace fd',
              '']
    return '\n'.join(lines)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    lines = open(sys.argv[1], encoding='utf-8', errors='replace').read().splitlines()
    rows = read(lines)
    pairs, unresolved = [], []
    # One engine parameter can back one row: a pair naming a parameter an earlier row already took would be a pair that
    # can never be live, and the panel would still draw its row disabled. Strobe Light is the case - the board draws
    # three rows and the engine has one parameter - so two of its three pairs are dropped and those rows stay disabled.
    taken = set()
    for t, b, labels in rows:
        e = resolve(b, labels)
        if e and (t, e) not in taken:
            taken.add((t, e))
            pairs.append((t, b, e))
        else:
            unresolved.append((t, b, labels if not e else labels))
    pairs.sort()
    text = render(pairs)
    if '--check' in sys.argv:
        have = open(OUT, encoding='utf-8').read() if os.path.exists(OUT) else ''
        if have != text:
            print(f'fx names: {OUT} does not match the audit ({len(pairs)} pairs resolve)')
            return 1
        print(f'fx names: {len(pairs)} pairs match the audit')
        return 0
    open(OUT, 'w', encoding='utf-8').write(text)
    print(f'{len(rows)} unmatched rows from the audit: {len(pairs)} resolve into pairs, {len(unresolved)} do not')
    for t, b, labels in unresolved:
        print(f'  unresolved  {t:34} "{b}"   engine: {", ".join(labels)[:90]}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
