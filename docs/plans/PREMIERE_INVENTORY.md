# جرد FilmDraft على مرجع السلوك

طلب المالك 26 ديسمبر 2026: كل أمر واختيار يتقارن بالمرجع (`.claude/skills/adobe-reference` على فرع `foto/adobe-reference`)، والمختلف يتصلح الأول وبعده الناقص، والأهم للمونتير قبل غيره.

- اسم الصفحة هنا بعد `premiere-pro/desktop/` ومن غير `.md`.
- **✔** موجود، **≠** بيتصرف بشكل مختلف، **○** ناقص، **؟** الأمر موجود عندنا بس تفاصيله لسه ما اتقارنتش بالصفحة.
- «اتأكد بـ» معناها الكود اتقرا أو الاختبار اتشغّل. السطر اللي مفيهوش دليل بيبقى **؟** مش ✔.
- المرجع إعادة صياغة وفيه غلط أحيانًا، فأي رقم مهم يتراجع من مصدر تاني.

## الترتيب

| الأولوية | البند | الحالة |
|---|---|---|
| 1 | Match Frame كان بيقف على أول الملف، وبيتجاهل التراك المستهدف والكليب المتحدد والصوت | اتصلح |
| 2 | Shift مع القفل أو Sync Lock أو العين أو الكتم كان بيغيّر تراك واحد | اتصلح |
| 3 | Extract كان بيسيب علامات الجزء المقصوص ويزحلقها على مكان القص | اتصلح |
| 4 | `Ctrl+Alt+R` و`Ctrl+Alt+E` مكتوبين في القائمة ومش شغالين، ومفاتيح ترتيب الطبقات والترجمة ناقصة | اتصلح |
| 5 | Multi-camera: كان بيطلع من غير صوت، والكليب بصوته بيتعد زاويتين، والزوايا بتبدأ مع بعض بس | اتصلح: مزامنة بالبداية والنهاية والعلامة والصوت، وصوت الكاميرا الأولى أو كله |
| 6 | تلات اختيارات ناقصة في تفضيلات القص، وزراير Trim Mode كانت ثابتة على 5 إطارات أيًا كان Large Trim Offset | اتصلح |
| 7 | مفاتيح لوحة لوحدها (نفس المفتاح بمعنى تاني حسب اللوحة) | اتصلح: `ui/PanelKeys.cpp`. الباقي تحت في الاختصارات |
| 8 | Extract Audio، وفك الستيريو لمونو، وقايمة Audio Options كانت فاضية | اتصلح |
| 8ب | Render and Replace والرجوع للأصل | الجاي |
| 9 | عناصر جاهزة: Black Video، وColor Matte، وBars and Tone، وعدّ البداية، وفيديو شفاف | |
| 10 | بحث واستبدال في النص المفرّغ والترجمة | |

## التايم لاين والقص

| الصفحة | السلوك | عندنا |
|---|---|---|
| `work-with-clips-on-the-timeline-using-track-targeting/using-track-targeting-to-control-timeline-edits` | Match Frame من أعلى تراك مستهدف (درس 54 في الكورس بيقول نفس الكلام: المتحدد الأول وبعده أعلى تراك مستهدف) | ≠ ← ✔ اتأكد بـ `edit_replace_relink_snap_match_frame` و`filmdraft2027_keyboard_shortcuts_are_one_table` |
| نفس الصفحة | اللصق على أوطى تراك مستهدف | ✔ اتأكد بـ `Editor::pasteClips` |
| `edit-projects/change-clip-sequence/sync-lock-to-prevent-changes`، `.../track-lock-to-prevent-changes`، `.../edit-track-appearance/exclude-tracks-in-a-sequence` | Shift مع الزر لكل تراكات النوع | ≠ ← ✔ اتأكد بـ `filmdraft_shift_sets_every_track_of_a_kind` |
| `edit-projects/trim-clips/perform-ripple-edits/control-how-sequence-markers-behave-during-ripple-edits` | Extract بيمسح علامات الجزء المقصوص، أيًا كان Ripple Sequence Markers | ≠ ← ✔ اتأكد بـ `edit_extract_takes_the_markers_of_its_range` |
| `rearrange-clips-on-the-timeline/set-clip-order-in-an-adobe-premiere-video` | Ctrl+Alt مع السحب يبدّل الترتيب على التراك ده بس | ؟ (`m_gesture.swap` في `TimelineEdit.cpp`) |
| `edit-projects/change-clip-sequence/navigate-sequences-in-the-timeline/position-playhead-in-the-timeline-panel` | Shift مع سحب رأس التشغيل يلزق في الحواف والعلامات | ✔ اتأكد بـ `Panels.cpp` |
| `edit-projects/change-clip-sequence/snap-clips` | Snap بمفتاح S | ✔ |
| `edit-projects/change-clip-sequence/detect-edit-points-using-scene-edit-detection` | قص، أو سلة subclips، أو علامات | ✔ التلاتة في الشاشة |
| `edit-projects/change-clip-sequence/simplify-a-sequence` | فراغات رأسية، وعلامات باللون، وفك الكاميرات، وإزالة من فيديو أو صوت أو الاتنين | ؟ فك الكاميرات مش ظاهر في الشاشة |
| `edit-projects/trim-clips/asymmetrical-trimming` | قص غير متماثل على كذا تراك | ؟ |
| `about-trim-mode/*` | Trim Mode بصورتين وعدّادين | ✔؛ ؟ مدة ما قبل وما بعد القطع في التشغيل المتكرر |
| `perform-j-k-l-dynamic-trimming-in-trim-mode/jkl-dynamic-trimming` | القص بـ J وK وL | ؟ |
| `trim-preferences/trim-preferences-in-adobe-premiere` | Large Trim Offset، واختيار Roll وRipple بأداة التحديد | ✔ في التفضيلات |
| نفس الصفحة | Shift clips that overlap، وRipple trim adds edits، وتشغيل حسب رأس التشغيل | ○ ← ✔ التلاتة، اتأكد بـ `edit_ripple_trim_moves_or_cuts_what_lies_across_it` و`filmdraft_trim_preferences_do_what_they_say`. الصفحة ما بتقولش إيه اللي يحصل لو الاتنين الأولانيين متعلّمين مع بعض: عندنا القطع بيكسب |
| نفس الصفحة | الزرار الكبير في Trim Mode بيتحرك بعدد الإطارات المكتوب في التفضيلات | ≠ ← ✔ اتأكد بـ `filmdraft_trim_preferences_do_what_they_say` |
| `edit-projects/change-clip-sequence/find-clips-in-a-sequence` | أماكن استخدام الكليب من لوحة المشروع | ؟ |
| `edit-projects/trim-clips/track-trimming-actions-in-the-history-panel` | كل قص خطوة لوحدها في History | ؟ |

## السرعة

| الصفحة | السلوك | عندنا |
|---|---|---|
| `edit-projects/change-clip-speed/speed-duration-command` | سرعة، وعكس، وحفظ الطبقة، وRipple، وتلات طرق للإطارات البينية | ✔ في شاشة Speed/Duration |
| `edit-projects/change-clip-speed/change-clip-speed-and-duration-using-the-rate-stretch-tool` | Rate Stretch بمفتاح R، والنسبة ظاهرة وقت السحب | ✔ الأداة؛ ؟ النسبة |
| `edit-projects/change-clip-speed/change-clip-speed-and-duration-using-time-remapping` | خط السرعة ونقط بـ Ctrl+ضغطة ومقابض انحناء | ✔ (`ui/SpeedLines.cpp`) |
| `edit-projects/change-clip-speed/freeze-a-video-frame-for-the-duration-of-a-clip` | Frame Hold على In أو Out أو رأس التشغيل أو وقت | ✔؛ ؟ Marker 0 |

## الصوت وEssential Sound

| الصفحة | السلوك | عندنا |
|---|---|---|
| `add-audio-effects/adjust-volume-and-levels/adjust-gain-in-audio` | Set وAdjust وNormalize Max وNormalize All، وأعلى قيمة مقاسة | ✔ في شاشة Audio Gain |
| `add-audio-effects/advanced-audio-techniques/assign-multiple-audio-channels` | توزيع قنوات خرج التراك | ✔ للستيريو (REG-335)؛ ○ أزواج 3+4 وما بعدها، لأن الميكس ستيريو |
| `add-audio-effects/basic-audio-editing/extract-audio-from-clips` | Extract Audio لعنصر صوت لوحده في المشروع | ○ ← ✔ اتأكد بـ `edit_sound_items_are_parts_of_the_same_file` و`filmdraft_the_sound_of_a_file_is_taken_apart` |
| `add-audio-effects/advanced-audio-techniques/break-a-stereo-track-into-mono-tracks` | فك الستيريو لكليبات مونو | ○ ← ✔ نفس الاختبارين؛ ○ ملفات 5.1 (ست كليبات)، لأن القراية عندنا بتنزّلها لستيريو |
| `add-audio-effects/basic-audio-editing/synchronize-clips-using-the-synchronize-function` | بالبداية والنهاية والتايم كود والعلامة والصوت | ؟ الاختيارات موجودة، والنتايج ما اتقارنتش |
| `add-audio-effects/basic-audio-editing/merge-clips-in-the-project-panel` | دمج صوت وصورة بنقطة مزامنة | ✔ الشاشة؛ ○ Use Audio Timecode From Clip |
| `add-audio-effects/apply-audio-effects/designate-a-track-effect-as-pre-fade-or-post-fade` | مؤثر التراك قبل الفيدر أو بعده | ○ (قبل وبعد للـ sends بس) |
| `add-audio-effects/apply-audio-effects/channelize-effects` | مؤثر على قناة واحدة | ○ |
| `add-audio-effects/apply-audio-effects/loudness-meter-overview` | مقياس الجهارة كمؤثر على التراك | ○ |
| `add-audio-effects/apply-audio-effects/audio-effects-library/surround-reverb` | Surround Reverb | ○ محتاج ميكس 5.1 |
| `add-audio-effects/apply-audio-effects/remix-audio-in-premiere/*` | Remix بمدة وSegments وVariations وStretch | ✔ (REG-334) |
| `add-audio-effects/adjust-volume-and-levels/automatically-duck-audio` | Duck against أنواع معينة، وحساسية، ومقدار، وتلاشي | ≠ المفتاح كل التراكات التانية، مش نوع بعينه (`docs/KNOWN_LIMITS.md`) |

## الألوان وLumetri

| الصفحة | السلوك | عندنا |
|---|---|---|
| `correct-color/color-correction-fundamentals/basic-color-correction-options`، `.../tone`، `.../white-balance`، `.../input-lut` | التصحيح الأساسي وLUT | ؟ الأقسام موجودة، والحدود ما اتقارنتش |
| `correct-color/add-color-effects/correct-color-using-color-wheels`، `.../correct-color-using-hsl-secondary-controls` | العجلات وHSL Secondary | ؟ |
| `correct-color/add-color-effects/available-lumetri-scopes` | Vectorscope وHistogram وParade وWaveform | ✔ الأنواع؛ ؟ باقي الإعدادات |
| `correct-color/set-up-color-management/*` | إدارة الألوان للسيكونس والملف والتصدير | ○ المحرك Rec. 709 |

## المؤثرات والانتقالات

| الصفحة | السلوك | عندنا |
|---|---|---|
| `add-video-effects/apply-video-transitions/align-and-reposition-transitions/*` | محاذاة الانتقال ومدته ومركزه | ✔ (`ui/TransitionControls.cpp`) |
| `add-video-effects/apply-video-transitions/morph-cut-overview` | Morph Cut | ✔ المؤثر؛ ؟ التحليل في الخلفية |
| `add-video-effects/keyframe-controls/change-the-keyframe-interpolation-method` | Linear وBezier وHold وEase | ✔ الأساسي؛ ؟ Auto وContinuous |
| `add-video-effects/work-with-masks/*` | أقنعة بأنواعها وتتبع | ✔ الأنواع؛ ؟ مفاتيح التعديل |
| `add-video-effects/commonly-used-effects/create-a-black-video`، `.../create-a-color-matte`، `.../create-a-counting-leader`، `.../create-a-transparent-video-clip`، `.../create-color-bars-and-a-1-k-hz-tone` | عناصر جاهزة من New Item | ○ |

## النص والترجمة

| الصفحة | السلوك | عندنا |
|---|---|---|
| `default-keyboard-shortcuts/graphics-and-titles-menu` | مفاتيح المستطيل والبيضاوي وترتيب الطبقات واختيارها | ≠ ← ✔ اتأكد بـ `filmdraft_layers_and_captions_have_their_keys` |
| `default-keyboard-shortcuts/sequence-menu` | تراك ترجمة، وترجمة عند رأس التشغيل، والتنقل بين الترجمات | ○ ← ✔ نفس الاختبار |
| `add-text-and-images/insert-captions/find-and-replace-text-in-transcript` | بحث واستبدال، واحد أو الكل | ○ |
| `add-text-and-images/insert-captions/translate-captions` | ترجمة آلية لتراك جديد | ○ محتاج خدمة أو موديل، وقرار المالك |
| `add-text-and-images/insert-captions/translate-captions/manage-multiple-caption-tracks` | Alt مع العين يعزل تراك ترجمة | ○ |
| `edit-projects/edit-video-using-text-based-editing/detect-and-delete-pauses-in-transcripts` | حذف السكوت وكلمات الحشو | ✔ (Remove Pauses)؛ ؟ نص بعينه |
| `edit-projects/edit-video-using-text-based-editing/remove-all-instances-of-one-speaker-in-transcript` | فصل المتكلمين وحذف كلام واحد | ○ |
| `add-text-and-images/images-and-graphics/check-spelling-using-the-graphics-tab` | تدقيق إملائي | ○ |

## Multi-camera

| الصفحة | السلوك | عندنا |
|---|---|---|
| `edit-projects/set-up-multi-camera-sequences-for-editing/create-a-multi-camera-source-sequence` | المزامنة بـ In أو Out أو التايم كود أو الصوت أو علامة | ≠ ← ✔ اتأكد بـ `filmdraft2027_multicam_lines_up_by_sound_and_is_heard`؛ ○ التايم كود |
| نفس الصفحة | صوت الكاميرا الأولى، أو كله، أو يتبدل مع الصورة؛ وتقديم الصوت بإطارات | ≠ ← ✔ الأولى أو كله؛ ○ يتبدل مع الصورة، وتقديم الصوت |
| نفس الصفحة | أسماء الكاميرات بالعد أو التراك أو الكليب | ✔ |
| نفس الصفحة، وصورة حوار الإنشاء في درس 61 من الكورس | في الحوار نفسه: التايم كود (بتجاهل الساعات أو من غيره)، وتقديم الصوت بإطارات، وإعداد التسلسل، ونقل المصادر لصندوق لوحدهم | ○ الأربعة |
| `edit-projects/set-up-multi-camera-sequences-for-editing/create-and-edit-a-multi-camera-target-sequence` | التبديل بالأرقام وقت التشغيل | ✔ |
| `edit-projects/set-up-multi-camera-sequences-for-editing/change-the-order-of-cameras-in-source-and-program-monitors` | Edit Cameras: ترتيب وإيقاف | ○ |

## التصدير والمعاينة

| الصفحة | السلوك | عندنا |
|---|---|---|
| `render-and-export/export-files/export-a-project-as-an-edl-file`، `.../export-a-project-as-a-final-cut-pro-xml-file` | EDL وXML | ✔ |
| `render-and-export/export-files/export-aaf-files`، `.../export-omf-files-for-pro-tools` | AAF وOMF | ○ |
| `render-and-export/export-files/preset-manager-overview` | بحث ومفضلة وترتيب وحذف للقوالب | ✔ (`COURSE_NOTES.md`، الفصل 2) |
| `render-and-export/render-sequences-for-playback/render-and-replace-media-in-a-sequence`، `.../replace-rendered-clips-with-original-media` | Render and Replace والرجوع للأصل | ○ |
| `render-and-export/render-sequences-for-playback/preview-with-preroll-and-postroll` | تشغيل حوالين رأس التشغيل بمدة من التفضيلات | ✔ Play Around |

## الاختصارات

اتقارنت كل جداول `default-keyboard-shortcuts/*` بجدول `defaultKeys()` في `ui/Shortcuts.cpp`. الباقي بعد إصلاح الدفعة دي:

| الصفحة | المفتاح | عندنا |
|---|---|---|
| `default-keyboard-shortcuts/program-monitor-panel` | `Ctrl+R` للمساطر، و`Ctrl+Shift+;` للـ Snap، و`Ctrl+Alt+Shift+R` لقفل الأدلة، لما Program نشط | ≠ ← ✔ اتأكد بـ `filmdraft_a_panel_has_keys_of_its_own` (المساطر؛ التانيين في نفس الجدول من غير اختبار لوحدهم)، والمفاتيح القديمة شغالة في باقي البرنامج |
| نفس الصفحة | Ctrl مع الأسهم يحرّك الطبقة، ومع Shift بخطوة أكبر | ○ ← ✔ لطبقة الجرافيك المتحددة: بكسل، و5 مع Shift. نفس الاختبار |
| `default-keyboard-shortcuts/project-panel` | حجم المصغرات بـ `Shift+[` و`Shift+]`، والتنقل بالأسهم، وحذف باختيارات | ○ ← ✔ الأسهم وShift معاها وHome وEnd وPage Up/Down و`Shift+O` والحجم. ○ حذف باختيارات (`Ctrl+Delete`)، والتنقل بين خانات الجدول بـ Tab وEnter |
| `default-keyboard-shortcuts/history-panel` | يمين وشمال بين الخطوات | ○ ← ✔ من غير اختبار لوحدهم؛ ○ مسح خطوة |
| `get-started/keyboard-shortcuts/about-keyboard-shortcuts/application-shortcuts-and-panel-shortcuts` | تغيير مفتاح لوحة لوحدها من شاشة الاختصارات | ○ مفاتيح اللوحات ثابتة ومش باينة في الشاشة. المفتاح اللي المستخدم غيّره بنفسه بيكسب في كل اللوحات |
| `default-keyboard-shortcuts/audio-track-mixer-panel` | `Ctrl+Alt+T` و`Ctrl+L` و`Ctrl+Shift+I` | ✔ `Ctrl+L`؛ ○ الاتنين التانيين، لأن الأمرين نفسهم مش عندنا |
| `default-keyboard-shortcuts/timeline-panel` | `Alt+[` و`Alt+]` لمنطقة العمل | ○ مفيش شريط منطقة عمل |
| `default-keyboard-shortcuts/file-menu` | `Alt+Shift+M` للإرسال لطابور التصدير | ○ |

## تصدير بمقاس ثابت (من #179)

DV وXDCAM HD لسه ○. الفرع القديم ما اندمجش. اللي هيعملهم يستخدم `ExportDress.cpp` (المقاس والمعدل و`fit`)، وياخد باله إن DV بـ 720×480 لازم 29.97 وبـ 720×576 لازم 25، وإن بكسله مش مربع.

## اللي لسه ما اتقراش من المرجع

باقي صفحات Lumetri وColor Mode، ومكتبة المؤثرات واحد واحد، وإعدادات التصدير بالتفصيل، والشاشات، ولوحة المشروع. أي بند فيهم مكتوب **؟** لحد ما يتقارن.
