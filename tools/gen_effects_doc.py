#!/usr/bin/env python3
"""Regenerates docs/EFFECTS_LIBRARY.md from the engine's own registry.
Usage: python3 tools/gen_effects_doc.py build/qdraft-cli > docs/EFFECTS_LIBRARY.md"""
import json, subprocess, sys
from collections import OrderedDict

cli = sys.argv[1] if len(sys.argv) > 1 else "build/qdraft-cli"
out = subprocess.run([cli, "bridge", '{"id":1,"method":"effects.list"}'], capture_output=True, text=True).stdout
lib = json.loads(out)["result"]

def table(items, gpu_col):
    groups = OrderedDict()
    for e in items:
        groups.setdefault(e["category"], []).append(e)
    lines = []
    for cat, es in groups.items():
        lines.append(f"\n### {cat}\n")
        lines.append("| المؤثر | المعرّف (type) | يقابل في أدوبي | GPU |" if gpu_col else "| المؤثر | المعرّف (type) | يقابل في أدوبي |")
        lines.append("|---|---|---|---|" if gpu_col else "|---|---|---|")
        for e in es:
            row = f"| {e['name']} | `{e['type']}` | {e.get('replaces') or '—'} |"
            if gpu_col:
                row += " ✅ |" if e.get("gpu") else " CPU |"
            lines.append(row)
    return "\n".join(lines)

video = [e for e in lib["video"] if e["kind"] == "video"]
trans = [e for e in lib["video"] if e["kind"] == "transition"]
gens = [e for e in lib["video"] if e["kind"] in ("generator", "composite")]
gpu = sum(1 for e in lib["video"] if e.get("gpu"))
print("# مكتبة المؤثرات (Effects Library)\n")
print("> هذا الملف يُولَّد تلقائياً من المحرك نفسه: `python3 tools/gen_effects_doc.py build/qdraft-cli`\n")
print(f"- مؤثرات فيديو: **{len(video)}**\n- انتقالات: **{len(trans)}**\n- مولّدات وعُقد تركيب: **{len(gens)}**\n- مؤثرات صوت: **{len(lib['audio'])}**\n- تعمل على كرت الشاشة (GPU): **{gpu}**، والباقي على المعالج (CPU) بنتائج مطابقة\n")
print("عمود \"يقابل في أدوبي\" هو ما يستخدمه مستورد ملفات بريمير وأفتر إفكتس لتحويل المؤثر تلقائياً إلى مقابله عندنا.\n")
print("## مؤثرات الفيديو"); print(table(video, True))
print("\n## الانتقالات"); print(table(trans, True))
print("\n## المولّدات والتركيب"); print(table(gens, True))
print("\n## مؤثرات الصوت\n\nالصوت يُعالج على المعالج (CPU)، وهذا هو المعيار في كل برامج الصوت الاحترافية."); print(table(lib["audio"], False))
