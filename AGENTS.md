# AGENTS.md — إزاي الشغل ماشي في الريبو ده

الملف ده لأي AI agent أو مطوّر هيشتغل على Draft Core. اقراه كله قبل أول تعديل. المالك بيكتب بالعربي المصري: رد عليه بالعربي.

الحالة الحالية واللي فاضل: [README.md](README.md) و[docs/ROADMAP.md](docs/ROADMAP.md). البنية: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

---

## 0. الواجهة: DraftUI بس، مفيش Qt خالص (قرار المالك)

- كل برامج EffectDraft بتتبني على **DraftUI** (`draftui/`)، مكتبة الواجهة بتاعتنا: Direct2D وDirectWrite، ولوحات JSON متحوّلة من التصميم بـ `tools/draftui/extract_boards.py`.
- **ممنوع Qt بأي شكل:** لا Qt Widgets، ولا QML، ولا أي مكتبة Qt، ولا `.qml` ولا `.qrc` في البناء. Qt اتشال في #143، ومش راجع.
- ملفات التصميم في `design/` مكتوب فيها «Build it in Qt/QML». تجاهل الجملة دي، وخد من التصميم الشكل والمقاسات والخطوط والألوان والصيغ والسلوك بالظبط، وابنيه بـ DraftUI.
- التصميمات (`design/`) هي المرجع. أي برنامج جديد بيبدأ من تصميمه هناك.

## 1. الأسماء (قرار المالك، 20 ديسمبر 2026)

تصميمات الواجهات في `design/` هي المرجع للأسماء والخطوط والألوان والصيغ (انظر `design/README.md`).

- **EffectDraft:** اسم الشركة والبراند، وصاحب حقوق النشر. الموقع الوحيد: effectdraft.com.
- **Draft Core:** المحرك. المكتبة المشحونة اسمها `EffectDraftCore.dll`.
- **EffectDraft Suite:** البرنامج اللي بيثبّت البرامج ويحدّثها ويفتحها (توأم Creative Cloud Desktop). تصميمه في `design/effectdraft-suite-2027/`.
- **البرامج الـ 19:** FilmDraft Pro، MotionDraft Pro، FotoDraft، AudioDraft، DraftEncoder، VectorDraft، DrawDraft، LayoutDraft، InterfaceDraft، ColorDraft، AssetDraft، ModelDraft، TextureDraft، MaterialDraft، SceneDraft، CharacterDraft، DocumentDraft، PDFDraft، QuickDraft. البرنامج المبني منهم: **FilmDraft Pro 2027**.
- **RawDraft:** نافذة تحميض الصور جوه FotoDraft (توأم Camera Raw). جزء من FotoDraft وبيتحدّث معاه، مش برنامج لوحده (قرار المالك، 26 ديسمبر 2026).
- **أسماء ملغية في أي نص يقراه إنسان:** Qassimz Draft وQASSIMZ كاسم شركة أو منتج، وEffect Draft Pro، وMotion Draft Pro، وFoto Draft، وSound Draft، وMovie Draft، وFilmCraft، وPhotoDraft، وdraft.qassimz.com، وDraft Space وEffectDraft Space (الاسم المعتمد **EffectDraft Suite**، قرار المالك من تصميم البرنامج).
- **المعرّفات التقنية ما بتتغيرش**، لأن نسخ متثبتة بتقراها: أسماء الملفات التنفيذية (`FilmDraftPro2027.exe`)، أهداف CMake، الـ namespaces (`qd`، `qcore`)، مسار `sdk/include/qassimz/`، `qassimz-ipc-worker`، App IDs في الكتالوج، ProgIDs في الريجستري، امتدادات الملفات، أرقام REG، أسماء الاختبارات، الـ salt بتاع device id، ومسارات التثبيت اللي الـ hub بيدوّر عليها. المرجع: `qcore/docs/products/PRODUCT_MAP.md`.

## 2. خريطة الريبو

| المسار | فيه إيه | قاعدة |
|---|---|---|
| `engine/` | المحرك (`qd`)، مكتبة ثابتة `qd_core` | أي قدرة جديدة تتبني هنا وتظهر في الـ SDK |
| `qcore/` | أقسام المنصة (`qcore`) | أي تغيير تحت `qcore/engine` له قيد في `qcore/docs/ENGINE_CHANGE_REGISTER.md` |
| `sdk/` | `draft.h` و`draft_api.cpp`: الواجهة العامة الوحيدة | البرامج ما بتلمسش بيانات المشروع غير من هنا. `check_exports.py` بيمنع أي رمز غير `qd_*` |
| `apps/filmdraft-2027/` | البرنامج و`ui/` | الواجهة بتنادي `qd_*` بس |
| `draftui/` | الرسم واللوحات | `boards/` مولّدة بـ `tools/draftui/extract_boards.py`، ما تتعدلش بإيدك |
| `tests/`، `fuzz/` | `qd-tests` وأهداف libFuzzer | كل تغيير معاه اختبار |
| `tools/ci/` | البوابات | تغيير في بوابة معاه اختبار للبوابة نفسها |
| `installer/`، `tools/release/`، `.github/workflows/release.yml` | التسليم | الترخيص (القسم 6) |
| `encoder-gpl/` | عملية الترميز GPL | ممنوع يتربط بالمحرك |

## 3. البناء والاختبار

```bash
cmake -S . -B build -G Ninja && cmake --build build
./build/qd-tests                 # كله، لازم 0 failed
./build/qd-tests playback        # اختبارات اسمها فيه playback
ctest --test-dir build/qcore     # أقسام المنصة
```
Windows: `cmake --preset windows-release` من x64 Native Tools مع `VCPKG_ROOT` و`VULKAN_SDK`. ThreadSanitizer: `-fsanitize=thread -DQD_WITH_GPU=OFF` و`TSAN_OPTIONS=suppressions=tests/tsan.supp`.

## 4. قواعد المحرك

- C++20 بأسلوب cpp-pro: RAII وملكية صريحة، Rule of Zero/Five، const-correctness، خوارزميات STL وranges، أقفال RAII، عقد أخطاء واحد (`qd::Result` / `qcore::result`)، ASan وTSan نضاف، وقياس قبل أي تحسين.
- مسار CPU لكل مسار GPU، والاختبارات بتقارن الاتنين.
- عرض وارتفاع `RenderContext` = مقاس التأليف، والصورة بتطلع بـ `outWidth()`/`outHeight()`، وكل باراميتر بالبكسل بيعدي على `Node::px` / `pxv` (`test_preview.cpp` بيفرض ده).
- تعديلات التايم لاين عن طريق `Editor` و`UndoStack` (قفل حصري على `Project::lock`)، والرندر في الخلفية بياخد القفل مشترك. ما تاخدش القفل بنفسك جوه أمر بيعدي على الـ undo stack.
- الوقت `Rational` دايماً، ممنوع تجمع ثواني float.
- الفاحص المعزول بيفضل بوضعه الكامل (بصمات، AppContainer، أكواد مثبتة). ممنوع تخففه عشان اختبار يعدّي.
- ممنوع تربط مرجع على حاوية راجعة بالقيمة من دالة (`const auto& x = f().asArray();`). وفحوصات الحجم تفضل فحوصات، مش فهرسة.
- كنترول مش قادر يعمل حاجة يفضل ظاهر ومعطّل، مش مخفي. القوايم بتعرض اسم الأمر والاختصار بس من غير شرح (قرار المالك، 26 ديسمبر 2026)، والسبب بيتسجل في اللوج.

## 5. التصميم

بنصمم بفكرتنا. قبل أي حاجة جديدة: ابحث إزاي برامج التصميم والمونتاج المعروفة بتعملها، وإيه اللي مستخدمينها بيشتكوا منه، وافهم السبب، وبعدين ابنيها عندنا أحسن. اللي جاي من برنامج تاني لازم يلاقي اختصاراته وطريقة شغله من غير ما يتعلم من الأول. الكود والأصول كلها بتاعتنا، مفيش حاجة منقولة.

## 6. التراخيص

- FFmpeg وFriBidi LGPL: ربط ديناميكي بس، ومصدرهم بيطلع مع الإصدار.
- x264 وx265 وFFmpeg GPL: في `draft-gpl-encoder` بس، عملية منفصلة. `check_encoder_boundary.py` و`check_linked_ffmpeg.py` بيمسكوا أي ربط.
- إضافة feature لـ FFmpeg في `vcpkg.json` لازم تعدّي قائمة السماح في `.github/scripts/check_ffmpeg_licence.py`.
- ممنوع نسخ كود من مشروع رخصته ما تسمحش. أي مكتبة جديدة: رخصتها تتكتب في الـ PR.
- بيانات تصميم Spectrum (Apache-2.0، قرار المالك 25 ديسمبر 2026) في `design/spectrum-design-data`، وبيقراها `tools/draftui/gen_design_tokens.py` ويكتب `DesignTokens.h`. رخصتها وإشعارها بيطلعوا مع البرنامج. المقاسات والحركة بس: الخطوط والأسماء والشعارات بره.
- البنود المفتوحة قانونياً (OpenH264، براءات HEVC وAAC، خط ZT Nature، رخصة After Effects SDK، توقيع الكود) قرار المالك، مش قرار agent.

## 7. طريقة الشغل (إلزامية)

1. فرع لكل مهمة من `main`، والشغل يترفع على الفرع أول ما يتعمل. مفيش شغل يفضل محلي.
2. ما تلمسش ملف في PR مفتوح لحد تاني. شوف المفتوح الأول: `gh api repos/ahmedqassimtv-commits/qassimz-draft-core/pulls?state=open`.
3. قبل الـ push: `qd-tests` واختبارات `qcore` خضر محلياً. ادفع لما الشغل يخلص مش كل شوية، لأن طابور CI مشترك.
4. **`.github/expected_counts.json` بيكتبه `main` بس** (`record-counts`). الـ PR ما يعدّلوش. لو اختبارات قلّت، لازم `reason` جنب المجموعة (انظر `docs/CI.md`).
5. **أرقام REG:** شوف آخر رقم على `main` واحجز اللي بعده. شغل FotoDraft بياخد من REG-400 لـ REG-499، والباقي بيكمّل من بعد آخر رقم تحت الـ 400. `check_register_ids.py` بيمسك أي تعارض.
6. **قاعدة الدمج واحدة:** فرع واحد وPR واحد لكل مرحلة، وCI أخضر على نفس الـ head قبل الدمج، وعدد الاختبارات ما يقلّش، ومافيش تحذير يتكتم، ومافيش حذف لوحدة قبل ما يثبت إنها مش مستخدمة. مفيش شرط تاني عليها في أي مستند.
7. ما تغيّرش شاشة معتمدة وانت بتصلح منطقة تانية.
8. مفيش تقديرات بأيام أو أسابيع في أي مستند.
9. كل PR بيقول: إيه اتغير، إيه اتثبت (بأي اختبار أو تشغيل)، وإيه ما اتثبتش.
10. أي غلطة اتكلفت وقت تتكتب كسطر واحد في `docs/mistakes.d/`، مكتوب بأمر `python3 tools/ci/mistakes.py --add <ملف السطر> --lane <المسار>`: إيه حصل، إزاي اتلقط، واللي اتغير عشان ما تتكررش. `docs/mistakes.md` بيتجمّع من السطور دي، فما حد يعدّله بإيده.

## 8. CI والبوابات

`ci.yml` (على كل PR وعلى `main`): `linux`، `windows` (MSVC، وبيشغّل البرنامج وياخد صور: النقر، اللوحات، الثيمات، المقاسات، العربي، ويفشل لو الصورة فاضية)، `windows-gpu`، `asan` (+UBSan)، `tsan`، `qcore-tsan`، `fuzz` (10 أهداف × 60 ثانية)، `gates`، `record-counts` (على `main` بس).

البوابات في `tools/ci/`: `count_gate.py`، `pin_counts.py`، `check_includes.py` (headers ناقصة وماكروهات windows.h)، `check_register_ids.py`، `check_encoder_boundary.py`، `check_dist.py` (شكل التثبيت)، `check_exports.py`، `check_linked_ffmpeg.py`.

`encoder-gpl.yml` أسبوعي ويدوي. `release.yml` يدوي: بناء، تثبيت في `dist`، بوابتا الترخيص، عملية الترميز ومصدرها، ثم المثبّت.

## 9. مراجع سريعة

| عايز | روح لـ |
|---|---|
| مسار عملية من الضغطة للملف | `docs/ARCHITECTURE.md` |
| المؤثرات الموجودة والناقصة | `docs/EFFECTS_LIBRARY.md` و`docs/FX_COVERAGE.md` (مولّدين، ما يتعدلوش بإيدك) |
| صيغة ملف المشروع | `docs/FILE_FORMAT.md` |
| الحسابات | `docs/ACCOUNT_API.md` |
| غلطات اتعملت قبل كده | `docs/mistakes.md` (متجمّع) و`docs/mistakes.d/` (سطر لكل غلطة) |
| شغل FotoDraft كله، وتقسيم الملفات بين الوكيلين | `docs/plans/FOTODRAFT.md` |
| الاسم المعروض ↔ App ID | `qcore/docs/products/PRODUCT_MAP.md` |
