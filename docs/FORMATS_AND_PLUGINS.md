# الصيغ والبلجنز: إيه اللي شغال وإيه اللي ناقص

ملف واحد لكل حاجة بتدخل البرامج أو بتخرج منها. الحالة هنا من الكود يوم 22 ديسمبر 2026، مش من الخطة. امتدادات ملفاتنا إحنا (`.fdproj` و`.ftd` وباقي البرامج) في [FILE_TYPES.md](FILE_TYPES.md)، وتفاصيل فتح ملفات Adobe في [ADOBE_COMPATIBILITY.md](ADOBE_COMPATIBILITY.md).

الحالات: **شغال** (في المحرك وله اختبار)، **جزئي**، **محرك بس** (الواجهة لسه ما بتنادهوش)، **ناقص**.

## ملفات Adobe

| الصيغة | برنامجنا | الحالة |
|---|---|---|
| `.psd` و`.psb` | FotoDraft | جزئي: بتفتح وتتحفظ بالطبقات والأقنعة وأنماط الدمج ومؤثرات الطبقات. ناقص: 16-bit، نص قابل للتعديل، Smart Objects، جزء من طبقات الضبط |
| `.prproj` | FilmDraft Pro | جزئي: استيراد التسلسلات والمسارات والمقاطع والحركة. التصدير موجود في المحرك |
| `.xml` (Premiere / FCP7) | FilmDraft Pro | استيراد شغال، التصدير محرك بس |
| `.aep` | MotionDraft Pro | ناقص |
| `.mogrt` | FilmDraft Pro وMotionDraft Pro | ناقص |
| `.ai` | VectorDraft | ناقص (الطريق: نسخة الـ PDF اللي جوه الملف) |
| `.idml` و`.indd` | LayoutDraft | ناقص (الطريق الرسمي: `.idml`) |
| `.sesx` | AudioDraft | ناقص |
| `.abr` و`.asl` و`.grd` و`.pat` و`.atn` | FotoDraft | ناقص |
| `.cube` (LUT) | FilmDraft Pro | شغال |
| `.look` | FilmDraft Pro | ناقص |

## تبادل بين برامج المونتاج

| الصيغة | استيراد | تصدير |
|---|---|---|
| FCPXML و EDL و OTIO | شغال | محرك بس |
| AAF | ناقص | ناقص |

## فيديو: التصدير

| الترميز | الحاويات |
|---|---|
| H.264 | MP4، MOV، MKV، TS، M4V، AVI |
| H.265 | MP4، MKV |
| AV1 | MP4، MKV، WebM |
| VP9 | WebM، MKV |
| ProRes 422 | MOV |
| DNxHR | MXF، MOV |
| CineForm | MOV |
| MPEG-4 Part 2 | AVI |
| متحرك | GIF، APNG |
| صور ثابتة | PNG، JPEG، TIFF، OpenEXR، WebP، PSD |

القايمة اللي بتظهر للمستخدم أقل لو الجهاز أو نسخة البناء مش قادرة تكتب صيغة، والصف بيقول السبب. المصدر: `engine/src/media/ExportMatrix.cpp`. الاستيراد بيقرا اللي FFmpeg بيقراه، وكل ملف بيعدّي على الفاحص المعزول الأول.

## البلجنز

| النوع | الحالة | التفاصيل |
|---|---|---|
| **بلجنز EffectDraft (الـ SDK بتاعنا)** | شغال، من غير أدوات نشر | واجهة C: `qcore/plugin/api.h`، والمضيف `engine/src/plugins/Plugins.cpp`. ناقص: حزمة SDK تتنزّل بأمثلة ودليل |
| **After Effects (`.aex`)** | جزئي | بتشتغل في عملية منفصلة `qd-aex-host.exe` عشان بلجن واقع ما يوقّعش البرنامج. محتاجة نسخة البناء يكون فيها After Effects SDK (رخصته قرار المالك)، وزرار البحث عنها مش واصل للواجهة |
| **OpenFX (`.ofx`)** | ناقص | المعيار المفتوح اللي DaVinci Resolve وNuke بيستخدموه. المضيف لسه ما اتكتبش |
| **Premiere (`.prm`)** | ناقص | محتاج Premiere SDK ورخصته |
| **صوت: VST3 وCLAP** | ناقص | VST3 محتاج موافقة على رخصة Steinberg، وCLAP مفتوح برخصة MIT |
| **لوحات HTML** | جزئي | `sdk/examples/panels` |

### مكان البلجنز

- بلجنز المستخدم: `%APPDATA%\EffectDraft\Plug-ins`، مكان واحد لكل البرامج. **ده الهدف؛** المجلدات اللي المحرك بيدوّر فيها دلوقتي بترجع من `qd_plugin_folders_json`.
- OpenFX له مكان ثابت في المعيار نفسه: `C:\Program Files\Common Files\OFX\Plugins`، فالبلجن المتثبت لبرنامج تاني يظهر عندنا من غير تثبيت جديد.

## ترتيب الشغل

المرحلتين 5 و6 في [PLAN.md](PLAN.md).

1. مضيف OpenFX: أكبر عدد بلجنز بمعيار مفتوح، وبيخدم FilmDraft وMotionDraft وFotoDraft مع بعض. يشتغل في عملية منفصلة زي `.aex`.
2. شاشة إدارة البلجنز في الواجهة: القايمة، المكان، التشغيل والإيقاف، وسبب أي رفض.
3. توصيل التصدير لـ FCPXML وEDL وOTIO وXML.
4. حزمة الـ SDK.
5. CLAP ثم VST3.
6. باقي صيغ Adobe مع كل برنامج لما يتبني.
