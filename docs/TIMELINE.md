# التايم لاين: الأصل، وشكاوى المستخدمين، واللي عندنا

22 ديسمبر 2026. طلب المالك: ناخد السلوك اللي المونتير متعوّد عليه، ونحوّل مشاكل المستخدمين لمميزات. الحالة هنا عن فرع `filmdraft/workspace` (#278)، ومتجربة على Linux بس.

## اللي بيشتغل

| الخاصية | ملاحظات |
|---|---|
| تحريك، نسخ بـ Alt، تغيير تراك، اختيار بمستطيل | الصورة وصوتها مع بعض، وخطوة تراجع واحدة |
| Trim وRipple وRoll وSlip وSlide وRate Stretch وRazor وTrack Select وHand وZoom | المؤشر بيقول الضغطة هتعمل إيه |
| Ctrl عند الإفلات = إدراج، وCtrl من أول السحب = الفراغ يتقفل، وCtrl+Alt = تبديل مكان | سهم على كل تراك هيتحرك |
| Snap بخط واضح، وShift مع المؤشر الأصفر ينط بين القطعات | |
| التكبير والتمرير (`apps/shared/TimelineView.h`) | ناعمين، بيتقطعوا في نصهم من غير قفزة، واللحظة تحت الماوس ثابتة |
| السحب عند الحافة | يفضل يمشي والإيد ثابتة، وأسرع كل ما تبعد |
| الموجة | من عينات الملف، وبتفضل ظاهرة أثناء السحب |
| السحب | الأصل يفضل مكانه لحد الإفلات، ونسخة شفافة هي اللي بتتحرك |
| Cut وCopy وPaste وPaste Insert | على التراكات المستهدفة، والمؤشر يقف بعد اللي اتلصق. اللصق بيقول لو غطّى حاجة، وبيزوّد تراك لو ناقص |
| Group وUngroup وRename وDelete Track وDelete Tracks | |
| خط الصوت على الكليب | بمقياس قريب من السمع، بيمسك عند 0، وCtrl أدق |
| المفك (إعدادات العرض)، Sync Lock، Shift على زرار الاستهداف، Selection Follows Playhead، Through Edits | |
| شريط الإرشادات تحت اللوحات | بيقول الماوس هيعمل إيه هنا، ونسبة قياس الصوت والمعاينة |
| خطوة تراجع واحدة لأي سحبة أو أمر | `qd_history_group` |

## شكاوى مستخدمي Premiere، وموقفنا

| الشكوى | المصدر | عندنا |
|---|---|---|
| السحب أو اللصق يمسح كليبات بره الشاشة | [طلب](https://community.adobe.com/t5/premiere-pro-ideas/visual-cues-in-timeline-to-avoid-overwriting-out-of-visual-bounds-media-by-mistake/idi-p/13605886) | **اتعمل للسحب:** اللي هيتغطى يتلوّن، وعدّاد باللي بره الشاشة، واللصق بيقول نفس الكلام |
| الموجة تختفي أثناء السحب | [Creative COW](https://creativecow.net/forums/thread/live-waveform-drawing-during-drag-on-premiere-timeline/) | **اتعمل** |
| الموجة تختفي أو تتأخر | [بلاغ](https://community.adobe.com/bug-reports-728/adobe-premiere-pro-2026-audio-waveform-generation-after-importing-clips-into-the-timeline-is-extremely-slow-1625444) | بتترسم أول بأول وتتحفظ. السرعة على ملفات كبيرة لسه ما اتقاستش |
| Ripple لتراك واحد من غير ما الباقي يتحرك | [طلبات](https://community.adobe.com/feature-requests-730/index34.html) | ناقص: مفتاح مع الـ Ripple |
| وضع مغناطيسي اختياري يقفل الفراغات | [طلب](https://community.adobe.com/feature-requests-730/optional-magnetic-timeline-mode-ripple-edit-snap-behavior-similar-to-final-cut-pro-and-capcut-1643873) | ناقص. قفل الفراغ جاهز في المحرك (`qd_clips_place_how`) |
| تشغيل وإيقاف استهداف كل التراكات مرة واحدة | [طلب](https://community.adobe.com/feature-requests-730/add-global-controls-for-track-targeting-1555732) | **اتعمل:** Shift مع الضغط |
| قفل كليب في زمنه من غير قفل التراك | [طلب](https://community.adobe.com/t5/premiere-pro-discussions/lock-in-time/m-p/11113213) | ناقص |
| إخفاء تراكات مش محتاجها دلوقتي | [طلب](https://community.adobe.com/feature-requests-730/timeline-views-1548039) | ناقص |
| اختيار الـ Snap يمسك في إيه (مدة الكليب عليه **اتعملت**) | [طلبات](https://community.adobe.com/feature-requests-730/index34.html) | ناقص |
| الكيفريمات تتبع بداية الكليب أو نهايته | [طلبات](https://community.adobe.com/feature-requests-730/index34.html) | ناقص |

## مراجعة فيديو المالك لـ Premiere 2025 (22 ديسمبر، 4:13)

عيوب ظهرت في الفيديو نفسه، وهي فرص لينا: الصور المصغّرة بتختفي وقت تغيير ارتفاع التراك، والموجة بتختفي لحظة التكبير، وصفحة Export بتعرض "Media pending" قبل المعاينة، ولوحة Lumetri Scopes بتفضل عارضة محتوى Effect Controls ثواني بعد الضغط عليها.

لسه ناقص من اللي في الفيديو:

- شاشة البرنامج وقت السحب تعرض أول وآخر كادر هيتغطى، وعليهم الوقت.
- شريط تكبير وعلامات زمن تحت الشاشتين.
- أداة القص تبان ممنوعة على مكان فاضي.
- في Properties: Fill وFit وCrop وAdjust speed.
- في الألوان: معاينة الـ Look بسهمين، ومفتاح لكل قسم، ومقياس HDR للسكوبات.
- صفحة Export: الأقسام المطوية بمفاتيحها، وملخص الدخل والخرج والحجم.

## زي التسجيل بالظبط (25 ديسمبر)

الأرقام في نص علامتها وعشر خطوات بين كل رقمين، وكل التراكات مفتوحة بنفس الارتفاع باسمها وكيفريماتها (والارتفاع محفوظ)، وصف Mix تحت
الصوت، وتبويب لكل سيكونس مفتوح بلونه وبيترجع له زي ما اتساب، والصورة وصوتها بلون واحد، و`[V]` في الاسم، ومربع التلاشي على المختار، وA1
وA2 وA3 كلهم هدف في سيكونس جديد. الألوان وأسماؤها من Preferences > Labels (`kLabels` بيتكتب من `applyLabels`).

## ناقص من الأصل

- Synchronize، وسحب سيكونس جوه سيكونس، والترجمة كتراكات، والتسجيل من الميكروفون (أزرارهم واقفة وبتقول السبب).
- علامات الكليب، والفريمات المكررة.
- Frame Hold، وScene Edit Detection، وSimplify Sequence، وتنبيه خروج الصوت عن الصورة.

## الترتيب

1. تمرير وارتفاع منفصل للفيديو والصوت، والكادرين وقت السحب، وشريط التكبير تحت الشاشتين.
2. Fade والانتقالات باليد، والكيفريمات على خط الصوت والشفافية.
3. Ripple لتراك واحد، والوضع المغناطيسي، وقفل الكليب في زمنه.
4. إخفاء التراكات.

## The panels, measured against the reference video (22 December 2026)

Every size below was read in pixels from the owner's recording and is taken from `md_tokens.json` when the program
starts (`Style.h`, `S::take`); a test keeps the program's own numbers and the file's the same.

| What | Size | Token |
|---|---|---|
| between two panels | 4 | `spacing-75` |
| round all the panels | 2 | `spacing-50` |
| a tool, a timeline button, a transport button | 24, 8 apart | `base-height-s`, `spacing-100` |
| either side of the tools, start of a row | 12 | `spacing-200` |
| either side of a monitor's picture | 20 | `spacing-350` |
| a track | 40 | `base-height-l` |

- Monitors: a ruler of the time shown, a bar under it that looks closer, buttons on one or two lines with the rest
  behind arrows, safe margins over the picture.
- Project: where this is, search and count, the items in their own frame with name, length and what they hold, sorting.
- Properties: rows of 32; numbers are pulled or typed; a diamond adds and removes a keyframe; Fill, Fit, Crop, speed.
- Not built, and shown disabled with the reason: rulers and guides, freeform view, search bins, automate to sequence.
