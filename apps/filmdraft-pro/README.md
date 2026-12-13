# FilmDraft Pro · واجهة Qt / QML

واجهة **FilmDraft Pro** (مساحة Edit كاملة) جاهزة تتدمج في المحرك.
نفس ألوان التصميم الأصلية (الأزرق `#4069FD`)، ولوجو EffectDraft الأب جنب اسم البرنامج في الشريط العلوي.

## اللي في الحزمة

```
FilmDraftPro-QML/
├─ CMakeLists.txt          بناء التطبيق (Qt 6.4 أو أحدث)
├─ src/main.cpp            نقطة البداية: الخطوط، الأيقونة، تحميل Main.qml
├─ qml/
│  ├─ Main.qml             النافذة الرئيسية
│  └─ FilmDraft/           الموديول  (import FilmDraft)
│     ├─ Theme.qml         كل الألوان والمقاسات (Singleton)
│     ├─ Icon.qml + IconData.js   106 أيقونة فيكتور
│     ├─ BrandSymbol.qml   رمز EffectDraft
│     ├─ Ed*.qml           العناصر الأساسية: Button, IconButton, Segmented, Tabs, Slider, Switch, SearchField, Panel
│     ├─ AppHeader.qml     الشريط العلوي
│     ├─ ToolRail.qml      شريط الأدوات
│     ├─ MediaPanel.qml / MediaTile.qml
│     ├─ ViewerPanel.qml   الشاشة + أزرار التشغيل
│     ├─ InspectorPanel.qml / PropertyRow.qml
│     ├─ TimelinePanel.qml / TrackHeader.qml / ClipItem.qml
│     └─ EditWorkspace.qml الشاشة كلها مجمّعة
├─ fonts/                  IBM Plex Sans / Mono / Sans Arabic + رخصة OFL
├─ assets/icons/           نفس الأيقونات SVG (currentColor)
├─ assets/brand/           رمز EffectDraft + أيقونة التطبيق (16 → 1024)
├─ tokens.json             نفس قيم Theme بصيغة JSON
└─ tools/preview.py        فتح الواجهة أو تصويرها من غير بناء C++
```

## التشغيل

**بناء C++:**

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/FilmDraftPro
```

متطلبات: Qt 6.4+ بموديولات Gui, Qml, Quick, QuickControls2, و QtQuick.Shapes.
على Qt 6.6+ الأيقونات بتترسم بـ Curve Renderer (أنعم)، وعلى الأقدم بتترسم بـ multisampling تلقائي.

**معاينة سريعة (Python):**

```bash
pip install PySide6
python tools/preview.py                       # يفتح النافذة
python tools/preview.py --shot out.png        # صورة من غير شاشة
python tools/preview.py --shot out.png --size 1100x720
```

## الربط بالمحرك

كل لوحة بتاخد بياناتها من properties وبتطلع signals. `EditWorkspace` بيكشف اللوحات بأسماء:
`header`, `tools`, `media`, `viewer`, `inspector`, `timeline`.

### 1. صورة الفيديو

حط عنصر العرض بتاعك (VideoOutput أو QQuickItem من المحرك) جوه `viewer.videoSurface`، وساعتها الـ placeholder بيختفي:

```qml
EditWorkspace {
    id: edit
    viewer.videoSurface: [ EngineFrameItem { anchors.fill: parent; engine: playback } ]
}
```

| Property | معناه |
|---|---|
| `timecode` | التايم كود المعروض في الشاشة |
| `frameRate` | نص الفريم ريت |
| `aspect` | نسبة الأبعاد (16/9 افتراضي) |
| `playing` | حالة التشغيل |
| `progress` | 0..1 مكان رأس التشغيل في الشريط الصغير |

Signals: `playToggled`, `stepBack`, `stepForward`, `goStart`, `goEnd`, `markIn`, `markOut`.

### 2. التايم لاين

```qml
edit.timeline.tracks: engineTracks     // نفس الشكل تحت
edit.timeline.playhead: playback.position / sequence.duration
edit.timeline.onPlayheadMoved: (p) => playback.seek(p * sequence.duration)
edit.timeline.onClipSelected: (trackId, index) => selection.select(trackId, index)
```

شكل البيانات (المواضع نسبة من 0 لـ 1 من المدة الظاهرة):

```js
{ id: "V1", name: "Main", height: 44, targeted: true, audio: false,
  clips: [ { start: 0.224, length: 0.25, label: "Felucca_Wide",
             color: "blue", video: true, fx: true, selected: true } ] }
```

ألوان الكليبات من `Theme.labels`: blue, purple, seafoam, celery, turquoise, fuchsia, …
للصوت: `ClipItem.waveform` بياخد مصفوفة قمم 0..1 من المحرك؛ لو فاضية بيترسم شكل تجريبي.

خصائص تانية: `timecode`, `ticks`, `renderBar`, `inPoint`, `outPoint`, `showRange`, `headerWidth`.

### 3. المكتبة (Media)

`edit.media.clips` مصفوفة:
```js
{ name, meta, duration, label, top, bottom, thumbnail }   // thumbnail = رابط صورة؛ top/bottom لون مؤقت لحد ما الصورة تيجي
```

### 4. الـ Inspector

`clipName`, `clipMeta`, `groups` (مجموعات Transform/Opacity/Time وصفوفها)، `effects` (اسم + تشغيل/إيقاف).
كل `PropertyRow` بيطلع `valueMoved(v)` و `keyframeToggled()`.

### 5. الشريط العلوي

`projectName`, `saveState`, `currentWorkspace` · Signals: `workspaceActivated(index)`, `menuActivated(name)`, `exportClicked()`.

## ملاحظات

- الألوان كلها في `Theme.qml`؛ أي تعديل هناك بيمشي على الواجهة كلها. `tokens.json` نسخة منها لأي أداة تانية.
- النافذة بتتظبط تلقائي لحد 1100×720: حالة المشروع وبعض القوايم وأزرار ثانوية بتختفي في المساحات الصغيرة.
- البيانات الموجودة دلوقتي (Nile Documentary وغيره) تجريبية، مكانها في `EditWorkspace.qml`، واستبدلها بموديلات المحرك.
- الخطوط تحت رخصة SIL OFL (الملف في `fonts/`).
- الشاشات التانية (Color, Audio, Titles, Export) لسه مش في الحزمة دي؛ زرار التبديل موجود وبيطلع `workspaceActivated`.
