"""Every standard-library name a file uses must come from a header it includes (itself, or through the project's
own headers it includes). GCC and Clang pull many headers in through others, MSVC does not, so a missing
<array> builds on Linux and breaks the Windows build. This catches it before a push.

python3 tools/ci/check_includes.py [paths...]   (default: apps/filmdraft-2027 apps/fotodraft-2027 apps/shared draftui sdk/src engine/src/photo engine/include/qd/photo)
"""
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
NEEDS = {
    'array': [r'std::array\b'], 'map': [r'std::map\b'], 'set': [r'std::set\b'], 'unordered_map': [r'std::unordered_map\b'],
    'unordered_set': [r'std::unordered_set\b'], 'functional': [r'std::function\b'], 'thread': [r'std::thread\b'],
    'optional': [r'std::optional\b'], 'memory': [r'std::(unique_ptr|shared_ptr|weak_ptr|make_shared|make_unique)\b'],
    'atomic': [r'std::atomic\b'], 'mutex': [r'std::(mutex|lock_guard|unique_lock|scoped_lock)\b'], 'chrono': [r'std::chrono\b'],
    'filesystem': [r'std::filesystem\b'], 'fstream': [r'std::(ifstream|ofstream|fstream)\b'],
    'sstream': [r'std::(stringstream|istringstream|ostringstream)\b'],
    'algorithm': [r'std::(sort|find|find_if|clamp|min_element|max_element|any_of|all_of|none_of|count_if|remove_if|transform|reverse|unique|stable_sort|lower_bound|upper_bound|fill|copy_if)\b'],
    'vector': [r'std::vector\b'], 'string': [r'std::(string|to_string|stoi|stod)\b'], 'string_view': [r'std::string_view\b'],
    'utility': [r'std::(pair|move|swap|exchange)\b'], 'cstdio': [r'std::(snprintf|printf|fopen|fprintf)\b'],
    'cmath': [r'std::(abs|lround|llround|round|floor|ceil|pow|sqrt|sin|cos|atan2|hypot|log10|fmod|isfinite)\b'],
    'cstdlib': [r'std::(strtoull|strtol|atof|atoi|getenv)\b'], 'cctype': [r'std::(tolower|toupper|isalnum|isalpha|isdigit|isspace)\b'],
    'ctime': [r'std::(time|strftime|localtime|time_t)\b'], 'limits': [r'std::numeric_limits\b'], 'numeric': [r'std::(accumulate|iota)\b'],
    'cstring': [r'std::(memcpy|memset|strlen|strcmp)\b'], 'cstdint': [r'std::u?int(8|16|32|64)_t\b'], 'deque': [r'std::deque\b'],
    'variant': [r'std::(variant|visit|get_if)\b'], 'tuple': [r'std::(tuple|tie)\b'], 'iterator': [r'std::(istreambuf_iterator|back_inserter)\b'],
}
# a header that brings another with it by the standard's own rule
IMPLIES = {'string': {'string_view'}, 'memory': set(), 'map': {'utility'}, 'iostream': {'string'}}
INC = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', re.M)


def includes(path, seen):
    if path in seen or not os.path.exists(path):
        return set()
    seen.add(path)
    text = open(path, encoding='utf-8', errors='replace').read()
    out = set()
    for kind, name in INC.findall(text):
        if kind == '<':
            out.add(name)
            out |= IMPLIES.get(name, set())
        else:  # the project's own headers, followed
            for base in (os.path.dirname(path), os.path.join(ROOT, 'engine', 'include'), os.path.join(ROOT, 'sdk', 'include'),
                         os.path.join(ROOT, 'draftui', 'include'), os.path.join(ROOT, 'apps', 'filmdraft-2027', 'ui'),
                         os.path.join(ROOT, 'apps', 'fotodraft-2027', 'ui')):
                p = os.path.join(base, name)
                if os.path.exists(p):
                    out |= includes(os.path.normpath(p), seen)
                    break
    return out


def strip(text):
    text = re.sub(r'//[^\n]*', '', text)
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'"(\\.|[^"\\])*"', '""', text)


def main():
    roots = sys.argv[1:] or ['apps/filmdraft-2027', 'apps/fotodraft-2027', 'apps/shared', 'draftui', 'sdk/src', 'engine/src/photo', 'engine/include/qd/photo']
    bad = 0
    for r in roots:
        for d, _, files in os.walk(os.path.join(ROOT, r)):
            for f in files:
                if not f.endswith(('.cpp', '.h', '.hpp')):
                    continue
                p = os.path.join(d, f)
                have = includes(p, set())
                code = strip(open(p, encoding='utf-8', errors='replace').read())
                for header, pats in NEEDS.items():
                    if header in have:
                        continue
                    for pat in pats:
                        m = re.search(pat, code)
                        if m:
                            print(f'{os.path.relpath(p, ROOT)}: uses {m.group(0)} without #include <{header}>')
                            bad += 1
                            break
    # windows.h defines these as macros: a name like near() or small compiles on Linux and breaks MSVC
    macros = re.compile(r'\b(near|far|small|interface|ERROR|DELETE|IN|OUT|OPTIONAL|CALLBACK|min|max)\s*\(')
    for r in roots:
        for d, _, files in os.walk(os.path.join(ROOT, r)):
            for f in files:
                if not f.endswith(('.cpp', '.h')):
                    continue
                p = os.path.join(d, f)
                text = open(p, encoding='utf-8', errors='replace').read()
                named = 'windows.h' in text.lower()
                if not named and not f.endswith('.h'):
                    continue
                code = strip(text)
                # near and far are macros that expand to nothing, so a variable of that name vanishes. A header is read
                # after windows.h in some program or other, whatever it includes itself.
                for m in re.finditer(r'\b(near|far)\s*[=;,)&|<>+*/-]', code):
                    print(f'{os.path.relpath(p, ROOT)}: "{m.group(1)}" is a macro in windows.h')
                    bad += 1
                if not named:
                    continue
                for m in macros.finditer(code):
                    word = m.group(1)
                    before = code[max(0, m.start() - 6):m.start()]
                    if word in ('min', 'max') and ('std::' in before or '(std::' in code[m.start() - 7:m.start()]):
                        continue
                    if word in ('min', 'max') and 'NOMINMAX' in text:
                        continue
                    print(f'{os.path.relpath(p, ROOT)}: "{word}" is a macro in windows.h')
                    bad += 1
    if bad:
        sys.exit(f'check_includes: {bad} problems that break the MSVC build (missing standard headers, windows.h macros)')
    print('check_includes: every standard name has its header')


if __name__ == '__main__':
    main()
