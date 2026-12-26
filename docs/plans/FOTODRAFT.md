# خطة FotoDraft 2027: للوكيل اللي هيكمّله لوحده

كُتبت 25 ديسمبر 2026 بطلب المالك. الهدف: تدخل، تقرا الملف ده، وتشتغل لحد ما FotoDraft يخلص، من غير ما تحتاج حد يشرحلك.

الحالة والأرقام هنا متراجعة من الكود نفسه يوم الكتابة، والبرنامج اترسم واتقاس. لو وثيقة أقدم (`ROADMAP.md`، `WORKPLAN.md`، `ORCHESTRATION.md`، `ONE_ENGINE.md`) قالت غير كده عن FotoDraft، الملف ده هو اللي يمشي. و`AGENTS.md` فوق الكل.

---

## 1. ابدأ من هنا

**1. اقرا بالترتيب:** `AGENTS.md`، بعده `.claude/skills/draft-core-playbook/SKILL.md` (إزاي بنشتغل والفخاخ)، بعده الملف ده، بعده `docs/DRAFTUI_NEW_APP.md`. الباقي لما تحتاجه.

**2. خد الفرع الصح:**
```bash
git fetch origin
git switch -c foto/<اسم-المرحلة> origin/foto/start
```
`foto/start` فيه الخطة والأدوات، ومبني على `ui/motion` اللي فيه آخر DraftUI. ما تبدأش من `main`: لسه ما وصلوش آخر DraftUI. السلسلة المفتوحة: #306 ← #307 ← #308 ← #309 (`ui/motion`). كل PR ليك قاعدته الفرع اللي طالع منه، ولما السلسلة تندمج في `main` حوّل القاعدة لـ `main`.

**3. ابني واختبر (Linux):** قائمة المكتبات في `.github/workflows/ci.yml`، وظيفة `linux`. وللصور زوّد `libpango1.0-dev librsvg2-dev libgdk-pixbuf-2.0-dev`.
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DQD_DEVELOPMENT_GPL_ENCODERS=ON -DQD_UI_PICTURES=ON
cmake --build build --target qd-tests foto-ui-pictures foto-bench
./build/qd-tests photo          # المحرك
./build/qd-tests fotodraft      # الواجهة
```
الاختبارات كلها فيها فشلين معروفين لو موديل الكلام مش موجود (`test_transcribe.cpp`)، ومالهمش علاقة بيك.

**4. بص وقيس:**
```bash
F=build/apps/fotodraft-2027
$F/foto-ui-pictures /tmp/edit.png 1440 900 1 apps/fotodraft-2027/pictures.json edit
$F/foto-bench 4000 3000 3 /tmp
```
المشاهد الجاهزة في `pictures.json`: `start`، `edit`، `menu`، `transform`، `dialog`، `dock`، `opening`، `about`، `style`، `job`. ضيف مشهد لكل شاشة جديدة: نفس الملف بيتصوّر على Windows في CI.

**5. على Windows:** `.github/workflows/fotodraft.yml` بيبني البرنامج ويشغّله ويصوّره، وبيطلّع ملف اسمه `FotoDraft2027-windows`: البرنامج كامل، يتفك ويتشغّل. ده اللي المالك بيجرّب منه.

---

## 2. تقسيم الشغل بين الوكيلين

فيه وكيل تاني شغال على FilmDraft Pro والمحرك في نفس الوقت. الجدول ده بيمنع إننا نخبط في بعض.

| المكان | مين |
|---|---|
| `apps/fotodraft-2027/`، `engine/{include/qd,src}/photo/`، `engine/src/interop/Psd*`، `sdk/include/qassimz/draft_photo.h`، `sdk/src/photo_*`، `web/`، `tests/test_photo*`، `tests/test_fotodraft*`، `fuzz/fuzz_psd*` و`fuzz_ftd*`، `tools/fotodraft/`، `.github/workflows/fotodraft.yml` و`web-module.yml`، `docs/plans/FOTODRAFT*` | **انت** |
| `apps/filmdraft-2027/`، `engine/` في الوسائط والتشغيل والرندر والتايم لاين والصوت والسكوبات والمشروع، `sdk/include/qassimz/draft.h` و`sdk/src/draft_api.cpp`، `ci.yml` | **وكيل FilmDraft** |
| `draftui/`، `apps/shared/`، `engine/` في اللون والنص والصور (`image`) والمؤثرات والـ GPU، `CMakeLists.txt` الرئيسي، `vcpkg.json` | **مشترك** |

**قواعد المشترك:**
- شوف الـ PRs المفتوحة الأول. لو الملف في واحد منهم، ما تلمسهوش: استنى، أو حط الجديد في ملف جديد.
- زوّد، ما تغيّرش. قيمة افتراضية جديدة لازم تسيب FilmDraft زي ما هو بالبكسل.
- كل تعديل مشترك في PR صغير لوحده، قبل الشغل اللي محتاجه.
- قبل أي ملف مشترك: اقرا تعليقات الـ PRs المفتوحة، واكتب الأول على الـ PR بتاعك إنك هتلمسه.
- كل وكيل بيدمج PRs بتاعته. الدمج بيمسح الفرع، والـ CI بتاع اللي مبني فوقه بيقع لو لسه شغال: استنى اللي فوق يخلص.
- الاتفاق على DraftUI (#340، 26 ديسمبر 2026): `Widgets` و`Painter` و`Opening` و`StartWindow` و`StartProgress` عندك. تمرير القوايم والنوافذ (مكانها وسحبها وقفلها) عند وكيل FilmDraft، وتوصيلهم في FotoDraft عليك لما يوصلوا `main`.

**أرقام وأسامي محجوزة:**
- قيود REG: ليك من **REG-400 لـ REG-499**. وكيل FilmDraft بيكمّل من 329. لو تعارض ظهر في `ENGINE_CHANGE_REGISTER.md` وقت الدمج، خلّي صفوف الجهتين.
- الغلطات: `docs/mistakes.d/<التاريخ>-<رقم>-foto.md`.
- الفروع: `foto/...`.
- `.github/expected_counts.json`: `main` بس اللي بيكتبه.

**الـ CI مشترك وبطيء:** ارفع لما الجزء يخلص، مش كل شوية. الرفع بيلغي التشغيل اللي قبله على نفس الفرع.

**جهاز المالك:** المجلد `C:\ExtraSpace\QassimzDraft` والمراقب اللي فيه بتوع FilmDraft. ما تغيّرش فيهم حاجة. التجربة من ملف `FotoDraft2027-windows` في مجلد لوحده، وقول للمالك قبل ما تفتح أو تقفل برنامج عنده.

**الدمج:** واحد في المرة على `main` من الوكيلين مع بعض، على CI أخضر لنفس الـ head، وتجربة المالك على Windows، وبكلمته.

---

## 3. المالك عايز إيه

- **تجربة Photoshop نفسها، مش شكله بس:** مكان الأمر، نتيجته، الاختصار، شكل المؤشر، السحب، السرعة. اللي جاي من Photoshop ما يتعلمش حاجة جديدة.
- **كل حاجة شغالة.** مفيش زرار مستني حاجة، ومفيش حاجة مزيفة أو شكل ثابت مكان حساب. لحد ما الحاجة تشتغل، تفضل ظاهرة ومعطّلة وبتقول السبب.
- **السرعة أهم حاجة.** مفيش كلام عن السرعة من غير رقم قبل ورقم بعد على نفس الجهاز.
- **قبل ما تبني جزء، ابحث:** Photoshop بيعمله إزاي من المصدر الرسمي، والمستخدمين بيشتكوا من إيه فيه. وحوّل الشكوى لميزة عندنا.
- **التصميم المعتمد يفضل:** `design/effectdraft-suite-2027/assets/app-screens/fotodraft.jpg` والأيقونات اللي في `apps/fotodraft-2027/icons`. الأساس Spectrum من خلال DraftUI، بخطّنا وألواننا.
- **التفاصيل الصغيرة:** مفيش عنصر لازق في عنصر، المسافات والأركان محسوبة، ومظبوط من 1024×640 لحد 8K.
- **الكل لكل البرامج:** اللي ينفع برنامجين يتكتب في `draftui/` أو `engine/`.
- **ممنوع:** كود أو أيقونات أو أسامي أو شعارات من Adobe. وكود الـ GPL تاخد منه الفكرة بس. ومفيش خدمة بفلوس. وملفات خط «ثمانية» ما تدخلش الريبو.
- **قراره هو:** الأسامي، أي حاجة ليها تكلفة، رخصة موديل أو مكتبة فيها شك، والنشر.
- **الرد عليه:** عامية مصرية، مختصر: اتعمل إيه، واتثبت بإيه، وإيه اللي ما اتثبتش. من غير تقديرات بأيام. وآخر سطر: أنهي مهارة استخدمتها وفادت في إيه.

---

## 4. اللي موجود دلوقتي

البرنامج شغال على Windows. القايمة دي من الكود والاختبارات، فما تبنيش حاجة منها تاني.

| القسم | موجود |
|---|---|
| المستند | مربعات 256×256 مشتركة، تراجع بيحتفظ باللي اتغير بس، أوامر بالاسم وقيم JSON (`Commands.h`)، 28 طريقة دمج |
| الطبقات | بكسلات، مجموعات، ضبط، نص، أشكال، ماسك بكثافة، قص، Fill، محاذاة، ترتيب، دمج |
| الأدوات | 24 أداة من 26: تحريك، تحديدات، لاسو، عصا، قص، قطّارة، فرشة بضغط القلم، ختم، ممحاة، تدرّج، دلو، Blur وSharpen وDodge وBurn وSponge، نص، أشكال، يد، تكبير |
| الضبط | 16 نوع: Brightness وLevels وCurves وExposure وVibrance وHue بالستة ألوان وColor Balance بالضلال والنور وBlack & White وPhoto Filter وChannel Mixer وColor Lookup وSelective Color وInvert وPosterize وThreshold وGradient Map |
| Layer Style | 10 تأثيرات وصفحة Blending Options (Blend If وKnockout والقنوات)، بتتنقل في PSD |
| المقارنة بـ Photoshop | `tools/fotodraft/match.py` على ملفات PSD، و`make_reference.py` للفلاتر. الأرقام في [FOTODRAFT_PARITY.md](FOTODRAFT_PARITY.md) |
| الملفات | `.ftd`، PSD وPSB، PNG وJPEG وWebP وTIFF |
| الواجهة | لوحات بتتنقل وتتقفل، نافذة Layer Style، مشاهد تصوير، شاشة افتتاح |
| الويب | نفس المحرك WebAssembly (`web/`)، ونتيجته بتتقارن بالكمبيوتر بايت ببايت |

**قرار قديم لاغي:** نقل الفرش من ريبو `fotodraft` القديم (`ps_engine`). الفرش اللي في المحرك هنا أكمل منها. القديم للقراية بس.

### المعطّل النهارده بالاسم

- **الأدوات (2):** Quick Selection، Spot Healing Brush.
- **File:** Print. **Edit:** Stroke، Content-Aware Fill. **Image:** Mode، Trim.
- **Type:** خطوط Draft Fonts، OpenType، Warp Text، Convert to Shape. **Select:** Subject، Select and Mask.
- **Filter:** Filter Gallery، Camera Raw، Liquify، Motion Blur، Distort، Noise، Pixelate، Smart Sharpen، Stylize.
- **View:** Snap، Guides. **Plugins:** Browse Plugins.
- **لوحات:** Gradients، Channels، Paths. **أزرار:** Quick Mask، ربط الطبقات، Share، Generative Fill، Remove background، Select subject.

الأوامر المكتوب عليها `later` في `apps/fotodraft-2027/interface.json`. الملف ده بتقراه صفحة الويب كمان، والمحرك واحد: أي أمر جديد يشتغل في الاتنين، أو يقول السبب في اللي مش قادر.

### ناقص ومش باين في القوايم

- 8-بت بس. ملف 16-بت بيتفتح 8-بت مع تنبيه.
- مفيش Preferences، ولا حفظ تلقائي واسترجاع، ولا محرر اختصارات، ولا مثبّت، ولا تسجيل دخول.
- النصوص العربي موجودة في `interface.json`، بس برنامج الكمبيوتر ما بيختارهاش ومفيش قلب للاتجاه.
- الفتح والحفظ على خيط الواجهة، فالنافذة بتقف لحد ما يخلصوا.
- الرسم على المعالج بس (اتحل: كارت الشاشة بقى بيشيل التقيل).
- من PSD بينزل لبكسلات أو بيضيع بتنبيه: Smart Objects، النص، الأشكال، الماسك المتجه، الباترن، كنتور التأثيرات، وجزء من طبقات الضبط.

### القياس الأول

جهاز بناء بمعالجين ومن غير كارت شاشة، `foto-bench`. للمقارنة بنفسه بس، مش حكم على جهاز المالك (i5-6500، RX 580، 16 جيجا، شاشة 1600×900).

| الحاجة | 12 ميجابكسل، 3 طبقات | 1920×1080، 3 طبقات |
|---|---|---|
| أول رسمة للصورة كلها | 280 ms | 113 ms |
| خطوة فرشة 300 بكسل مع الرسم: الوسط / أسوأ واحدة | 50 / 83 ms | 48 / 75 ms |
| Gaussian Blur 20 | 3332 ms | 392 ms |
| حفظ PSD | 2620 ms | 520 ms |
| أعلى ذاكرة وقت الحفظ | **1756 MB** (والمستند نفسه حوالي 300) | 346 MB |

وملف 48 ميجابكسل بخمس طبقات وقّع البرنامج من الذاكرة على جهاز بـ 7 جيجا: الخطوة كانت حفظ PSD.

### بعد أول شغل في المرحلة 1

نفس الجهاز ونفس الملف (12 ميجابكسل، 3 طبقات)، والقياسين يوم 25 ديسمبر:

| الحاجة | قبل | بعد |
|---|---|---|
| خطوة فرشة 300 بكسل مع الرسم: الوسط / 95% | 38.6 / 42.0 ms | 4.0 / 4.8 ms |
| خطوة فرشة 1000 بكسل: 95% | 86.9 ms | 43.8 ms |
| إعادة رسم الصورة عند 100% | 28 ms | 2 ms |
| حفظ PSD | 2366 ms | 520 ms |
| فتح PSD | 1124 ms | 186 ms |
| أعلى ذاكرة وقت الحفظ | 1756 MB | 675 MB |
| 48 ميجابكسل بخمس طبقات: حفظ PSD | الذاكرة خلصت | 2961 ms |

---

## 5. الشغل بالترتيب

الترتيب مقصود: اللي بيغيّر أساس المحرك قبل اللي بيتبني عليه، وإلا كل فلتر وأداة هيتكتبوا مرتين. كل مرحلة فرع وPR، ولو كبيرة قسّمها. المرحلة ما تتقفلش غير بشروط القسم 6.

### المرحلة 0: الجرد
- [x] ملف `docs/plans/FOTODRAFT_PARITY.md`: كل أمر وأداة ولوحة في Photoshop من المصدر الرسمي، قصاده: شغال، أو جزئي وناقص إيه، أو ناقص، أو مش عندنا وليه. ده اللي هيتراجع عليه الإنجاز.
- [ ] `foto-bench` على جهاز المالك، والأرقام تتكتب في نفس الملف.

### المرحلة 1: السرعة والذاكرة
- [ ] الفتح والحفظ والتصدير والفلاتر التقيلة بره خيط الواجهة، بتقدّم وإلغاء.
- [x] كتابة PSD وقرايته بالمربعات مش بنسخة كاملة لكل طبقة.
- [ ] ملف 48 ميجابكسل بخمس طبقات يتفتح ويتعدّل ويتحفظ (اتعمل لـ PSD في حدود 7 جيجا). ولو الذاكرة ما كفتش، المربعات القديمة تنزل على القرص (لسه).
- [x] الفرشة ما ترسمش غير اللي اتغير.
- [x] الرسم على كارت الشاشة مع مسار معالج بنفس النتيجة (`engine/photo/Card`): تجميع الطبقات للنافذة بكل أوضاع الدمج والتأثيرات والضبط، وفلاتر Gaussian وHigh Pass وBox وMotion وRadial وSurface وSmart وColor Halftone. الحفظ والتصدير من المعالج دايماً. الأرقام على كارت حقيقي لسه: `foto-bench` بيقيس المعالج وبعده الكارت.
- [x] صورة تتحط على طبقة موجودة: بالسحب على صفها أو من File > Place on Layer، تتقص على شكلها، وبخطوة تراجع واحدة (طلب المالك 25 ديسمبر).
- **الهدف على جهاز المالك:** خطوة الفرشة والتحريك والتكبير تحت 16 ms في 95% من المرات على ملف 12 ميجابكسل، ومفيش عملية توقف النافذة أكتر من 100 ms.

### المرحلة 2: العمق والألوان
- [ ] 16-بت و32-بت في `Raster` والدمج والفرش والضبط والملفات. نتيجة الـ 8-بت ما تتغيرش ولا بايت.
- [ ] Image > Mode: RGB وGrayscale وCMYK وLab وIndexed، وAssign وConvert to Profile وProof Colors. المحرك فيه Little CMS و`engine/color`: استخدمهم.

### المرحلة 3: الواجهة على DraftUI
- [x] `Look` اتشال (طلب المالك 25 ديسمبر: الاعتماد على DraftUI بالكامل). الألوان من `BoardColors` و`ControlInk` عن طريق `ThemeTokens::boardColors`، والمقاسات من `Layout.h` و`Component.h`، والحركة من `Motion.h` و`Flow`، والقوايم من `Menu.h`. واختبار `fotodraft_is_drawn_with_the_tokens_of_draftui` بيقع لو لون اتكتب بالإيد في الواجهة.
- [x] الثيمات (Dark وDarkest وLight) ولون التمييز (أزرق وكهرماني) من Window > Appearance، وبيوصلوا للقوايم والنوافذ والتلميحات.
- [ ] الثيم في شريط عنوان Windows وشاشة الافتتاح.
- [ ] العربي كامل بقلب الاتجاه. الصورة والمساطر ما يتقلبوش.
- [ ] Preferences بترتيب Photoshop، ومحرر اختصارات، ومساحات عمل، وحفظ تلقائي واسترجاع بعد وقوع.
- [ ] مؤشرات الأدوات: دايرة الفرشة بمقاسها ونعومتها الحقيقيين، ومؤشر لكل أداة.
- [ ] السحب بالإيد للوحات والتابات والطبقات. وكيل FilmDraft شغال على سحب اللوحات دلوقتي: خد اللي يطلع منه، ما تكتبش واحد تاني.
- [ ] مجموعة الأدوات تفتح بالوقوف عليها، ومقارنة قبل وبعد (`docs/reference/adobe-2027.md`).

### المرحلة 4: التحديد والماسك والقنوات والمسارات
- [ ] Quick Selection وObject Selection. ابص على `engine/src/effects/ObjectSelect.cpp` قبل ما تكتب جديد.
- [ ] Select and Mask بصقل الشعر، وColor Range، وQuick Mask، وحفظ وتحميل التحديد.
- [ ] لوحة Channels بقنوات ألفا، ولوحة Paths، وأدوات القلم، والماسك المتجه، ونعومة الماسك.
- [ ] Guides وGrid وSnap وSmart Guides، وربط الطبقات، وTrim، وStroke.

### المرحلة 5: الترميم والفرش
- [ ] Spot Healing، Healing Brush، Patch، Remove، Red Eye.
- [ ] Content-Aware Fill وMove وScale. راجع براءات الخوارزمية قبل ما تختارها، واكتب نتيجة المراجعة في الـ PR.
- [ ] محرك فرش كامل: شكل رأس الفرشة، Shape Dynamics، Scattering، Texture، Dual Brush، Smoothing، Mixer Brush، ولوحة Brushes ومجموعاتها.

### المرحلة 6: الفلاتر والضبط
- [ ] الضبط الناقص: Channel Mixer، Color Lookup (`.cube`)، Selective Color، Shadows/Highlights، HDR Toning، Match Color، Replace Color، Hue/Saturation لكل لون، Color Balance بمستوياته التلاتة.
- [ ] الفلاتر المعطّلة كلها: Blur وBlur Gallery، Distort، Noise، Pixelate، Render، Sharpen، Stylize، Filter Gallery.
- [x] Camera Raw كفلتر (طلب المالك 26 ديسمبر، له أولوية). الناقص جواه مكتوب في الجرد.
- [x] Liquify، من غير الوشوش.
- [x] Lens Correction، من غير ملفات العدسات.
- [ ] Perspective Warp، Puppet Warp.
- [ ] نافذة فلتر بمعاينة قبل وبعد، وSmart Filters (اتعملت).
- المحرك فيه مؤثرات صورة لـ FilmDraft بمسار معالج وكارت (`engine/src/effects/PictureEffects.cpp`). استخدم الحساب، بس FotoDraft بيدمج بلون المستند مش بالضوء الخطي: قارن قبل ما تعتمد.

### المرحلة 7: النص والأشكال وSmart Objects
- [ ] لوحتين Character وParagraph، نص على مسار وجوه شكل، OpenType، Warp Text، Convert to Shape. والعربي كامل: كشيدة، أشكال بديلة، تشكيل.
- [ ] الأشكال: عمليات بوليانية، مضلع ونجمة وشكل مخصص، تعديل النقط، وتدرّج وباترن في الملء والإطار.
- [x] Smart Objects مدمجة، وتعديل المحتوى، والتحويل من غير فقد، والفلاتر الذكية.
- [ ] Smart Objects مربوطة بملف. وArtboards وLayer Comps وFrame.
- [ ] Pattern Overlay، وكنتور التأثيرات وخامتها، وعدة نسخ من نفس التأثير.

### المرحلة 8: الملفات
- [ ] PSD وPSB من غير خسارة رايح جاي: 16 و32-بت، نص وأشكال قابلين للتعديل، Smart Objects، كل طبقات الضبط، كثافة الماسك، القنوات، المسارات، الدلائل. وأي حاجة ما نعرفهاش تتحفظ زي ما هي وترجع في الملف.
- [ ] `.abr` و`.asl` و`.grd` و`.pat` و`.atn` و`.aco` و`.ase` استيراد، وصيغنا من `docs/FILE_TYPES.md`: `.ftb` و`.ftaction` و`.ftbrush` و`.ftstyle` و`.ftgrad` و`.ftpat`.
- [ ] RAW الكاميرات، HEIC، AVIF، EXR، GIF، BMP، SVG، PDF. رخصة كل مكتبة تتكتب في الـ PR.
- [ ] Export As بمقاسات ومعاينة وحجم الملف، وتصدير الطبقات، والبيانات الوصفية (EXIF وXMP وIPTC).
- [ ] كل قارئ ملفات جديد معاه هدف fuzz.

### المرحلة 9: الأتمتة والتكامل
- [x] بلاجنز Photoshop (طلب المالك 26 ديسمبر؛ الحدود مكتوبة في `docs/FORMATS_AND_PLUGINS.md`): تشغيل فلاتر `.8bf` في عملية منفصلة، زي ما `engine/src/plugins/Aex.cpp` بيشغّل `.aex`. البلاجن اللي يقع ما يوقّعش البرنامج. المرجع المكتوب: `AdobeDocs/photoshop-cpp-sdk-docs` (توثيق بس، Apache-2.0) و`sonictk.github.io/ps_cpp_recipes`. نكتب التعريفات بإيدنا من التوثيق، ولا سطر من الـ SDK نفسه.
- [ ] Actions تسجيل وتشغيل، وBatch، وImage Processor، وPhotomerge، وHDR Merge. الأوامر بالاسم موجودة، فالتسجيل قايمة منها.
- [ ] الطباعة، الحافظة بالطبقات، والسحب من البرامج التانية وليها.
- [ ] Draft Link: فتح طبقة من FilmDraft في FotoDraft ورجوعها. الاتفاق على الواجهة مع وكيل FilmDraft قبل الكود.
- [ ] تسجيل الدخول المشترك (`docs/ACCOUNT_API.md`، وFilmDraft شغال بيه)، والإضافات، والمثبّت، وأيقونات الملفات في Windows.

### المرحلة 10: الذكاء على الجهاز
- [ ] Select Subject، Remove Background، Sky، تكبير الصورة، تقليل التشويش، على جهاز المستخدم.
- [ ] رخصة كل موديل وأوزانه لازم تسمح بالاستخدام التجاري، وتتكتب في الـ PR. لو فيها شك، اسأل المالك.
- [ ] Generative Fill: لحد ما يبقى فيه طريقة من غير خدمة بفلوس، الزرار يفضل معطّل ويقول السبب الحقيقي.

### المرحلة 11: القفل
- [ ] 10 شغلانات حقيقية كاملة من الأول للآخر، منها: ترميم صورة قديمة، بوستر عربي، قص منتج، دمج صور، تجهيز طباعة CMYK، وفتح وتعديل وحفظ PSD كبير. كل واحدة سكريبت في `pictures.json` ونتيجتها متراجعة بالعين.
- [ ] صفر `later` في `interface.json`، أو سبب المالك وافق عليه.
- [ ] الجرد كله مقفول، والمالك جرّب بنفسه.

**بعد FotoDraft:** أقرب برنامج DrawDraft، لأن الفرش والطبقات والملفات هي نفسها. ما تبدأش فيه ولا في غيره قبل ما المالك يقول.

---

## 6. الجزء يخلص إمتى

1. اتقارن بـ Photoshop من مصدر رسمي، والمصدر مكتوب في الـ PR.
2. اختبار للمحرك واختبار للواجهة بالماوس والكيبورد. واختبار التراجع: خطوة واحدة، وبترجع نفس الصورة.
3. صورة اتبص عليها بعينك: كبير وصغير، غامق وفاتح، إنجليزي وعربي (الثيم والعربي بعد المرحلة 3).
4. رقم قبل وبعد من `foto-bench` لأي حاجة بتلمس الرسم أو الملفات.
5. `qd-tests` كله، `ctest --test-dir build/qcore`، والبوابات:
   ```bash
   python3 tools/ci/check_includes.py; python3 tools/ci/check_register_ids.py
   python3 tools/ci/check_encoder_boundary.py; python3 tools/ci/check_conflict_markers.py
   python3 tools/ci/mistakes.py --check-fragments
   ```
6. لو لمست `engine/src/photo`: `python3 web/build.py --native && node web/test.mjs`.
7. الـ PR فيه: اتغير إيه، اتثبت بإيه، وما اتثبتش إيه.
8. `FOTODRAFT_PARITY.md` متحدّث، والمربع في الملف ده متعلّم.

## 7. فخاخ تخص FotoDraft

- **الرسم ما يطلبش رسم تاني.** حصلت قبل كده وخلّت البرنامج يرسم من غير توقف. لو فيه حاجة بتتحرك، اطلبها من الحركة.
- **COM لازم يفضل شغال طول ما الـ Canvas موجود** في اختبارات Windows، وإلا بتقع عند القفل.
- **رؤوس C++ الناقصة** بتعدّي على GCC وتقع على MSVC (`<iterator>` عملتها في `Document.cpp`). `check_includes.py` قبل أي رفع.
- **قايمة خطوات فيها خطوة واحدة** لازم تفضل قايمة جوه قايمة في JSON.
- **الأمر اللي يفشل ما يغيّرش حاجة** في المستند، ويقول السبب بكلام يفهمه المستخدم.
- **أثناء تحريك سلايدر** ابعت `"live": true`، والخطوة تتسجل عند السيبان بس.
- **نص المستخدم** (اسم طبقة أو ملف) ما يتترجمش.

## 8. مصادر

- دليل Photoshop الرسمي وجديده: helpx.adobe.com/photoshop/desktop/whats-new/photoshop-on-desktop-release-notes.html
- مواصفة PSD وPSB الرسمية: www.adobe.com/devnet-apps/photoshop/fileformatashtml/
- عندنا: `docs/reference/adobe-2027.md` (Photoshop 28 والشكاوى)، `docs/FILE_FORMAT.md` (`.ftd`)، `docs/FILE_TYPES.md`، `docs/FORMATS_AND_PLUGINS.md`، `design/spectrum-design-data/README.md`.

## 9. لما تقف أو تسلّم

حدّث الملف ده قبل ما تمشي: المربعات، والفرع اللي شغال عليه، وآخر commit، واللي كنت هتعمله بعده. اللي هيكمّل هيقرا هنا الأول.

| التاريخ | المرحلة | الفرع | الحالة |
|---|---|---|---|
| 25 ديسمبر 2026 | قبل البداية | `foto/start` | الخطة و`foto-bench` و`foto-ui-pictures` جاهزين |
| 25 ديسمبر 2026 | 0 و1 | `foto/stage0-inventory` ← `foto/stage1-speed` | الجرد، PSD بالصفوف، الفرشة، وصورة على طبقة. اللي بعده: الفتح والحفظ والفلاتر بره خيط الواجهة |
| 25 ديسمبر 2026 | أول المرحلة 3 (اتقدّمت بطلب المالك) | `foto/stage3-draftui` على `foto/stage1-speed` | الواجهة كلها على DraftUI. نقل اللوحات لسه بكود FotoDraft لحد ما يطلع شغل وكيل FilmDraft في `Docking.h` |
| 26 ديسمبر 2026 | القوايم وخانات الأدوات (طلب المالك: نفس التخطيط وطريقة العمل) | `foto/menus` على `foto/stage3-draftui` | القوايم بترتيب Photoshop، واللي ينفع يشتغل من غير مرحلته اشتغل: الدمج والتوزيع والتشذيب والدوران والدرجات التلقائية والحواف وFill وStroke واللصق الخاص وملء الشاشة والشبكة. نفس الترتيب بيتحرس بـ `fotodraft_menus_follow_the_order_people_know` |
| 26 ديسمبر 2026 | أول المرحلة 6: الفلاتر | `foto/filters` على `foto/menus` | 41 فلتر، موصوفين مرة واحدة في `Filters.cpp`، والنافذة والقايمة بيتبنوا من الوصف. الناقص: Lens وShape Blur وBlur Gallery وDisplace وShear وReduce Noise وExtrude وOil Paint وLens Flare وLighting وFlame وTree وPicture Frame وSmart Sharpen وCustom، والمعرض وCamera Raw وLiquify |
| 26 ديسمبر 2026 | بقية المرحلة 3: الهوم والتخصيص وشريط الإعدادات | `foto/home` على `foto/filters` | الهوم بالأخيرة وصورها، New Document بالقوالب، Preferences، تعديل الاختصارات والشريط، مساحات عمل خاصة، حفظ في الخلفية واسترجاع، إعدادات كل أداة، وخط ثمانية من ملف مقفول `fotodraft.edpak`. الناقص من المرحلة: إخفاء أوامر القوايم، وNavigator وInfo وHistogram، وترتيب النوافذ، وQuick Compare، وTool Presets |
| 26 ديسمبر 2026 | المرحلة 3 و4: من دروس 9 و10 ومن 16 لحد 23 و27 و28 و32 | `foto/view` على `foto/home` | الأدلة والالتصاق وSmart Guides، وSnapshots، وQuick Compare، وترتيب المستندات، وNavigator وHistogram وInfo، وImage Size بالوحدات وطرق الحساب، وCanvas Size، وCrop بالميل والمقاس والخطوط، وإخفاء القوايم وتلوينها. الناقص: Rotate View، والنوافذ العايمة، وPreserve Details، وTool Presets |
| 26 ديسمبر 2026 | الألوان والفلاتر بأرقام Photoshop | `foto/look` ← `foto/exact` | الواجهة على صور المالك، والفلاتر اتقاست على ملفات حفظها Photoshop. فيه خمس فلاتر لسه مختلفة، ومكتوبة في الجرد |
| 26 ديسمبر 2026 | الفرش (طلب المالك) | `foto/brushes` على `foto/exact` | محرك الفرشة الكامل، ولوحتي Brushes وBrush Settings، وقراية `.abr` وكتابته |
| 26 ديسمبر 2026 | النص (طلب المالك) | `foto/type` على `foto/brushes` | الكتابة على الصورة، وCharacter وParagraph وGlyphs، والكشيدة وOpenType، وWarp، ونص PSD رايح جاي |
| 26 ديسمبر 2026 | فلتر Camera Raw (طلب المالك) | `foto/raw` على `foto/type` | `Raw.cpp` في المحرك ونافذته في `ui/Raw.cpp`. اللي بعده: بلاجنز `.8bf` |
| 26 ديسمبر 2026 | بلاجنز `.8bf` (طلب المالك) | `foto/plugins` على `foto/raw` | `qd-8bf-host.exe` والمحرك والقايمة وPreferences. اللي بعده: الفلاتر الناقصة (Lens Blur وSmart Sharpen وReduce Noise وOil Paint وLighting) |
| 26 ديسمبر 2026 | نافذة Raw بتاعتنا كاملة: RawDraft (طلب المالك) | `foto/develop` على `foto/plugins` | `RawMore.cpp` في المحرك وفي `ui/`: ترميم وعين حمرا، ماسك من كذا جزء، Profiles وLUTs، Snapshots، Guided. الاسم RawDraft (قرار المالك، 26 ديسمبر 2026). اللي بعده: فتح ملفات RAW نفسها |
| 26 ديسمبر 2026 | فتح ملفات الكاميرات (RAW) | `foto/rawfiles` على `foto/develop` | القراية في `RawFile.cpp`، والألوان في `RawCamera.cpp`: كلها كودنا من غير أي مكتبة. 31 ملف من 31 كاميرا طلعت أرقامهم مطابقة لـ LibRaw رقم برقم. اللي بعده: CR3 وRAF، وشريط الصور والمزامنة، وبعدها الفلاتر الناقصة |
| 26 ديسمبر 2026 | 15 فلتر من الناقصين | `foto/morefilters` على `foto/rawfiles` | `FiltersMore.cpp`: Lens Blur وSmart Sharpen وReduce Noise وOil Paint وLens Flare وLighting وExtrude وShear وDe-Interlace وNTSC والـ Blur Gallery الخمسة. الاختيارات والحدود متراجعة على مرجع `adobe-reference`. اللي بعده: Liquify وFilter Gallery والدبابيس على الصورة |
| 26 ديسمبر 2026 | Liquify | `foto/liquify` على `foto/onto-main` | `Liquify.cpp` في المحرك وفي `ui/`: شبكة إزاحة بتتبني من ضربات الفرشة، والصورة بتتقري من الأصل مرة واحدة مهما اتعمل. اللي بعده: Filter Gallery |
| 26 ديسمبر 2026 | Filter Gallery | `foto/gallery` على `foto/liquify` | الـ 47 فلتر في `FiltersGallery.cpp`، كل واحد بيشتغل على مربعات من الصفحة وجزء الصورة بيطلع زي ما هو في الصورة كلها بالظبط. النافذة في `ui/Gallery.cpp`، وصورها المصغرة من صورة المستخدم نفسها. اللي بعده: Smart Filters والدبابيس على الصورة |
| 26 ديسمبر 2026 | Lens Correction وShape Blur وCustom | `foto/lens` على `foto/gallery` | في `FiltersMore.cpp`. اللي بعده: Smart Filters والدبابيس على الصورة، وDisplace |
| 26 ديسمبر 2026 | العناصر وشاشة الفتح جوه DraftUI (طلب المالك) | `foto/opening` على `foto/lens` | `Painter.h` و`Widgets.h` و`Opening.h` و`StartWindow.h`. رسم FotoDraft قبل وبعد متطابق بكسل ببكسل في كل مشاهد `pictures.json`. اللي بعده: Smart Filters |
| 26 ديسمبر 2026 | Smart Objects وSmart Filters | `foto/smart` على `foto/opening` | `Smart.cpp` في المحرك وفي `ui/`: الطبقة بتشيل مستند كامل جواها وبتترسم منه، وكل فلتر أمر محفوظ بقيمه بيتعاد لما اللي تحته يتغيّر. اللي بعده: الدبابيس على الصورة، والمربوط بملف، وPuppet Warp وPerspective Warp |
| 26 ديسمبر 2026 | أماكن الفلاتر على الصورة | `foto/pins` على `foto/smart` | `ui/Pins.cpp`: Iris وSpin وTilt-Shift وField وPath وLens Flare وLighting بيتمسكوا بالماوس على الصورة. اللي بعده: Puppet Warp وPerspective Warp وDisplace |
| 26 ديسمبر 2026 | صندوق التحويل كله، وPuppet Warp وPerspective Warp | `foto/warp` على `main` | `Bend.cpp` و`Puppet.cpp` في المحرك: أي تحويل أكبر من مصفوفة بقى شبكة بتترسم الصورة من خلالها مرة واحدة من الأصل. في الواجهة `Transform.cpp` و`Puppet.cpp`. قرار المالك (26 ديسمبر): PRs بتاعة FotoDraft بتتدمج أول ما فحصها يخضر من غير سؤال، وتجربته على Windows مرة واحدة في الآخر. اللي بعده بطلبه: ملف PSD رايح جاي (Smart Objects والأشكال وكل طبقات الضبط)، وبعدين Quick Selection وSelect and Mask والقلم، وبعدين Relight |
