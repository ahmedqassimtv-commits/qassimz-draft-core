# صيغ ملفات EffectDraft: السجل الواحد

قرار المالك (20 ديسمبر 2026). **ده المرجع الوحيد** لأي امتداد ملف في أي برنامج. أي امتداد جديد بيتضاف هنا الأول.

## القاعدة

**حرفين للبرنامج + نوع الملف**، وكل البرامج على نفس الوزن: `.fdproj` و`.mdproj` و`.ftproj`...

- **الحرفين** ثابتين لكل برنامج، ومفيش برنامجين بنفس الحرفين.
- **النوع** كلمة واحدة بتتكرر بنفس المعنى في كل البرامج: `proj` مشروع، `keys` اختصارات، `preset` إعداد جاهز، `fx` حزمة إفكتات، `fxp` إعداد إفكت، `look` لون، `gt` قالب جرافيك، `tpl` قالب، `brush` فرش.
- **الحرف Q من Qassimz ملغي.** أي امتداد بيبدأ بـ `qd` (`.qdmovie` و`.qdmotion` و`.qdphoto` و`.qdsound` و`.qdraft`) اتشال، وكمان النوع الداخلي `application/x-qassimz-draft`. وفي QuickDraft، الـ Q جاية من كلمة Quick نفسها، ومسموح بيها.
- **التصميم بيكسب:** صيغ FilmDraft Pro وMotionDraft Pro جاية من ملفات تصميمهم بالحرف، وما بتتغيرش. ولما تصميم أي برنامج تاني ييجي، صيغه بتحل محل الاقتراح اللي تحت.

## صيغ كل برنامج

| البرنامج | الحرفين | المشروع | ملفات تانية | المصدر |
|---|---|---|---|---|
| **FilmDraft Pro** | `fd` | `.fdproj` | `.fdkeys` اختصارات · `.fdpreset` إعداد تصدير · `.fdfx` حزمة إفكتات · `.fdfxp` إعداد إفكت · `.fdlook` لون · `.fdgt` قالب جرافيك | التصميم (لوحات FileIcons وFxFileIcons) |
| **MotionDraft Pro** | `md` | `.mdproj` | `.mdfx` حزمة إفكتات · `.mdpreset` حركة جاهزة · `.mdtpl` قالب مشروع · `.mdgt` قالب جرافيك (بيفتح في FilmDraft Pro) | التصميم (`design/motiondraft-pro-2027`) |
| FotoDraft | `ft` | `.ftproj` | `.ftbrush` فرش · `.ftaction` أوامر متسجلة · `.ftlook` لون | اقتراح |
| AudioDraft | `au` | `.auproj` | `.aupreset` إعداد صوت · `.aufx` إفكتات صوت | اقتراح |
| DraftEncoder | `de` | — | `.depreset` إعداد تصدير · `.dequeue` طابور | اقتراح |
| VectorDraft | `vr` | `.vrproj` | `.vrbrush` · `.vrswatch` ألوان | اقتراح |
| DrawDraft | `dw` | `.dwproj` | `.dwbrush` | اقتراح |
| LayoutDraft | `ly` | `.lyproj` | `.lytpl` قالب صفحات | اقتراح |
| InterfaceDraft | `ix` | `.ixproj` | `.ixkit` مكونات | اقتراح |
| ColorDraft | `co` | `.copal` لوحة ألوان | `.colook` | اقتراح |
| AssetDraft | `as` | `.ascat` كتالوج | — | اقتراح |
| ModelDraft | `ml` | `.mlproj` | — | اقتراح |
| TextureDraft | `tx` | `.txproj` | `.txmat` | اقتراح |
| MaterialDraft | `mt` | `.mtmat` خامة | `.mtlib` مكتبة خامات | اقتراح |
| SceneDraft | `sc` | `.scproj` | — | اقتراح |
| CharacterDraft | `ch` | `.chproj` | `.chrig` هيكل الشخصية | اقتراح |
| DocumentDraft | `dc` | `.dcdoc` | `.dctpl` | اقتراح |
| PDFDraft | `pf` | بيشتغل على `.pdf` نفسه | `.pfaction` | اقتراح |
| QuickDraft | `qk` | `.qkproj` | `.qktpl` | اقتراح |

## ملفات مشتركة بين كل البرامج (`ed` = EffectDraft)

| الامتداد | إيه هو |
|---|---|
| `.edtheme` | ثيم: ألوان وسطوع وخط ومقاس (انظر `DRAFTUI_CUSTOMIZATION.md`) |
| `.edworkspace` | ترتيب اللوحات |
| `.edkeys` | مجموعة اختصارات لكل البرامج مرة واحدة. والـ `.fdkeys` و`.mdkeys` لكل برنامج لوحده |
| `.edlib` | مكتبة ألوان وخطوط وأصول مشتركة |
| `.edpak` | ملف الواجهة المقفول جوه البرنامج. داخلي، والمستخدم ما بيتعاملش معاه |

## جوه ملف المشروع

- كل الصيغ حاوية ZIP (انظر `FILE_FORMAT.md`). أول ملف جواها `mimetype`، وقيمته `application/x-effectdraft-<البرنامج>`، زي `application/x-effectdraft-filmdraft`.
- **مفيش توافق مع `.qdmovie`.** البرنامج ما نزلش لأي مستخدم، فمفيش ملفات قديمة نحتاج نفتحها.

## اللي فاضل في الكود (PR لوحده بعد ما الـ PRs المفتوحة تتدمج)

- **`engine/src/project/Package.cpp`:** الـ mimetype الجديد، وأنواع المستندات.
- **FilmDraft:** يشيل `.qdmovie` و`.qdraft` من فتح وحفظ الملفات.
- **`qdraft-cli` وعيّنات الـ fuzz والاختبارات:** تتحوّل لـ `.fdproj`.
- **`.gitignore`، وتسجيل الصيغ في المثبّت، وdraft.h.**
