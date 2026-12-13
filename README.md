# Qassimz Draft: محرك Draft Core

منصة إبداعية متكاملة (بديل حزمة أدوبي)، مبنية على **محرك C++20 واحد مغلق المصدر** تشترك فيه كل البرامج:

| البرنامج | الدور | الصيغة |
|---|---|---|
| **Qassimz Draft** | البرنامج الرئيسي: تثبيت وتحديث وتشغيل (بديل Creative Cloud) | — |
| **Effect Draft Pro** | مونتاج فيديو (بديل Premiere) | `.qdmovie` |
| **Motion Draft Pro** | موشن جرافيك ومؤثرات (بديل After Effects) | `.qdmotion` |
| **Foto Draft** | تصميم وتعديل صور (بديل Photoshop) | `.qdphoto` |
| **Sound Draft** | صوت ومكساج (بديل Audition) | `.qdsound` |

الإصدار الحالي: **Draft Core 0.2.0**، والمرحلتان 1 و 2 مكتملتان.

---

## البنية في صورة واحدة

```
   Qassimz Draft (Hub, HTML)        Splash (HTML)        Web panels (HTML, UXP-style)
              │                          │                          │
              └──────────── JSON Bridge (qd_bridge_call + صلاحيات) ──┘
                                         │
 Effect Draft Pro · Motion Draft Pro · Foto Draft · Sound Draft   (واجهات رفيعة)
            │          ↕ Draft Link: مشروع داخل مشروع، حي          │
            └───────────────── C API: draft.h (44 دالة) ───────────┘
                                         │
╔═══════════════════ QassimzDraftCore.dll (مغلق) ═══════════════════════╗
║ Workspace/Docking │ Project·Undo·Format·Link │ Timeline │ Node Graph    ║
║ Renderer CPU⇄GPU  │ GPU: Vulkan (كل الكروت)   │ FFmpeg   │ Audio Mixer   ║
║ 64 عقدة فيديو      │ 29 مؤثر صوت               │ PSD      │ Hub·SHA-256   ║
║ Core: Jobs · Rational time · Color · JSON · Logging                   ║
╚═══════════════════════════════════════════════════════════════════════╝
```

التفاصيل الكاملة في [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

---

## هيكل المجلدات

```
qassimz-draft/
├── CMakeLists.txt              نظام البناء: يبني المحرك الداخلي + الـ DLL المغلق + الأدوات + الاختبارات
├── engine/                     ⛔ لا يُشحن: كود المحرك
│   ├── include/qd/             رؤوس C++ الداخلية
│   │   ├── core/               Log, Result, Time (Rational), JobSystem, Signal, Math, Json, Id
│   │   ├── image/              Image (Float32 linear premultiplied), ImageOps, BitmapFont
│   │   ├── anim/               Keyframes (Hold / Linear / Bezier)
│   │   ├── graph/              Node, NodeRegistry, NodeGraph (DAG)
│   │   ├── effects/            PixelOps (المرجع الـ CPU لشيدرات الـ GPU), LUT .cube
│   │   ├── gpu/                Gpu.h: Device, Texture, Dispatch (طبقة GPU موحدة)
│   │   ├── audio/              AudioBuffer, AudioEffects
│   │   ├── media/              MediaReader / MediaWriter
│   │   ├── timeline/           Sequence, Track, Clip (Media / Generator / Linked)
│   │   ├── project/            Project, Editor (undo), MediaPool, Package (.qd*), LinkedDocuments
│   │   ├── render/             Renderer (CPU/GPU, export), TimelineView
│   │   ├── interop/            Psd (استيراد فوتوشوب)
│   │   ├── workspace/          Workspace (docking + presets), PanelManifest
│   │   └── hub/                Version, Feed, UpdatePlan, SHA-256
│   ├── src/                    التنفيذ (نفس التقسيم) + media/ffmpeg + gpu/VulkanDevice
│   └── shaders/                8 شيدرات compute بـ GLSL ← تُترجم لـ SPIR-V وتُدمج في الـ DLL
├── sdk/                        ✅ ما يُشحن للمطوّرين
│   ├── include/qassimz/draft.h الـ API العام الوحيد (C ABI)
│   └── src/draft_api.cpp       تنفيذه + جسر JSON للواجهات الـ HTML
├── ui/                         ✅ يُشحن مع البرنامج
│   ├── splash/index.html       الافتتاحية (كل البرامج، كل برنامج بلونه)
│   ├── panels/                 لوحات HTML (panel.json + index.html)
│   └── tokens/md_tokens.json   نظام التصميم (darkest / dark / light)
├── installer/QassimzDraft.iss  مثبّت ويندوز (Inno Setup)
├── apps/qdraft_cli/            أداة سطر أوامر تستخدم الـ API العام فقط
├── tools/gen_effects_doc.py    يولّد توثيق المؤثرات من المحرك نفسه
├── tests/                      اختبارات: core, gpu, effects, audio, platform
└── docs/                       التوثيق
```

---

## ما تم بناؤه

### المرحلة 1: النواة
- زمن كسري دقيق (29.97fps = 30000/1001 بلا انجراف)، و Timecode، ومجمّع خيوط.
- صور Float32 خطية، و 10 أنماط دمج، وتحويلات، و Blur، وتصحيح ألوان.
- كيفريمات لكل خاصية مع Bezier easing.
- رسم عُقد (Node Graph) للمؤثرات والكومبوزيشن.
- تايم لاين كامل: مسارات، مقاطع، Motion، شفافية، انتقالات، صوت.
- تعديل بتراجع وإعادة: إضافة، حذف، نقل، Trim، Razor، مؤثرات.
- FFmpeg: فك أي صيغة + تصدير H.264/AAC بألوان BT.709.
- لوحة التايم لاين يرسمها المحرك، مع Hit-testing.
- صيغة خاصة (ZIP + JSON، حفظ ذري، تجميع وسائط).
- استيراد PSD.

### المرحلة 2: GPU، المكتبات، المنصة
- **GPU لكل الأنواع:** Vulkan compute (NVIDIA و AMD و Intel، و Apple عبر MoltenVK). كل kernel مطابق لمرجع الـ CPU، وأي مؤثر بلا kernel يعمل على الـ CPU تلقائياً داخل نفس السلسلة.
- **مكتبة مؤثرات الفيديو:** 47 مؤثر + 11 انتقال + 6 مولّدات (27 منها على GPU)، مقسمة بفئات لوحة Effects، ومربوطة بأسماء مؤثرات أدوبي للاستيراد. القائمة في [docs/EFFECTS_LIBRARY.md](docs/EFFECTS_LIBRARY.md).
- **مكتبة مؤثرات الصوت (29):** EQ بارامتري، و Compressor، و Limiter بنظرة مسبقة، و Gate، و DeEsser، و Delay، و Chorus، و Flanger، و Phaser، و Reverb، و Pitch Shifter، و Stereo… مع مكساج: مؤثرات مقطع ← مستوى مقطع ← bus المسار ← مؤثرات المسار ← Master.
- **Draft Link:** مقطع حي من مستند آخر (Motion داخل Effect)، يتحدث تلقائياً عند الحفظ.
- **مساحات العمل داخل المحرك:** 15 مساحة جاهزة من ملف الـ tokens، و docking بخمس مناطق إفلات، وحفظ واسترجاع.
- **لوحات HTML** بنظام manifest وصلاحيات، و**جسر JSON** يكلّم المحرك.
- **منطق البرنامج الرئيسي:** إصدارات، قنوات stable/beta، خطة تحديث، حظر الإصدار غير المتوافق، SHA-256.
- **الافتتاحية + المثبّت + تصاميم الواجهات** (Effect Draft Pro، البرنامج الرئيسي، الافتتاحية).

### المرحلة 3: الدفعة الأولى (الصور، النص العربي، الألوان، التبادل مع البرامج الأخرى)
- **الصور الثابتة:** فتح وتصدير PNG (8/16 بت) و JPEG و TIFF (8/16 بت) و WebP و OpenEXR (Float 32 بت خطي، يحفظ قيم HDR فوق 1.0). الصورة على التايم لاين = مقطع 5 ثوانٍ يتمدد لأي طول. ملفات الفيديو 10 بت تُقرأ بدقتها الكاملة.
- **تصدير PSD بطبقات:** أسماء عربية (Unicode)، موضع، شفافية، إخفاء، أنماط دمج، ضغط RLE، وصورة مدمجة. نقرؤه بقارئنا وبـ psd-tools.
- **محرك نصوص عربي:** HarfBuzz للتشكيل (اتصال الحروف، لام ألف، التشكيل)، FriBidi لاتجاه النص (عربي + إنجليزي + أرقام في سطر واحد)، FreeType للرسم، و fontconfig لاختيار الخط واستبداله تلقائياً للحروف غير الموجودة فيه. التفاف أسطر، محاذاة، تباعد، حدود، ظل، وظهور بالآلة الكاتبة بترتيب القراءة. مؤثر `fx.generate.text` بخصائص متحركة.
- **إدارة الألوان:** Rec.709 و Rec.2020 و Display P3 و Adobe RGB و ACES (AP0/AP1، ACEScct) و Sony S-Log3/S-Gamut3(.Cine) و ARRI LogC3 و Panasonic V-Log، و HDR بـ PQ و HLG مع Tone mapping، وملفات ICC المدمجة في الصور (Little CMS). مؤثر Color Space Transform.
- **التبادل مع البرامج الأخرى:** استيراد وتصدير Premiere XML (FCP7) و FCPXML و EDL (CMX 3600، مع Drop-frame) و OpenTimelineIO، واستيراد `.prproj` بأفضل جهد. المؤثرات تُربط بأسمائها في أدوبي مع الكيفريمات، وكل ما لا مقابل له يظهر في تقرير بدل أن يضيع.
- **تحقق خارجي:** ملفاتنا تُفتح بمكتبة OpenTimelineIO الرسمية (الصيغ الأربع)، والملفات التي تكتبها OTIO تُفتح عندنا بنفس التوقيتات.

### المرحلة 4: التشغيل الفوري ودقة المعاينة
- **محرك تشغيل:** خيط يرندر الفريمات مقدماً، وخيط يمكس الصوت مقدماً، والصوت هو الساعة اللي الصورة بتمشي عليها. فيه Pre-roll، و J/K/L، و In/Out، وتكرار، وفريم بفريم. الصوت اللي بيوصل لكارت الصوت مطابق للتايم لاين عينة بعينة.
- **التعديل وهو شغال:** قفل للمشروع بين التعديل والرندر، والفريمات القديمة بتتمسح لوحدها. اتفحص بـ ThreadSanitizer: صفر تحذيرات.
- **Proxy:** توليد نسخ صغيرة للتنقل السريع، والتبديل بينها وبين الأصل بزرار واحد.
- **تصحيح دقة المعاينة:** المؤثرات بنص أو ربع الدقة بقت شكلها مطابق للتصدير بالظبط (كان فيه مؤثرات زي الـ Blur شكلها في المعاينة غير التصدير). اختبار بيمر على كل المؤثرات.
- **السرعة:** المشروع التجريبي على المعالج بس (نواتين): ربع الدقة 18 مللي ثانية للفريم (لحظي على 30 فريم في الثانية من غير ما يقع ولا فريم)، ونص الدقة من 154 لـ 45 مللي ثانية. الـ Blur بقى أسرع بالاستفادة من تماثل الـ kernel وتعليمات SIMD، وتحويل ألوان sRGB بقى بجداول جاهزة خطؤها حوالي واحد على مليون.

---

## حجم الكود

| الوحدة | الأسطر |
|---|---|
| Core (زمن، خيوط، JSON، سجلّات) | 891 |
| Imaging (صور، دمج، ألوان، خط) | 679 |
| Animation (كيفريمات) | 202 |
| Node graph + مؤثرات أساسية | 817 |
| مكتبة مؤثرات الفيديو والانتقالات | 1,519 |
| GPU (Vulkan) | 622 |
| شيدرات GPU (GLSL) | 353 |
| الصوت ومؤثرات الصوت | 906 |
| FFmpeg (فك وترميز + الصور الثابتة) | 887 |
| التايم لاين | 405 |
| المشروع، التراجع، الصيغة، Draft Link | 903 |
| الرندر + عرض التايم لاين | 784 |
| PSD (قراءة وكتابة) | 567 |
| XML + التبادل (Premiere XML، FCPXML، EDL، OTIO، prproj) | 2,102 |
| محرك النصوص العربي | 563 |
| إدارة الألوان | 317 |
| مساحات العمل واللوحات | 523 |
| Hub / التحديثات / SHA-256 | 276 |
| التشغيل الفوري + Proxy | 647 |
| C API + جسر JSON | 1,060 |
| أداة سطر الأوامر + أدوات | 349 |
| الاختبارات | 1,704 |
| واجهات HTML (افتتاحية، لوحات) | 180 |
| مثبّت ويندوز | 119 |
| نظام البناء (CMake) | 144 |
| **المجموع** | **17,747** |

يُضاف إليها حوالي 860 سطر توثيق، وحوالي 600 سطر في ملفات تصميم الواجهات.

---

## الاختبارات

```bash
./build/qd-tests            # 1136 فحص، 0 فشل
./build/qd-tests playback   # اختبارات محددة بالاسم
```

| الاختبار | ما يتحقق منه |
|---|---|
| core / timeline / project | الزمن الدقيق، JSON، الكيفريمات، التراجع والإعادة، الحفظ والفتح، Hit-testing |
| gpu | كل أنماط الدمج + Blur + ألوان + Mix على GPU = CPU |
| effects | كل الـ 64 عقدة تعمل، وكل عقدة GPU تطابق الـ CPU، وتسلسل كامل CPU = GPU |
| audio | استجابة الفلاتر (−3dB عند القطع)، الضغط، الـ Limiter، الـ Gate، توقيت الـ Delay، ذيل الـ Reverb، تغيير الطبقة |
| draft link | تعديل في مستند Motion يظهر في مستند Effect بعد الحفظ |
| platform | مساحات العمل، الـ docking، manifest اللوحات، خطة التحديث، متجهات SHA-256 الرسمية |
| stills / psd | كل صيغ الصور ذهاباً وإياباً، EXR يحفظ قيم HDR، الصورة = مقطع 5 ثوانٍ، PSD بطبقات وأسماء عربية |
| text | اتصال الحروف، لام ألف، اتجاه الأرقام داخل العربي، استبدال الخط، الالتفاف، الحدود، الظل، الظهور التدريجي |
| color | انعكاس كل منحنيات Log/HDR، القيم المرجعية الرسمية (S-Log3، LogC3، V-Log، ACEScct، PQ، HLG)، مصفوفات الألوان، ICC = تحويلنا |
| interchange | المحلّل، الذهاب والعودة عبر الصيغ الأربع، ملفات بأسلوب Premiere و FCPXML و EDL Drop-frame و OTIO و prproj |
| playback | التوقيت، الفريم المظبوط عند التنقل، الصوت مطابق عينة بعينة وبيقود الساعة، In/Out، التكرار، العكس، التعديل وهو شغال |
| preview | كل مؤثر بنص الدقة = نتيجته الكاملة بعد التصغير، وفريم تسلسل كامل كذلك |
| proxies | توليد، تبديل، المقاس الأصلي محفوظ للمؤثرات، والحفظ مع المشروع |

**ThreadSanitizer:** `tests/tsan.supp` بيتجاهل الإنذارات الكاذبة المعروفة جوه FFmpeg بس. البناء: `-DCMAKE_CXX_FLAGS=-fsanitize=thread -DQD_WITH_GPU=OFF`، والتشغيل: `TSAN_OPTIONS=suppressions=tests/tsan.supp ./qd-tests`.

---

## البناء

```bash
# Ubuntu / Debian
sudo apt install build-essential cmake ninja-build pkg-config zlib1g-dev \
     libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev \
     libvulkan-dev glslang-tools \
     libfreetype-dev libharfbuzz-dev libfribidi-dev libfontconfig-dev liblcms2-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/qd-tests
```

- **Windows:** Visual Studio 2022 (أو Build Tools) + [Vulkan SDK](https://vulkan.lunarg.com) + vcpkg، والمكتبات في `vcpkg.json` بتتثبت تلقائياً (FFmpeg كـ DLL). الخطوط بتتلاقى عن طريق DirectWrite بدل fontconfig.
  من "x64 Native Tools Command Prompt" ومعاك `VCPKG_ROOT` و `VULKAN_SDK`:
  ```bat
  cmake --preset windows-release
  cmake --build --preset windows-release
  build\windows-release\qd-tests.exe
  ```
- **macOS:** `brew install cmake ninja ffmpeg pkg-config molten-vk vulkan-headers glslang freetype harfbuzz fribidi fontconfig little-cms2`
- بدون Vulkan SDK: `-DQD_WITH_GPU=OFF`، فيعمل المحرك على المعالج فقط.

## التجربة السريعة

```bash
./build/qdraft-cli gpu                                         # كروت الشاشة المتاحة
./build/qdraft-cli demo out/ clipA.mp4 clipB.mp4 music.m4a     # مشروع كامل ← صور + تايم لاين + .qdmovie + mp4
./build/qdraft-cli backend gpu out/demo.qdmovie 3.5            # رندر فريم على الـ GPU
./build/qdraft-cli bridge '{"id":1,"method":"effects.list"}'   # ما تراه واجهة HTML
./build/qdraft-cli psd design.psd flat.ppm
./build/qdraft-cli convert edit_from_premiere.xml edit.fcpxml   # من Premiere إلى Final Cut (أو .edl / .otio)
./build/qdraft-cli import edit.fcpxml edit.qdmovie              # استيراد مع تقرير بما لم يُنقل
./build/qdraft-cli still out/demo.qdmovie 3.0 frame.exr         # فريم بـ PNG 16 بت / EXR / PSD / JPEG / WebP / TIFF
./build/qdraft-cli play out/demo.qdmovie 0.25 4 cpu              # قياس التشغيل الفوري: فريمات معروضة / واقعة / تقطيع صوت
```

---

## التوثيق

| الملف | المحتوى |
|---|---|
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | المخطط الكامل، إغلاق المصدر، خط الرندر، GPU، Draft Link |
| [UI_DESIGN.md](docs/UI_DESIGN.md) | كيف تبني أدوبي واجهتها (DVA + UXP + Spectrum) وكيف نبنيها نحن |
| [EFFECTS_LIBRARY.md](docs/EFFECTS_LIBRARY.md) | كل المؤثرات بفئاتها ومقابلها في أدوبي (مولّد من الكود) |
| [ADOBE_COMPATIBILITY.md](docs/ADOBE_COMPATIBILITY.md) | فتح ملفات أدوبي: الممكن والمستحيل والخطة |
| [FILE_FORMAT.md](docs/FILE_FORMAT.md) | صيغة `.qdmovie` وأخواتها |
| [HUB_AND_INSTALLER.md](docs/HUB_AND_INSTALLER.md) | البرنامج الرئيسي، التحديثات، المثبّت، الافتتاحية |
| [ROADMAP.md](docs/ROADMAP.md) | المراحل القادمة |

---

## التراخيص (مهم قبل البيع)

- © Qassimz. جميع الحقوق محفوظة. برنامج خاص ومغلق المصدر.
- **FFmpeg:** مرخّص LGPL، ويُربط ديناميكياً ويُذكر في صفحة التراخيص. **تنبيه:** مُرمِّز libx264 مرخّص GPL، فللبيع المغلق استخدم مُرمِّزات العتاد (NVENC / QuickSync / AMF / VideoToolbox) أو اشترِ ترخيص x264 التجاري.
- **Vulkan / MoltenVK:** تراخيص مفتوحة تسمح بالاستخدام التجاري المغلق (Apache 2.0).
- **IBM Plex** و **Noto Sans/Naskh Arabic** (الخطوط): رخصة SIL Open Font.
- **HarfBuzz** (MIT) و **fontconfig** (MIT) و **Little CMS** (MIT): استخدام تجاري مغلق مسموح مع ذكر الترخيص.
- **FreeType:** نستخدمه برخصة FreeType License (مثل BSD)، وتتطلب ذكره في التوثيق.
- **FriBidi:** LGPL 2.1، فيُربط ديناميكياً (DLL منفصل) مثل FFmpeg.
- الأسماء والشعارات: يُنصح بفحص العلامات التجارية رسمياً في مصر وفي WIPO قبل الإطلاق.
