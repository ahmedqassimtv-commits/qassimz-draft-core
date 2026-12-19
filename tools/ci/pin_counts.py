"""Pins the test counts the CI jobs measured for a commit (the count gate's "measured N" lines), so counts are never
worked out by hand. Only jobs whose tests all passed are taken.

python3 tools/ci/pin_counts.py <commit sha>
"""
import json, os, re, subprocess, sys

REPO = 'ahmedqassimtv-commits/qassimz-draft-core'
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def gh(*args):
    return subprocess.run(['gh', 'api', *args], check=True, capture_output=True, text=True).stdout


def main():
    sha = sys.argv[1]
    runs = json.loads(gh(f'repos/{REPO}/commits/{sha}/check-runs'))['check_runs']
    path = os.path.join(ROOT, '.github', 'expected_counts.json')
    counts = json.load(open(path, encoding='utf-8'))
    changed = {}
    for r in runs:
        if r['status'] != 'completed':
            print('still running:', r['name'])
            continue
        log = gh(f'repos/{REPO}/actions/jobs/{r["id"]}/logs')
        if re.search(r'count gate: [1-9]\d* qd-tests checks failed', log) or re.search(r'error C\d+|error LNK', log):
            print('not taken (failed tests or build):', r['name'])
            continue
        for key, measured in re.findall(r'count gate (\w+): measured (\d+), pinned \d+', log):
            if counts.get(key) != int(measured):
                changed[key] = (counts.get(key), int(measured))
                counts[key] = int(measured)
    json.dump(counts, open(path, 'w', encoding='utf-8'), indent=2, ensure_ascii=False)
    open(path, 'a').write('\n')
    for k, (a, b) in changed.items():
        print(f'{k}: {a} -> {b}')
    if not changed:
        print('counts already match')


if __name__ == '__main__':
    main()
