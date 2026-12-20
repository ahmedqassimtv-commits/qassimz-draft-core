# FilmDraft Pro 2027 ومحرك Draft Core

**Draft Core** محرك C++20 مغلق المصدر. فوقه برنامج واحد بيثبّت ويحدّث ويفتح كل البرامج: **Draft Space**.
والريبو ده بيبني **FilmDraft Pro 2027**، وهو برنامج مونتاج الفيديو (بديل Premiere Pro) بواجهة DraftUI على ويندوز.
**FilmDraft Pro** هو برنامج المونتاج نفسه، والـ18 برنامج التانية في الجدول مخططة، مش متوفرة، وكلها على نفس المحرك.

## البرامج الـ19

دي الأسماء المستقرة (قرار المالك، 20 ديسمبر 2026). كل برنامج في الجدول ضمن خطة **All Apps**.

| # | البرنامج | بيعمل إيه | الفئة | مقابل أدوبي | الحالة |
|---|---|---|---|---|---|
| 1 | **FilmDraft Pro** | Video editing and production · `.fdproj` (وبيقرا `.qdmovie` القديم) | Video and audio | Premiere Pro | **FilmDraft Pro 2027 بيتبني في الريبو ده** |
| 2 | **MotionDraft Pro** | Motion graphics and visual effects · `.qdmotion` | Video and audio | After Effects | مخطط |
| 3 | **FotoDraft** | Photo editing and compositing · `.qdphoto` | Photo | Photoshop | مخطط |
| 4 | **AudioDraft** | Record, mix and repair audio · `.qdsound` | Video and audio | Audition | مخطط |
| 5 | **DraftEncoder** | Encode and export media in batches | Video and audio | Media Encoder | مخطط |
| 6 | **VectorDraft** | Vector graphics and illustration | Design | Illustrator | مخطط |
| 7 | **DrawDraft** | Drawing and painting | Design | Fresco | مخطط |
| 8 | **LayoutDraft** | Page layout for print and digital | Documents | InDesign | مخطط |
| 9 | **InterfaceDraft** | UI design and prototyping | Design | XD | مخطط |
| 10 | **ColorDraft** | Colour palettes, themes and gradients | Design | Color | مخطط |
| 11 | **AssetDraft** | Browse and organise your media | Utilities | Bridge | مخطط |
| 12 | **ModelDraft** | 3D modelling and sculpting | 3D | Substance 3D Modeler | مخطط |
| 13 | **TextureDraft** | Paint textures on 3D models | 3D | Substance 3D Painter | مخطط |
| 14 | **MaterialDraft** | Build materials for 3D | 3D | Substance 3D Designer | مخطط |
| 15 | **SceneDraft** | Stage and render 3D scenes | 3D | Substance 3D Stager | مخطط |
| 16 | **CharacterDraft** | Animate characters with your face and voice | Video and audio | Character Animator | مخطط |
| 17 | **DocumentDraft** | Writing and editorial workflows | Documents | InCopy | مخطط |
| 18 | **PDFDraft** | Create, edit and sign PDFs | Documents | Acrobat Pro | مخطط |
| 19 | **QuickDraft** | Quick designs, social posts and short videos | | Express | مخطط |

## أسماء البرامج: القديم والجديد

الأسماء القديمة لسه بتظهر في حاجتين بس، والاتنين مقصودين: سجل تاريخي مؤرخ (سجل تعديلات المحرك، الـ ADR، قرارات
12 ديسمبر)، ومعرّف تقني بيقراه البناء أو نسخة متثبتة (اسم فولدر أو ملف، هدف CMake، اسم الملف التنفيذي، معرّف
برنامج في الكتالوج، ProgID، امتداد ملف، اسم اختبار). أي مكان تاني، الاسم الجديد هو الصح. القاعدة اللي بتمشي
عليها كل التعديلات دي: **الأسماء اللي حد بيقراها بتتغير، والمعرّفات لأ.**

| الاسم القديم | الاسم الحالي | فين لسه موجود |
|---|---|---|
| MovieDraft / Movie Draft | FilmDraft Pro 2027 | السجلات المؤرخة بس (سجل تعديلات المحرك، ADR-001، DRAFT_DECISIONS)، والاسم الجديد مكتوب جنبه |
| FilmCraft / filmcraft | FilmDraft Pro 2027 | معرّف البرنامج `filmcraft` في الكتالوج والـ manifest، وملف `qcore/docs/FILMCRAFT_STAGE3_INVENTORY.md`، وصيغة `.fcproj` بتاعة مشروع خارجي اتنقلت منه (اسمه الحقيقي مش اسمنا) |
| EffectDraft / Effect Draft | MotionDraft Pro (برنامج الموشن)؛ وFilmDraft Pro لما كان الاسم القديم لبرنامج المونتاج | معرّف `effectdraft`، ونص تاريخي في سجل التعديلات |
| EffectDraft account | Qassimz account (حساب الشركة، مش حساب برنامج واحد) | نصوص تاريخية بس (`docs/ACCOUNT_API.md`)، وسلسلة سرّية واحدة في `engine/src/account/Account.cpp` بتتغيرش لأن معرّف الجهاز مبني عليها |
| Qassimz Draft / QASSIMZ Draft | Draft Space (برنامج التثبيت والتحديث) | معرّف `qassimz-draft` في الكتالوج، وأسماء ملفات زي `QassimzDraft.iss` و`qassimz-draft-project` |
| Sound Draft | AudioDraft | مفيش |
| Foto Draft | FotoDraft | مفيش |
| Motion Draft Pro | MotionDraft Pro | مفيش |
| PhotoDraft | FotoDraft | معرّف `photodraft` |
| MediaDraft | DraftEncoder | معرّف `mediadraft` |
| PageDraft | LayoutDraft | معرّف `pagedraft` |
| DocDraft | PDFDraft | معرّف `docdraft` |
| UIDraft | InterfaceDraft | معرّف `uidraft` |
| Draft Encoder | DraftEncoder | مفيش |
| Draft Bridge | AssetDraft | مفيش |

**حاجات لسه مش من الـ19، واتسابت زي ما هي:**

- **Draft Review:** برنامج مراجعة وتعليقات (بديل Frame.io) مذكور في الوثائق، ومش في الـ19.
- **FontDraft وLightDraft:** لسه في `qcore/config/apps.manifest.json` و`qcore/docs/products/PRODUCT_MAP.md`، ومش في الـ19.


**Draft Core محرك واحد.** أقسام الأمان والعزل والتخزين والحفظ الآمن اللي اتبنت قبل كده في مشروع qassimz-core اتدمجت جواه بالكامل، ومكانها في فولدر `qcore/` عشان مصدرها وسجل تعديلاتها يفضلوا واضحين، لكنها جزء من نفس المحرك ونفس البناء ونفس الاختبارات.

---

## البنية في صورة واحدة

الخط المتصل = متوصل وشغّال ومتختبر. الخط المتقطع = موجود جوه المحرك ومتختبر لوحده، لكن لسه ما اتوصلش بالباقي (ده شغل المراحل الجاية).

```mermaid
flowchart TB
    subgraph L6["الطبقة 6: البرامج"]
        FD["FilmDraft Pro 2027<br/>DraftUI · Win32 + Direct2D"]
        DS["Draft Space<br/>(برنامج التثبيت والتحديث)"]
        MO["MotionDraft Pro · FotoDraft · AudioDraft<br/>(لاحقًا)"]
        CLI["qdraft-cli<br/>أداة سطر الأوامر"]
    end

    subgraph L5["الطبقة 5: الواجهة العامة الوحيدة · DraftCore.dll (مغلق)"]
        API["C API: sdk/include/qassimz/draft.h<br/>رموز مخفية · جسر JSON للوحات HTML"]
        HTML["الافتتاحية واللوحات (HTML)<br/>manifest + صلاحيات"]
    end

    subgraph L4["الطبقة 4: محرك المونتاج · engine/ (namespace qd)"]
        TL["التايم لاين والتعديل<br/>Timeline · Editor · Undo · Keyframes"]
        PRJ["المشروع<br/>Package .qd* · Draft Link · Proxy · الاسترجاع"]
        PB["التشغيل الفوري<br/>الصوت هو الساعة · J/K/L"]
        RN["الرندر<br/>CPU ⇄ GPU متطابقين · Render Cache · Scopes"]
        FX["المؤثرات<br/>Node Graph · 64 عقدة فيديو · 29 مؤثر صوت"]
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

1. **الاستيراد:** FilmDraft Pro يبعت الملف للفاحص المعزول الأول. الفاحص برنامج صغير بيتأكد المحرك من بصمته قبل كل تشغيل، وشغّال في عزل AppContainer، ومش بياخد غير الملف ده بس. لو الملف وقّعه أو علّقه، ما بيتقراش في البرنامج نفسه خالص.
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
│   ├── filmdraft-2027/         FilmDraft Pro 2027 على DraftUI، التطبيق اللي بيتبني من الريبو ده
│   └── qdraft_cli/             أداة سطر الأوامر
├── ui/                         ✅ يُشحن: الافتتاحية واللوحات و tokens التصميم (md_tokens.json)
├── tests/                      qd-tests (فحوصات المحرك) + tests/media (فيديوهات اختبار صغيرة معمولة بإيدينا)
├── tools/                      أدوات البناء وبوابة عدد الاختبارات وتغليف الفاحص
├── .claude/skills/             مهارات العمل على المشروع (C++، فيديو، أداء، أمان، اختبارات...)
├── installer/                  مثبّت ويندوز
└── docs/                       التوثيق
```

---

## توحيد المحرك (دمج qassimz-core)

| المرحلة | المحتوى | الحالة |
|---|---|---|
| 1 | نقل الـ 26 قسم باختباراتها + بوابة عدد الاختبارات | ✅ مدموجة |
| 2 | الحفظ الآمن، سجل الاسترجاع، تقارير الأعطال | ✅ مدموجة ومتوصلة بـ FilmDraft Pro |
| 3 | الفاحص المعزول (AppContainer، بصمة العامل والأكواد، سقف ذاكرة) لكل صيغ المونتاج | ✅ مدموجة |
| 4 | الصور (PNG و JPEG و TIFF و WebP و PSD و Krita و GIMP...) بالقرّاء المحصّنة، الاتجاه، 16 بت، XMP، فحص الصور في الفاحص المعزول | ✅ مدموجة |
| 5 | ملفات Premiere ‏(.prproj): القراءة بعد فحص الضغط والحجم، والكتابة لأول مرة، والأوقات دقيقة من غير كسور عشرية | ✅ مدموجة |
| 6 | الصوت والوسائط والنص والخطوط | مؤجلة: أقسام qcore هنا قطع أساسية، والمحرك عنده النسخة الكاملة |
| 7 | الإضافات (Plugins) بعد فحصها، وقراءة إضافات أدوبي من غير تشغيلها، ونسخة لكل حفظ في الربط الحي، وسجل البرامج من ملف معتمد | ✅ مدموجة |
| 8 | التوثيق | التالية |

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
- **Draft Link:** مقطع حي من مستند تاني (كومبوزيشن MotionDraft Pro جوه FilmDraft Pro 2027)، بيتحدث تلقائياً عند الحفظ.
- **مساحات العمل داخل المحرك:** 15 مساحة جاهزة من ملف الـ tokens، و docking بخمس مناطق إفلات، وحفظ واسترجاع.
- **لوحات HTML** بنظام manifest وصلاحيات، و**جسر JSON** يكلّم المحرك.
- **منطق البرنامج الرئيسي:** إصدارات، قنوات stable/beta، خطة تحديث، حظر الإصدار غير المتوافق، SHA-256.
- **الافتتاحية + المثبّت + تصاميم الواجهات** (FilmDraft Pro 2027، Draft Space، الافتتاحية).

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

حوالي **174 ألف سطر** (C++ و GLSL و QML)، منهم حوالي 55 ألف سطر اختبارات.

| الجزء | الأسطر |
|---|---|
| محرك المونتاج (`engine/`): التايم لاين، المشروع، الرندر، المؤثرات، الوسائط، الصوت، التبادل، النص، الألوان، التشغيل | 21,930 |
| شيدرات كارت الشاشة | 816 |
| الواجهة العامة (C API + جسر JSON) | 2,373 |
| FilmDraft Pro (Qt/QML) | 7,211 |
| أداة سطر الأوامر | 393 |
| فحوصات المحرك (`tests/`) | 5,117 |
| أقسام المنصة (`qcore/engine`) مع اختباراتها: الاستضافة 29.5 ألف، الصور 20.1، الاتصال 10.6، الأمان 9.6، التبادل 9.3، التخزين 9.1، وغيرهم | 122,397 |
| برامج المنصة (`qcore/apps`): الفاحص المعزول وغيره | 13,613 |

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

- © Qassimz. جميع الحقوق محفوظة. برنامج خاص ومغلق المصدر.
- **FFmpeg:** مرخّص LGPL، ويُربط ديناميكياً ويُذكر في صفحة التراخيص. **تنبيه:** مُرمِّز libx264 مرخّص GPL، فللبيع المغلق استخدم مُرمِّزات العتاد (NVENC / QuickSync / AMF / VideoToolbox) أو اشترِ ترخيص x264 التجاري.
- **Vulkan / MoltenVK:** تراخيص مفتوحة تسمح بالاستخدام التجاري المغلق (Apache 2.0).
- **IBM Plex** و **Noto Sans/Naskh Arabic** (الخطوط): رخصة SIL Open Font.
- **HarfBuzz** (MIT) و **fontconfig** (MIT) و **Little CMS** (MIT): استخدام تجاري مغلق مسموح مع ذكر الترخيص.
- **FreeType:** نستخدمه برخصة FreeType License (مثل BSD)، وتتطلب ذكره في التوثيق.
- **FriBidi:** LGPL 2.1، فيُربط ديناميكياً (DLL منفصل) مثل FFmpeg.
- الأسماء والشعارات: يُنصح بفحص العلامات التجارية رسمياً في مصر وفي WIPO قبل الإطلاق.
