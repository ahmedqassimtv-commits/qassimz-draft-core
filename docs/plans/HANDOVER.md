# تسليم الشغل: FilmDraft Pro 2027

للي هيكمّل بعد الجلسة دي. اقرا `AGENTS.md` الأول، وبعده الملف ده، وبعده `docs/plans/COURSE_NOTES.md`.
الملف ده بيتحدّث مع كل دفعة شغل. آخر تحديث: 26 ديسمبر 2026.

## طلب المالك الحالي

- تجربة المونتاج تبقى زي Premiere في الترتيب والسلوك والأوامر، بهويتنا وأيقوناتنا (`AGENTS.md` القسم 5).
- المرجع كورس 103 درس: https://tooltorial.net/premiere-pro/ . كل حاجة فيه مش عندنا تتعمل. المقارنة درس بدرس في `COURSE_NOTES.md`.
- مفيش نسخة تتبعت لجهازه غير لما القايمة تخلص، ويتقال له قبلها.
- القوالب الجاهزة آخر حاجة.
- القوايم فيها اسم الأمر واختصاره بس، والمش متاح رمادي، ومفيش شرح جنب الأدوات.
- الشغل اللي خلص و CI بتاعه أخضر على نفس الـ head، والفرع فيه `main`، يتدمج من غير انتظار (قراره 26 ديسمبر 05:11).

- كل بند جديد بيتقارن الأول بمرجع السلوك (`.claude/skills/adobe-reference`، على فرع `foto/adobe-reference`). الجرد والأولويات في `PREMIERE_INVENTORY.md`، وصور الكورس للشكل.

## فين كل حاجة

| الحاجة | الملفات |
|---|---|
| مسك الكليب والطبقة من شاشة البرنامج، مسار الحركة، نقط المسار المرسوم، الكتابة على الصورة، Kerning | `apps/filmdraft-2027/ui/PictureHands.cpp` |
| أدوات الرسم وطبقات الجرافيك ولوحتها | `ui/GraphicLayers.cpp` |
| شكل كلمة لوحدها، والمسافة بين حرفين | `engine/include/qd/text/Spans.h` و`Kerning.h`، والتخطيط في `engine/src/text/Text.cpp` |
| اختيار كذا إطار مفتاحي، والرسم البياني | `ui/KeyGraph.cpp`، والقايمة في `ui/EffectControls.cpp` (`keyframeMenu`) |
| الخط اللي على الكليب من شارة fx | `ui/KeyLines.cpp` و`ui/TimelineLines.cpp` و`ui/SpeedLines.cpp` |
| نوافذ مؤثرات الصوت ورسوماتها | `ui/SoundWindow.cpp` و`ui/SoundGraphs.cpp` |
| الفلاتر وتصميمها | `engine/include/qd/audio/FilterDesign.h` و`FilterRun.h`، والمؤثرات في `engine/src/audio/AudioEffectsBatch5.cpp` |
| الميكسرين | `ui/TrackMixer.cpp` |
| أي قايمة بتتمرر | `draftui/Scrolling.h`: `withinList` **قبل** أول سطر بيترسم، وإلا القايمة بتعدّي آخرها وترجع. حركة العجلة `WheelGlide`، والتاتش باد بيمشي مع الصباع. الاختبار `filmdraft_a_list_never_goes_past_its_end` |
| نوافذ البرنامج (المكان والسحب والقفل) | `draftui/Windows.h`: `WindowPlace` و`WindowLeaves`، والرسم في `ui/Dialogs.cpp` |
| المشترك مع FotoDraft | التقسيم في `docs/plans/FOTODRAFT.md` القسم 2 وتعليقات #340. اللي ينفع برنامجين يتكتب في DraftUI من الأول (قرار المالك 26 ديسمبر) |
| مفاتيح كل لوحة لوحدها | `ui/PanelKeys.cpp` (الجدول `kPanelKeys`) |
| توزيع قنوات خرج التراك | `Track::Outs` في `Timeline.h`، والخلط في `Renderer::renderAudio` (`deliver`)، والشاشة `Editor::askTrackOuts` في `ui/PanelOptions.cpp` |
| الانتقالات الأساسية بإعداداتها الكاملة | `engine/shaders/tr_main.glsl` (نفس السطور على المعالج والكارت)، والجدول في `engine/src/effects/SceneTransitions.cpp` |
| Warp Stabilizer | التحليل `engine/src/effects/Stabilize.cpp`، والمؤثر في `VideoEffectsBatch2.cpp`، والزر `Editor::analyzeShake` في `ui/EffectControls.cpp` |
| مؤثرات الملف نفسه (تاب Source) | `Project::sources` و`Sequence::sourceOf` في المحرك، و`Editor::readClipInfo` و`putOnFile` في الواجهة |
| زراير الشاشات (Gang وMute وRevert Trim) | `ui/MonitorButtons.cpp` |
| البروكسي (Attach وDetach) | `ui/ItemCommands.cpp` |
| شكل الوقت المكتوب (Drop-Frame) | `ui/TimeCode.h` |
| Remix للموسيقى | `engine/src/audio/Remix.cpp`، و`Clip::remix`، والواجهة `ui/Remix.cpp` |
| Ingest | `Editor::ingested` في `ui/ImportWays.cpp` |
| انتقالات النص | `engine/src/effects/TextTransitions.cpp` |
| Paste وRemove Attributes | `ui/ClipDialogs.cpp` (`attrRows`) |
| النصوص العربي | `ui/Arabic.cpp` و`ui/ArabicEffects.cpp`؛ اختبار `filmdraft2027_every_effect_speaks_arabic` بيمسك الناقص |

## إزاي تتأكد

- الاختبارات: `./build/qd-tests filmdraft_` للواجهة، و`text_` و`sound_` و`scene_transitions_` للباقي. في بيئة من غير موديل الكلام، فحصين في `test_transcribe.cpp` بيفشلوا وده معروف.
- الصور: `build/apps/filmdraft-2027/qd-ui-pictures <فولدر> <عرض> <ارتفاع> 1 dark <سكريبت.json>`؛ خطوات السكريبت في `ui/AcceptanceScript.cpp`. بيكتب `CUT SIDE` و`SHORTENED` لأي نص اتقص.
- قبل الـ push: بوابات `tools/ci/` (`check_includes`، `check_register_ids`، `check_encoder_boundary`، `check_conflict_markers`)، و`python3 tools/gen_effects_doc.py build/qdraft-cli > docs/EFFECTS_LIBRARY.md` لو مؤثر اتغير.

## اللي لسه ناقص

- إدارة الألوان كصفحة في إعدادات السيكونس (المحرك شغال Rec. 709).
- Surround Reverb، ومقياس Loudness كمؤثر.
- توزيع قنوات الخرج مش بيتكتب في ملفات التبادل (XML وFCPXML)، بيتحفظ في `.fdproj` بس.
- البحث بالمحتوى وتوليد المؤثرات الصوتية: محتاجين موديل يشتغل على الجهاز.
- الرفع لمواقع بحساب: محتاج حسابات المالك.
- قياس السرعة على جهاز المالك (i5-6500، RX 580، 1600×900) بمئات الكليبات.
- كليب 4K وقت السحب السريع.
- الإضافات الخارجية: OpenFX وAEX بواجهتها.
- لوحة القوالب: آخر حاجة.

## حاجات ما تتغيرش

- الفاحص المعزول بوضعه الكامل. المالك وافق على الفولدرات المربوطة والملفات فوق 2 GiB والأقراص الخارجية بس.
- FotoDraft شغل وكيل تاني: ملفاته في `docs/plans/FOTODRAFT.md`، ما تلمسهاش.
- `.github/expected_counts.json` بيكتبه `main` بس.
