# تسليم الشغل: FilmDraft Pro 2027

للي هيكمّل بعد الجلسة دي. اقرا `AGENTS.md` الأول، وبعده الملف ده، وبعده `docs/plans/COURSE_NOTES.md`.
الملف ده بيتحدّث مع كل دفعة شغل، وقبل الـ push مش بعده: مفيش حاجة تتعمل من غير صف هنا يقول المشكلة، والحل، والملف، والاختبار (طلب المالك 26 ديسمبر 12:45). آخر تحديث: 26 ديسمبر 2026.

## طلب المالك الحالي

- تجربة المونتاج تبقى زي Premiere في الترتيب والسلوك والأوامر، بهويتنا وأيقوناتنا (`AGENTS.md` القسم 5).
- المرجع كورس 103 درس: https://tooltorial.net/premiere-pro/ . كل حاجة فيه مش عندنا تتعمل. المقارنة درس بدرس في `COURSE_NOTES.md`.
- مفيش نسخة تتبعت لجهازه غير لما القايمة تخلص، ويتقال له قبلها.
- القوالب الجاهزة آخر حاجة.
- القوايم فيها اسم الأمر واختصاره بس، والمش متاح رمادي، ومفيش شرح جنب الأدوات.
- الشغل اللي خلص و CI بتاعه أخضر على نفس الـ head، والفرع فيه `main`، يتدمج من غير انتظار (قراره 26 ديسمبر 05:11).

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

### الصوت: مشاكل معروفة وحلولها (REG-338)

كل صف: المشكلة اللي الناس بتقابلها، وإزاي اتحلت، والملف، والاختبار اللي بيثبتها.

| المشكلة | الحل | فين | الاختبار |
|---|---|---|---|
| المزامنة بالصوت بتفشل مع تسجيل واطي أو فيه دوشة | بنقارن تغيّر النطاقات 100 مرة في الثانية (`soundPrint`)، وبعدها ضبط أدق من جزء من ألف من الثانية. الكليبات بتلاقي بعض عن طريق بعض، واللي مفيش صوت مشترك معاه بيفضل مكانه ويتقال اسمه. تحت درجة `kSure = 7` مفيش تطابق | `engine/src/audio/SoundSync.cpp`، `Editor::listenTogether` و`placeSounds` في `EditOps.cpp`، `Editor::syncBySound` | `two_recordings_find_each_other`، `clips_are_lined_up_by_way_of_each_other` |
| مسجل خارجي توقيته بيزحف مع الوقت | Correct Drift: ميل الفرق (Theil-Sen) بيتحول لسرعة على كليب الصوت | نفس الملفات | نفس الاختبارات |
| تكّة عند القص | Soft Audio Cuts: تلاشي 3 ms عند القص، إلا لو الصوت مكمّل من نفس الملف | `Sequence::softCuts`، `Renderer.cpp` | `a_cut_does_not_click` |
| أوتوميشن الميكسر ما بيمشيش مع الكليب | Automation Follows Clips | `Sequence::automationFollows`، `TrackSnapshotCommand::carry` في `Project.cpp` | `what_the_mixer_wrote_goes_with_the_clip` |
| صوت دخيل (كحة، تليفون، كرسي) | Spectral Repair: مكان من الوقت والدرجة؛ اللي أعلى من اللي قبله وبعده بينزل لمستواهم. الملف ما بيتكتبش فيه: الفرق بس بيتجمع وقت القراءة، ومتخزن في `Clip::repairs` بثواني الملف | `engine/src/audio/Repair.cpp`، `Renderer::repairOf`، `ui/SpectralPanel.cpp` | `repair_takes_a_whistle_out_and_leaves_the_rest`، `filmdraft_a_whistle_is_drawn_out_of_a_clip` |
| صوت النفس | مؤثر Breath Control: هوا من غير صوت تحته، أوطى من الكلام، وأطول من 30 ms؛ حرف السين بيعدي | `engine/src/audio/AudioEffectsRepair.cpp` | `breath_control_lowers_breaths_and_nothing_else` |
| فرقعة حرف P وB | مؤثر Pop Remover: بيقص الواطي بس وقت الفرقعة | نفس الملف | `pop_remover_takes_the_burst_and_leaves_the_voice` |
| فراغ ميت بين الكلام | Fill Gaps with Room Tone: صوت المكان بيتعمل من أهدى لحظات الكليب بنفس الطيف ومن غير تكرار، ملف WAV في فولدر Room Tones جنب المشروع | `engine/src/audio/RoomTone.cpp`، `Editor::fillRoomTone` في `ui/Remix.cpp` | `room_tone_sounds_like_the_room` |
| قياس الجهارة للكليب أو التراك لوحده | `measureAlone`: الكليب أو التراك بنسخة من مؤثراته. Auto-Match كان بيقيس الميكس كله، واتصلح | `engine/src/render/Analysis.cpp`، `Editor::measureSound` في `ui/ClipDialogs.cpp` | آخر `filmdraft_a_whistle_is_drawn_out_of_a_clip` |

### فروق صور الكورس (REG-339)

السجل صورة بصورة في `docs/plans/COURSE_IMAGES.md`. اللي اتعمل منه:

| الحاجة | إزاي وفين |
|---|---|
| File › New وزر New Item: Bars and Tone، Black Video، Color Matte، Transparent Video، Counting Leader، Adjustment Layer | عنصر من غير ملف: مساره `made:<نوع> <مقاس> <معدل> <لون> <رقم>`، والقارئ `engine/src/media/MadeMedia.cpp` بيفتحه زي أي ملف، فكل أوامر الكليبات شغالة عليه. الواجهة `Editor::makeItem` و`colourMatte` في `ui/ItemCommands.cpp` |
| Mark Out بيحسب الكادر الظاهر | `Editor::markIn`: `m_out` نهاية الكادر، وGo to Out بيرجع للكادر نفسه |
| Media Browser: رجوع وتقدّم، Ingest، نوع الملف، بحث، قائمة أو صور، المدة، والفتح في Source من غير استيراد | `ui/MediaBrowser.cpp`. الملف بيعدي على الفاحص المعزول الأول (`m_onlyLookAt`)، وبيدخل المشروع لما يتحط على التايم لاين (`sourceIntoProject`) |
| صورة السيكونس في لوحة المشروع | `Editor::askSequencePicture` في `ui/Sequences.cpp` |
| Export: EDL وXML وFCPXML وOTIO والعلامات | `Editor::exportTimeline` و`exportMarkers` في `ui/ProjectTools.cpp` |
| مساحات عمل زيادة، ومعدلات من 2 لـ 20 إطار، وProperties وAudio Meters في قائمة Window | `Workspace.cpp`، `kRates`، `kFps` في `ui/Modes.cpp` (الجديد بيتحط في الآخر عشان القوالب المحفوظة)، `menus.json` |

## إزاي تتأكد

- الاختبارات: `./build/qd-tests filmdraft_` للواجهة، و`text_` و`sound_` و`scene_transitions_` للباقي. في بيئة من غير موديل الكلام، فحصين في `test_transcribe.cpp` بيفشلوا وده معروف.
- الصور: `build/apps/filmdraft-2027/qd-ui-pictures <فولدر> <عرض> <ارتفاع> 1 dark <سكريبت.json>`؛ خطوات السكريبت في `ui/AcceptanceScript.cpp`. بيكتب `CUT SIDE` و`SHORTENED` لأي نص اتقص.
- قبل الـ push: بوابات `tools/ci/` (`check_includes`، `check_register_ids`، `check_encoder_boundary`، `check_conflict_markers`)، و`python3 tools/gen_effects_doc.py build/qdraft-cli > docs/EFFECTS_LIBRARY.md` لو مؤثر اتغير.

## اللي لسه ناقص

- إدارة الألوان كصفحة في إعدادات السيكونس (المحرك شغال Rec. 709).
- توزيع قنوات الخرج لكل تراك، وSurround Reverb، ومقياس Loudness كمؤثر.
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
