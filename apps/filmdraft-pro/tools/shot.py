"""Screenshot one component, offscreen, to check it renders.

    python tools/shot.py HomeScreen out.png [--size 1440x900] [--props '{"key": value}']

A Popup-based dialog (name ends in Dialog) is opened inside an empty window.
"""
import json
import os
import sys
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QTimer, QUrl
from PySide6.QtGui import QFont, QFontDatabase, QGuiApplication
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtQuick import QQuickWindow  # noqa: F401

ROOT = Path(__file__).resolve().parent.parent
name, out = sys.argv[1], sys.argv[2]
size = sys.argv[sys.argv.index("--size") + 1].split("x") if "--size" in sys.argv else ["1440", "900"]
props = json.loads(sys.argv[sys.argv.index("--props") + 1]) if "--props" in sys.argv else {}

app = QGuiApplication(sys.argv)
for f in (ROOT / "fonts").glob("*.ttf"):
    QFontDatabase.addApplicationFont(str(f))
QFont.insertSubstitution("ZT Nature", "Vazirmatn")
QGuiApplication.setFont(QFont("ZT Nature", 10))

is_dialog = name.endswith("Dialog")
prop_text = "".join(f"\n        {k}: {json.dumps(v)}" for k, v in props.items())
body = (f"    {name} {{ id: d{prop_text}\n        Component.onCompleted: open() }}" if is_dialog
        else f"    {name} {{ anchors.fill: parent{prop_text} }}")
src = f"""import QtQuick
import QtQuick.Controls.Basic
import FilmDraft
ApplicationWindow {{
    width: {size[0]}; height: {size[1]}; visible: true; color: Theme.pasteboard
{body}
}}
"""
tmp = ROOT / "tools" / "_shot.qml"
tmp.write_text(src)
engine = QQmlApplicationEngine()
engine.addImportPath(str(ROOT / "qml"))
warnings = []
engine.warnings.connect(lambda ws: warnings.extend(w.toString() for w in ws))
engine.load(QUrl.fromLocalFile(str(tmp)))
if not engine.rootObjects():
    print("\n".join(warnings) or "failed to load")
    sys.exit(1)
win = engine.rootObjects()[0]


def grab():
    win.grabWindow().save(out)
    for w in sorted(set(warnings)):
        print("warning:", w)
    print("saved", out)
    app.quit()


QTimer.singleShot(int(os.environ.get("SHOT_DELAY", "700")), grab)
app.exec()
