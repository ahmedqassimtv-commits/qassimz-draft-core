# FilmDraft Pro · الواجهة الكاملة (Qt 6 / QML)

الواجهة كاملة لبرنامج المونتاج **FilmDraft Pro**: الشاشة الرئيسية و7 مساحات عمل وكل النوافذ،
جاهزة تتركّب على المحرك. اتجربت على **Qt 6.4** (بناء C++ وتشغيل) وعلى Qt 6.12 (معاينة PySide6).

- اللون الأساسي للواجهة الأزرق الأصلي `#4069FD`.
- لوجو البرنامج جوه الواجهة هو رمز **FilmDraft Pro** نفسه بلونه الكهرماني `#F0A34A`،
  مرسوم على خلفية الواجهة مباشرة من غير مربع ملوّن، ومن غير لوجو EffectDraft بتاع الشركة.
  جملة "An EffectDraft product" بس في الشاشة الرئيسية وشاشة About.
- الخطوط: **ZT Nature** للواجهة والأرقام (التايم كود الشغال بيتكتب كل رقم في خانة ثابتة عشان ما يتهزش)، **Vazirmatn** للعربي
  (أي نص عربي في خانة ZT Nature بيترسم بـ Vazirmatn تلقائي). رخص الخطين جوه `fonts/`.

## اللي في الواجهة

| الجزء | الملف | فيه إيه |
|---|---|---|
| الشاشة الرئيسية | `HomeScreen` | مشروع جديد، فتح، قوالب، آخر المشاريع |
| الشريط العلوي | `AppHeader` | رمز البرنامج، قوائم File / Edit / Clip / Timeline / Marker / Effects / View / Window / Help بالاختصارات، مساحات العمل، حالة الحفظ، زر Export |
| Edit | `EditWorkspace` | أدوات، Media (bins، list / icons / freeform، ألوان labels، قوائم كليك يمين)، Viewer (Source / Timeline، compare + wipe، trim two-up، slip / slide four-up، safe margins، dropped frames، in / out، insert / overwrite، lift / extract)، Inspector، Timeline (patch / target / lock / sync / mute / solo، markers، render bar، snap، linked)، Markers، Index |
| Color | `ColorWorkspace` + `ColorLooks` `ColorMatch` `ColorMapView` | لقطات، wipe و compare، scopes (waveform / vectorscope / curves / histogram)، operations بمستويات Clip / Group / Timeline، Basic / Ranges / Hue shifts / Detail، Looks، Match، Map |
| Audio | `AudioWorkspace` | Sound panel (Dialogue / Music / Effects / Ambience، تصليح الصوت)، mixer بـ inserts و pan و fader و M / S / R، Loudness بأهداف Streaming / Web / Broadcast، timeline صوت |
| Text | `TextWorkspace` | Transcript بالمتكلمين وحذف الوقفات والكلمات الزيادة، Captions بلغات (عربي RTL)، قواعد القراءة، تصدير |
| Titles | `TitlesWorkspace` | قوالب، طبقات، معاينة، خصائص النص والعربي والـ layout والأنيميشن |
| Effects | `EffectsWorkspace` | مكتبة Video / Audio / Transitions / Saved، effect controls بالـ keyframes، رسم القيمة، easing |
| Export | `ExportWorkspace` | وجهات متعددة مرة واحدة (ملف، YouTube، Reels، TikTok، مربع، صوت بس، GIF)، bitrate، overlays، صيغ الصوت MP3 / WAV / AAC / AIFF، GIF، معاينة، range، queue |
| نوافذ | `*Dialog` | New project، New timeline، Import، Find، Subclip، Simplify، Render progress، Preferences (6 أقسام)، Keyboard shortcuts (خريطة كيبورد)، Confirm، About |
| عناصر مشتركة | `Ed*`، `TimecodeField`، `XYPad`، `Fader`، `Knob`، `LevelMeter`، `ScopeView`، `Icon` (106 أيقونة)، `ProductSymbol` | |

## التشغيل

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/FilmDraftPro
```

متطلبات: Qt 6.4 أو أحدث، بموديولات Gui و Qml و Quick و QuickControls2 (و QtQuick.Shapes و QtQuick.Layouts).
على Qt 6.6+ الأيقونات بتترسم بالـ Curve Renderer، وعلى الأقدم بـ multisampling تلقائي.
النسخة اللي بتظهر في Home و About جاية من `project(... VERSION ...)` في `CMakeLists.txt`.

**معاينة من غير بناء C++:**

```bash
pip install PySide6
python tools/preview.py                                   # يفتح الواجهة ويطبع كل أمر بيطلع منها
python tools/preview.py --shot out.png --cmd ui.workspace '{"name": "Color"}'
python tools/shot.py AudioWorkspace out.png               # يصوّر جزء لوحده
```

## الربط بالمحرك

### 1. الأوامر (الواجهة ← المحرك)

كل زرار وقائمة واختصار ونافذة بينادي `Cmd.run(id, args)`.
- الأوامر اللي بتبدأ بـ `ui.` الواجهة بتنفذها لوحدها (تفتح نافذة، تغيّر مساحة العمل، تخفي لوحة).
- أي أمر تاني بيروح للمحرك على `execute(id, args)`.

`src/FilmDraftEngine.h` هو العقد الوحيد:

```cpp
class MyEngine : public FilmDraftEngine {
    Q_OBJECT
public:
    Q_INVOKABLE void execute(const QString &id, const QVariantMap &args) override {
        if (id == "transport.togglePlay") player.toggle();
        else if (id == "mark.in")         timeline.markIn();
        else if (id == "export.start")    exporter.start(args["destinations"].toStringList(), args["settings"].toMap());
        // ...
    }
};
```

البرنامج دلوقتي شغال على المحرك الحقيقي: `src/DraftCoreEngine.cpp` بياخد الأوامر وينفذها على Draft Core
عن طريق الـ C API بس (`qassimz/draft.h`، مكتبة `QassimzDraftCore`)، وبعدين يكتب الحالة في الواجهة.
المتوصل لحد دلوقتي (المرحلة 1): مشروع جديد وفتح وحفظ وحفظ باسم وحفظ نسخة وقفل، قايمة المشاريع الأخيرة،
سؤال "تحفظ التغييرات؟"، الاستيراد من نافذة الملفات بتاعة النظام، الـ bins، الألوان، المسح، الصور المصغرة،
والتراجع والإعادة. أي أمر لسه ما اتوصلش بيتطبع في الـ log زي `LoggingEngine`.
للفحص من غير ما حد يضغط: `FILMDRAFT_SCRIPT=steps.json` بيشغّل أوامر بالترتيب، مع `FILMDRAFT_SHOT=shot.png`.
**`COMMANDS.md`** فيه الـ 221 أمر كلهم: الاسم، طالع من أنهي ملف، والـ args.
لو زودت زرار جديد شغّل `python tools/gen_commands.py` يحدّث القايمة.

### 2. الحالة (المحرك ← الواجهة)

النافذة الرئيسية بتكشف كل مساحة عمل بـ property، والمحرك يكتب فيها مباشرة:

```cpp
QObject *win = engine.rootObjects().first();
win->property("headerBar").value<QObject*>()->setProperty("projectName", "Nile Documentary");
QQmlProperty::write(win, "editWorkspace.viewer.playing", true);
QQmlProperty::write(win, "editWorkspace.timeline.playhead", 0.42);
```

| من النافذة | أهم الـ properties |
|---|---|
| `headerBar` | `projectName` `timelineName` `saveState` `currentWorkspace` |
| `homeView` | `userName` `recent` `templates` |
| `editWorkspace.viewer` | `videoSurface` `playing` `frames` `fps` `duration` `progress` `inPos` `outPos` `mode` `droppedFrames` `zoom` `resolution` |
| `editWorkspace.timeline` | `tracks` `playhead` `inPoint` `outPoint` `markers` `renderBar` `timelines` `zoom` `snap` `linked` |
| `editWorkspace.media` | `clips` `bins` `currentBin` `view` |
| `editWorkspace.inspector` | `clipName` `clipMeta` `groups` `effects` |
| `colorWorkspace` `audioWorkspace` `textWorkspace` `titlesWorkspace` `effectsWorkspace` `exportWorkspace` | الـ properties اللي فوق كل ملف (الشكل نفسه متوثق في أول كل ملف) |

البيانات اللي ظاهرة دلوقتي (Nile Documentary، الكليبات، الأرقام) **بيانات عرض** عشان الشاشات تبان مليانة؛
المحرك يكتب مكانها. نفس الشكل: نفس أسماء المفاتيح في كل object.

### 3. صورة الفيديو

حط عنصر العرض بتاع المحرك (`QQuickItem` أو `VideoOutput`) جوه `viewer.videoSurface` والـ placeholder بيختفي:

```qml
// في Main.qml
Component.onCompleted: editWs.viewer.videoSurface = [ engineFrameItem ]
```

## الاختصارات

الطقم الافتراضي متسجل في `Main.qml` (`keyMap` للحروف المنفردة و `appKeys` للـ Ctrl):
Space / J / K / L / I / O / M / V / A / B / N / R / C / Y / U / P / H / Z / T، و Ctrl+Z / S / I / M / K / D / F / U، و Ctrl+1…7 لمساحات العمل.
الحروف المنفردة بتشتغل في مساحات العمل بس، ومش وانت بتكتب في خانة.

## الهوية جوه البرنامج

| العنصر | القاعدة |
|---|---|
| `ProductSymbol` | رمز FilmDraft Pro، لونه `Theme.productAmber`، من غير مربع خلفية |
| `assets/brand/filmdraftpro-symbol.svg` | نفس الرمز SVG |
| `assets/brand/filmdraftpro-appicon-*.png` | أيقونة التطبيق للنظام (16 → 1024): الرمز الكهرماني على لون خلفية الواجهة `#111111` |
| `tokens.json` | كل قيم `Theme.qml` بصيغة JSON (متولّدة منه) |

## ملاحظات

- الواجهة ما فيهاش أي حاجة بتشغّل فيديو أو صوت أو تصدير بنفسها؛ ده شغل المحرك عن طريق الأوامر.
- الـ waveforms والـ scopes والـ meters مرسومة من بيانات عرض؛ المحرك يبعت القيم الحقيقية لنفس الـ properties.
- `tools/gen_module.py` بيحدّث `qmldir` و `qml/FilmDraft/CMakeLists.txt` لو زودت ملفات.
