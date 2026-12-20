# خارطة الطريق

> **آخر تحديث:** 20 ديسمبر 2026. كل بند متعلّم ✅ تحت ليه دليل في الشجرة (ملف أو اختبار أو وظيفة CI)، والبنود المتعلّمة من غير دليل اتفكت علامتها.

## قرار الواجهة الواحدة (20 ديسمبر 2026)

**البرنامج الرسمي هو FilmDraft 2027 على DraftUI (`apps/filmdraft-2027` + `draftui/`)، وتطبيق Qt/QML القديم خارج شجرة `main` والبناء والمثبّت بعد PR #143؛ المرجع محفوظ عند `qt-frozen-reference`.** التفاصيل والأدلة في [README](../README.md) تحت عنوان "قرار الواجهة الواحدة". يعني "المرحلة 3" تحت بتتكلم عن برنامج واحد بس، والـ Qt مش نسخة تانية بتتبني بالتوازي.

الحالة بتفرّق بين كود موجود، مسار موصول بالبرنامج، واختبار على جهاز استخدام فعلي. نجاح [CI](../.github/workflows/ci.yml) مش بديل عن تجربة كاملة على أجهزة وملفات كاميرا مختلفة.

## المرحلة 1: النواة ✅
المحرك، التايم لاين، الرندر على المعالج، FFmpeg، الصيغة الخاصة، استيراد PSD، الـ C API.
> الدليل: `engine/src/` (timeline · project · render · effects · media · interop · text) و`sdk/include/qassimz/draft.h`، واختبارات `tests/test_main.cpp` (core · timeline · project · keyframes · editor) و`tests/test_batch1.cpp` (PSD).

## المرحلة 2: GPU والمكتبات والمنصة ✅ (الإصدار 0.2)
> الدليل: `tests/test_gpu.cpp` · `tests/test_effects.cpp` · [EFFECTS_LIBRARY.md](EFFECTS_LIBRARY.md) (مولّد من المحرك) · `tests/test_platform.cpp` · `engine/src/hub/` · `engine/src/workspace/Workspace.cpp` · `installer/QassimzDraft.iss`.
- [x] رندر على كرت الشاشة عبر Vulkan (NVIDIA / AMD / Intel / Apple عبر MoltenVK)، مطابق للمعالج بكسل ببكسل
- [x] سجل مؤثرات وانتقالات ومولّدات؛ `tests/test_effects.cpp` واختبارات GPU في [CI](../.github/workflows/ci.yml). الكتالوج القديم مش دليل على العدد الحالي.
- [x] مكتبة مؤثرات صوت (29) + مكساج بمسارات وإدخالات (inserts) + Solo/Mute
- [x] Draft Link: مشروع داخل مشروع حي بين البرامج
- [x] مساحات العمل والـ docking داخل المحرك (16 مساحة جاهزة من md_tokens: 7 للـ effect و3 للـ motion و3 للـ foto و3 للـ sound، `engine/src/workspace/Workspace.cpp:549`)
- [x] لوحات HTML بنظام manifest + صلاحيات + جسر JSON
- [x] منطق البرنامج الرئيسي (Hub): إصدارات، خطة تحديث، SHA-256
- [x] الافتتاحية (HTML) + مثبّت ويندوز (Inno Setup) + تصميم الواجهات

## الدفعة 1 ✅ (0.3)
> الدليل: `tests/test_still_image.cpp` (الصور)، `tests/test_batch1.cpp` (PSD والنص والألوان)، `tests/test_interchange.cpp` (الصيغ الخمس).
- [x] صور ثابتة: PNG/TIFF (8/16 بت)، JPEG، WebP، OpenEXR (Float خطي)، الصورة مقطع 5 ثوانٍ
- [x] تصدير PSD بطبقات وأسماء عربية
- [x] النصوص والعناوين العربية: HarfBuzz + FriBidi + FreeType + fontconfig + عقدة `fx.generate.text`
- [x] إدارة الألوان: Log الكاميرات، ACES، Rec.2020، P3، HDR (PQ/HLG) + Tone mapping، ICC
- [x] استيراد وتصدير Premiere XML / FCPXML / EDL / OTIO، واستيراد `.prproj` بأفضل جهد

## المحرك: التشغيل الفوري ✅ (0.4)
> الدليل: `engine/src/playback/` و`tests/test_playback.cpp`؛ `tests/test_preview.cpp`؛ `tests/test_auto_proxy.cpp`؛ وظيفة `tsan` في `.github/workflows/ci.yml`.
- [x] محرك تشغيل بخيطين والصوت كساعة، Pre-roll، J/K/L، In/Out، تكرار
- [x] قفل التعديل مع الرندر + فحص ThreadSanitizer
- [x] Proxy
- [x] دقة المعاينة مطابقة للتصدير لكل المؤثرات + تسريع الرندر 3.4×

## المحرك: الباقي بالترتيب
> الدليل: `tests/test_nested_speed.cpp` · `tests/test_time_remap.cpp` · `engine/shaders/flow_warp.comp` · `tests/test_audio_reader.cpp` · `tests/test_scopes_loudness.cpp` · `engine/src/media/ffmpeg/FFmpegHw.cpp`.
- [x] التسلسلات المتداخلة (Nest بخطوة تراجع واحدة، ومنع الدوائر) + السرعة والعكس (Speed/Duration، Rate Stretch، Ripple)، والصوت بيتغيّر بتغيير الطبقة (varispeed) أو بيحتفظ بيها (WSOLA)
- [x] Time remapping بكيفريمات (ثابت، Ramp، تجميد، عكسي، وصيغة After Effects)، وFrame Hold، والصوت بيتبع المنحنى؛ وفريمات بينية بـ Frame Blending وOptical Flow
- [x] Optical Flow على كرت الشاشة (الـ warp على الكرت، وحساب الحركة بيتشال لكل فريمين ويتعاد استخدامه في الحركة البطيئة)
- [x] قارئ الصوت: نفس المدى بيتفك لنفس العينات مهما كان الـ seek اللي قبله (بداية الملف بتتفتح من جديد بدل الـ seek علشان الـ priming بتاع AAC)
- [x] Scopes (Waveform / RGB Parade / Vectorscope / Histogram) بأرقام وصور جاهزة + عداد LUFS بمقاييس BS.1770-4 / EBU R128 (Momentary، Short-term، Integrated، LRA، True peak)، مباشر أثناء التشغيل وتحليل كامل قبل التسليم
- [x] فك وترميز بكرت الشاشة: فك بـ D3D11VA / DXVA2 / NVDEC / VAAPI / VideoToolbox، وترميز بـ NVENC / AMF / QuickSync / Media Foundation / VideoToolbox، وبيختار اللي شغّال على الجهاز ويرجع للمعالج لوحده

## المحرك: الأداء والتكيّف ✅ (0.5) — قياسات جهاز التطوير: i5-6500 + RX 580
> الدليل: `tests/test_perf_profile.cpp` · `tests/test_gpu_transfers.cpp` · `tests/test_render_cache.cpp` · `tests/test_smart_render.cpp` · `tests/test_hardware.cpp` · `tools/qd_bench`. الأرقام (فريم/ث، مللي ثانية) من قياس المالك على جهازه، والـ CI بيثبت السلوك مش الرقم.
- [x] ملف أداء للجهاز (Low / Mid / High / Workstation) بيحدد دقة المعاينة وعدد خيوط الرندر والكاش والبروكسي، وأداة قياس `qd-bench`
- [x] فك الترميز: معايرة لكل جهاز ولكل نوع ملف (بيقيس المعالج والكرت مرة ويفتكر الأسرع)
- [x] ذاكرة الكرت: الصور في VRAM والنقل عبر staging (حل انهيار الـ RX 580)، وتجميع الـ buffers
- [x] ذاكرة الفريمات: تخصيص بدون تصفير وإعادة استخدام (تحويل UHD من 90 لـ 15 مللي ثانية)
- [x] تشغيل وتصدير بأكتر من خيط رندر بالتوازي
- [x] بروكسي تلقائي وزي بريمير: H.264 / ProRes Proxy / DNxHR LB بدقة 540–1080، إنشاء للمحدد، إلغاء، Attach/Detach بفحص التطابق
- [x] كاش الريندر على الهارد زي بريمير: شريط أحمر/أصفر/أخضر، Render In to Out (16.6 → 18 فريم/ث)، الأخضر بيتعرض 40 فريم/ث، النقل والـ ripple بيحتفظوا بالريندر
- [x] Smart Rendering لـ ProRes و DNxHR: الفريمات اللي ما اتلمستش بتتنسخ (7078 فريم/ث بدل 4.5)
- [x] نقل مضغوط مع الكرت: الرفع 8 بت والتنزيل half float (رندر 1080p على الكرت من 25.8 لـ 37.7 فريم/ث)
- [ ] H.264 / HEVC في الـ Smart Rendering (محتاج قص على حدود الـ GOP)
- [ ] تحويل YUV → RGB على الكرت، وبقاء الفريم على الكرت من فك الترميز للعرض (محتاج ربط D3D11/Vulkan لكل منصة)

## الدفعة 2: الصلابة
- [x] عملية منفصلة (sandbox worker) لفك الملفات غير الموثوقة: `qcore/apps/qassimz-ipc-worker` + `engine/src/media/MediaSandbox.cpp` + `qd_sandbox_*` في الـ C API، واختبارات في `tests/test_sandbox.cpp`، والـ CI بيبنيها ويشغّلها على ويندوز. **اللي لسه ناقص:** تطبيق 2027 ما بيناديش الـ sandbox في مسار الاستيراد، فوجود العامل واختباراته مش معناه إن استيراد البرنامج معزول.
- [x] Fuzzing لعشرة أهداف محددة: `fuzz/` فيه 10 أهداف (PSD، prproj، FCP7، FCPXML، OTIO، JSON، EDL، framecodec، package، cube)، ووظيفة `fuzz` في `.github/workflows/ci.yml` بتشغّل كل واحد 60 ثانية تحت ASan+UBSan على كل PR.
- [x] CI على ويندوز ولينكس مع ASAN / UBSAN / TSAN: وظايف `linux` و`windows` و`windows-gpu` و`asan` و`tsan` و`qcore-tsan` و`fuzz` في `.github/workflows/ci.yml` (9 وظايف مع `gates` و`record-counts`).
- [ ] CI على ماك: مفيش أي وظيفة على macOS في الـ workflows، فالبند ده لسه مفتوح (وماك خارج v1 بقرار المالك).

## المرحلة 3: FilmDraft 2027 على ويندوز
- [x] الهيكل الأصلي لـ FilmDraft فوق الـ C API: Win32 + Direct2D + DirectWrite على DraftUI (`apps/filmdraft-2027`، أول التزام `fcfb776` في 18 ديسمبر 2026، و301 لوحة في `draftui/boards`). مفيش WebView2 ولا Qt في البرنامج ده.
- [x] محرك التشغيل الفوري (Playback): خيط فك ترميز مسبق + ساعة الصوت كمرجع + Proxy (اتعمل في 0.4 فوق، `engine/src/playback/`، `tests/test_playback.cpp`)
- [x] فك وترميز بكرت الشاشة (اتعمل فوق، في الدفعة الأولى)
- [ ] بقاء الإطارات على الـ GPU من فك الترميز حتى العرض (بدون نسخ للمعالج) — الخطوة الأولى اتعملت: نقل مضغوط (8 بت رفع، half تنزيل)
- [x] قراءة وكتابة Motion/Opacity في `.prproj` (PR #85، `engine/src/interop/Interchange.cpp`)، وكل حاجة الكاتب ما يقدرش ينقلها بيقول اسمها بدل ما تضيع
- [ ] استيراد Audition `.sesx` (مفيش قارئ ليه في الشجرة؛ `sesx` مذكور في `engine/src/hub/Hub.cpp` كربط نوع ملف بس)
- [x] مصفوفة التصدير فيها AV1/WebM مع Opus وCineForm/QuickTime وGIF وAPNG متحركين لما البناء يقدر يكتبهم (PR #138، `engine/src/media/ExportMatrix.cpp` واختبارات `tests/test_export_formats.cpp`).
- [ ] الشعار النهائي: الأيقونات موجودة (106 أيقونة SVG في `draftui/icons` وأيقونات أنواع الملفات في `installer/icons`)، والشعار نفسه قرار تصميم لسه مفتوح

## المرحلة 4: Motion Draft Pro + Foto Draft + Sound Draft
- [ ] كومبوزيشن متداخلة، أقنعة Bezier، Track mattes، Graph editor
- [ ] Foto Draft: طبقات، فرش، تحديد، طبقات ضبط
- [ ] Sound Draft: محرر Waveform، العرض الطيفي، إزالة الضوضاء
- [ ] استيراد After Effects (سكربت تصدير) و InDesign (IDML) و Illustrator (PDF)

## المرحلة 5: الذكاء الاصطناعي والسحابة
- [ ] ترجمة وتفريغ صوتي عربي، قص الصمت، إزالة الخلفية، مطابقة الألوان
- [ ] مزامنة سحابية وتعاون لحظي، SDK للإضافات الخارجية
