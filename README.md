# EffectDraft — محرك Draft Core وبرنامج FilmDraft Pro 2027

EffectDraft شركة بتبني عيلة من 19 برنامج إبداعي فوق محرك واحد مغلق المصدر اسمه **Draft Core** (C++20).
الريبو ده فيه المحرك، وواجهته العامة، ومكتبة الواجهة DraftUI، وبرنامجين على Windows: **FilmDraft Pro 2027** للمونتاج، و**FotoDraft 2027** للصور.

- الموقع: [effectdraft.com](https://effectdraft.com). موقع draft.qassimz.com القديم اتلغى وفولدره اتمسح.
- كل الصيغ والبلجنز وحالتها: [docs/FORMATS_AND_PLUGINS.md](docs/FORMATS_AND_PLUGINS.md).
- قبل أي شغل في الريبو، سواء انت بني آدم أو AI agent: اقرا [AGENTS.md](AGENTS.md).

---

## الحالة النهارده (22 ديسمبر 2026)

| الحالة | البرامج |
|---|---|
| مبني وشغّال على Windows | **FilmDraft Pro 2027**: مونتاج وإنتاج فيديو |
| بيتبني وبيشتغل على Windows، ومفيش مثبّت لسه | **FotoDraft 2027** (`apps/fotodraft-2027/`): فتح وحفظ PSD، طبقات، أقنعة، مؤثرات طبقات، فرش، وتحديد |
| له كود قديم مستني ينتقل جوه المحرك، ومفيش برنامج | **MotionDraft Pro** (`legacy/vfx_core_lib`). الريبو القديم بتاعه اتمسح، والكود هنا |
| اسم وخطة، ومفيش كود | AudioDraft، DraftEncoder، VectorDraft، DrawDraft، LayoutDraft، InterfaceDraft، ColorDraft، AssetDraft، ModelDraft، TextureDraft، MaterialDraft، SceneDraft، CharacterDraft، DocumentDraft، PDFDraft، QuickDraft |

**EffectDraft Suite** هو البرنامج اللي هيثبّت البرامج ويحدّثها ويفتحها (منطقه موجود في المحرك تحت `engine/hub`، والبرنامج نفسه لسه).

---

## الواجهة: DraftUI بتاعتنا، ومفيش Qt خالص

**ده الأساس اللي ماشيين عليه:** كل برامج EffectDraft واجهتها مبنية على **DraftUI**، مكتبة الواجهة اللي كتبناها بنفسنا. **مفيش Qt خالص.** لا في البناء، ولا في المثبّت، ولا في أي برنامج جاي.

- **DraftUI** (`draftui/`) بترسم بـ Direct2D وDirectWrite على Windows. والشاشات بتيجي من التصميم نفسه: لوحات التصميم بتتحوّل لـ JSON بالأداة `tools/draftui/extract_boards.py`، والبرنامج بيرسمها بنفس المقاسات والألوان والخطوط، بالبكسل.
- **ليه مش Qt؟**
  - الشكل بيطلع مطابق للتصميم بالظبط.
  - العربي من اليمين للشمال متظبط من الأساس.
  - مفيش رخصة Qt (LGPL/تجارية) محتاجين نتعامل معاها.
  - البرنامج أخف، والواجهة بتاعتنا إحنا من أولها لآخرها.
- Qt اتشال من المشروع يوم 20 ديسمبر (#143). أي ملف تصميم مكتوب فيه «Qt/QML» (زي ملفات الـ handoff في `design/`) بيتبني بـ DraftUI.
- **التصميمات كلها في الريبو** في [`design/`](design/)، عشان أي حد يشتغل منها وما يتوهش:
  - FilmDraft Pro 2027: متحوّل لـ `draftui/boards/`.
  - MotionDraft Pro 2027: `design/motiondraft-pro-2027/`.
  - EffectDraft Suite 2027: `design/effectdraft-suite-2027/`.

---

## الموقع والروابط

| الرابط | إيه هو | الحالة |
|---|---|---|
| [effectdraft.com](https://effectdraft.com) | الموقع الرئيسي: البرامج، EffectDraft Suite، Draft AI، الخطط، عربي وإنجليزي | شغال |
| [account.effectdraft.com](https://account.effectdraft.com/signin/) | الحساب وتسجيل الدخول، وده نفس الحساب اللي البرنامج بيفتح بيه | شغال |
| [help.effectdraft.com](https://help.effectdraft.com) | مركز المساعدة: مقالات FilmDraft Pro، وبحث، وتقييم المقالات | شغال |
| [developer.effectdraft.com](https://developer.effectdraft.com) | المطوّرين: الـ SDK، والإضافات، ولوحات HTML، والصيغ المفتوحة | شغال، والمحتوى بيفتح بعد الإطلاق |
| [blog.effectdraft.com](https://blog.effectdraft.com) | الأخبار وملاحظات التطوير بتواريخها | شغال |
| [status.effectdraft.com](https://status.effectdraft.com) | حالة الخدمات من فحوصات كل 5 دقايق | شغال. الدفع «لسه ما اتفعّلش» |
| [fonts.effectdraft.com](https://fonts.effectdraft.com) | مكتبة الخطوط Draft Fonts | شغال |
| [community.effectdraft.com](https://community.effectdraft.com) و[exchange.effectdraft.com](https://exchange.effectdraft.com) | المنتدى، ومتجر الإضافات (الشراء بيفتح بعدين) | شغال |

- الموقع في ريبو منفصل (`Effectdraft-website-`): Cloudflare Worker ومعاه D1 وR2، والإيميل بـ Resend، والخط العربي Thmanyah.
- **الدفع لسه مقفول:** Paddle رفض الحساب، والطعن متبعت. لحد ما يتحل، زرار الاشتراك بيرجّع «billing not configured».
- النشر يدوي من حساب Cloudflare بتاع المالك (`npm run deploy`).

---

## البنية

```
 FilmDraft Pro 2027 · FotoDraft 2027 (apps/)    برامج العيلة الجاية
                │                                        │
 DraftUI (draftui/): رسم بـ Direct2D وDirectWrite، 301 لوحة JSON مولّدة من التصميم
                │
 draft.h (sdk/): واجهة C واحدة، 264 دالة qd_*  ← العقد الوحيد بين أي برنامج والمحرك
                │
 EffectDraftCore.dll — Draft Core المغلق
   engine/  : 22 وحدة (namespace qd): الوسائط والتصدير، التايم لاين، المشروع، الرندر، GPU، المؤثرات،
              الصوت، الألوان، النص العربي، التبادل مع البرامج التانية، الإضافات، الحساب، الـ hub
   qcore/   : طبقة خدمات تحت المحرك (namespace qcore) · 16 قسم جوه الـ DLL: app · base · color · diagnostics ·
              host · image · interchange · ipc · json · logging · media · metadata · plugin · project · security ·
              storage، وعشرة برّه البناء (audio · codec · doc · fonts · gpu · livelink · render · text · vector · video)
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
        FD["FilmDraft Pro 2027<br/>مونتاج · مبني، وحركته وتنظيمه بيتوحّدوا مع FotoDraft"]
        FT["FotoDraft 2027<br/>صور · طبقات · PSD · مؤثرات طبقات<br/>مبني، ومفيش مثبّت لسه"]
        SP["EffectDraft Suite<br/>تثبيت وتحديث وفتح البرامج<br/>(المنطق في engine/hub، البرنامج لسه)"]
        VID["MotionDraft Pro · AudioDraft · DraftEncoder · CharacterDraft<br/>(فيديو وصوت، لاحقًا)"]
        OTH["DrawDraft · VectorDraft · InterfaceDraft · ColorDraft · QuickDraft<br/>LayoutDraft · DocumentDraft · PDFDraft · AssetDraft<br/>ModelDraft · TextureDraft · MaterialDraft · SceneDraft<br/>(لاحقًا)"]
        CLI["qdraft-cli<br/>أداة سطر الأوامر"]
    end

    subgraph L5["الطبقة 5: الواجهة والرسم"]
        UI["DraftUI · draftui/<br/>Direct2D · DirectWrite · 301 لوحة JSON · يمين لشمال"]
        KIT["طقم الكنترولات المشترك<br/>أزرار · سلايدرات · لوحات · حركة · سمات · عربي<br/>كل البرامج تتبني منه (المرحلة 1)"]
        API["draft.h · sdk/<br/>264 دالة qd_* · جسر JSON للوحات HTML<br/>العقد الوحيد بين أي برنامج والمحرك"]
    end

    subgraph DLL["Draft Core · EffectDraftCore.dll · مغلق"]
        subgraph L4["الطبقة 4: محرك المونتاج · engine/ (namespace qd)"]
            TL["التايم لاين والتعديل<br/>Editor · Undo · Ripple/Roll/Slip/Slide · Multicam · Keyframes"]
            PRJ["المشروع<br/>Package · Draft Link · Proxy · الاسترجاع بعد الأعطال<br/>الملفات المفقودة وربطها من جديد"]
            PB["التشغيل الفوري<br/>الصوت هو الساعة · J/K/L"]
            RN["الرندر<br/>CPU ⇄ GPU متطابقين · Render Cache<br/>Scopes: Waveform · Parade · Vectorscope · Histogram"]
            FX["المؤثرات<br/>Node Graph · 83 من 83 مؤثر وانتقال<br/>قوالب العناوين (10 قوالب)"]
            AUD["الصوت<br/>مكساج · Loudness · مؤثرات · WASAPI<br/>تسجيل من المايك (PR 170)"]
            TXT["النص العربي والألوان<br/>HarfBuzz · FriBidi · ACES · HDR · ICC"]
            EXP["التصدير<br/>مصفوفة الصيغ · طابور تصدير في الخلفية<br/>H.265 بكرت الشاشة"]
            PHO["الصور · qd::photo<br/>طبقات · أقنعة · أنماط دمج · فرش<br/>مؤثرات طبقات · وعلى الويب كمان (wasm)"]
            INT["التبادل<br/>Premiere XML · FCPXML · EDL · OTIO · prproj · PSD"]
            WS["مساحات العمل والحساب والـ hub<br/>Docking · md_tokens · Account"]
        end
        subgraph NEW["هيتبني جوه نفس المحرك"]
            AI["ذكاء اصطناعي<br/>تفريغ الكلام عربي/إنجليزي (PR 172)<br/>أقنعة · تعبئة"]
            TRK["تتبّع وتثبيت<br/>من legacy/vfx_core_lib"]
            PNT["رسم متقدّم: قلم · فرشة علاج<br/>من legacy/ps_engine"]
            VEC["متجهات"]
            PDF["صفحات وPDF"]
            D3["ثلاثي الأبعاد"]
        end
    end

    subgraph L3["الطبقة 3: الوسائط وكرت الشاشة والعمليات المنفصلة"]
        MED["الوسائط<br/>FFmpeg LGPL (DLL) · فك وترميز · Smart Render"]
        GPU["GPU<br/>Vulkan compute: كل الكروت"]
        SBX["الفاحص المعزول<br/>MediaSandbox → qassimz-ipc-worker<br/>(بيفحص الملفات قبل الاستيراد لو متاح على الجهاز)"]
        GPL["draft-gpl-encoder<br/>x264 · x265 · عملية منفصلة"]
        OFX["مضيف OpenFX<br/>عملية منفصلة (المرحلة 6)"]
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

    FD & FT --> UI
    FD & FT & VID & OTH -.-> KIT
    KIT -.-> UI
    API --> PHO
    PHO --> IMG & BASE
    FX -.-> OFX
    SP -.-> UI
    VID -.-> UI
    OTH -.-> UI
    UI --> API
    CLI --> API
    API --> TL & PRJ & PB & RN & EXP & WS & AUD
    API -.-> AI
    API --> SBX
    TL --> FX
    PB --> RN
    RN --> FX & GPU & MED & TXT
    EXP --> MED & GPL
    AUD --> MED
    PRJ --> INT & STO
    SBX --> IPC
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
    class SP,VID,OTH,KIT,OFX,AI,TRK,PNT,VEC,PDF,D3 pending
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
| `apps/fotodraft-2027/` | برنامج الصور: `main.cpp` و`ui/` |
| `apps/shared/` | المشترك بين البرامج: شاشة الافتتاح |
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
├── engine/                     ⛔ لا يُشحن: المحرك الواحد (namespace qd)
│   ├── include/qd/             core · image · anim · graph · effects · gpu · audio · media · timeline · project
│   │                           render · playback · scopes · interop · color · text · workspace · hub · ui · perf
│   │                           account · plugins
│   ├── src/                    التنفيذ بنفس التقسيم + media/ffmpeg + gpu/VulkanDevice
│   └── shaders/                شيدرات compute بـ GLSL ← SPIR-V مدمجة في الـ DLL
├── qcore/                      ⛔ لا يُشحن: طبقة خدمات تحت المحرك (namespace qcore) · 16 قسم منها جوه EffectDraftCore
│   ├── engine/qcore-*/         16 قسم داخل الـ DLL، مسمّاة: app · base · color · diagnostics · host · image ·
│   │                           interchange · ipc · json · logging · media · metadata · plugin · project ·
│   │                           security · storage — كل قسم معاه اختباراته (Google Test)
│   ├── outside (10)            عشرة مش مربوطة بالـ DLL: audio · codec · doc · fonts · gpu · livelink ·
│   │                            render · text · vector · video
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
│   ├── fotodraft-2027/         برنامج الصور (main.cpp + ui/)، لسه من غير مثبّت
│   ├── shared/                 المشترك بين البرامج: شاشة الافتتاح
│   ├── qdraft_cli/             أداة سطر الأوامر (للتطوير)
│   └── qd-aex-host/            مضيف إفكتات After Effects
├── encoder-gpl/                عملية الترميز GPL المنفصلة
├── design/                     تصميمات واجهات MotionDraft Pro وEffectDraft Suite (المرجع) · README.md
├── legacy/                     كود قديم مستني ينتقل جوه المحرك (مش بيتبني) · PORTING.md
├── ui/tokens/                  الثيمات
├── tests/ · fuzz/              qd-tests · أهداف libFuzzer
├── tools/                      البوابات (ci/) · استخراج اللوحات · الإصدار
├── installer/                  المثبّت (Inno Setup)
└── docs/                       التوثيق
```

---

## الصيغ

كل صيغة في الجداول دي موجودة **لأن فيه اختبار بيكتبها ويقراها تاني**. صف التصدير اللي مش هينفع على جهاز معيّن بيظهر رمادي وبيقول السبب، بدل ما يقع في النص. والمصدر في الكود: `engine/src/media/ExportMatrix.cpp` و`AudioExport.cpp` و`ImageSequence.cpp`.

### ملفات المشاريع

| البرنامج | الامتداد | الحالة |
|---|---|---|
| FilmDraft Pro 2027 | **`.fdproj`** | الصيغة الحالية، ومعاها `.fdkeys` · `.fdpreset` · `.fdfx` · `.fdfxp` · `.fdlook` · `.fdgt` (من التصميم) |
| MotionDraft Pro 2027 | **`.mdproj`** | المشروع (من تصميم البرنامج) |
| MotionDraft Pro 2027 | `.mdfx` · `.mdpreset` · `.mdtpl` · `.mdgt` | حزمة إفكتات · Animation preset · قالب مشروع · Motion Graphics Template بيفتح جوه FilmDraft Pro |
| FotoDraft · AudioDraft · وباقي البرامج | `.ftd` · `.ausess` · ... | نفس طريقة Adobe بأسامينا: كل برنامج ليه توأم من Adobe وصيغه على منطقه. السجل الكامل في [docs/FILE_TYPES.md](docs/FILE_TYPES.md). والصيغ القديمة بحرف Q (`.qd...`) اتلغت |

**ليه كده؟** الملف حاوية ZIP، زي فكرة `.docx`. جواه `manifest.json` و`project.json` وصورة مصغّرة، والوسائط لو اتجمّعت.
- **الحفظ ذري:** بيتكتب في ملف مؤقت، وبعدين بيتعمله rename. فلو الكهربا قطعت وانت بتحفظ، الملف ما يبوظش.
- **الوقت كسور دقيقة** مش أرقام عشرية، فمفيش فريم بيزحف مع الوقت.
- **الإصدار القديم بيفتح ملف أحدث:** بيتجاهل اللي مش فاهمه، ومش بيمسحه.

التفاصيل في [docs/FILE_FORMAT.md](docs/FILE_FORMAT.md).

### FilmDraft Pro: الاستيراد

| النوع | الصيغ |
|---|---|
| فيديو | MP4، MOV، MKV، AVI، MXF، WebM، M4V، MTS |
| صوت | WAV، MP3، AAC، M4A، FLAC، AIF/AIFF |
| صور | PNG، JPG/JPEG، TIFF، PSD بطبقاته، OpenEXR، WebP |
| مشاريع من برامج تانية | Premiere `.prproj`، Premiere/FCP7 XML، FCPXML، EDL، OpenTimelineIO `.otio` |

فك الترميز بيتعمل بـ FFmpeg، ومعاه dav1d لـ AV1. والملفات بتعدّي على فاحص معزول (AppContainer) قبل الاستيراد. لو الفاحص مش متاح على الجهاز، الملف بيتقرا جوه البرنامج نفسه، والبرنامج بيكتب ده في Events.

### FilmDraft Pro: التصدير (فيديو)

| الصف | الترميز · الحاوية | الصوت | ليه موجود |
|---|---|---|---|
| H.264 · MP4 / MOV / MKV / TS / M4V / AVI | H.264 | AAC أو PCM | أكتر صيغة بتشتغل في كل حتة: يوتيوب، والسوشيال، والموبايلات |
| H.265 (HEVC) · MP4 / MKV | H.265 | AAC | نفس الجودة بنص الحجم تقريباً، ومناسبة لـ 4K. وبتمشي على كرت الشاشة (NVENC/AMF/QSV) أو عملية الترميز المنفصلة |
| AV1 · MP4 / MKV / WebM | AV1 | AAC أو Opus | الصيغة المفتوحة الأحدث ومن غير رسوم. بتشتغل على كرت الشاشة، أو SVT-AV1 على المعالج |
| VP9 · WebM / MKV | VP9 | Opus | للويب، ومفتوحة |
| ProRes 422 HQ · MOV | ProRes | PCM | للمونتاج الاحترافي وتسليم الماستر. والتصدير الذكي بينسخ الفريمات اللي ما اتلمستش من غير ما يعيد ترميزها |
| DNxHR HQ · MXF / MOV | DNxHR | PCM | للتسليم في البث والمونتاج الاحترافي |
| CineForm · MOV | CineForm | PCM | ترميز وسيط خفيف للمونتاج |
| MPEG-4 Part 2 · AVI | MPEG-4 | PCM | للأجهزة والبرامج القديمة |
| GIF، APNG | صورة متحركة | — | للسوشيال وصفحات الويب |
| صفوف بمقاس ثابت: DV، XDCAM HD 422 | حسب الصيغة | — | قيد المراجعة (#179). بتصغّر الصورة لحد ما تدخل، وبتحط أسود على الأطراف، ومش بتقص |

**ليه H.264 وH.265 ليهم عملية منفصلة؟** أحسن مرمّزات ليهم (x264 وx265) رخصتها GPL، والرخصة دي تمنع إننا نربطها بمحرك مقفول. عشان كده بيشتغلوا في برنامج لوحده اسمه `draft-gpl-encoder.exe`، والمحرك بيشغّله وما بيربطوش، وسورسه بيطلع معاه.
ومن غيره، H.264 بيتعمل بـ OpenH264 أو بكرت الشاشة، بس من غير تحكم حقيقي في الجودة.

### FilmDraft Pro: تصدير صوت بس، وتسلسل صور، وصورة واحدة

| النوع | الصيغ |
|---|---|
| صوت بس | MP3 320، WAV 16-bit، M4A (AAC)، FLAC، Opus، AIFF |
| تسلسل صور مترقّم | PNG (8/16-bit)، TIFF (8/16-bit)، JPEG، OpenEXR (32-bit float) |
| صورة واحدة | PNG، JPEG، TIFF، OpenEXR، WebP، PSD |
| تبادل المونتاج | Premiere `.prproj`، XML، FCPXML، EDL، OTIO |

**طابور التصدير:** بيصدّر في الخلفية من نسخة ثابتة من المشروع، فتقدر تكمّل مونتاج وهو شغال. وفيه نسبة تقدم، ووقت متبقي، وإيقاف مؤقت، وإلغاء، وإعادة محاولة. وده نفس الأساس اللي DraftEncoder هيتبني عليه.

### MotionDraft Pro: الصيغ (التصميم جاهز، والبرنامج لسه ما اتبنتش)

| | الخطة |
|---|---|
| ملف المشروع | `.mdproj` (نفس حاوية ZIP)، ومعاه `.mdfx` و`.mdpreset` و`.mdtpl` و`.mdgt`، وشكل أيقوناتهم في التصميم |
| الواجهة | التصميم كامل في `design/motiondraft-pro-2027/` (341 لوحة): ماجنتا `#D65BFF`، وخط Barlow للواجهة، وAzeret Mono للأرقام، وVazirmatn للعربي. والترتيب نفس ترتيب After Effects |
| Essential Graphics | Export Motion Graphics Template بيحفظ `.mdgt` وFilmDraft Pro بيفتحه |
| Render Queue | بيرندر جوه البرنامج، أو Queue in DraftEncoder بيبعته لطابور التصدير |
| جوه FilmDraft Pro | **Draft Link**: تركيبة MotionDraft تتحط في تايم لاين FilmDraft من غير تصدير، زي Dynamic Link عند Adobe. وده موجود في المحرك |
| التصدير | نفس مصفوفة FilmDraft بالظبط، لأنه نفس المحرك. ومعاها ProRes 4444 وصور بقناة شفافية للموشن |
| إفكتات After Effects | `qd-aex-host` بيشغّل إضافات `.aex` في عملية منفصلة. بيتبني بس لو الـ AE SDK موجود، ومحتاج مراجعة رخصة |
| الأساس | `legacy/vfx_core_lib`: التتبّع، والتثبيت، وعزل الخلفية الخضرا، والجزيئات. هتنتقل جوه المحرك على GPU (انظر `legacy/PORTING.md`) |

---

## اللي اتعمل

- **المحرك:** مشروع بتراجع كامل وحفظ ذري واسترجاع بعد الأعطال، تايم لاين بزمن كسري دقيق، رندر على المعالج وعلى Vulkan بنتيجة واحدة، كل المؤثرات والانتقالات في قايمة Premiere موجودة (83 من 83، `docs/FX_COVERAGE.md`)، وقوالب عناوين جاهزة (10 قوالب بالعربي والإنجليزي)، Loudness على BS.1770، scopes، ACES وHDR (PQ وHLG) وICC وLUT، تشكيل عربي بـ HarfBuzz وFriBidi، تشغيل فوري بصوت WASAPI بيقود الساعة، بروكسي، كاش رندر على القرص.
- **التبادل:** Premiere XML وFCPXML وEDL وOpenTimelineIO واستيراد `.prproj` وPSD بطبقاته، و36 صيغة تصدير كل واحدة باختبار.
- **الأمان:** فاحص ملفات معزول في AppContainer ببصمات مثبتة، و10 أهداف fuzzing، وASan وUBSan وTSan في CI.
- **البرنامج:** FilmDraft Pro 2027 على DraftUI: Home وFirst run وEffect Controls وMulticam وTrim وRender In to Out وNormalize Mix Track وAdd Tracks وMake Subsequence وCopy/Paste Attributes وغيرهم (كل PR مكتوب في `docs/RELEASE_NOTES.md` ووصفه على GitHub).
- **التسليم:** مثبّت باسم FilmDraft Pro 2027 بيتصرّف على كل PR، وعملية الترميز GPL بتطلع مع الإصدار ومعاها سورسها.
- **ديسمبر 20:** Qt خرج من البناء (#143)، والـ hub بيفتح البرنامج الصح (#144)، والمثبّت اتظبط (#146، #148). والريبو اتنضف. واتضاف: طابور التصدير (#165)، والملفات المفقودة وربطها من جديد (#161)، وتصدير H.265 بكرت الشاشة (#169).

## وصلنا لفين: التسلسل

| التاريخ | اللي حصل |
|---|---|
| 13 ديسمبر 2026 | أول نسخة من Draft Core: المحرك، والـ C API، والاختبارات. وفي نفس اليوم: كرت الشاشة، والبروكسي، وكاش الرندر، والتصدير الذكي، وأدوات المونتاج (Ripple وRoll وSlip وSlide)، وتغيير السرعة، والـ scopes. 22 PR |
| 14 ديسمبر | أول واجهة لـ FilmDraft Pro (Qt) على المحرك الحقيقي |
| 15 ديسمبر | دمج `qassimz-core` كله جوه المحرك (26 قسم)، والحفظ الآمن، واسترجاع الشغل بعد الأعطال، والفاحص المعزول |
| 16 ديسمبر | الصور، وملفات Premiere، وإضافات المؤثرات، وإفكتات After Effects (تجربة)، وCI على Windows، وبوابات الرخص |
| 17 ديسمبر | الصوت بيطلع من السماعات (WASAPI)، ومزامنة الصوت مع الصورة، ومثبّت بيتبني، وfuzzing لكل قارئ ملفات. **effectdraft.com اتنشر** |
| 18 ديسمبر | بداية DraftUI، مكتبة الواجهة بتاعتنا بدل Qt |
| 19 ديسمبر | FilmDraft Pro 2027 على DraftUI بمساحة Editing شغالة، وتسجيل الدخول بحساب EffectDraft، ومصفوفة التصدير كاملة بالاختبارات، وكل زرار معطّل بيقول السبب |
| 20 ديسمبر | Qt خرج خالص. وعملية الترميز GPL المنفصلة، والمؤثرات بقت 83 من 83، وقوالب العناوين، وطابور التصدير، والملفات المفقودة، وH.265 بكرت الشاشة. والاسم بقى EffectDraft، والريبو اتنضف، والكود القديم اتنقل لـ `legacy/` |
| 21 و22 ديسمبر | FotoDraft 2027: محرك الصور جوه Draft Core، PSD، البرنامج على DraftUI، شاشة افتتاح، حركة، ومؤثرات الطبقات. وقرار توحيد حركة وتنظيم الواجهات من طقم واحد |

لحد 20 ديسمبر اتدمج **حوالي 150 PR** (146 في 8 أيام)، وكل واحد عدّى على 8 وظايف CI: Linux، وWindows مرتين، وASan، وTSan مرتين، وfuzzing، والبوابات.

## اللي فاضل وهيتعمل

الخطة الكاملة بترتيبها في [docs/PLAN.md](docs/PLAN.md)، والمرجع في [docs/reference/adobe-2027.md](docs/reference/adobe-2027.md). باختصار:

1. **طقم DraftUI المشترك:** كنترولات ولوحات وحركة وسمات وعربي، مرة واحدة لكل البرامج.
2. **FilmDraft على الطقم** بنفس تصميمه المعتمد، ومعاه التايم لاين والاستيراد.
3. **الألوان:** Curves وHSL وLooks وAuto tone، وصفحة Color مع اللوحة السريعة.
4. **المؤثرات:** مراجعة كل واحد، ومعاينة، وماسكات.
5. **الصيغ والتصدير**، ومنه DraftEncoder.
6. **البلجنز:** OpenFX، و`.aex`، والـ SDK.
7. **الصوت**، ومنه AudioDraft.
8. **الإصدار:** التراخيص، التوقيع، المثبّت، والبيتا.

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
./build/qdraft-cli demo out/ clipA.mp4 clipB.mp4 music.m4a     # مشروع كامل ← صور + تايم لاين + .fdproj + mp4
./build/qdraft-cli backend gpu out/demo.fdproj 3.5            # رندر فريم على الـ GPU
./build/qdraft-cli bridge '{"id":1,"method":"effects.list"}'   # ما تراه واجهة HTML
./build/qdraft-cli psd design.psd flat.ppm
./build/qdraft-cli convert edit_from_premiere.xml edit.fcpxml   # من Premiere إلى Final Cut (أو .edl / .otio)
./build/qdraft-cli import edit.fcpxml edit.fdproj              # استيراد مع تقرير بما لم يُنقل
./build/qdraft-cli still out/demo.fdproj 3.0 frame.exr         # فريم بـ PNG 16 بت / EXR / PSD / JPEG / WebP / TIFF
./build/qdraft-cli play out/demo.fdproj 0.25 4 cpu              # قياس التشغيل الفوري: فريمات معروضة / واقعة / تقطيع صوت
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
| [docs/FILE_FORMAT.md](docs/FILE_FORMAT.md) و[docs/FILE_TYPES.md](docs/FILE_TYPES.md) | صيغة ملفات المشاريع، وسجل كل الامتدادات |
| [docs/HUB_AND_INSTALLER.md](docs/HUB_AND_INSTALLER.md) | EffectDraft Suite والتحديثات والمثبّت |
| [docs/ACCOUNT_API.md](docs/ACCOUNT_API.md) | تسجيل الدخول والجلسات |
| [docs/PLAYBACK_OUTPUT.md](docs/PLAYBACK_OUTPUT.md) | إخراج الصورة والصوت |
| [docs/CI.md](docs/CI.md) | الـ CI وبوابة الأعداد |
| [docs/mistakes.md](docs/mistakes.md) | سجل الغلطات وتكلفتها واللي اتغير بسببها |
| [docs/RELEASE_NOTES.md](docs/RELEASE_NOTES.md) | ملاحظات الإصدار |
| [qcore/MERGED.md](qcore/MERGED.md) | دمج أقسام المنصة |
| [qcore/docs/ENGINE_CHANGE_REGISTER.md](qcore/docs/ENGINE_CHANGE_REGISTER.md) | سجل تغييرات المحرك (REG-nnn) |

---

## المكتبات والتراخيص

### الكود بتاعنا
**EffectDraft** هي صاحبة الكود، وهو برنامج خاص ومغلق المصدر. ممنوع نسخه أو نشره من غير إذن مكتوب (انظر [LICENSE](LICENSE)).

### المكتبات اللي بنستخدمها

| المكتبة | بتعمل إيه عندنا | الرخصة | إزاي مربوطة |
|---|---|---|---|
| **FFmpeg** (avcodec، avformat، swscale، swresample، avfilter، avdevice) | فك وترميز كل الفيديو والصوت | LGPL 2.1+ | **DLL منفصلة بس** |
| **FriBidi** | اتجاه النص العربي | LGPL 2.1+ | **DLL منفصلة بس** |
| LAME (جوه FFmpeg) | MP3 | LGPL | جوه DLL بتاعة FFmpeg |
| OpenH264 | H.264 من غير GPL | BSD-2 (وبراءة الاختراع ليها شرط، شوف تحت) | جوه DLL بتاعة FFmpeg |
| libvpx، SVT-AV1، dav1d، Opus، Vorbis، libwebp | VP9، وAV1، وOpus، وVorbis، وWebP | BSD | جوه DLL بتاعة FFmpeg |
| AMF، NVENC، Intel VPL | الترميز على كروت AMD وNVIDIA وIntel | MIT | بيتحمّلوا وقت التشغيل |
| HarfBuzz | تشكيل الحروف العربية | MIT | DLL |
| FreeType | رسم الخطوط | FreeType License | DLL |
| Little CMS | إدارة الألوان (ICC) | MIT | DLL |
| ICU | النصوص والأبجدية | Unicode License | DLL |
| libsodium | التوقيع والتشفير | ISC | DLL |
| SQLite | قواعد البيانات الداخلية | Public domain | DLL |
| zlib، libpng، Expat | ضغط، وPNG، وXML | zlib / libpng / MIT | DLL |
| Vulkan loader | كرت الشاشة | Apache 2.0 | DLL |
| WebView2 SDK | لوحات HTML جوه البرنامج | رخصة Microsoft | DLL |
| whisper.cpp (قيد المراجعة #172) | تفريغ الكلام عربي وإنجليزي | MIT | ثابتة. والموديلات **مش** في المثبّت، وبتتنزل بموافقة المستخدم |
| **x264، x265، FFmpeg بنسخة GPL** | H.264 وH.265 بجودة حقيقية | **GPL 2** | **عملية منفصلة بس** (`draft-gpl-encoder.exe`)، وسورسها بيطلع معاها |
| GoogleTest | الاختبارات بس | BSD-3 | مش بيتشحن |

### الخطوط

| الخط | فين | الرخصة |
|---|---|---|
| Vazirmatn | البرنامج | SIL OFL |
| ZT Nature | البرنامج | ⚠️ لسه مستني رخصة مكتوبة من Zelowtype قبل البيع |
| Thmanyah (ثمانية) | الموقع | حسب ملف الرخص في ريبو الموقع |

### القواعد اللي بتحمينا (والبوابات اللي بتفرضها)

1. **LGPL = ربط ديناميكي بس.** FFmpeg وFriBidi DLL منفصلة، والمستخدم يقدر يبدّلها. `check_linked_ffmpeg.py` و`check_ffmpeg_licence.py` بيمنعوا أي feature بتاعة GPL.
2. **GPL = عملية منفصلة بس.** `check_encoder_boundary.py` بيفشّل البناء لو المحرك اتربط بـ x264 أو x265.
3. **كل رخصة بتتنسخ** لـ `Common\licenses` في التثبيت.
4. **مفيش كود منقول** من مشروع رخصته ما تسمحش، ومفيش أي أصول أو شعارات من Adobe.

### البنود المفتوحة (قرار المالك، مش قرار agent)

| البند | ليه مهم |
|---|---|
| براءات H.264 وHEVC وAAC | الترميز ممكن يحتاج رخصة براءة اختراع حسب البلد وطريقة البيع |
| OpenH264 | رخصة Cisco للبراءة بتغطي النسخة اللي Cisco بتبنيها بس، وإحنا بنبنيها من السورس |
| ZT Nature | محتاجة رخصة مكتوبة |
| After Effects SDK | محتاج مراجعة قبل شحن `qd-aex-host` |
| شهادة توقيع الكود | من غيرها Windows بيحذّر المستخدم وهو بيثبّت |
| مصدر FFmpeg وFriBidi وx264 وx265 مع كل إصدار، وEULA في المثبّت | شغال عليها في فرع `legal/licence-compliance` |
| العلامة التجارية «EffectDraft» | تسجيل الاسم |
