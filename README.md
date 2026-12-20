# Effect Draft: محرك Draft Core

> **آخر تحديث:** 20 ديسمبر 2026.

منصة إبداعية متكاملة على طريقة أدوبي، شركتها **Effect Draft**، وكل برامجها مبنية على **محرك واحد بلغة C++20 مغلق المصدر: Draft Core**.

| البرنامج | الدور | الحالة |
|---|---|---|
| **Draft Space** | البرنامج الرئيسي: تثبيت وتحديث وتشغيل البرامج (بديل Creative Cloud) | منطق التحديث جاهز في المحرك، والواجهة لاحقًا |
| **FilmDraft Pro** | مونتاج فيديو (بديل Premiere Pro) · `.qdmovie` | **FilmDraft 2027 على DraftUI** (`apps/filmdraft-2027`) هو البرنامج الرسمي. تطبيق Qt/QML القديم (`apps/filmdraft-pro`) مجمّد كمرجع، مش المنتج المقصود |
| **Motion Draft Pro** | موشن جرافيك ومؤثرات (بديل After Effects) · `.qdmotion` | بعد FilmDraft Pro |
| **Foto Draft** | تصميم وتعديل صور (بديل Photoshop) · `.qdphoto` | بعد FilmDraft Pro |
| **Sound Draft** | صوت ومكساج (بديل Audition) · `.qdsound` | بعد FilmDraft Pro |

## قرار الواجهة الواحدة (20 ديسمبر 2026)

**واجهة واحدة: برنامج المونتاج الرسمي هو FilmDraft 2027 على DraftUI، وتطبيق Qt/QML مجمّد كمرجع لا كمنتج.**

| | الواجهة الرسمية | المجمّدة |
|---|---|---|
| البرنامج | `apps/filmdraft-2027` على `draftui/` | `apps/filmdraft-pro` (Qt 6 / QML) |
| التقنية | Win32 + Direct2D + DirectWrite، وبيتكلم مع المحرك عن طريق الـ C API بس | Qt 6 / QML |
| الحالة | كل شغل الواجهة بيتعمل هنا | مرجع للسلوك والمقارنة، مفيش شغل ميزات |
| الدليل | أول التزام `fcfb776` وأساس DraftUI `08711ec` (18 ديسمبر 2026)، و301 لوحة في `draftui/boards` | آخر تغيير فيه إصلاح `296a34e` (19 ديسمبر 2026) |

- **ليه القرار ده:** الواجهة القديمة بتبعت **221 معرّف أمر** (`apps/filmdraft-pro/COMMANDS.md`): 7 منهم بيتعاملوا في الواجهة نفسها (Main.qml)، والباقي بيوصل لـ `FilmDraftEngine::execute`، و**30 بس** منهم بيتنفذوا فعلاً (اتنين منهم `dev.*` للاختبار). الباقي بيتسجل `not connected yet` في `src/DraftCoreEngine.cpp`، ومنهم كل `export.*`، يعني أوامر التصدير فيه مش موصولة. البرنامج الجديد هو اللي بيصدّر فعلاً وبيشتغل على نفس المحرك.
- **التطبيق القديم لسه في الريبو** وبيتبني محلياً لو Qt 6.4+ موجودة (`QD_BUILD_FILMDRAFT`، الافتراضي `ON`). وظيفتا ويندوز في [CI](.github/workflows/ci.yml) بتعطّلوا البناء القديم صراحةً بـ `-DQD_BUILD_FILMDRAFT=OFF`.
- **القرار لسه محتاج تنفيذ في المثبّت:** `installer/QassimzDraft.iss` (سطر 72–73) لسه فيه اختصارات للتطبيقين، وبينقل ملفات مجلد التوزيع حسب اللي اتبنى، و`tools/ci/check_dist.py --with-app` لسه بيتأكد إن الاتنين موجودين. حدف القديم من المثبّت شغل بناء، مش توثيق، ومحدش عمله لسه.

**Draft Core محرك واحد.** أقسام الأمان والعزل والتخزين والحفظ الآمن اللي اتبنت قبل كده في مشروع qassimz-core اتدمجت جواه بالكامل، ومكانها في فولدر `qcore/` عشان مصدرها وسجل تعديلاتها يفضلوا واضحين، لكنها جزء من نفس المحرك ونفس البناء ونفس الاختبارات.

---

## البنية في صورة واحدة

الخط المتصل = متوصل وشغّال ومتختبر. الخط المتقطع = موجود جوه المحرك ومتختبر لوحده، لكن لسه ما اتوصلش بالباقي (ده شغل المراحل الجاية).

```mermaid
flowchart TB
    subgraph L6["الطبقة 6: البرامج"]
        FD["FilmDraft 2027<br/>DraftUI · Win32 + Direct2D"]
        DS["Draft Space<br/>(البرنامج الرئيسي)"]
        MO["Motion Draft Pro · Foto Draft · Sound Draft<br/>(لاحقًا)"]
        CLI["qdraft-cli<br/>أداة سطر الأوامر"]
    end

    subgraph L5["الطبقة 5: الواجهة العامة الوحيدة · QassimzDraftCore.dll (مغلق)"]
        API["C API: sdk/include/qassimz/draft.h<br/>رموز مخفية · جسر JSON للوحات HTML"]
        HTML["الافتتاحية واللوحات (HTML)<br/>manifest + صلاحيات"]
    end

    subgraph L4["الطبقة 4: محرك المونتاج · engine/ (namespace qd)"]
        TL["التايم لاين والتعديل<br/>Timeline · Editor · Undo · Keyframes"]
        PRJ["المشروع<br/>Package .qd* · Draft Link · Proxy · الاسترجاع"]
        PB["التشغيل الفوري<br/>الصوت هو الساعة · J/K/L"]
        RN["الرندر<br/>CPU ⇄ GPU متطابقين · Render Cache · Scopes"]
        FX["المؤثرات<br/>Node Graph · مؤثرات فيديو وصوت"]
        TXT["النص العربي والألوان<br/>HarfBuzz · FriBidi · ACES · HDR · ICC"]
        INT["التبادل<br/>Premiere XML · FCPXML · EDL · OTIO · prproj · PSD"]
        WS["مساحات العمل والتصميم<br/>Docking · md_tokens"]
    end

    subgraph L3["الطبقة 3: الوسائط وكارت الشاشة والعزل"]
        MED["الوسائط<br/>FFmpeg (DLL) · فك وترميز · Smart Render"]
        GPU["GPU<br/>Vulkan: كل الكروت"]
        SBX["الفاحص المعزول<br/>MediaSandbox → qassimz-ipc-worker"]
    end

    subgraph L2["الطبقة 2: أقسام المنصة · qcore/ (namespace qcore)"]
        SEC["الأمان<br/>Ed25519 · DPAPI · WinVerifyTrust · بصمة العامل والأكواد"]
        IPC["الاتصال والعزل<br/>Named Pipes · AppContainer · Job (ذاكرة ١ جيجا)"]
        STO["التخزين<br/>حفظ ذري · سجل الاسترجاع · SQLite WAL"]
        DIA["التشخيص<br/>تقارير الأعطال · السجلات"]
        IMG["الصور<br/>قرّاء صيغ كتير · XMP · Vector"]
        CLR["الألوان والبيانات<br/>qcore-color · qcore-metadata"]
        MID["التبادل والمشروع والتراجع<br/>qcore-interchange · qcore-project · qcore-doc"]
        AFT["الصوت والنص والخطوط<br/>qcore-audio · qcore-text · qcore-fonts"]
        PLG["الإضافات والربط<br/>qcore-plugin (AEX) · Live Link · تسجيل البرامج"]
    end

    subgraph L1["الطبقة 1: الأساس"]
        BASE["qd::core: Result · وقت كسري دقيق · Jobs · JSON<br/>qcore-base · qcore-json"]
    end

    FD --> API
    CLI --> API
    DS -.-> API
    MO -.-> API
    HTML --> API
    API --> TL & PRJ & PB & RN & WS & SBX
    TL --> FX
    PB --> RN
    RN --> FX & GPU & MED & TXT
    PRJ --> INT & STO
    SBX --> IPC
    IPC --> SEC
    API --> DIA
        TXT -.-> CLR
    MED --> IMG
    INT --> MID
    FX -.-> AFT
    PRJ --> PLG
    TL & PRJ & RN & MED & STO & SEC --> BASE

    classDef pending stroke-dasharray: 5 5
    class CLR,AFT,DS,MO pending
```

### مسار ملف من الاستيراد لحد التصدير

1. **الاستيراد:** FilmDraft 2027 بيستدعي المحرك من واجهة C. الفاحص المعزول موجود في المحرك على ويندوز، لكن تطبيق DraftUI ما بيستدعيش `qd_sandbox_*` في مسار الاستيراد؛ ما نعتبرش المسار معزول لحد ما الربط ده يتعمل ويتختبر.
2. **المشروع:** الملف بيتضاف للمشروع. كل تعديل بيعدّي على Editor وبيتسجل في التراجع، وبعد ثانيتين بتتعمل نسخة احتياطية في سجل الاسترجاع.
3. **التشغيل:** خيط بيرندر الفريمات مقدمًا على كارت الشاشة أو المعالج، والصوت هو الساعة.
4. **الحفظ:** المشروع بيتكتب في ملف مؤقت، ويتأكد إنه وصل للهارد، وبعدين يتبدل بالقديم في خطوة واحدة.
5. **التصدير:** FFmpeg كـ DLL (رخصة LGPL)، و Smart Render بينسخ اللقطات اللي ما اتعدلتش من غير ما يعيد ترميزها.

التفاصيل في [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

---

## هيكل المجلدات

```
qassimz-draft-core/
├── CMakeLists.txt              نظام البناء: المحرك + الـ DLL المغلق + البرامج + الاختبارات + تغليف الفاحص المعزول
├── engine/                     ⛔ لا يُشحن: محرك المونتاج (namespace qd)
│   ├── include/qd/             core · image · anim · graph · effects · gpu · audio · media · timeline · project
│   │                           render · playback · scopes · interop · color · text · workspace · hub · ui · perf
│   ├── src/                    التنفيذ بنفس التقسيم + media/ffmpeg + gpu/VulkanDevice
│   └── shaders/                شيدرات compute بـ GLSL ← SPIR-V مدمجة في الـ DLL
├── qcore/                      ⛔ لا يُشحن: أقسام المنصة (namespace qcore)، جزء من نفس المحرك
│   ├── engine/qcore-*/         26 قسم: الأمان، الاتصال، التخزين، التشخيص، الصور، الألوان، التبادل...
│   │                           كل قسم معاه اختباراته (Google Test)
│   ├── apps/qassimz-ipc-worker الفاحص المعزول (بيتغلف جنب البرنامج مع أكواد FFmpeg بصماتها مثبتة)
│   ├── docs/ENGINE_CHANGE_REGISTER.md   سجل كل تعديل على أقسام qcore
│   └── MERGED.md               إزاي اتدمجت ومين متوصل بإيه
├── sdk/                        ✅ الواجهة العامة الوحيدة
│   ├── include/qassimz/draft.h C API
│   └── src/draft_api.cpp       تنفيذه + جسر JSON
├── apps/
│   ├── filmdraft-2027/         ✅ FilmDraft 2027: البرنامج الرسمي على DraftUI (Win32 + Direct2D)، بيكلم المحرك عن طريق الـ C API بس
│   ├── filmdraft-pro/          مرجع مجمّد: واجهة Qt 6 / QML القديمة، مفيش شغل ميزات فيها ومش جزء من المنتج المقصود
│   ├── qdraft_cli/             أداة سطر الأوامر
│   └── qd-aex-host/            مضيف إفكتات After Effects في عملية منفصلة (ويندوز، تجربة شخصية)
├── draftui/                    ✅ يُشحن: واجهة DraftUI — 301 لوحة (boards) و tokens والخطوط والأيقونات والمينو
├── fuzz/                       أهداف libFuzzer لمجموعة من القرّاء؛ بتشتغل في CI (وظيفة `fuzz`)
├── encoder-gpl/                عملية الترميز المنفصلة (GPL، x264/x265)؛ المحرك مش بيربطها ولا بيحمّلها
├── ui/                         ✅ يُشحن: الافتتاحية واللوحات و tokens التصميم (md_tokens.json)
├── tests/                      qd-tests (فحوصات المحرك) + tests/media (فيديوهات اختبار صغيرة معمولة بإيدينا)
├── tools/                      أدوات البناء وبوابة عدد الاختبارات وتغليف الفاحص
├── website/                    مولّد صفحات الموقع (build.py + src)
├── .claude/skills/             مهارات العمل على المشروع (C++، فيديو، أداء، أمان، اختبارات...)
├── installer/                  مثبّت ويندوز
└── docs/                       التوثيق
```

---

## توحيد المحرك (دمج qassimz-core)

| المرحلة | المحتوى | الحالة | الدليل في الشجرة (20 ديسمبر 2026) |
|---|---|---|---|
| 1 | نقل الـ 26 قسم باختباراتها + بوابة عدد الاختبارات | ✅ مدموجة | `qcore/engine/` فيه 26 مجلد `qcore-*`، وكل واحد معاه اختبارات CTest؛ البوابة `.github/expected_counts.json` + وظيفة `gates` في `.github/workflows/ci.yml` |
| 2 | الحفظ الآمن، سجل الاسترجاع، تقارير الأعطال | ✅ مدموجة ومتوصلة | `engine/src/core/SafeFile.cpp` ← `qcore::storage::write_file_atomic` · `engine/src/project/Recovery.cpp` ← `qcore::storage::recovery_journal` · `sdk/src/draft_api.cpp` ← `qcore::diagnostics::install_crash_handler` · `tests/test_recovery.cpp` |
| 3 | الفاحص المعزول (AppContainer، بصمة العامل والأكواد، سقف ذاكرة) لكل صيغ المونتاج | ⚠️ موجود ومتوصّل في تطبيق Qt بس | `engine/src/media/MediaSandbox.cpp` و`qd_sandbox_*` في `sdk/include/qassimz/draft.h` و`tests/test_sandbox.cpp`؛ اللي بيناديه: `apps/filmdraft-pro/src/DraftCoreEngine.cpp`. تطبيق 2027 (`apps/filmdraft-2027`) لسه ما بيناديش الـ sandbox، فالاستيراد فيه بيقرأ الملف في نفس العملية |
| 4 | الصور (PNG و JPEG و TIFF و WebP و PSD و Krita و GIMP...) بالقرّاء المحصّنة، الاتجاه، 16 بت، XMP | ✅ مدموجة | `engine/src/media/StillImage.cpp` ← `qcore::image` و`qcore::metadata` · `tests/test_still_image.cpp` |
| 5 | ملفات Premiere ‏(.prproj): القراءة بعد فحص الضغط والحجم، والكتابة، وأوقات دقيقة | ✅ مدموجة | `engine/src/interop/Interchange.cpp` ← `qcore::interchange::read_prproj` · `tests/test_interchange.cpp` |
| 6 | الصوت والوسائط والنص والخطوط | ⏸️ مؤجلة | `qcore-audio` و`qcore-text` مفيش حاجة في الشجرة بتنادي عليهم، والمحرك عنده نسخته الكاملة في `engine/src/audio/` و`engine/src/text/`؛ `qcore-fonts` بيستخدمه برنامج FontDraft بس |
| 7 | الإضافات (Plugins) بعد فحصها، وقراءة إضافات أدوبي من غير تشغيلها، ونسخة لكل حفظ في الربط الحي، وسجل البرامج من ملف معتمد | ✅ مدموجة | `engine/src/plugins/Plugins.cpp` ← `qcore::plugin` · `tests/test_plugins.cpp` · `tests/test_aex.cpp` |
| 8 | التوثيق | 🔄 هذا التحديث | README و ROADMAP اتظبطوا على الكود في 20 ديسمبر 2026؛ سجل بوابة العدد في `docs/CI.md` |

---

## ما تم بناؤه

القسم ده عن إمكانيات المحرك، مش عن اكتمال واجهة FilmDraft أو إصدار جاهز للبيع. دليل التشغيل الآلي: [وظائف Linux وWindows وWindows GPU في CI](.github/workflows/ci.yml)، وتغطية كل مجموعة موضحة في [خارطة الطريق](docs/ROADMAP.md). لسه محتاجين تحقق على أجهزة فعلية وملفات كاميرا من خارج الاختبارات.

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
- **مكتبة مؤثرات الفيديو:** مؤثرات وانتقالات ومولّدات، وبعضها له تنفيذ Vulkan؛ أعداد الكتالوج القديمة مش قياس للسجل الحالي، وهي مقسمة بفئات لوحة Effects، ومربوطة بأسماء مؤثرات أدوبي للاستيراد. القائمة في [docs/EFFECTS_LIBRARY.md](docs/EFFECTS_LIBRARY.md).
- **مكتبة مؤثرات الصوت (29):** EQ بارامتري، و Compressor، و Limiter بنظرة مسبقة، و Gate، و DeEsser، و Delay، و Chorus، و Flanger، و Phaser، و Reverb، و Pitch Shifter، و Stereo… مع مكساج: مؤثرات مقطع ← مستوى مقطع ← bus المسار ← مؤثرات المسار ← Master.
- **Draft Link:** مقطع حي من مستند آخر (Motion داخل FilmDraft)، يتحدث تلقائياً عند الحفظ.
- **مساحات العمل داخل المحرك:** 16 مساحة في `presetNames()` (7 للفيديو و3 لكل من Motion وFoto وSound)، و docking بخمس مناطق إفلات، وحفظ واسترجاع.
- **لوحات HTML** بنظام manifest وصلاحيات، و**جسر JSON** يكلّم المحرك.
- **منطق البرنامج الرئيسي:** إصدارات، قنوات stable/beta، خطة تحديث، حظر الإصدار غير المتوافق، SHA-256.
- **الافتتاحية + المثبّت + تصاميم الواجهات** (FilmDraft Pro، Draft Space، الافتتاحية).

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

حوالي **204 ألف سطر** (C++ و GLSL و QML)، منهم حوالي **55 ألف سطر اختبارات**. القياس على `main` في 20 ديسمبر 2026 بـ `find … | xargs wc -l`.

| الجزء | الأسطر |
|---|---|
| محرك المونتاج (`engine/src` + `engine/include`): التايم لاين، المشروع، الرندر، المؤثرات، الوسائط، الصوت، التبادل، النص، الألوان، التشغيل | 28,436 |
| شيدرات كارت الشاشة | 1,078 |
| الواجهة العامة (C API + جسر JSON) | 3,377 |
| FilmDraft 2027 + DraftUI (`apps/filmdraft-2027` + `draftui/src`) | 14,702 |
| FilmDraft Pro القديم (Qt/QML، مجمّد) | 7,587 |
| أداة سطر الأوامر | 472 |
| فحوصات المحرك (`tests/`) | 10,486 |
| أقسام المنصة (`qcore/engine`) بلا اختباراتها: الاستضافة 15.2 ألف، الصور 14.5، التبادل 7.9، التخزين 5.5، الأمان 5.3، وغيرهم | 72,361 |
| اختبارات أقسام المنصة | 44,904 |
| برامج المنصة (`qcore/apps`): الفاحص المعزول و FontDraft وغيرهما | 13,758 |

---

## الاختبارات

```bash
./build/qd-tests                      # العدد على لينكس مثبّت في .github/expected_counts.json (بوابة CI)
ctest --test-dir build/qcore          # نفس الملف؛ أرقام ويندوز بتتسجل من وظيفة `windows` في CI، مش من جهاز المالك
./build/qd-tests playback   # اختبارات محددة بالاسم
```

| الاختبار | ما يتحقق منه |
|---|---|
| core / timeline / project | الزمن الدقيق، JSON، الكيفريمات، التراجع والإعادة، الحفظ والفتح، Hit-testing |
| gpu | كل أنماط الدمج + Blur + ألوان + Mix على GPU = CPU |
| effects | حالات اختبار لسجل المؤثرات ومسارات CPU وVulkan؛ مش ضمان تطابق على كل جهاز |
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
| recovery | الحفظ الذري، استرجاع الشغل بعد قفل مفاجئ، سجل مقطوع، ملفات بأسماء عربية، تقارير الأعطال |
| sandbox (ويندوز) | الفاحص المعزول: 11 صيغة (ProRes 10-bit، HEVC، AV1، MXF، TS، 4K...)، ملفات تالفة وعشوائية، الروابط والفولدرات، وإنه يفضل شغّال بعدها |
| qcore (Google Test) | الأمان، الاتصال، العزل، التخزين، الصور، الألوان، التبادل، الخطوط، الإضافات... كل قسم باختباراته |

**بوابة العدد:** `.github/expected_counts.json` بيثبّت العدد لكل مجموعة ومنصة. الزيادة والمجموعة الجديدة بيعدّوا بإشعار؛ النقص بيفشل إلا لو فيه سبب مسجّل. `record-counts` على `main` هو اللي بيحدّث الأرقام. التفاصيل في [CI](docs/CI.md).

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
| [qcore/MERGED.md](qcore/MERGED.md) | دمج أقسام المنصة في المحرك |
| [qcore/docs/ENGINE_CHANGE_REGISTER.md](qcore/docs/ENGINE_CHANGE_REGISTER.md) | سجل تعديلات أقسام المنصة |
| [CLAUDE.md](CLAUDE.md) | قواعد العمل على المحرك (البناء، الاختبارات، قواعد C++، طريقة الدمج) |

---

## التراخيص (مهم قبل البيع)

- © Qassimz. جميع الحقوق محفوظة. البرنامج خاص ومغلق المصدر، و`LICENSE` في الجذر هو النص الحاكم. **مفيش أي رخصة مفتوحة على كودنا.**
- **الريبو عام دلوقتي** عشان دقايق GitHub Actions المجانية، والنية إرجاعه خاص قبل البيع. ده مش ترخيص مفتوح: [شروط GitHub](https://docs.github.com/en/site-policy/github-terms/github-terms-of-service#5-license-grant-to-other-users) بتسمح بالمشاهدة والـ fork داخل الخدمة؛ [LICENSE](LICENSE) بيحتفظ بباقي الحقوق في كود المشروع، ومكوّنات الطرف التالت تحت تراخيصها الخاصة.
- **FFmpeg:** LGPL، ربط ديناميكي بـ DLLs قابلة للاستبدال، ومن غير أي مكوّن GPL. `tools/ci/check_linked_ffmpeg.py` بتفشّل البناء لو رجع مكوّن GPL، و`tools/ci/check_encoder_boundary.py` بتمنع دخول `encoder-gpl/` للمحرك. **الالتزام اللي لسه مش متعمول:** نشر مصدر FFmpeg المطابق للـ DLLs مع كل إصدار (مكتوب صراحةً في `qcore/docs/LICENCE-NOTES.md` §4).
- **OpenH264:** هو مُرمِّز H.264 البرمجي في بناء LGPL. الكود برخصة BSD، لكن تغطية براءات الاختراع اللي سيسكو بتدفعها مرتبطة بالنسخ اللي سيسكو بتوزّعها؛ إحنا بنبنيه من المصدر بـ vcpkg، فالموقف القانوني للبيع **لسه مفتوح ومحتاج محامي** (`vcpkg.json` بيسجل نفس النقطة).
- **x264 / x265:** GPL. مكانهم `encoder-gpl/` كعملية منفصلة، والمحرك مش بيربطها ولا بيحمّلها؛ محتاجين مراجعة قبل ما تتشحن، والـ workflow بيحط أرشيف مصدر غلاف العملية جنب البرنامج في artifact؛ تغطية تبعيات البناء لازم تتراجع قبل التوزيع (`.github/workflows/release.yml`).
- **Vulkan / MoltenVK:** Apache 2.0، بتسمح بالاستخدام التجاري المغلق.
- **خطوط الواجهة:** Vazirmatn برخصة SIL Open Font، و**ZT Nature** ملفه المرفق بيقول "Free for commercial use" بس وهو readme مش نص رخصة — محتاج تأكيد من المسبك قبل الشحن. الاتنين في `draftui/fonts/` ومعاهم نصوصهم. (خطوط Noto في CI بتتثبت كملفات اختبار للمحرك، مش بتتشحن.)
- **HarfBuzz** و **fontconfig** و **Little CMS**: MIT. **FreeType**: FreeType License (زي BSD). **FriBidi**: LGPL 2.1، ربط ديناميكي.
- **Qt:** لو التطبيق القديم اتشحن في أي وقت، فهو LGPL 3 وبيحتاج نصوص الترخيص في `Common\licenses` (`installer/licenses/qt.txt`). القرار إنه مرجع، لكن لازم نفحص محتوى المثبّت الفعلي؛ وجوده في الحزمة يتحقق من الملفات، مش من القرار.
- **الأسماء والعلامات:** مفيش فحص علامات تجارية موثّق لأي اسم من أسماء البرامج، ولا في الشجرة ولا في السجل. البند مفتوح ومحتاج محامي قبل الإطلاق.
