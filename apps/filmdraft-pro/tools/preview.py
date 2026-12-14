"""Open (or screenshot) the whole FilmDraft Pro interface without building the C++ app.

    pip install PySide6
    python tools/preview.py                          # opens the window; every command is printed
    python tools/preview.py --shot out.png           # renders offscreen and saves a PNG
    python tools/preview.py --shot out.png --size 1600x1000 --cmd ui.workspace '{"name": "Audio"}'

--cmd can be repeated; each one is sent through Cmd.run before the picture is taken.
A small Python stand-in engine is exposed as "fdEngine", the same way main.cpp exposes the C++ one.
"""
import json
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
QML = ROOT / "qml"
argv = sys.argv[1:]

if "--shot" in argv:
    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QObject, QTimer, QUrl, Slot
from PySide6.QtGui import QFont, QFontDatabase, QGuiApplication
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtQuick import QQuickWindow  # noqa: F401  (gives rootObjects() its Quick type)


class PreviewEngine(QObject):
    """Prints what the interface asks for. Replace with the real engine."""

    @Slot(str, "QVariantMap")
    def execute(self, command, args):
        if not command.startswith("ui."):
            print("engine:", command, json.dumps(args, ensure_ascii=False, default=str))


app = QGuiApplication(sys.argv)
app.setApplicationName("FilmDraft Pro")
for f in (ROOT / "fonts").glob("*.ttf"):
    QFontDatabase.addApplicationFont(str(f))
QFont.insertSubstitution("ZT Nature", "Vazirmatn")   # Arabic text in a ZT Nature field falls back to Vazirmatn
QGuiApplication.setFont(QFont("ZT Nature", 10))

engine = QQmlApplicationEngine()
preview_engine = PreviewEngine()
engine.rootContext().setContextProperty("fdEngine", preview_engine)
engine.addImportPath(str(QML))
errors = []
engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
engine.load(QUrl.fromLocalFile(str(QML / "Main.qml")))
if not engine.rootObjects():
    print("\n".join(errors) or "QML failed to load")
    sys.exit(1)
win = engine.rootObjects()[0]

if "--size" in argv:
    w, h = argv[argv.index("--size") + 1].split("x")
    win.resize(int(w), int(h))

# commands to send before showing / grabbing
cmds = [(argv[i + 1], json.loads(argv[i + 2]) if i + 2 < len(argv) and argv[i + 2].startswith("{") else {})
        for i, a in enumerate(argv) if a == "--cmd"]
if cmds:
    from PySide6.QtQml import QQmlComponent
    runner = QQmlComponent(engine)
    runner.setData(b"import QtQuick\nimport FilmDraft\nQtObject { function run(id, a) { Cmd.run(id, a) } }", QUrl())
    obj = runner.create()
    def send():
        for cid, cargs in cmds:
            obj.run(cid, cargs)
    QTimer.singleShot(300, send)

if "--shot" in argv:
    out = argv[argv.index("--shot") + 1]

    def grab():
        win.grabWindow().save(out)
        for e in sorted(set(errors)):
            print("warning:", e)
        print("saved", out)
        app.quit()

    QTimer.singleShot(int(os.environ.get("SHOT_DELAY", "1200")), grab)

sys.exit(app.exec())
