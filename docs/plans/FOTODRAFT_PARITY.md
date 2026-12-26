# جرد FotoDraft قصاد Photoshop

المرحلة 0 من [FOTODRAFT.md](FOTODRAFT.md)، اتكتب 25 ديسمبر 2026. ده اللي بيتراجع عليه الإنجاز: أي جزء يخلص، صفه يتغير في نفس الـ PR.

- **شغال:** بيعمل اللي Photoshop بيعمله. ده من قراية الكود والاختبارات، مش مقارنة جنب Photoshop نفسه.
- **جزئي:** شغال، والناقص مكتوب.
- **ناقص:** لسه، والمرحلة مكتوبة.
- **مش عندنا:** مقصود، والسبب مكتوب.

عمود «عندنا» هو الاسم في `interface.json` (و`tool:` للأدوات). `python3 tools/fotodraft/check_parity.py` بيقع لو أمر أو أداة هناك مالهاش صف هنا، أو لو الحالة بتقول غير اللي في الملف.

## الملخص

| القسم | شغال | جزئي | ناقص | مش عندنا |
|---|---|---|---|---|
| الأدوات | 11 | 29 | 22 | 0 |
| File | 5 | 11 | 8 | 1 |
| Edit | 21 | 8 | 9 | 0 |
| Image | 23 | 9 | 10 | 0 |
| Layer | 45 | 12 | 12 | 0 |
| Type | 6 | 2 | 5 | 0 |
| Select | 11 | 2 | 9 | 0 |
| Filter | 20 | 20 | 4 | 1 |
| View | 12 | 4 | 5 | 0 |
| Plugins وWindow وHelp | 9 | 9 | 12 | 1 |
| الجديد في الإصدار 28 | 2 | 3 | 10 | 1 |
| من فهرس دروس Tooltorial | 6 | 8 | 31 | 0 |
| الذكاء | 0 | 0 | 2 | 2 |
| الملفات | 0 | 4 | 4 | 0 |
| **المجموع** | **171** | **121** | **143** | **6** |

العدد عدد صفوف، والصف ممكن يضم أكتر من أمر: ما ينفعش يتقري كنسبة إنجاز.

## القياس على جهاز المالك

لسه. `foto-bench.exe` محتاج يشتغل على الجهاز نفسه (i5-6500، RX 580)، والأرقام تتكتب هنا.

## القياس قصاد Photoshop نفسه

كل ملف PSD حفظه Photoshop جواه الصورة اللي هو رسمها. `tools/fotodraft/match.py` بيفتح الملف بمحركنا، يرسم نفس الطبقات، ويطرح الصورتين. الملفات من `tests/psd_files` في [psd-tools](https://github.com/psd-tools/psd-tools) (رخصة MIT)، ومش محفوظة في الريبو.

| 520 مستند | مطابق (فرق 3 من 255 بالكتير) | مطابق في 99% من الصورة | مختلف |
|---|---|---|---|
| قبل | 314 | 26 | 180 |
| بعد | 447 | 29 | 44 |

اللي لسه مختلف: Brightness/Contrast الجديد (الفرق في المتوسط 4 وأقصاه 13)، Vibrance فوق ضبط تاني، شكل Bevel الناعم، Dissolve، تدرّج Noise، الضوضاء جوه التأثيرات، Stroke بتدرّج Shape Burst، نعومة ماسك طبقات اللون عند حافة الصورة، وArtboards.

**الفلاتر والضبط:** الملفات دي مفيهاش فلاتر. `tools/fotodraft/make_reference.py` بيعمل سكريبت واحد يشتغل جوه Photoshop، والمالك شغّله على Photoshop 28.0.0 يوم 26 ديسمبر 2026. `foto-flat --reference` بيقارن 166 نتيجة منهم بنتايجنا:

| 166 نتيجة | أقل من 1% من البكسلات مختلفة | أكتر |
|---|---|---|
| قبل | 61 | 105 |
| بعد | 115 | 51 |

من الـ 51: العشوائي (السحاب والألياف والحبيبات والبلورات والتنقيط والبعثرة والبلاط والرياح) عمره ما هيتطابق بكسل ببكسل، والمقارنة فيه بالشكل. والتشويهات (Pinch وTwirl وSpherize وZigZag) والتمويه الدائري فرقهم في المتوسط أقل من 3 من 255، على الحواف بس. اللي شكله نفسه مختلف: Ripple وWave وFacet وDiffuse الـ Anisotropic. ومعرض الفلاتر وLens Flare وShadows/Highlights نتايجهم موجودة، وفلاترهم عندنا لسه.

**النص:** ملفات من [psd-tools](https://github.com/psd-tools/psd-tools) و[ag-psd](https://github.com/Agamnentzar/ag-psd) (رخصة MIT، ومش محفوظة في الريبو) فيها طبقات نص حفظها Photoshop بصورتها. الطبقة بتتقرا كنص، وبنكتبها من الأول بمحركنا، ومكان النص ومقاسه بيتقارنوا بالصورة. القياس على اللي خطوطه موجودة بنفس المقاسات (Arial وNoto Sans KR): 32 طبقة من 35 في حدود 2 بكسل، والتلاتة الباقيين الفرق فيهم في الخط اللي تحت الكلام وسمك الـ Bold. اللي اتعرف من القياس واتعمل زيه: أول سطر في الصندوق بينزل بارتفاع حرف d، والمسافات بتضيق لحد 80% قبل ما كلمة تنزل سطر، والتقطيع بالشرطة، والمسافة اللي بعد آخر حرف مش محسوبة، وArc بيثبّت طرفين الحافة اللي تحت.

## الأدوات

المصدر: [تحديد](https://helpx.adobe.com/photoshop/desktop/make-selections/get-started-selections/selection-tools-overview.html)، [رسم](https://helpx.adobe.com/photoshop/desktop/apply-painting-techniques/fill-objects-selections-layers/painting-tools-overview.html)، [ترميم](https://helpx.adobe.com/photoshop/desktop/repair-retouch/remove-objects-fill-space/retouch-tools-overview.html). أدوات القلم والأشكال والنص والتنقل من معرفة بالبرنامج، صفحتها الرسمية ما اتفتحتش.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Move | `tool:move` | جزئي | حدود الطبقة عند الوقوف عليها | 3 |
| Artboard | - | ناقص | - | 7 |
| Rectangular Marquee | `tool:marquee` | جزئي | نسبة ثابتة ومقاس ثابت، ونقل حدود التحديد بالسحب | 4 |
| Elliptical Marquee | `tool:ellipseMarquee` | جزئي | نفس اللي فوق | 4 |
| Single Row / Single Column Marquee | - | ناقص | - | 4 |
| Lasso | `tool:lasso` | شغال | - | - |
| Polygonal Lasso | `tool:polygonLasso` | شغال | - | - |
| Magnetic Lasso | `tool:magneticLasso` | ناقص | - | 4 |
| Object Selection | `tool:objectSelect` | ناقص | - | 4 |
| Quick Selection | `tool:quickSelect` | ناقص | - | 4 |
| Selection Brush | - | ناقص | - | 4 |
| Magic Wand | `tool:wand` | جزئي | مقاس العينة | 4 |
| Crop | `tool:crop` | جزئي | تدوير الإطار بالإيد، وقوالب محفوظة، وContent-Aware Fill | 4 |
| Perspective Crop | `tool:perspectiveCrop` | ناقص | - | 4 |
| Slice / Slice Select | - | ناقص | - | 8 |
| Frame | `tool:frame` | ناقص | - | 7 |
| Eyedropper | `tool:eyedropper` | جزئي | متوسط 3×3 وما فوق، وعينة من الطبقة الحالية | 3 |
| Color Sampler | `tool:sampler` | ناقص | - | 3 |
| Ruler | `tool:ruler` | ناقص | - | 4 |
| Note | - | ناقص | - | 9 |
| Count | - | ناقص | - | 9 |
| Spot Healing Brush | `tool:heal` | جزئي | Sample All Layers، وCreate Texture | 5 |
| Healing Brush | `tool:healingBrush` | جزئي | Sample All Layers، ومصدر من باترن، وDiffusion | 5 |
| Patch | `tool:patch` | جزئي | شكل التحديد نفسه يبان وهو بيتسحب، وPatch: Content-Aware | 5 |
| Content-Aware Move | - | ناقص | - | 5 |
| Remove | `tool:remove` | جزئي | على المساحات الكبيرة المعقدة أضعف من بتاع Photoshop، ومفيش Find Distractions | 5 |
| Red Eye | `tool:redEye` | شغال | - | - |
| Brush | `tool:brush` | جزئي | الفرش اللي بتتبري والشعر المتحرك بترسم برأس ثابت، وSymmetry بمحور يتحرك، والنعومة مش متقارنة بـ Photoshop نفسه | 5 |
| Pencil | `tool:pencil` | جزئي | Auto Erase | 5 |
| Color Replacement | `tool:replace` | جزئي | Limits | 5 |
| Mixer Brush | `tool:mixer` | جزئي | Clean وLoad بعد كل خط، وSample All Layers | 5 |
| Clone Stamp | `tool:stamp` | جزئي | النسخ من كل الطبقات، ولوحة Clone Source | 5 |
| Pattern Stamp | `tool:patternStamp` | جزئي | Impressionist | 5 |
| History Brush | `tool:historyBrush` | شغال | - | - |
| Art History Brush | - | ناقص | - | 5 |
| Eraser | `tool:eraser` | جزئي | Erase to History | 5 |
| Background Eraser | `tool:backgroundEraser` | جزئي | Limits | 5 |
| Magic Eraser | `tool:magicEraser` | شغال | - | - |
| Gradient | `tool:gradient` | جزئي | خطي ودائري بلونين بس: ناقص Angle وReflected وDiamond ومحرر التدرّج | 6 |
| Paint Bucket | `tool:bucket` | جزئي | الملء بباترن | 7 |
| Blur | `tool:blur` | جزئي | العينة من كل الطبقات | 5 |
| Sharpen | `tool:sharpen` | جزئي | حماية التفاصيل | 5 |
| Smudge | `tool:smudge` | جزئي | Sample All Layers | 5 |
| Dodge | `tool:dodge` | جزئي | Shadows وMidtones وHighlights، وحماية الألوان | 5 |
| Burn | `tool:burn` | جزئي | نفس اللي فوق | 5 |
| Sponge | `tool:sponge` | جزئي | اختيار Saturate من الشريط (دلوقتي بـ Alt) | 5 |
| Pen / Freeform / Curvature Pen | `tool:pen`<br>`tool:freePen`<br>`tool:curvePen` | ناقص | - | 4 |
| Add / Delete / Convert Point | - | ناقص | - | 4 |
| Path Selection / Direct Selection | `tool:pathSelect`<br>`tool:directSelect` | ناقص | - | 4 |
| Horizontal Type | `tool:type` | شغال | - | - |
| Vertical Type | `tool:verticalType` | شغال | - | - |
| Type Mask | - | ناقص | - | 7 |
| Rectangle | `tool:rectangle` | جزئي | أركان مستقلة وتعديل على الصورة | 7 |
| Ellipse | `tool:ellipse` | شغال | - | - |
| Line | `tool:line` | جزئي | رؤوس أسهم | 7 |
| Triangle / Polygon / Star / Custom Shape | `tool:polygon` | ناقص | - | 7 |
| Hand | `tool:hand` | شغال | - | - |
| Rotate View | - | ناقص | - | 3 |
| Zoom | `tool:zoom` | شغال | - | - |
| Foreground / Background (X, D) | - | شغال | - | - |
| Quick Mask (Q) | - | ناقص | الزرار ظاهر ومعطّل | 4 |
| Screen Modes (F) | - | جزئي | زي صف View | 3 |

## File

المصدر: من معرفة بقوايم Photoshop 28. صفحة رسمية واحدة بكل القوايم ما اتلقتش، فأي صف يتراجع على صفحته وقت بنائه.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| New… | `New…` | جزئي | عمق 16 و32 بت، ووضع لون غير RGB | 6 |
| Open… | `Open…` | جزئي | بيوقف الواجهة، والصيغ الناقصة تحت | 1 |
| Open Recent | `Open Recent` | شغال | - | - |
| Browse in Bridge | - | مش عندنا | برنامج تاني عند Adobe، المقابل AssetDraft | - |
| Open As / Open as Smart Object | `Open as Smart Object…` | جزئي | الناقص: Open As | 7 |
| Close | `Close` | شغال | - | - |
| Close All / Close Others | `Close All`<br>`Close Others` | شغال | - | - |
| Save | `Save` | جزئي | بيوقف الواجهة | 1 |
| Save As… | `Save As…` | جزئي | PSB وخيارات كل صيغة | 8 |
| Save a Copy… | `Save a Copy…` | جزئي | نفس اللي فوق | 8 |
| Revert | `Revert` | جزئي | بيسأل الأول، لأن الرجوع بيمسح السجل بدل ما يبقى خطوة فيه | 3 |
| Quick Export | `Export > Quick Export as PNG` | جزئي | بيوقف الواجهة | 1 |
| Export As… (JPEG, WebP, TIFF) | `Export > Export as JPEG…`<br>`Export > Export as WebP…`<br>`Export > Export as TIFF…` | جزئي | مقاسات ومعاينة وحجم الملف وجودة | 8 |
| Export Layers / Layer Comps / Paths | `Export > Save for Web…`<br>`Export > Layers to Files…`<br>`Export > Artboards to Files…`<br>`Export > Layer Comps to Files…`<br>`Export > Color Lookup Tables…`<br>`Export > Paths to SVG…`<br>`Export > Render Video…` | ناقص | - | 8 |
| Generate Image Assets | - | ناقص | - | 8 |
| Place على طبقة أو Frame | `Place on Layer…` | جزئي | بتتقص على شكل الطبقة وتتحرك جواها. ناقص أداة Frame نفسها، وإبراز الصف وقت السحب | 7 |
| Place Embedded / Place Linked | `Place…` | جزئي | بتدخل Smart Object. الناقص: المربوط بملف | 7 |
| Package | `Package…`<br>`Place Linked…` | ناقص | - | 7 |
| Automate: Batch, Photomerge, HDR, Contact Sheet | `Automate > Batch…`<br>`Automate > PDF Presentation…`<br>`Automate > Contact Sheet…`<br>`Automate > Conditional Mode Change…`<br>`Automate > Lens Correction…`<br>`Automate > Merge to HDR…`<br>`Automate > Photomerge…`<br>`Automate > Crop and Straighten Photos` | ناقص | - | 9 |
| Automate > Fit Image | `Automate > Fit Image…` | شغال | - | - |
| Scripts: Image Processor, Load Files into Stack | `Scripts > Image Processor…`<br>`Scripts > Load Files into Layers…`<br>`Scripts > Load Files into Stack…` | ناقص | - | 9 |
| Import / Export: Data Sets | `Import > Variable Data Sets…`<br>`Import > Video Frames to Layers…`<br>`Import > Notes…` | ناقص | - | 9 |
| File Info | `File Info…` | ناقص | - | 8 |
| Print… | `Print…`<br>`Print One Copy` | ناقص | - | 9 |
| Exit | `Exit` | شغال | - | - |

## Edit

المصدر: زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Undo | `Undo` | شغال | - | - |
| Redo | `Redo` | شغال | - | - |
| Toggle Last State | `Toggle Last State` | شغال | - | - |
| Fade | `Fade…` | ناقص | - | 6 |
| Cut | `Cut` | شغال | - | - |
| Copy | `Copy` | جزئي | بكسلات بس، مش طبقات | 9 |
| Copy Merged | `Copy Merged` | شغال | - | - |
| Paste | `Paste` | شغال | - | - |
| Paste Special: In Place, Into, Outside | `Paste Special > Paste in Place`<br>`Paste Special > Paste Into`<br>`Paste Special > Paste Outside` | شغال | - | - |
| Clear | `Clear` | شغال | - | - |
| Search | `Search…` | جزئي | أوامر بس | 3 |
| Check Spelling / Find and Replace Text | `Check Spelling…`<br>`Find and Replace Text…` | ناقص | - | 7 |
| Fill… | `Fill with Foreground Color`<br>`Fill with Background Color` | جزئي | نافذة Fill بباترن وشفافية ودمج | 4 |
| Stroke… | `Stroke…` | جزئي | من غير طرق دمج | 5 |
| Fill (Shift+F5) | `Fill…` | جزئي | من غير باترن ولا طرق دمج | 7 |
| Sky Replacement | `Sky Replacement…` | ناقص | - | 10 |
| Content-Aware Fill | `Content-Aware Fill` | جزئي | نافذته: اختيار منين ياخد، والنتيجة على طبقة جديدة | 5 |
| Content-Aware Scale | `Content-Aware Scale` | ناقص | - | 5 |
| Puppet Warp / Perspective Warp | `Puppet Warp`<br>`Perspective Warp` | شغال | - | - |
| Free Transform | `Free Transform` | جزئي | طريقة حساب البكسلات (Interpolation) في الشريط، وتذكّر المقاس والزاوية لما Smart Object يتفتح تاني | 4 |
| Transform > Again (ومعاها نسخة بـ Ctrl+Alt+Shift+T) | `Transform > Again` | شغال | - | - |
| Transform > Scale / Rotate | `Transform > Scale`<br>`Transform > Rotate` | شغال | - | - |
| Transform > Skew / Distort / Perspective / Warp | `Transform > Skew`<br>`Transform > Distort`<br>`Transform > Perspective`<br>`Transform > Warp` | شغال | - | - |
| Transform > Rotate 180° | `Transform > Rotate 180°` | شغال | - | - |
| Transform > Rotate 90° Clockwise | `Transform > Rotate 90° Clockwise` | شغال | - | - |
| Transform > Rotate 90° Counter Clockwise | `Transform > Rotate 90° Counter Clockwise` | شغال | - | - |
| Transform > Flip Horizontal | `Transform > Flip Horizontal` | شغال | - | - |
| Transform > Flip Vertical | `Transform > Flip Vertical` | شغال | - | - |
| Auto-Align / Auto-Blend Layers | `Auto-Align Layers…`<br>`Auto-Blend Layers…` | ناقص | - | 9 |
| Define Brush | `Define Brush Preset…` | شغال | - | - |
| Define Pattern / Shape | `Define Pattern…`<br>`Define Custom Shape…` | ناقص | - | 5 |
| Purge | `Purge` | ناقص | - | 3 |
| Presets | `Preset Manager…` | ناقص | - | 8 |
| Color Settings / Assign Profile / Convert to Profile | `Color Settings…`<br>`Assign Profile…`<br>`Convert to Profile…` | ناقص | - | 2 |
| Keyboard Shortcuts… | `Keyboard Shortcuts…` | شغال | - | - |
| Menus: إخفاء الأوامر وتلوينها | `Menus…` | شغال | - | - |
| Toolbar… | `Toolbar…` | شغال | - | - |
| Preferences | `Preferences…` | جزئي | عشر صفحات بكل اللي عندنا ليه إعداد. اللي جاي مع مراحله: Color، وTransparency، وScratch، وType | 10 |

## Image

المصدر: الضبط: [صفحة التصحيح في الدليل](https://helpx.adobe.com/photoshop/desktop/repair-retouch/remove-objects-fill-space/retouch-tools-overview.html) (الفهرس الجانبي). الباقي زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Mode > RGB / 8 Bits | `Mode > RGB Color`<br>`Mode > 8 Bits/Channel` | شغال | - | - |
| Mode > باقي الأوضاع والأعماق | `Mode > Bitmap…`<br>`Mode > Grayscale`<br>`Mode > Duotone…`<br>`Mode > Indexed Color…`<br>`Mode > CMYK Color`<br>`Mode > Lab Color`<br>`Mode > Multichannel`<br>`Mode > 16 Bits/Channel`<br>`Mode > 32 Bits/Channel`<br>`Mode > Color Table…` | ناقص | 8-بت RGB بس | 2 |
| Brightness/Contrast | `Adjustments > Brightness/Contrast…`<br>`New Adjustment Layer > Brightness/Contrast` | شغال | - | - |
| Levels | `Adjustments > Levels…`<br>`New Adjustment Layer > Levels` | جزئي | قطّارات الأسود والرمادي والأبيض، وAuto | 6 |
| Curves | `Adjustments > Curves…`<br>`New Adjustment Layer > Curves` | جزئي | قطّارات، ورسم حر، وAuto | 6 |
| Exposure | `Adjustments > Exposure…`<br>`New Adjustment Layer > Exposure` | شغال | - | - |
| Vibrance | `Adjustments > Vibrance…`<br>`New Adjustment Layer > Vibrance` | شغال | - | - |
| Hue/Saturation | `Adjustments > Hue/Saturation…`<br>`New Adjustment Layer > Hue/Saturation` | جزئي | الستة ألوان شغالين. ناقص القطّارات والسحب على الصورة | 6 |
| Color Balance | `Adjustments > Color Balance…`<br>`New Adjustment Layer > Color Balance` | شغال | - | - |
| Black & White | `Adjustments > Black & White…`<br>`New Adjustment Layer > Black & White` | جزئي | Auto | 6 |
| Photo Filter | `Adjustments > Photo Filter…`<br>`New Adjustment Layer > Photo Filter` | شغال | - | - |
| Invert | `Adjustments > Invert`<br>`New Adjustment Layer > Invert` | شغال | - | - |
| Posterize | `Adjustments > Posterize…`<br>`New Adjustment Layer > Posterize` | شغال | - | - |
| Threshold | `Adjustments > Threshold…`<br>`New Adjustment Layer > Threshold` | شغال | - | - |
| Gradient Map | `Adjustments > Gradient Map…`<br>`New Adjustment Layer > Gradient Map` | جزئي | محرر التدرّج | 6 |
| Channel Mixer | `Adjustments > Channel Mixer…`<br>`New Adjustment Layer > Channel Mixer` | شغال | - | - |
| Color Lookup | `Adjustments > Color Lookup…`<br>`New Adjustment Layer > Color Lookup` | جزئي | ملفات ‎.cube، واللي جوه PSD أياً كان نوعه. ناقص فتح ‎.look و‎.3dl وجداول جاهزة | 6 |
| Selective Color | `Adjustments > Selective Color…`<br>`New Adjustment Layer > Selective Color` | شغال | - | - |
| Shadows/Highlights | `Adjustments > Shadows/Highlights…` | ناقص | - | 6 |
| HDR Toning | `Adjustments > HDR Toning…` | ناقص | - | 6 |
| Desaturate | `Adjustments > Desaturate` | شغال | - | - |
| Match Color | `Adjustments > Match Color…` | ناقص | - | 6 |
| Replace Color | `Adjustments > Replace Color…` | ناقص | - | 6 |
| Equalize | `Adjustments > Equalize` | شغال | - | - |
| Clarity and Dehaze, Grain, Light (طبقات ضبط جديدة) | - | ناقص | مذكورة في فهرس الدليل الرسمي | 6 |
| Auto Tone / Auto Contrast / Auto Color | `Auto Tone`<br>`Auto Contrast`<br>`Auto Color` | جزئي | من غير نافذة الخيارات، والأرقام مش متقارنة بـ Photoshop نفسه | 6 |
| Image Size… | `Image Size…` | جزئي | Preserve Details 2.0، والمعاينة جوه النافذة | 6 |
| Canvas Size… | `Canvas Size…` | شغال | - | - |
| Image Rotation > 180° | `Image Rotation > 180°` | شغال | - | - |
| Image Rotation > 90° CW | `Image Rotation > 90° Clockwise` | شغال | - | - |
| Image Rotation > 90° CCW | `Image Rotation > 90° Counter Clockwise` | شغال | - | - |
| Image Rotation > Arbitrary | `Image Rotation > Arbitrary…` | شغال | - | - |
| Flip Canvas Horizontal | `Image Rotation > Flip Canvas Horizontal` | شغال | - | - |
| Flip Canvas Vertical | `Image Rotation > Flip Canvas Vertical` | شغال | - | - |
| Crop | `Crop` | شغال | - | - |
| Trim… | `Trim…` | شغال | - | - |
| Reveal All | `Reveal All` | شغال | - | - |
| Duplicate… | `Duplicate…` | جزئي | بيدمج الطبقات بدل ما ينسخها | 3 |
| Apply Image / Calculations | `Apply Image…`<br>`Calculations…` | ناقص | - | 4 |
| Variables | `Variables…`<br>`Apply Data Set…` | ناقص | - | 9 |
| Trap | `Trap…` | ناقص | - | 8 |
| Analysis | `Analysis` | ناقص | - | 9 |

## Layer

المصدر: زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| New Layer | `New > Layer` | جزئي | نافذة الاسم والدمج | 3 |
| New Group | `New > Group` | شغال | - | - |
| Layer from Background / Background from Layer | `New > Layer from Background…` | ناقص | - | 4 |
| Layer via Copy | `New > Layer via Copy` | شغال | - | - |
| Layer via Cut | `New > Layer via Cut` | شغال | - | - |
| Duplicate Layer | `Duplicate Layer` | جزئي | النسخ لمستند تاني | 4 |
| Delete Layer | `Delete > Layer` | شغال | - | - |
| Quick Export Layer as PNG | `Quick Export Layer as PNG` | جزئي | طبقة واحدة، من غير المجموعات | 8 |
| Copy CSS / Copy SVG | `Copy CSS`<br>`Copy SVG` | ناقص | - | 8 |
| Rename Layer | `Rename Layer…` | شغال | - | - |
| New > Artboard / Frame from Layers | `New > Artboard…`<br>`New > Frame from Layers…` | ناقص | - | 7 |
| New > Group from Layers | `New > Group from Layers` | شغال | - | - |
| Delete > Hidden Layers | `Delete > Hidden Layers` | شغال | - | - |
| Layer Style > Drop Shadow | `Layer Style > Drop Shadow…` | جزئي | أكتر من نسخة | 7 |
| Layer Style > Inner Shadow | `Layer Style > Inner Shadow…` | جزئي | أكتر من نسخة | 7 |
| Layer Style > Outer Glow | `Layer Style > Outer Glow…` | شغال | - | - |
| Layer Style > Inner Glow | `Layer Style > Inner Glow…` | شغال | - | - |
| Layer Style > Bevel & Emboss | `Layer Style > Bevel & Emboss…` | جزئي | Contour وTexture وStroke Emboss | 7 |
| Layer Style > Satin | `Layer Style > Satin…` | شغال | - | - |
| Layer Style > Stroke | `Layer Style > Stroke…` | جزئي | Contour وملء بتدرّج وباترن وأكتر من نسخة | 7 |
| Layer Style > Color Overlay | `Layer Style > Color Overlay…` | جزئي | أكتر من نسخة | 7 |
| Layer Style > Gradient Overlay | `Layer Style > Gradient Overlay…` | جزئي | أكتر من نسخة | 7 |
| Layer Style > Pattern Overlay | `Layer Style > Pattern Overlay…` | جزئي | 8 باترن بتوعنا، واللي بييجي في PSD. ناقص تعريف باترن جديد | 7 |
| Blending Options, Blend If | `Layer Style > Blending Options…` | شغال | - | - |
| Layer Style > Copy Layer Style | `Layer Style > Copy Layer Style` | شغال | - | - |
| Layer Style > Paste Layer Style | `Layer Style > Paste Layer Style` | شغال | - | - |
| Layer Style > Clear Layer Style | `Layer Style > Clear Layer Style` | شغال | - | - |
| Layer Style > Hide All Effects | `Layer Style > Show or Hide Effects` | شغال | - | - |
| Layer Style > Create Layers | `Layer Style > Rasterize Layer Style` | جزئي | بيدمجهم في الطبقة بدل طبقات منفصلة | 7 |
| Layer Style > Global Light, Scale Effects | `Layer Style > Global Light…`<br>`Layer Style > Scale Effects…`<br>`Layer Style > Create Layers` | ناقص | - | 7 |
| New Fill Layer: Solid, Gradient, Pattern | `New Fill Layer > Solid Color…`<br>`New Fill Layer > Gradient…`<br>`New Fill Layer > Pattern…`<br>`Layer Content Options…` | ناقص | - | 7 |
| Layer Mask > Reveal All | `Layer Mask > Reveal All` | شغال | - | - |
| Layer Mask > Hide All | `Layer Mask > Hide All` | شغال | - | - |
| Layer Mask > Reveal Selection | `Layer Mask > Reveal Selection` | شغال | - | - |
| Layer Mask > Hide Selection, From Transparency | `Layer Mask > Hide Selection`<br>`Layer Mask > From Transparency` | شغال | - | - |
| Layer Mask > Apply | `Layer Mask > Apply` | شغال | - | - |
| Layer Mask > Delete | `Layer Mask > Delete` | شغال | - | - |
| Layer Mask > Disable | `Layer Mask > Turn On or Off` | شغال | - | - |
| Vector Mask | `Vector Mask > Reveal All`<br>`Vector Mask > Hide All`<br>`Vector Mask > Current Path` | ناقص | - | 4 |
| Create Clipping Mask | `Create Clipping Mask` | شغال | - | - |
| Smart Objects | `Smart Objects > Convert to Smart Object`<br>`Smart Objects > New Smart Object via Copy`<br>`Smart Objects > Edit Contents`<br>`Smart Objects > Replace Contents…`<br>`Smart Objects > Export Contents…`<br>`Smart Objects > Convert to Layers`<br>`Smart Filter > Disable or Enable Smart Filters`<br>`Smart Filter > Filter Mask from Selection`<br>`Smart Filter > Invert Filter Mask`<br>`Smart Filter > Delete Filter Mask`<br>`Smart Filter > Clear Smart Filters` | جزئي | التحويل والنسخة المستقلة وتعديل المحتوى واستبداله وتصديره وفكه لطبقات، والفلاتر الذكية بترتيبها ودمجها وماسكها. الناقص: الرسم على ماسك الفلاتر، وحفظه في PSD كعنصر ذكي | 7 |
| Smart Objects: المربوط بملف، وStack Mode | `Smart Objects > Convert to Linked…`<br>`Smart Objects > Stack Mode` | ناقص | - | 7 |
| Video Layers | `Video Layers` | ناقص | - | 9 |
| New Layer Based Slice | `New Layer Based Slice` | ناقص | - | 8 |
| Rasterize | `Rasterize` | شغال | - | - |
| Group Layers | `Group Layers` | شغال | - | - |
| Ungroup Layers | `Ungroup Layers` | شغال | - | - |
| Hide Layers | `Hide or Show Layers` | شغال | - | - |
| Arrange > Bring to Front | `Arrange > Bring to Front` | شغال | - | - |
| Arrange > Bring Forward | `Arrange > Bring Forward` | شغال | - | - |
| Arrange > Send Backward | `Arrange > Send Backward` | شغال | - | - |
| Arrange > Send to Back | `Arrange > Send to Back` | شغال | - | - |
| Arrange > Reverse | `Arrange > Reverse` | شغال | - | - |
| Align > Left Edges | `Align > Left Edges` | شغال | - | - |
| Align > Horizontal Centers | `Align > Horizontal Centers` | شغال | - | - |
| Align > Right Edges | `Align > Right Edges` | شغال | - | - |
| Align > Top Edges | `Align > Top Edges` | شغال | - | - |
| Align > Vertical Centers | `Align > Vertical Centers` | شغال | - | - |
| Align > Bottom Edges | `Align > Bottom Edges` | شغال | - | - |
| Distribute، ومعاها المسافات المتساوية | `Distribute > Top Edges`<br>`Distribute > Vertical Centers`<br>`Distribute > Bottom Edges`<br>`Distribute > Left Edges`<br>`Distribute > Horizontal Centers`<br>`Distribute > Right Edges`<br>`Distribute > Horizontal Gaps`<br>`Distribute > Vertical Gaps` | شغال | - | - |
| Combine Shapes | `Combine Shapes > Unite Shapes`<br>`Combine Shapes > Subtract Front Shape`<br>`Combine Shapes > Unite Shapes at Overlap`<br>`Combine Shapes > Subtract Shapes at Overlap` | ناقص | - | 7 |
| Lock Layers | `Lock Layer` | شغال | - | - |
| Link Layers | `Link Layers` | ناقص | الزرار ظاهر ومعطّل | 4 |
| Merge Down | `Merge Down` | شغال | - | - |
| Merge Visible | `Merge Visible` | شغال | - | - |
| Stamp Visible | `Stamp Visible` | شغال | - | - |
| Flatten Image | `Flatten Image` | شغال | - | - |
| Matting: Defringe, Remove Black / White Matte | `Matting > Defringe…`<br>`Matting > Remove Black Matte`<br>`Matting > Remove White Matte` | شغال | - | - |
| Matting: Color Decontaminate | - | ناقص | - | 4 |

## Type

المصدر: زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Add Fonts | `Add Fonts from Draft Fonts…` | ناقص | مستني الخدمة نفسها | 9 |
| OpenType | `OpenType > Standard Ligatures`<br>`OpenType > Contextual Alternates`<br>`OpenType > Discretionary Ligatures`<br>`OpenType > Swash`<br>`OpenType > Oldstyle`<br>`OpenType > Stylistic Alternates`<br>`OpenType > Titling Alternates`<br>`OpenType > Ornaments`<br>`OpenType > Ordinals`<br>`OpenType > Fractions`<br>`OpenType > Tabular Figures`<br>`OpenType > Slashed Zero`<br>`OpenType > Stylistic Set 1`<br>`OpenType > Stylistic Set 2`<br>`OpenType > Stylistic Set 3`<br>`OpenType > Stylistic Set 4`<br>`OpenType > Stylistic Set 5`<br>`OpenType > Stylistic Set 6`<br>`OpenType > Stylistic Set 7`<br>`OpenType > Stylistic Set 8`<br>`OpenType > Stylistic Set 9`<br>`OpenType > Stylistic Set 10`<br>`OpenType > Justification Alternates` | شغال | - | - |
| Warp Text… | `Warp Text…` | جزئي | Arc متقاس على ملف من Photoshop وطلع زيه، والـ 14 التانيين معمولين بالشكل المعروف ومش متقاسين | 7 |
| Rasterize Type Layer | `Rasterize Type Layer` | شغال | - | - |
| Convert to Shape | `Convert to Shape` | شغال | - | - |
| Create Work Path | `Create Work Path` | ناقص | - | 7 |
| Horizontal / Vertical | `Orientation > Horizontal`<br>`Orientation > Vertical` | شغال | - | - |
| Convert to Paragraph / Point Text | `Convert to Paragraph Text`<br>`Convert to Point Text` | شغال | - | - |
| Match Font | `Match Font…` | ناقص | - | 10 |
| Dynamic Text | `Convert to Dynamic Text` | ناقص | - | 7 |
| Middle Eastern | `Language Options > Automatic Direction`<br>`Language Options > Left-to-Right`<br>`Language Options > Right-to-Left`<br>`Language Options > Digits as Typed`<br>`Language Options > Western Digits`<br>`Language Options > Arabic Digits`<br>`Language Options > Persian Digits` | شغال | - | - |
| Font Preview Size / Update All / Default Styles | `Font Preview Size`<br>`Update All Text Layers`<br>`Load Default Type Styles`<br>`Save Default Type Styles` | ناقص | - | 7 |
| Paste Lorem Ipsum | `Paste Placeholder Text` | جزئي | بيكتب مكان النص كله، مش عند المؤشر | 7 |

## Select

المصدر: [صفحة أدوات التحديد](https://helpx.adobe.com/photoshop/desktop/make-selections/get-started-selections/selection-tools-overview.html) وفهرسها.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| All | `All` | شغال | - | - |
| Deselect | `Deselect` | شغال | - | - |
| Reselect | `Reselect` | شغال | - | - |
| Inverse | `Inverse` | جزئي | Shift+F7 كمان | 3 |
| All Layers / Deselect Layers | `All Layers`<br>`Deselect Layers` | شغال | - | - |
| Find Layers / Isolate Layers | `Find Layers`<br>`Isolate Layers` | ناقص | - | 4 |
| Color Range… | `Color Range…` | ناقص | - | 4 |
| Focus Area | `Focus Area…` | ناقص | - | 10 |
| Subject | `Subject` | ناقص | - | 10 |
| Sky | `Sky` | ناقص | - | 10 |
| Select People | `People…` | ناقص | - | 10 |
| Select and Mask… | `Select and Mask…` | ناقص | - | 4 |
| Modify > Border | `Modify > Border…` | شغال | - | - |
| Modify > Smooth | `Modify > Smooth…` | شغال | - | - |
| Modify > Expand | `Modify > Expand…` | شغال | - | - |
| Modify > Contract | `Modify > Contract…` | شغال | - | - |
| Modify > Feather | `Modify > Feather…` | شغال | - | - |
| Grow / Similar | `Grow`<br>`Similar` | شغال | - | - |
| Transform Selection | `Transform Selection` | شغال | - | - |
| Edit in Quick Mask Mode | `Edit in Quick Mask Mode` | ناقص | - | 4 |
| Load Selection | `Load Selection from Layer` | جزئي | من قناة محفوظة | 4 |
| Save Selection / Load Selection من قناة | `Save Selection…`<br>`Load Selection…` | ناقص | - | 4 |

## Filter

المصدر: [مرجع الفلاتر الرسمي](https://helpx.adobe.com/photoshop/using/filter-effects-reference.html). ‏Neural Filters وBlur Gallery من فهرس الدليل.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Last Filter | `Last Filter` | شغال | - | - |
| Convert for Smart Filters | `Convert for Smart Filters` | شغال | - | - |
| Neural Filters | - | مش عندنا | خدمة وموديلات Adobe. المقابل اللي ينفع على الجهاز في المرحلة 10 | 10 |
| Filter Gallery | `Filter Gallery…` | جزئي | الـ 47 فلتر، والطبقات فوق بعض وترتيبها وإخفاؤها. الناقص: تحميل Texture من ملف، واختيار لون Neon Glow من لوحة ألوان (دلوقتي من اللون الأمامي) | 6 |
| Camera Raw Filter | `RawDraft…` | جزئي | نافذته كلها: Light وColor وEffects وCurve وColor Mixer وPoint Color وColor Grading وDetail وOptics وCalibration وCrop & Geometry بالـ Upright وMasking وPresets وقبل/بعد. وRemove وHeal وClone وRed Eye، والماسك من كذا جزء (Add وSubtract وIntersect)، والـ Profiles بقوتها (24 شكل بتوعنا)، وثلاث LUTs، وSnapshots، وقوة الـ Preset واستيراده وتصديره، والـ Upright Guided وConstrain Crop. الناقص: Lens Blur، وماسك Subject وSky وPeople، وHDR، والـ Denoise بالذكاء، ومزامنة كذا صورة. ملفات الكاميرات بتتفتح فيها على طول: DNG وCR2 وNEF وARW وRW2 وORF وPEF، والحرارة بالكلفن، واللي فوق الأبيض بيرجع. لسه: CR3 وRAF وsRAW | 6 |
| Liquify | `Liquify…` | جزئي | نافذته كلها: Warp وReconstruct وSmooth وTwirl وPucker وBloat وPush Left وFreeze وThaw، والماسك والشبكة وحفظها. الناقص: Face-Aware (محتاج موديل)، وShow Backdrop، وضغط القلم، والماسك من التحديد | 6 |
| Lens Correction | `Lens Correction…` | جزئي | التشويه والهوامش الملونة والـ Vignette والمنظور والدوران والحواف. الناقص: ملفات العدسات (Auto Correction) والأدوات على الصورة | 6 |
| Adaptive Wide Angle, Vanishing Point | `Adaptive Wide Angle…`<br>`Vanishing Point…` | ناقص | - | 6 |
| Blur > Gaussian Blur | `Blur > Gaussian Blur…` | جزئي | بيوقف الواجهة | 1 |
| Blur: Motion Blur | `Blur > Motion Blur…` | شغال | - | - |
| Blur: Average, Blur, Blur More, Box Blur, Surface Blur | `Blur > Average`<br>`Blur > Blur`<br>`Blur > Blur More`<br>`Blur > Box Blur…`<br>`Blur > Surface Blur…` | شغال | - | - |
| Blur: Radial Blur, Smart Blur | `Blur > Radial Blur…`<br>`Blur > Smart Blur…` | شغال | - | - |
| Blur: Lens Blur | `Blur > Lens Blur…` | جزئي | الناقص: Depth Map من الشفافية أو الماسك | 6 |
| Blur: Shape Blur | `Blur > Shape Blur…` | جزئي | 9 أشكال جاهزة. الناقص: أشكال المستخدم | 6 |
| Blur Gallery: Field, Iris, Tilt-Shift, Path, Spin | `Blur Gallery > Field Blur…`<br>`Blur Gallery > Iris Blur…`<br>`Blur Gallery > Tilt-Shift…`<br>`Blur Gallery > Path Blur…`<br>`Blur Gallery > Spin Blur…` | جزئي | الأماكن والحلقات والخطوط بتتمسك على الصورة. الناقص: أكتر من دبوس، وBokeh، والماسك المحفوظ | 6 |
| Distort: Pinch, Polar Coordinates, Spherize, Twirl | `Distort > Pinch…`<br>`Distort > Polar Coordinates…`<br>`Distort > Spherize…`<br>`Distort > Twirl…` | شغال | - | - |
| Distort: ZigZag | `Distort > ZigZag…` | شغال | - | - |
| Distort: Ripple, Wave | `Distort > Ripple…`<br>`Distort > Wave…` | جزئي | شكل الموجة نفسها مش هو بتاع Photoshop | 6 |
| Distort: Displace | `Distort > Displace…` | ناقص | - | 6 |
| Distort: Shear | `Distort > Shear…` | جزئي | خمس نقط بأرقام بدل خط بيتسحب | 6 |
| Noise: Dust & Scratches, Median | `Noise > Dust & Scratches…`<br>`Noise > Median…` | شغال | - | - |
| Noise: Despeckle | `Noise > Despeckle` | شغال | - | - |
| Noise: Add Noise | `Noise > Add Noise…` | جزئي | الحبيبات عشوائية، وقوتها لسه مش متقارنة | 6 |
| Noise: Reduce Noise | `Noise > Reduce Noise…` | جزئي | الناقص: قوة لكل قناة لوحدها. القوة مش متقارنة بـ Photoshop | 6 |
| Pixelate: Color Halftone, Crystallize, Fragment, Mosaic | `Pixelate > Color Halftone…`<br>`Pixelate > Crystallize…`<br>`Pixelate > Fragment`<br>`Pixelate > Mosaic…` | شغال | - | - |
| Pixelate: Mezzotint, Pointillize | `Pixelate > Mezzotint…`<br>`Pixelate > Pointillize…` | شغال | - | - |
| Pixelate: Facet | `Pixelate > Facet` | جزئي | القاعدة اللي Photoshop بيجمّع بيها الألوان مش معروفة، والفرق في حواف الأشكال | 6 |
| Render: Clouds, Difference Clouds, Fibers | `Render > Clouds`<br>`Render > Difference Clouds`<br>`Render > Fibers…` | جزئي | عشوائية، والشكل لسه مش متقارن | 6 |
| Render: Flame, Picture Frame, Tree | `Render > Flame…`<br>`Render > Picture Frame…`<br>`Render > Tree…` | ناقص | - | 6 |
| Render: Lens Flare, Lighting Effects | `Render > Lens Flare…`<br>`Render > Lighting Effects…` | جزئي | النور بيتسحب على الصورة، وLighting بنور واحد. الشكل بتاعنا | 6 |
| Sharpen > Unsharp Mask | `Sharpen > Unsharp Mask…` | جزئي | Threshold، وبيوقف الواجهة | 1 |
| Sharpen > Smart Sharpen | `Sharpen > Smart Sharpen…` | جزئي | الأنواع التلاتة وShadows وHighlights شغالين. القوة مش متقارنة بـ Photoshop | 6 |
| Sharpen: Sharpen, Sharpen Edges, Sharpen More | `Sharpen > Sharpen`<br>`Sharpen > Sharpen Edges`<br>`Sharpen > Sharpen More` | شغال | - | - |
| Sharpen: Shake Reduction | `Sharpen > Shake Reduction…` | ناقص | - | 6 |
| Stylize: Emboss, Find Edges, Solarize, Tiles, Trace Contour | `Stylize > Emboss…`<br>`Stylize > Find Edges`<br>`Stylize > Solarize`<br>`Stylize > Tiles…`<br>`Stylize > Trace Contour…` | شغال | - | - |
| Stylize: Wind | `Stylize > Wind…` | شغال | - | - |
| Stylize: Diffuse | `Stylize > Diffuse…` | جزئي | Anisotropic بيطلع أنعم من بتاع Photoshop | 6 |
| Stylize: Extrude, Oil Paint | `Stylize > Extrude…`<br>`Stylize > Oil Paint…` | جزئي | شغالين. الشكل مش متقارن بـ Photoshop | 6 |
| Other: High Pass, Maximum, Minimum, Offset | `Other > High Pass…`<br>`Other > Maximum…`<br>`Other > Minimum…`<br>`Other > Offset…` | شغال | - | - |
| Other: Custom | `Other > Custom…` | جزئي | الـ 25 خانة وScale وOffset. الناقص: Load وSave | 6 |
| Video: De-Interlace, NTSC Colors | `Video > De-Interlace…`<br>`Video > NTSC Colors` | شغال | - | 6 |
| Gallery > Artistic (13) | - | شغال | القوة مش متقارنة بـ Photoshop | - |
| Gallery > Brush Strokes (8) | - | شغال | القوة مش متقارنة بـ Photoshop | - |
| Gallery > Sketch (14) | - | شغال | القوة مش متقارنة بـ Photoshop | - |
| Gallery > Texture (6) | - | شغال | القوة مش متقارنة بـ Photoshop | - |

## View

المصدر: زي قسم File. المقارنة من [ملاحظات الإصدار](https://helpx.adobe.com/photoshop/desktop/whats-new/photoshop-on-desktop-release-notes.html).

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Zoom In | `Zoom In` | شغال | - | - |
| Zoom Out | `Zoom Out` | شغال | - | - |
| Fit on Screen | `Fit on Screen` | شغال | - | - |
| 100% | `100%` | شغال | - | - |
| 200% | `200%` | شغال | - | - |
| Fit Layer on Screen | `Fit Layer on Screen` | شغال | - | - |
| Print Size | `Print Size` | شغال | - | - |
| Pixel Aspect Ratio | `Pixel Aspect Ratio` | ناقص | - | 3 |
| Proof Setup / Proof Colors / Gamut Warning | `Proof Setup > Custom…`<br>`Proof Setup > Working CMYK`<br>`Proof Setup > Internet Standard RGB (sRGB)`<br>`Proof Setup > Color Blindness: Red`<br>`Proof Setup > Color Blindness: Green`<br>`Proof Colors`<br>`Gamut Warning` | ناقص | - | 2 |
| Pattern Preview | `Pattern Preview` | ناقص | - | 7 |
| Quick Compare | `Quick Compare` | شغال | - | - |
| Screen Mode (F) | `Screen Mode > Standard`<br>`Screen Mode > Full Screen with Menu Bar`<br>`Screen Mode > Full Screen` | جزئي | ملء الشاشة نفسه على Windows ما اتجربش بالعين لسه | 3 |
| Extras | `Extras` | شغال | - | - |
| Show > Grid / Pixel Grid | `Show > Grid`<br>`Show > Pixel Grid` | جزئي | المسافة ثابتة 100 بكسل، ومن غير التصاق | 4 |
| Show > Layer Edges / Selection Edges | `Show > Layer Edges`<br>`Show > Selection Edges` | شغال | - | - |
| Show > Guides / Smart Guides، وSnap To، وأوامر Guides | `Show > Guides`<br>`Show > Smart Guides`<br>`Snap To > Guides`<br>`Snap To > Grid`<br>`Snap To > Layers`<br>`Snap To > Document Bounds`<br>`Guides > New Guide…`<br>`Guides > New Guide Layout…`<br>`Guides > Lock Guides`<br>`Guides > Clear Guides` | شغال | - | - |
| Show > Target Path | `Show > Target Path` | ناقص | مع أداة القلم | 8 |
| Rulers | `Rulers` | جزئي | وحدات غير البكسل، ونقل الصفر | 4 |
| Snap | `Snap` | شغال | - | - |
| New Guide / Guide Layout / Lock / Clear | - | جزئي | لون لكل دليل لوحده | 4 |
| Flip View / Rotate View | `Flip Horizontal`<br>`tool:rotateView` | ناقص | - | 3 |

## Plugins وWindow وHelp

المصدر: اللوحات من [فهرس الدليل](https://helpx.adobe.com/photoshop/desktop/repair-retouch/remove-objects-fill-space/retouch-tools-overview.html)، والباقي زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Browse Plugins | `Browse Plugins…` | ناقص | - | 9 |
| Manage Plugins، وفلاتر `.8bf` في آخر قايمة Filter | `Manage Plugins…` | جزئي | فلاتر 8-بت 64-bit على Windows في عملية لوحدها. الناقص: 16 و32-بت، وChannel Ports، وAction Descriptors، وبلاجنز UXP | 9 |
| Adjustments | `Adjustments` | جزئي | قوالب جاهزة | 6 |
| Color | `Color` | جزئي | سلايدرات RGB وHSL وCMYK، وآخر الألوان | 3 |
| History | `History` | جزئي | Non-Linear History | 5 |
| Layers | `Layers` | جزئي | بحث وفلترة، ربط، ألوان الصفوف | 4 |
| Properties | `Properties` | جزئي | Kerning، وFeather وInvert للماسك، وأزرار طبقة الضبط (قص، قبل، رجوع، إخفاء) | 7 |
| Swatches | `Swatches` | جزئي | مجموعات، إضافة وحذف، .aco و.ase | 8 |
| Hide panels (Tab، وShift+Tab للوحات بس) | `Hide or Show Panels`<br>`Hide or Show Panels on the Right` | شغال | - | - |
| Channels | `Channels` | ناقص | التاب ظاهر ومعطّل | 4 |
| Paths | `Paths` | ناقص | التاب ظاهر ومعطّل | 4 |
| Gradients | `Gradients` | ناقص | التاب ظاهر ومعطّل | 6 |
| Actions | `Actions` | ناقص | - | 9 |
| Brushes / Brush Settings | `Brushes`<br>`Brush Settings` | شغال | - | - |
| Character / Paragraph / Glyphs / Styles | `Character`<br>`Paragraph`<br>`Glyphs`<br>`Panels > Character Panel`<br>`Panels > Paragraph Panel`<br>`Panels > Glyphs Panel`<br>`Panels > Character Styles Panel`<br>`Panels > Paragraph Styles Panel` | شغال | - | - |
| Clone Source | `Clone Source` | ناقص | - | 5 |
| Histogram / Info / Navigator | `Histogram`<br>`Info`<br>`Navigator` | جزئي | Histogram للتحديد أو لطبقة، وعينات Color Sampler في Info، ولون إطار Navigator | 6 |
| Layer Comps | `Layer Comps` | ناقص | - | 7 |
| Libraries | `Libraries` | ناقص | مرتبطة بالحساب | 9 |
| Patterns / Shapes / Styles | `Patterns`<br>`Shapes`<br>`Styles` | ناقص | - | 7 |
| Tool Presets | `Tool Presets` | ناقص | - | 3 |
| Timeline / Measurement Log / Notes | `Timeline`<br>`Notes` | ناقص | - | 9 |
| Version History | - | مش عندنا | قايمة على تخزين Adobe. عندنا الاسترجاع المحلي في المرحلة 3 | - |
| Contextual Task Bar | `Contextual Task Bar` | جزئي | الشريط موجود، وأزرار الذكاء معطّلة | 10 |
| Workspace: Essentials, Painting, Photography, Reset | `Workspace > Essentials`<br>`Workspace > Painting`<br>`Workspace > Photography`<br>`Workspace > Reset Workspace` | شغال | - | - |
| Workspace: New, Delete, Lock | `Workspace > New Workspace…`<br>`Workspace > Delete This Workspace`<br>`Workspace > Lock Workspace` | شغال | - | - |
| Arrange: Tile و2-up لحد 6-up وMatch | `Arrange > Tile All Vertically`<br>`Arrange > Tile All Horizontally`<br>`Arrange > 2-up Horizontal`<br>`Arrange > 2-up Vertical`<br>`Arrange > 3-up Horizontal`<br>`Arrange > 3-up Vertical`<br>`Arrange > 3-up Stacked`<br>`Arrange > 4-up`<br>`Arrange > 6-up`<br>`Arrange > Consolidate All to Tabs`<br>`Arrange > Match Zoom`<br>`Arrange > Match Location`<br>`Arrange > Match All` | شغال | - | - |
| Arrange: نوافذ عايمة | `Arrange > Float in Window`<br>`Arrange > Float All in Windows` | ناقص | نافذة Windows لكل مستند | 3 |
| Options / Tools / الملفات المفتوحة | `Options`<br>`Tools`<br>`Open Documents` | شغال | - | - |
| Shortcuts help | `Keyboard Shortcuts…` | شغال | - | - |
| About | `About FotoDraft` | شغال | - | - |

## الجديد في الإصدار 28

المصدر: [ملاحظات الإصدار الرسمية](https://helpx.adobe.com/photoshop/desktop/whats-new/photoshop-on-desktop-release-notes.html)، والسلوك بالتفصيل من مراجعات [PiXimperfect](https://www.piximperfect.com/blog/photoshop-2027-new-features) و[PhotoshopCAFE](https://photoshopcafe.com/photoshop-2027-new-features/) و[Glyn Dewis](https://glyndewis.com/blog/photoshop-facelift-2026).

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| الواجهة الجديدة: أركان مدوّرة، تباين أعلى، واختيار الثيم ولون التمييز | `Appearance > Dark`<br>`Appearance > Darkest`<br>`Appearance > Light`<br>`Appearance > Blue Accent`<br>`Appearance > Amber Accent` | جزئي | كله من DraftUI. ناقص صفحته في Preferences، وشريط عنوان النافذة في Windows | 3 |
| مجموعة الأداة تفتح بالوقوف عليها، ومفتاح لإيقافها | - | شغال | من Preferences > Tools، ومقفولة لوحدها | - |
| Quick Compare: يمين وشمال بخط يتسحب، فوق وتحت، أو تبديل بضغطة، والتكبير شغال جواه | - | شغال | - | - |
| منتقي الألوان: آخر الألوان تحت الحقل، مشتركة مع Swatches، وHSL، ولصق كود Hex | - | ناقص | كود Hex بيتكتب في لوحة Color، والباقي لسه | 3 |
| قنوات Curves وألوان Hue/Saturation دواير ملوّنة بدل قايمة | - | ناقص | - | 6 |
| Edit Rotation | - | ناقص | سلوكه ما اتوصفش في الصفحة الرسمية، يتراجع وقت بنائه | 4 |
| Noise Gradient | - | ناقص | مع محرر التدرّج | 6 |
| Copy / Paste Character Style | - | ناقص | - | 7 |
| نص مؤقت من اختيارك بدل Lorem Ipsum | - | ناقص | - | 7 |
| Layer Cleanup: مسح الطبقات الفاضية وتسمية الطبقات بمعاينة | - | ناقص | - | 4 |
| فتح JPEG كطبقة عادية، ومستند جديد من غير Background | - | جزئي | الـ JPEG بيفتح طبقة عادية. ناقص الاختيار في Preferences | 3 |
| Select Subject وRemove tool على الجهاز | - | ناقص | - | 10 |
| ثلاث LUTs فوق بعض في Camera Raw، وGlow باتجاه، وترميم البشرة | `RawDraft…` | جزئي | Glow بخمس أشكال شغال، ومنهم اتنين باتجاه. ثلاث LUTs فوق بعض شغالين وكل واحد بقوته. الناقص: ترميم البشرة | 6 |
| Timelapse: تسجيل الرسم كفيديو | - | ناقص | المحرك بيكتب فيديو، فالشغل في الواجهة | 9 |
| Convert to Text Layers، Mockup | - | ناقص | في النسخة التجريبية عندهم | 10 |
| Relight، Restyle، Recompose، Camera Angles، Prompt to edit | - | مش عندنا | بتشتغل على سيرفر وبرصيد مدفوع. الإضاءة على الجهاز تتبحث في المرحلة 10 | 10 |

### اللي المستخدمين بيشتكوا منه، وإحنا نعمله إزاي

| الشكوى | المصدر | عندنا |
|---|---|---|
| الفرشة بتبطأ مع الشغل، خصوصاً مع طبقات ضبط بماسك | [منتدى Adobe، 27.10](https://community.adobe.com/questions-712/photoshop-27-10-becomes-progressively-slower-during-normal-use-with-severe-brush-lag-and-masked-adjustment-layers-blinking-in-and-out-1639263) | الفرشة بترسم اللي لمسته بس، و`foto-bench` بيقيسها في كل PR |
| سحب صورة على المستند وEnter بيوقّف البرنامج 10 إلى 15 ثانية | [منتدى Adobe، 27.10 لحد 28.0](https://community.adobe.com/questions-712/photoshop-27-10-and-27-11-have-a-10-15-second-delay-when-placing-an-image-by-drag-and-drop-and-pressing-enter-to-confirm-transform-1645251) | السحب بينزل الصورة طبقة عادية. لما Smart Objects تتبني، التجهيز يبقى في الخلفية |
| مجموعة الأداة اللي بتفتح بالوقوف بتغطي الأداة اللي جنبها | [منتدى Adobe](https://community.adobe.com/questions-712/new-toolbar-flyouts-obscure-the-tool-next-to-it-1658258) | تفتح بعد وقفة قصيرة، بره عمود الأدوات، ومفتاح يقفلها |
| مجموعة الأدوات بترجع لأول أداة بعد إعادة التشغيل | [Glyn Dewis](https://glyndewis.com/blog/photoshop-facelift-2026) | آخر أداة في كل مجموعة تتحفظ مع الترتيب |
| منتقي الألوان الجديد: خطوات أكتر، والـ Hex كان بيطلع فاضي | [منتدى Adobe](https://community.adobe.com/questions-700/photoshop-beta-28-0-1-major-regression-in-color-picker-usability-1652454) | لون الطبقة يتغير بضغطة واحدة، والـ Hex دايماً ظاهر |
| حدود الطبقة اللي بتظهر مع كل حركة ماوس مزعجة | [منتدى Adobe](https://community.adobe.com/questions-700/hover-layer-bounds-is-now-in-photoshop-beta-668826/index3.html) | مقفولة من الأول، واختيار في شريط أداة التحريك |
| Quick Compare بيقارن ببداية الجلسة بس، فالملف اللي اتقفل وفتح ما يبانش فيه فرق | PiXimperfect وPhotoshopCAFE | نقارن بأي خطوة من History |

## من فهرس دروس Tooltorial

المصدر: [فهرس الكورس](https://tooltorial.net/photoshop/)، 475 درس في 24 شابتر، طلب المالك 26 ديسمبر 2026. الفهرس كله اتقارن بالجرد ده، واللي هنا هو اللي ما كانش مكتوب فوق أو كان مجمّع في صف واحد. رقم الدرس جنب كل صف عشان يتقري وقت بناء الجزء بتاعه.

اتقرت بالكامل: الدروس 1 و3 و4 و5 ومن 9 لحد 23 و27 و28 و32 و37 و258، ومراجع القوايم واللوحات 439 و445 لحد 452. ومن شابتر Camera Raw: ‏203 لحد 207 ومن 210 لحد 217 (الباقي منه 202 و208 و209). ومن شابتر الفلاتر: 237 و259 لحد 262 و264 و270 و281 و285 و286 و287 و289 و291 و292 و294 و300. ومن Smart Objects والتحويل: 243 لحد 246 و330 و331. ترتيب القوايم واختصاراتها في `interface.json` ماشي عليهم. الباقي من عنوانه بس، فالإعدادات الداخلية لكل درس تتاخد منه لما نوصله. الموقع محفوظ الحقوق: بناخد منه إيه اللي البرنامج بيعمله، مش نصه ولا صوره.

**التخطيط:** ترتيب القوايم الحداشر، وشريط الإعدادات تحتها، والأدوات شمال، والتابات فوق الصورة، والشريط العائم تحتها، واللوحات يمين بعمود أيقونات، وشريط الحالة تحت: كله عندنا في نفس المكان. خانات الأدوات كلها في مكانها بترتيب الدرس 11، واللي لسه مش معمول ظاهر ومعطّل.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Home Screen: الأخيرة وجديد وفتح (درس 3) | - | شغال | - | - |
| قوالب مقاسات المستند الجديد (ورق، شاشة، سوشيال، فيديو) (درس 5) | - | شغال | - | - |
| نافذة مستند عايمة، وترتيب النوافذ، وMatch Zoom / Location (درس 9–10) | - | جزئي | النافذة العايمة، ونافذة تانية لنفس المستند | 3 |
| Edit Toolbar: ترتيب الشريط وتجميع الأدوات (درس 12) | - | شغال | - | - |
| تعديل القوايم: إخفاء وتلوين (درس 23) | - | جزئي | مجموعات محفوظة، وقوايم اللوحات | 3 |
| Spring-loaded: ضغطة مطوّلة على حرف الأداة ترجّع اللي قبلها لما تسيب (درس 24) | - | شغال | - | - |
| تكبير بحفظ التفاصيل (Preserve Details) (درس 30) | - | ناقص | - | 6 |
| ستايلات جاهزة للنص والصورة: لوحة Styles بالحفظ والتطبيق (درس 56) | - | ناقص | - | 7 |
| Refine Hair وتنقية اللون في Select and Mask (درس 74–75) | - | ناقص | - | 4 |
| Delete and Fill Selection في خطوة (درس 81) | - | ناقص | - | 5 |
| تنقيط وترقيم (درس 93) | - | ناقص | - | 7 |
| ستايلات الحروف والفقرات (درس 95) | - | ناقص | - | 7 |
| الخطوط المتغيرة والملونة والإيموجي (درس 99–100) | - | ناقص | - | 7 |
| نص على مسار ونص جوه شكل (درس 101) | - | ناقص | - | 7 |
| تدقيق إملائي، وبحث واستبدال في النص (درس 107) | - | ناقص | - | 7 |
| Anti-Alias | `Anti-Alias > None`<br>`Anti-Alias > Smooth` | جزئي | Sharp وCrisp وStrong | 7 |
| استبدال الخطوط الناقصة عند الفتح (درس 110) | `Manage Missing Fonts` | ناقص | - | 7 |
| كل صفحات Brush Settings: Shape وScattering وTexture وDual وColor وTransfer وPose (درس 116–120) | `Brush Settings` | جزئي | معاني الأرقام من دليل Adobe، ومش متقارنة بخط مرسوم في Photoshop | 5 |
| رسم متماثل (Symmetry) (درس 133) | - | ناقص | - | 5 |
| Bitmap وHalftone وDuotone وIndexed (درس 135–137) | - | ناقص | - | 2 |
| قنوات Spot (درس 140) | - | ناقص | - | 2 |
| شكل حي: نقط ومقاطع في الحد ورؤوس أسهم (درس 143–145) | - | ناقص | - | 7 |
| كثافة الماسك ونعومته من Properties (درس 156) | - | شغال | - | - |
| ماسك لكل عنصر في الصورة (درس 162) | - | ناقص | - | 10 |
| ماسكات الإضاءة من القنوات (درس 164, 344) | - | ناقص | - | 4 |
| Light وRelight وColor and Vibrance وClarity and Dehaze وGrain كطبقات ضبط (درس 188–190) | - | ناقص | - | 6 |
| Adjustment Brush (درس 191) | `tool:adjustBrush` | ناقص | - | 6 |
| عرض HDR وتصديره (درس 201) | - | ناقص | - | 2 |
| Camera Raw: ‏Light وColor وEffects وCurve وDetail وCalibration وCrop وMasks وPresets وLens ومزامنة صور (درس 202–217) | `RawDraft…` | جزئي | الناقص: مزامنة كذا صورة، وملفات CR3 وRAF، وتصحيح العدسة من ملفها | 6 |
| Content-Aware Fill بنافذته وContent-Aware Scale (درس 224, 228) | - | ناقص | - | 5 |
| Liquify على الوش: عين وأنف وبق (درس 238) | - | ناقص | - | 6 |
| Split Warp (درس 245) | - | شغال | - | - |
| Smart Objects: تعديل المحتوى واستبداله وربطه وتجميعه وفكه لطبقات (درس 249–252) | - | جزئي | الناقص: الربط بملف والتجميع | 7 |
| Flame وTree وPicture Frame (درس 299) | - | ناقص | - | 6 |
| لف التصميم على أسطوانة، وMockup (درس 329–330) | - | جزئي | الأسطوانة شغالة من Warp. الناقص: Mockup | 7 |
| بانوراما 360 (درس 333) | - | ناقص | - | 9 |
| Auto-Align وAuto-Blend وFocus Stacking وStack Modes (درس 248, 342–343) | - | ناقص | - | 9 |
| Actions بشروط ووقفات (درس 388–389) | - | ناقص | - | 9 |
| قص صور السكانر وتعديلها لوحدها (درس 394) | - | ناقص | - | 9 |
| تايم لاين: فريمات، Tween، كي فريمات، وRender Video (درس 397–402) | - | ناقص | - | 9 |
| مسار قص للطباعة، وحدود الحبر (درس 405–406) | - | ناقص | - | 8 |
| نسخ CSS وSVG من الطبقة (درس 411) | - | ناقص | - | 8 |
| بيانات الصورة: حقوق وكلمات (درس 412) | - | ناقص | - | 8 |
| نقل الإعدادات والقوالب من نسخة لنسخة (درس 436–437) | - | ناقص | - | 3 |
| رسالة واضحة لكل سبب بيمنع الأداة: طبقة مقفولة، مفيش تحديد، قناة مخفية (درس 458, 466–470) | - | جزئي | سبب التعطيل بيظهر في القوايم. باقي أسباب الأدوات تتراجع أداة أداة | 3 |

## الذكاء

المصدر: أسماء الخدمات من [ملاحظات الإصدار](https://helpx.adobe.com/photoshop/desktop/whats-new/photoshop-on-desktop-release-notes.html).

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Generative Fill / Expand / Generate Image / Harmonize | - | مش عندنا | محتاج خدمة بفلوس. الزرار معطّل ولازم يقول السبب ده بالظبط | 10 |
| Remove Background | - | ناقص | - | 10 |
| Super Zoom / Generative Upscale | - | ناقص | تكبير على الجهاز | 10 |
| AI Assistant | - | مش عندنا | خدمة على سيرفر | 10 |

## الملفات

المصدر: الدليل الرسمي وصيغنا في `docs/FILE_TYPES.md`.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| PSD فتح | - | جزئي | 16-بت بينزل 8، و32-بت بيترفض. Smart Objects بكسلات | 8 |
| PSD حفظ | - | جزئي | الأشكال بكسلات، وجزء من الضبط. النص بيتحفظ نص، وما اتفتحش في Photoshop نفسه لسه | 8 |
| PSB فتح | - | جزئي | زي PSD | 8 |
| PSB حفظ | - | ناقص | - | 8 |
| JPEG, PNG, WebP, TIFF | - | جزئي | 8-بت، ومن غير بيانات وصفية | 8 |
| GIF, BMP, HEIC, AVIF, EXR, SVG, PDF, RAW | - | ناقص | اللي بيفتحه FFmpeg ما اتجربش هنا | 8 |
| 16-بت و32-بت | - | ناقص | - | 2 |
| CMYK, Lab, Grayscale, Indexed | - | ناقص | - | 2 |
