"""Open (or screenshot) the FilmDraft Pro QML without building the C++ app.

    pip install PySide6
    python tools/preview.py                 # opens the window
    python tools/preview.py --shot out.png  # renders offscreen and saves a PNG
"""
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
QML = ROOT / "qml"

if "--shot" in sys.argv:
    os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QTimer, QUrl
from PySide6.QtGui import QGuiApplication, QFontDatabase
from PySide6.QtQml import QQmlApplicationEngine
from PySide6.QtQuick import QQuickWindow  # noqa: F401  (gives rootObjects() its Quick type)

app = QGuiApplication(sys.argv)
for f in (ROOT / "fonts").glob("*.ttf"):
    QFontDatabase.addApplicationFont(str(f))

engine = QQmlApplicationEngine()
engine.addImportPath(str(QML))
errors = []
engine.warnings.connect(lambda ws: errors.extend(w.toString() for w in ws))
engine.load(QUrl.fromLocalFile(str(QML / "Main.qml")))
if not engine.rootObjects():
    print("\n".join(errors) or "QML failed to load")
    sys.exit(1)

if "--shot" in sys.argv:
    out = sys.argv[sys.argv.index("--shot") + 1]
    win = engine.rootObjects()[0]
    if "--size" in sys.argv:
        w, h = sys.argv[sys.argv.index("--size") + 1].split("x")
        win.resize(int(w), int(h))

    def grab():
        try:
            img = win.grabWindow()
        except Exception as e:
            print("could not grab:", e)
            app.exit(1)
            return
        img.save(out)
        for e in errors:
            print("warning:", e)
        print("saved", out, img.width(), "x", img.height())
        app.quit()

    QTimer.singleShot(900, grab)

sys.exit(app.exec())
