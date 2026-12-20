# design/: تصميمات واجهات البرامج (المرجع اللي بنبني منه)

عندنا تصميم كامل لواجهات أول 3 برامج. أي واجهة بتتبني **زي التصميم بالظبط**: نفس المقاسات، والألوان، والخطوط، والصيغ، وشكل أيقونات الملفات. اللوحات (`*.dc.html`) هي المرجع، ولو فيه تعارض بينها وبين أي نص، اللوحة هي اللي بتكسب.

| البرنامج | التصميم | الحالة |
|---|---|---|
| **FilmDraft Pro 2027** (مونتاج، توأم Premiere Pro) | لوحاته اتحوّلت لـ `draftui/boards/` (حوالي 300 لوحة) | مبني وشغال |
| **MotionDraft Pro 2027** (موشن جرافيك ومؤثرات، توأم After Effects) | [`motiondraft-pro-2027/`](motiondraft-pro-2027/): ‏341 لوحة، و112 أيقونة واجهة، و130 أيقونة إفكت. المواصفات كاملة في `HANDOFF.md` | التصميم جاهز، والبرنامج لسه |
| **EffectDraft Suite 2027** (البرنامج اللي بيثبّت البرامج ويحدّثها، توأم Creative Cloud Desktop) | [`effectdraft-suite-2027/`](effectdraft-suite-2027/): ‏68 لوحة، و70 أيقونة، وأيقونات الـ 20 برنامج في `brand/` | التصميم جاهز، والمنطق في `engine/hub`، والبرنامج لسه |

## قاعدة البناء: DraftUI مش Qt

ملفات الـ handoff مكتوب فيها «Build it in Qt/QML». **ده اتغير.** المالك شال Qt من المشروع خالص (#143)، وكل البرامج بتتبني على **DraftUI** (`draftui/`)، زي FilmDraft Pro 2027 بالظبط:

1. اللوحات بتتحوّل لـ JSON بالأداة `tools/draftui/extract_boards.py`، بنفس طريقة FilmDraft.
2. DraftUI بيرسمها بـ Direct2D وDirectWrite، بنفس المقاسات اللي في اللوحة.
3. الواجهة بتنادي المحرك من `draft.h` بس.

اللي غير كده في الـ handoff، زي الألوان والخطوط والمقاسات والسلوك والاختصارات، بيتنفذ زي ما هو.

## الخطوط

| البرنامج | الواجهة | الأرقام والتايم كود | العربي | علامة الاسم |
|---|---|---|---|---|
| FilmDraft Pro 2027 | ZT Nature | ZT Nature | Vazirmatn | — |
| MotionDraft Pro 2027 | **Barlow** | **Azeret Mono** | **Vazirmatn** | — |
| EffectDraft Suite 2027 | **Barlow** (أرقام متساوية العرض، ومن غير أي خط Mono) | Barlow | **Vazirmatn** | **Geist SemiBold** |

Barlow وAzeret Mono وGeist وVazirmatn كلهم رخصة **SIL OFL**: ينفع يتشحنوا مع برنامج تجاري، بشرط ملف الرخصة يطلع معاهم. **الملفات نفسها موجودة** في `draftui/app-fonts/motiondraft-pro/` و`draftui/app-fonts/effectdraft-suite/`، بنفس العائلات والأوزان اللي في التصميم بالظبط، ومعاها رخصها وبصماتها (انظر `draftui/app-fonts/README.md`).

## الهوية

| البرنامج | اللون الأساسي | النص فوقه |
|---|---|---|
| FilmDraft Pro | زي لوحات FilmDraft | — |
| MotionDraft Pro | ماجنتا `#D65BFF` | `#22082B` |
| EffectDraft Suite | سماوي `#74AAFF` | — |

- لوجو EffectDraft الأساسي بيظهر بس في شاشة الافتتاح، أبيض، في الركن تحت على اليمين.
- ممنوع أي أصول أو أيقونات من Adobe أو Apple. كل الأيقونات هنا مرسومة مخصوص لينا.

## صيغ الملفات (من التصميم)

| البرنامج | الامتداد | إيه هو | لما تدوس عليه مرتين |
|---|---|---|---|
| FilmDraft Pro | `.fdproj` | مشروع مونتاج | بيفتح المشروع |
| MotionDraft Pro | `.mdproj` | مشروع موشن | بيفتح المشروع |
| MotionDraft Pro | `.mdfx` | حزمة إفكتات | بتفتح نافذة التثبيت في Effects Manager |
| MotionDraft Pro | `.mdpreset` | Animation preset | بيتضاف لـ Effects & Presets › Animation Presets |
| MotionDraft Pro | `.mdtpl` | قالب مشروع | بيفتح نسخة جديدة من القالب |
| MotionDraft Pro | `.mdgt` | Motion Graphics Template | بيفتح في Essential Graphics جوه FilmDraft Pro |

شكل أيقونة كل صيغة في `motiondraft-pro-2027/boards/FileIcons.dc.html` و`FxFileIcons.dc.html`.

## الصور

صور المعاينة في `assets/photos/` من Pexels، ومسموح استخدامها تجاريًا. مصدر كل صورة ورخصتها مكتوبين في `SOURCES_AND_LICENSES.txt`. وفي البرنامج نفسه، الصور دي بيتعرض مكانها فريمات الطبقات الحقيقية.

## الكانفس (للشوف بس)

- MotionDraft Pro 2027: https://claude.ai/artifact/Q2w9DsRwX6kcEmTUSEM3s2
- EffectDraft Suite 2027: https://claude.ai/artifact/WVGuuVmkSbBRBB7aiti1AX
