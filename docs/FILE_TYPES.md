# صيغ ملفات EffectDraft: السجل الواحد

قرار المالك (20 ديسمبر 2026). **ده المرجع الوحيد** لأي امتداد ملف في أي برنامج. أي امتداد جديد بيتضاف هنا الأول.

## القاعدة: نفس طريقة Adobe، بأسامينا

قرار المالك (20 ديسمبر 2026): كل برنامج من بتوعنا ليه توأم من Adobe، وصيغه ماشية بنفس منطق صيغ التوأم ده، بس بأسامينا. **الجدول اللي تحت هو الأصل اللي بنشتغل عليه.**

- **برامج الوقت** (فيديو وموشن وأنيميشن) مشروعها بينتهي بـ `proj`، زي `.prproj` بتاع Premiere.
- **برامج التصميم والمستندات** ملفها «مستند» قصير (حرفين + `d`)، زي `.psd` و`.indd`. وقالبها نفس الحرفين + `t`، زي `.indt` و`.ait`.
- **كل برنامج ليه حرفين ما بيتكرروش.** وما بناخدش أي صيغة Adobe بالحرف (مثلاً CharacterDraft بقى `cr` عشان ما يطلعش `.chproj`، اللي هي صيغة Character Animator).
- **حرف Q بتاع Qassimz ملغي:** `.qdmovie` و`.qdmotion` و`.qdphoto` و`.qdsound` و`.qdraft` اتشالوا، ومعاهم `application/x-qassimz-draft`. أما الـ Q في QuickDraft فجاية من كلمة Quick نفسها.
- **FilmDraft Pro وMotionDraft Pro** صيغهم جاية من تصميمهم بالحرف.

## صيغ كل برنامج، وتوأمه من Adobe

| التوأم من Adobe | صيغ Adobe | برنامجنا | الحرفين | صيغنا (الأصل) |
|---|---|---|---|---|
| Premiere Pro | `.prproj` · `.kys` · `.epr` · `.prfpset` · `.look` · `.mogrt` | **FilmDraft Pro** | `fd` | `.fdproj` مشروع · `.fdkeys` اختصارات · `.fdpreset` إعداد تصدير · `.fdfxp` إعداد إفكت · `.fdlook` لون · `.fdgt` قالب جرافيك · `.fdfx` حزمة إفكتات *(من التصميم)* |
| After Effects | `.aep` · `.aet` · `.ffx` · `.mogrt` | **MotionDraft Pro** | `md` | `.mdproj` مشروع · `.mdtpl` قالب مشروع · `.mdpreset` حركة جاهزة · `.mdgt` قالب جرافيك (بيفتح في FilmDraft) · `.mdfx` حزمة إفكتات *(من التصميم)* |
| Photoshop | `.psd` · `.psb` · `.atn` · `.abr` · `.asl` · `.grd` · `.pat` | **FotoDraft** | `ft` | `.ftd` مستند · `.ftb` مستند كبير · `.ftaction` أوامر متسجلة · `.ftbrush` فرش · `.ftstyle` ستايلات طبقات · `.ftgrad` تدرّجات · `.ftpat` باترن |
| Illustrator | `.ai` · `.ait` | **VectorDraft** | `vr` | `.vrd` مستند · `.vrt` قالب |
| Fresco | `.fresco` | **DrawDraft** | `dw` | `.dwd` مستند · `.dwbrush` فرش |
| InDesign | `.indd` · `.indt` · `.idml` · `.indl` · `.indb` | **LayoutDraft** | `ly` | `.lyd` مستند · `.lyt` قالب · `.lyml` تبادل · `.lylib` مكتبة · `.lybook` كتاب |
| XD | `.xd` | **InterfaceDraft** | `ix` | `.ixd` مستند · `.ixkit` مكوّنات |
| Audition | `.sesx` · `.ses` | **AudioDraft** | `au` | `.ausess` جلسة · `.aupreset` إعداد صوت |
| Media Encoder | `.epr` | **DraftEncoder** | `de` | `.depreset` إعداد تصدير · `.dequeue` طابور |
| Lightroom | `.lrcat` | **AssetDraft** | `as` | `.ascat` كتالوج · `.aspreset` إعداد |
| Adobe Color | `.ase` | **ColorDraft** | `co` | `.copal` لوحة ألوان · `.edswatch` ألوان مشتركة بين كل البرامج |
| Substance 3D Painter | `.spp` | **TextureDraft** | `tx` | `.txproj` مشروع |
| Substance 3D Designer | `.sbs` · `.sbsar` | **MaterialDraft** | `mt` | `.mtgraph` جراف · `.mtmat` خامة |
| Substance 3D Stager | `.ssg` | **SceneDraft** | `sc` | `.scproj` مشروع |
| Substance 3D Modeler | *(لسه ما اتأكدش)* | **ModelDraft** | `ml` | `.mlproj` مشروع |
| Character Animator | `.chproj` · `.puppet` | **CharacterDraft** | `cr` | `.crproj` مشروع · `.crpuppet` شخصية |
| InCopy | `.icml` | **DocumentDraft** | `dc` | `.dcd` مستند · `.dct` قالب |
| Acrobat | `.pdf` · `.sequ` | **PDFDraft** | `pf` | بيشتغل على `.pdf` نفسه · `.pfaction` أوامر |
| Express | *(على الويب)* | **QuickDraft** | `qk` | `.qkproj` مشروع · `.qktpl` قالب |

## ملفات مشتركة بين كل البرامج (`ed` = EffectDraft)

| الامتداد | إيه هو |
|---|---|
| `.edtheme` | ثيم: ألوان وسطوع وخط ومقاس (انظر `DRAFTUI_CUSTOMIZATION.md`) |
| `.edworkspace` | ترتيب اللوحات |
| `.edkeys` | مجموعة اختصارات لكل البرامج مرة واحدة. والـ `.fdkeys` لكل برنامج لوحده |
| `.edswatch` | ألوان مشتركة بين كل البرامج (توأم `.ase`) |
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
