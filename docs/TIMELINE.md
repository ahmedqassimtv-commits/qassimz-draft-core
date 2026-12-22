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

## شكاوى مستخدمي Premiere، وموقفنا

| الشكوى | المصدر | عندنا |
|---|---|---|
| السحب أو اللصق يمسح كليبات بره الشاشة | [طلب](https://community.adobe.com/t5/premiere-pro-ideas/visual-cues-in-timeline-to-avoid-overwriting-out-of-visual-bounds-media-by-mistake/idi-p/13605886) | **اتعمل للسحب:** اللي هيتغطى يتلوّن، وعدّاد باللي بره الشاشة. اللصق نفسه لسه ناقص |
| الموجة تختفي أثناء السحب | [Creative COW](https://creativecow.net/forums/thread/live-waveform-drawing-during-drag-on-premiere-timeline/) | **اتعمل** |
| الموجة تختفي أو تتأخر | [بلاغ](https://community.adobe.com/bug-reports-728/adobe-premiere-pro-2026-audio-waveform-generation-after-importing-clips-into-the-timeline-is-extremely-slow-1625444) | بتترسم أول بأول وتتحفظ. السرعة على ملفات كبيرة لسه ما اتقاستش |
| Ripple لتراك واحد من غير ما الباقي يتحرك | [طلبات](https://community.adobe.com/feature-requests-730/index34.html) | ناقص: مفتاح مع الـ Ripple |
| وضع مغناطيسي اختياري يقفل الفراغات | [طلب](https://community.adobe.com/feature-requests-730/optional-magnetic-timeline-mode-ripple-edit-snap-behavior-similar-to-final-cut-pro-and-capcut-1643873) | ناقص. قفل الفراغ جاهز في المحرك (`qd_clips_place_how`) |
| تشغيل وإيقاف استهداف كل التراكات مرة واحدة | [طلب](https://community.adobe.com/feature-requests-730/add-global-controls-for-track-targeting-1555732) | ناقص |
| قفل كليب في زمنه من غير قفل التراك | [طلب](https://community.adobe.com/t5/premiere-pro-discussions/lock-in-time/m-p/11113213) | ناقص |
| إخفاء تراكات مش محتاجها دلوقتي | [طلب](https://community.adobe.com/feature-requests-730/timeline-views-1548039) | ناقص |
| اختيار الـ Snap يمسك في إيه، ومدة الكليب عليه | [طلبات](https://community.adobe.com/feature-requests-730/index34.html) | ناقص |
| الكيفريمات تتبع بداية الكليب أو نهايته | [طلبات](https://community.adobe.com/feature-requests-730/index34.html) | ناقص |

## ناقص من الأصل

- Cut وPaste وPaste Insert، وGroup، وRename للكليب، وحذف التراكات، وSynchronize.
- أزرار مرسومة ومش شغالة: Nest، والمفك (إعدادات العرض)، والترجمة، وSync Lock، والميكروفون.
- خط الصوت والشفافية على الكليب، وFade من طرفه، والانتقالات باليد، وعلامات الكليب، وThrough Edits، والفريمات المكررة.
- كذا تايم لاين مفتوح بتبويبات أو فوق بعض، وFrame Hold، وScene Edit Detection، وSimplify Sequence.
- Selection Follows Playhead، وتنبيه خروج الصوت عن الصورة، وترتيب ارتفاعات التراكات محفوظ.

## الترتيب

1. الأزرار الميتة وCut/Paste وحذف التراكات وGroup.
2. خط الصوت والشفافية وFade والانتقالات باليد.
3. Ripple لتراك واحد، والوضع المغناطيسي، وقفل الكليب في زمنه، واستهداف الكل.
4. إعدادات العرض وإخفاء التراكات والتايم لاينات المتعددة.
