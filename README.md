# EffectDraft — محرك Draft Core وبرنامج FilmDraft Pro 2027

EffectDraft شركة بتبني عيلة من 19 برنامج إبداعي فوق محرك واحد مغلق المصدر اسمه **Draft Core** (C++20).
الريبو ده فيه المحرك، وواجهته العامة، ومكتبة الواجهة DraftUI، والبرنامج الوحيد المبني لحد النهارده: **FilmDraft Pro 2027** للمونتاج على Windows.

- الموقع: [effectdraft.com](https://effectdraft.com). موقع draft.qassimz.com القديم اتلغى وفولدره اتمسح.
- قبل أي شغل في الريبو، سواء انت بني آدم أو AI agent: اقرا [AGENTS.md](AGENTS.md).

---

## الحالة النهارده (20 ديسمبر 2026)

| الحالة | البرامج |
|---|---|
| مبني وشغّال على Windows | **FilmDraft Pro 2027**: مونتاج وإنتاج فيديو |
| له كود في ريبو منفصل، ومفيش برنامج | **MotionDraft Pro** (مكتبة `vfx_core_lib` على المعالج بس)، **FotoDraft** (مكتبة `ps_engine`) |
| اسم وخطة، ومفيش كود | AudioDraft، DraftEncoder، VectorDraft، DrawDraft، LayoutDraft، InterfaceDraft، ColorDraft، AssetDraft، ModelDraft، TextureDraft، MaterialDraft، SceneDraft، CharacterDraft، DocumentDraft، PDFDraft، QuickDraft |

**EffectDraft Space** هو البرنامج اللي هيثبّت البرامج ويحدّثها ويفتحها (منطقه موجود في المحرك تحت `engine/hub`، والبرنامج نفسه لسه).

---

## البنية

```
 FilmDraft Pro 2027 (apps/filmdraft-2027)       برامج العيلة الجاية
                │                                        │
 DraftUI (draftui/): رسم بـ Direct2D وDirectWrite، 301 لوحة JSON مولّدة من التصميم
                │
 draft.h (sdk/): واجهة C واحدة، 209 دالة qd_*  ← العقد الوحيد بين أي برنامج والمحرك
                │
 QassimzDraftCore.dll — Draft Core المغلق
   engine/  : 22 وحدة (namespace qd): الوسائط والتصدير، التايم لاين، المشروع، الرندر، GPU، المؤثرات،
              الصوت، الألوان، النص العربي، التبادل مع البرامج التانية، الإضافات، الحساب، الـ hub
   qcore/   : 26 قسم منصة (namespace qcore): الأمان، العزل، التخزين، الصور، التبادل، الخطوط...
                │
 عمليات منفصلة: qassimz-ipc-worker (فك ترميز معزول في AppContainer)، draft-gpl-encoder (x264/x265 GPL)،
                qd-aex-host (إفكتات After Effects، بيتبني بس لو الـ AE SDK موجود)
                │
 Windows: Direct2D · Vulkan compute · WASAPI · AppContainer
```

### البرامج بتتركّب إزاي على المحرك (بالطبقات)

المخطط ده بيمشي من تحت لفوق. الصناديق اللي حدودها **متقطعة** لسه ما اتبنتش أو لسه ما اتوصلتش.
وكل برنامج جديد بيتبني فوق نفس الطبقات دي، وما بيعملش محرك لوحده (التفاصيل في [docs/ONE_ENGINE.md](docs/ONE_ENGINE.md)).

```mermaid
flowchart TB
    subgraph L6["الطبقة 6: البرامج"]
        FD["FilmDraft Pro 2027<br/>مونتاج · مبني ودا اللي شغالين عليه"]
        SP["EffectDraft Space<br/>تثبيت وتحديث وفتح البرامج<br/>(المنطق في engine/hub، البرنامج لسه)"]
        VID["MotionDraft Pro · AudioDraft · DraftEncoder · CharacterDraft<br/>(فيديو وصوت، لاحقًا)"]
        OTH["FotoDraft · DrawDraft · VectorDraft · InterfaceDraft · ColorDraft · QuickDraft<br/>LayoutDraft · DocumentDraft · PDFDraft · AssetDraft<br/>ModelDraft · TextureDraft · MaterialDraft · SceneDraft<br/>(لاحقًا)"]
        CLI["qdraft-cli<br/>أداة سطر الأوامر"]
    end

    subgraph L5["الطبقة 5: الواجهة والرسم"]
        UI["DraftUI · draftui/<br/>Direct2D · DirectWrite · 301 لوحة JSON · يمين لشمال"]
        API["draft.h · sdk/<br/>209 دالة qd_* · جسر JSON للوحات HTML<br/>العقد الوحيد بين أي برنامج والمحرك"]
    end

    subgraph DLL["Draft Core · QassimzDraftCore.dll (هيبقى EffectDraftCore.dll) · مغلق"]
        subgraph L4["الطبقة 4: محرك المونتاج · engine/ (namespace qd)"]
            TL["التايم لاين والتعديل<br/>Editor · Undo · Ripple/Roll/Slip/Slide · Multicam · Keyframes"]
            PRJ["المشروع<br/>Package · Draft Link · Proxy · الاسترجاع بعد الأعطال<br/>الملفات المفقودة وربطها من جديد"]
            PB["التشغيل الفوري<br/>الصوت هو الساعة · J/K/L"]
            RN["الرندر<br/>CPU ⇄ GPU متطابقين · Render Cache · Scopes"]
            FX["المؤثرات<br/>Node Graph · 83 من 83 مؤثر وانتقال<br/>قوالب العناوين (10 قوالب)"]
            AUD["الصوت<br/>مكساج · Loudness · مؤثرات · WASAPI<br/>تسجيل من المايك (PR 170)"]
            TXT["النص العربي والألوان<br/>HarfBuzz · FriBidi · ACES · HDR · ICC"]
            EXP["التصدير<br/>مصفوفة الصيغ · طابور تصدير في الخلفية<br/>H.265 بكرت الشاشة"]
            INT["التبادل<br/>Premiere XML · FCPXML · EDL · OTIO · prproj · PSD"]
            WS["مساحات العمل والحساب والـ hub<br/>Docking · md_tokens · Account"]
        end
        subgraph NEW["هيتبني جوه نفس المحرك"]
            AI["ذكاء اصطناعي<br/>تفريغ الكلام عربي/إنجليزي (PR 172)<br/>أقنعة · تعبئة"]
            TRK["تتبّع وتثبيت<br/>من legacy/vfx_core_lib"]
            PNT["فرش رسم وتحديد<br/>من legacy/ps_engine"]
            VEC["متجهات"]
            PDF["صفحات وPDF"]
            D3["ثلاثي الأبعاد"]
        end
    end

    subgraph L3["الطبقة 3: الوسائط وكرت الشاشة والعمليات المنفصلة"]
        MED["الوسائط<br/>FFmpeg LGPL (DLL) · فك وترميز · Smart Render"]
        GPU["GPU<br/>Vulkan compute: كل الكروت"]
        SBX["الفاحص المعزول<br/>MediaSandbox → qassimz-ipc-worker<br/>(لسه مش متوصل بالاستيراد، issue 75)"]
        GPL["draft-gpl-encoder<br/>x264 · x265 · عملية منفصلة"]
        AEX["qd-aex-host<br/>إفكتات After Effects · عملية منفصلة"]
    end

    subgraph L2["الطبقة 2: أقسام المنصة · qcore/ (namespace qcore)"]
        SEC["الأمان<br/>Ed25519 · DPAPI · WinVerifyTrust · بصمة العامل والأكواد"]
        IPC["الاتصال والعزل<br/>Named Pipes · AppContainer · Job"]
        STO["التخزين<br/>حفظ ذري · سجل الاسترجاع · SQLite WAL"]
        DIA["التشخيص<br/>تقارير الأعطال · السجلات"]
        IMG["الصور<br/>قرّاء صيغ كتير · XMP · Vector"]
        CLR["الألوان والبيانات<br/>qcore-color · qcore-metadata"]
        MID["التبادل والمشروع والتراجع<br/>qcore-interchange · qcore-project · qcore-doc"]
        AFT["الصوت والنص والخطوط<br/>qcore-audio · qcore-text · qcore-fonts"]
        PLG["الإضافات والربط<br/>qcore-plugin (AEX) · Live Link"]
    end

    subgraph L1["الطبقة 1: الأساس"]
        BASE["qd::core: Result · وقت كسري دقيق (Rational) · Jobs · JSON<br/>qcore-base · qcore-json"]
    end

    FD --> UI
    SP -.-> UI
    VID -.-> UI
    OTH -.-> UI
    UI --> API
    CLI --> API
    API --> TL & PRJ & PB & RN & EXP & WS & AUD
    API -.-> AI & SBX
    TL --> FX
    PB --> RN
    RN --> FX & GPU & MED & TXT
    EXP --> MED & GPL
    AUD --> MED
    PRJ --> INT & STO
    SBX -.-> IPC
    IPC --> SEC
    API --> DIA
    TXT -.-> CLR
    MED --> IMG
    INT --> MID
    FX -.-> AFT
    FX --> AEX
    PRJ --> PLG
    VID -.-> TRK
    OTH -.-> PNT & VEC & PDF & D3
    TL & PRJ & RN & MED & STO & SEC --> BASE

    classDef pending stroke-dasharray: 5 5
    class SP,VID,OTH,AI,TRK,PNT,VEC,PDF,D3 pending
```

التفاصيل في [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). الأسامي اللي فيها `Qassimz` في الملفات والأهداف والمسارات **معرّفات تقنية** وبتفضل زي ما هي (انظر AGENTS.md).

---

## هيكل المجلدات

| المسار | الغرض |
|---|---|
| `engine/` | المحرك (namespace `qd`): `include/qd/<module>` و`src/<module>`، و`shaders/` (GLSL ← SPIR-V مدمجة في الـ DLL) |
| `qcore/` | أقسام المنصة المدموجة من `qassimz-core`، كل قسم باختبارات Google Test. سجل التغييرات: `qcore/docs/ENGINE_CHANGE_REGISTER.md` |
| `sdk/` | الواجهة العامة الوحيدة: `include/qassimz/draft.h` و`src/draft_api.cpp`. و`examples/panels/` مثال لوحة HTML بالجسر |
| `apps/filmdraft-2027/` | البرنامج: `main.cpp` (النافذة) و`ui/` (الواجهة كلها) |
| `apps/qdraft_cli/` | أداة سطر أوامر بتستخدم الـ C API بس (للتطوير، مش بتتثبت) |
| `apps/qd-aex-host/` | مضيف إفكتات After Effects في عملية منفصلة |
| `draftui/` | مكتبة الرسم: `boards/` (لوحات مولّدة)، `fonts/`، `icons/`، `menus/`، `fx/`، `tokens/` |
| `ui/tokens/` | ملف الثيمات اللي بيتدمج في المحرك وقت البناء |
| `tests/` | اختبارات المحرك والواجهة والـ SDK (`qd-tests`)، و`media/` لقطات اختبار |
| `fuzz/` | 10 أهداف libFuzzer لقرّاء الملفات، مع `corpus/` |
| `tools/` | `ci/` (البوابات)، `draftui/` (استخراج اللوحات والمؤثرات)، `release/`، `windows/`، `qd_bench/` |
| `installer/` | مثبّت Inno Setup (`QassimzDraft.iss`) والأيقونات |
| `encoder-gpl/` | عملية الترميز GPL المنفصلة، برّه بناء المحرك |
| `docs/` | التوثيق (الجدول تحت) |
| `.claude/skills/` | مهارات الـ AI agents (مش كود المشروع) |

والشكل الشجري للمجلدات المهمة:

```
qassimz-draft-core/
├── CMakeLists.txt              البناء: المحرك + الـ DLL المغلق + البرنامج + الاختبارات + تغليف الفاحص المعزول
├── engine/                     ⛔ لا يُشحن: المحرك (namespace qd)
│   ├── include/qd/             core · image · anim · graph · effects · gpu · audio · media · timeline · project
│   │                           render · playback · scopes · interop · color · text · workspace · hub · ui · perf
│   │                           account · plugins
│   ├── src/                    التنفيذ بنفس التقسيم + media/ffmpeg + gpu/VulkanDevice
│   └── shaders/                شيدرات compute بـ GLSL ← SPIR-V مدمجة في الـ DLL
├── qcore/                      ⛔ لا يُشحن: أقسام المنصة (namespace qcore)، جزء من نفس المحرك
│   ├── engine/qcore-*/         26 قسم، كل قسم معاه اختباراته (Google Test)
│   ├── apps/qassimz-ipc-worker الفاحص المعزول
│   ├── docs/ENGINE_CHANGE_REGISTER.md   سجل كل تعديل في المحرك (أرقام REG)
│   └── MERGED.md               إزاي اتدمجت
├── sdk/                        ✅ الواجهة العامة الوحيدة
│   ├── include/qassimz/draft.h C API
│   ├── src/draft_api.cpp       التنفيذ + جسر JSON
│   └── examples/panels/        مثال لوحة HTML
├── draftui/                    مكتبة الرسم: boards · fonts · icons · menus · fx · tokens
├── apps/
│   ├── filmdraft-2027/         ✅ يُشحن: البرنامج (main.cpp + ui/)
│   ├── qdraft_cli/             أداة سطر الأوامر (للتطوير)
│   └── qd-aex-host/            مضيف إفكتات After Effects
├── encoder-gpl/                عملية الترميز GPL المنفصلة
├── legacy/                     كود قديم مستني ينتقل جوه المحرك (مش بيتبني) · PORTING.md
├── ui/tokens/                  الثيمات
├── tests/ · fuzz/              qd-tests · أهداف libFuzzer
├── tools/                      البوابات (ci/) · استخراج اللوحات · الإصدار
├── installer/                  المثبّت (Inno Setup)
└── docs/                       التوثيق
```

---

## اللي اتعمل

- **المحرك:** مشروع بتراجع كامل وحفظ ذري واسترجاع بعد الأعطال، تايم لاين بزمن كسري دقيق، رندر على المعالج وعلى Vulkan بنتيجة واحدة، 47 مؤثر فيديو و11 انتقال و6 مولّدات و29 مؤثر صوت، Loudness على BS.1770، scopes، ACES وHDR (PQ وHLG) وICC وLUT، تشكيل عربي بـ HarfBuzz وFriBidi، تشغيل فوري بصوت WASAPI بيقود الساعة، بروكسي، كاش رندر على القرص.
- **التبادل:** Premiere XML وFCPXML وEDL وOpenTimelineIO واستيراد `.prproj` وPSD بطبقاته، و36 صيغة تصدير كل واحدة باختبار.
- **الأمان:** فاحص ملفات معزول في AppContainer ببصمات مثبتة، و10 أهداف fuzzing، وASan وUBSan وTSan في CI.
- **البرنامج:** FilmDraft Pro 2027 على DraftUI: Home وFirst run وEffect Controls وMulticam وTrim وRender In to Out وNormalize Mix Track وAdd Tracks وMake Subsequence وCopy/Paste Attributes وغيرهم (كل PR مكتوب في `docs/RELEASE_NOTES.md` ووصفه على GitHub).
- **التسليم:** مثبّت باسم FilmDraft Pro 2027 بيتصرّف على كل PR، وعملية الترميز GPL بتطلع مع الإصدار ومعاها سورسها.
- **ديسمبر 20:** Qt خرج من البناء (#143)، والـ hub بيفتح البرنامج الصح (#144)، والمثبّت اتظبط (#146، #148). والريبو اتنضف: الموقع القديم وفولدرات مش مستخدمة اتشالوا.

## اللي فاضل وهيتعمل

التفاصيل والترتيب في [docs/ROADMAP.md](docs/ROADMAP.md). باختصار:

1. **قبل أي إصدار:** التراخيص (مصدر FFmpeg وx264 وx265، EULA، ملف الإشعارات)، شهادة توقيع الكود، مراجعة قانونية لبراءات H.264 وHEVC وAAC وOpenH264 ورخصة خط ZT Nature، واسم المكتبة `EffectDraftCore.dll`.
2. **إكمال FilmDraft Pro 2027:** توصيل الفاحص المعزول بالاستيراد (#75)، Offline media وLink Media، Adjustment layers، الـ 32 مؤثر الناقصين، الأوامر والشاشات اللي لسه، العربي كامل (#145).
3. **برامج على المحرك الحالي:** DraftEncoder وAssetDraft وColorDraft وAudioDraft.
4. **دمج المكتبات المنفصلة:** `vfx_core_lib` و`ps_engine` جوه Draft Core على GPU، ثم MotionDraft Pro وFotoDraft وDrawDraft.
5. **محركات جديدة:** المتجهات، تخطيط الصفحات وPDF، الذكاء الاصطناعي على الجهاز، ثم 3D.
6. **المنصة:** الحسابات، التحديثات، السحابة، الخطوط، المراجعة، وsdk للإضافات.

---

## الاختبارات

```bash
./build/qd-tests                      # العدد على لينكس مثبّت في .github/expected_counts.json (بوابة CI)
ctest --test-dir build/qcore          # نفس الملف؛ أرقام ويندوز من تشغيل على جهاز المالك، مش من CI
./build/qd-tests playback   # اختبارات محددة بالاسم
```

| الاختبار | ما يتحقق منه |
|---|---|
| core / timeline / project | الزمن الدقيق، JSON، الكيفريمات، التراجع والإعادة، الحفظ والفتح، Hit-testing |
| gpu | كل أنماط الدمج + Blur + ألوان + Mix على GPU = CPU |
| effects | كل الـ 64 عقدة تعمل، وكل عقدة GPU تطابق الـ CPU، وتسلسل كامل CPU = GPU |
| audio | استجابة الفلاتر (−3dB عند القطع)، الضغط، الـ Limiter، الـ Gate، توقيت الـ Delay، ذيل الـ Reverb، تغيير الطبقة |
| draft link | تعديل في مستند MotionDraft يظهر في مستند FilmDraft بعد الحفظ |
| platform | مساحات العمل، الـ docking، manifest اللوحات، خطة التحديث، متجهات SHA-256 الرسمية |
| stills / psd | كل صيغ الصور ذهاباً وإياباً، EXR يحفظ قيم HDR، الصورة = مقطع 5 ثوانٍ، PSD بطبقات وأسماء عربية |
| text | اتصال الحروف، لام ألف، اتجاه الأرقام داخل العربي، استبدال الخط، الالتفاف، الحدود، الظل، الظهور التدريجي |
| color | انعكاس كل منحنيات Log/HDR، القيم المرجعية الرسمية (S-Log3، LogC3، V-Log، ACEScct، PQ، HLG)، مصفوفات الألوان، ICC = تحويلنا |
| interchange | المحلّل، الذهاب والعودة عبر الصيغ الأربع، ملفات بأسلوب Premiere و FCPXML و EDL Drop-frame و OTIO و prproj |
| playback | التوقيت، الفريم المظبوط عند التنقل، الصوت مطابق عينة بعينة وبيقود الساعة، In/Out، التكرار، العكس، التعديل وهو شغال |
| preview | كل مؤثر بنص الدقة = نتيجته الكاملة بعد التصغير، وفريم تسلسل كامل كذلك |
| proxies | توليد، تبديل، المقاس الأصلي محفوظ للمؤثرات، والحفظ مع المشروع |
| recovery | الحفظ الذري، استرجاع الشغل بعد قفل مفاجئ، سجل مقطوع، ملفات بأسماء عربية، تقارير الأعطال |
| sandbox (ويندوز) | الفاحص المعزول: 11 صيغة (ProRes 10-bit، HEVC، AV1، MXF، TS، 4K...)، ملفات تالفة وعشوائية، الروابط والفولدرات، وإنه يفضل شغّال بعدها |
| qcore (Google Test) | الأمان، الاتصال، العزل، التخزين، الصور، الألوان، التبادل، الخطوط، الإضافات... كل قسم باختباراته |

**بوابة العدد:** `.github/expected_counts.json` فيه عدد الاختبارات بالظبط، وأي تغيير يقلّله أو يزوّده من غير ما يتسجل بيوقف الدمج.

**ThreadSanitizer:** `tests/tsan.supp` بيتجاهل الإنذارات الكاذبة المعروفة جوه FFmpeg بس. البناء: `-DCMAKE_CXX_FLAGS=-fsanitize=thread -DQD_WITH_GPU=OFF`، والتشغيل: `TSAN_OPTIONS=suppressions=tests/tsan.supp ./qd-tests`.

---

## البناء

```bash
# Ubuntu / Debian
sudo apt install build-essential cmake ninja-build pkg-config zlib1g-dev \
     libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev \
     libvulkan-dev glslang-tools \
     libfreetype-dev libharfbuzz-dev libfribidi-dev libfontconfig-dev liblcms2-dev \
     libgtest-dev libgmock-dev libsodium-dev libsqlite3-dev libicu-dev libpng-dev libexpat1-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/qd-tests
ctest --test-dir build/qcore
```

- **Windows:** Visual Studio 2022 (أو Build Tools) + [Vulkan SDK](https://vulkan.lunarg.com) + vcpkg، والمكتبات في `vcpkg.json` بتتثبت تلقائياً (FFmpeg كـ DLL). الخطوط بتتلاقى عن طريق DirectWrite بدل fontconfig.
  من "x64 Native Tools Command Prompt" ومعاك `VCPKG_ROOT` و `VULKAN_SDK`:
  ```bat
  cmake --preset windows-release
  cmake --build --preset windows-release
  build\windows-release\qd-tests.exe
  ctest --test-dir build\windows-release\qcore
  ```
  البناء بيحط الفاحص المعزول (`qassimz-ipc-worker.exe`) وأكواد FFmpeg اللي بصماتها مثبتة (`worker-codecs\`) جنب البرنامج لوحده.
  الفاحص بيرفض يشتغل من مسار فيه رابط أو هارد متركّب كفولدر، فابنِ من مسار عادي على هارد ليه حرف.
- **macOS:** خارج الإصدار الأول. المحرك بيبني على لينكس، لكن الواجهة على Direct2D والصوت على WASAPI.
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
| [AGENTS.md](AGENTS.md) | إزاي الشغل ماشي في الريبو: الأسماء، القواعد، الفروع، البوابات (لأي agent أو مطوّر) |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | البنية، إغلاق المصدر، خط الرندر، GPU، Draft Link |
| [docs/ROADMAP.md](docs/ROADMAP.md) | اللي فاضل بالترتيب |
| [docs/ADOBE_STRUCTURE_MAP.md](docs/ADOBE_STRUCTURE_MAP.md) | كل جزء في منظومة Adobe ومقابله عندنا وحالته |
| [docs/ADOBE_COMPATIBILITY.md](docs/ADOBE_COMPATIBILITY.md) | فتح ملفات Adobe: الممكن والمستحيل |
| [docs/UI_DESIGN.md](docs/UI_DESIGN.md) | تصميم الواجهة |
| [docs/EFFECTS_LIBRARY.md](docs/EFFECTS_LIBRARY.md) و[docs/FX_COVERAGE.md](docs/FX_COVERAGE.md) | المؤثرات الموجودة والناقصة (مولّدين من الكود) |
| [docs/FILE_FORMAT.md](docs/FILE_FORMAT.md) | صيغة ملفات المشاريع |
| [docs/HUB_AND_INSTALLER.md](docs/HUB_AND_INSTALLER.md) | EffectDraft Space والتحديثات والمثبّت |
| [docs/ACCOUNT_API.md](docs/ACCOUNT_API.md) | تسجيل الدخول والجلسات |
| [docs/PLAYBACK_OUTPUT.md](docs/PLAYBACK_OUTPUT.md) | إخراج الصورة والصوت |
| [docs/CI.md](docs/CI.md) | الـ CI وبوابة الأعداد |
| [docs/mistakes.md](docs/mistakes.md) | سجل الغلطات وتكلفتها واللي اتغير بسببها |
| [docs/RELEASE_NOTES.md](docs/RELEASE_NOTES.md) | ملاحظات الإصدار |
| [qcore/MERGED.md](qcore/MERGED.md) | دمج أقسام المنصة |
| [qcore/docs/ENGINE_CHANGE_REGISTER.md](qcore/docs/ENGINE_CHANGE_REGISTER.md) | سجل تغييرات المحرك (REG-nnn) |

---

## التراخيص

- الكود ملك **EffectDraft**، برنامج خاص ومغلق المصدر (انظر [LICENSE](LICENSE)).
- **LGPL، مربوطة ديناميكياً بس:** FFmpeg وFriBidi. المرمّزات اللي جوه FFmpeg: LAME (LGPL)، وOpenH264 وlibvpx وSVT-AV1 وdav1d وOpus وVorbis (رخص من نوع BSD)، ومرمّزات كروت الشاشة AMF وNVENC وQSV بتتحمّل وقت التشغيل.
- **GPL، في عملية منفصلة بس:** `draft-gpl-encoder` (FFmpeg GPL وx264 وx265)، ومصدره بيطلع معاه. بوابة `check_encoder_boundary.py` بتمنع أي ربط ليه في المحرك.
- **رخص مفتوحة تسمح بالاستخدام المغلق:** FreeType، HarfBuzz، Little CMS، zlib، libpng، Expat، ICU، SQLite، libsodium، WebView2 SDK، Vulkan.
- **الخطوط:** Vazirmatn (OFL). ZT Nature: لسه مستني رخصة مكتوبة من Zelowtype.
- كل رخصة بتتنسخ لـ `Common\licenses` في التثبيت. البنود المفتوحة (OpenH264، HEVC وAAC، توقيع الكود، العلامة التجارية) محتاجة مراجعة قانونية قبل البيع.
