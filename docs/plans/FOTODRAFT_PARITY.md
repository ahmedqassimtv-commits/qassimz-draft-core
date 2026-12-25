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
| الأدوات | 5 | 20 | 37 | 0 |
| File | 3 | 9 | 11 | 1 |
| Edit | 11 | 6 | 15 | 0 |
| Image | 13 | 9 | 18 | 0 |
| Layer | 32 | 13 | 15 | 0 |
| Type | 1 | 1 | 10 | 0 |
| Select | 8 | 3 | 10 | 0 |
| Filter | 1 | 2 | 21 | 1 |
| View | 6 | 1 | 9 | 0 |
| Plugins وWindow وHelp | 2 | 9 | 14 | 1 |
| الجديد في الإصدار 28 | 0 | 2 | 13 | 1 |
| من فهرس دروس Tooltorial | 0 | 3 | 42 | 0 |
| الذكاء | 0 | 0 | 2 | 2 |
| الملفات | 0 | 4 | 4 | 0 |
| **المجموع** | **82** | **82** | **221** | **6** |

العدد عدد صفوف، والصف ممكن يضم أكتر من أمر: ما ينفعش يتقري كنسبة إنجاز.

## القياس على جهاز المالك

لسه. `foto-bench.exe` محتاج يشتغل على الجهاز نفسه (i5-6500، RX 580)، والأرقام تتكتب هنا.

## الأدوات

المصدر: [تحديد](https://helpx.adobe.com/photoshop/desktop/make-selections/get-started-selections/selection-tools-overview.html)، [رسم](https://helpx.adobe.com/photoshop/desktop/apply-painting-techniques/fill-objects-selections-layers/painting-tools-overview.html)، [ترميم](https://helpx.adobe.com/photoshop/desktop/repair-retouch/remove-objects-fill-space/retouch-tools-overview.html). أدوات القلم والأشكال والنص والتنقل من معرفة بالبرنامج، صفحتها الرسمية ما اتفتحتش.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Move | `tool:move` | جزئي | Show Transform Controls، واختيار المجموعة بدل الطبقة، وحدود الطبقة عند الوقوف عليها | 3 |
| Artboard | - | ناقص | - | 7 |
| Rectangular Marquee | `tool:marquee` | جزئي | نسبة ثابتة ومقاس ثابت، ونقل حدود التحديد بالسحب | 4 |
| Elliptical Marquee | `tool:ellipseMarquee` | جزئي | نفس اللي فوق | 4 |
| Single Row / Single Column Marquee | - | ناقص | - | 4 |
| Lasso | `tool:lasso` | شغال | - | - |
| Polygonal Lasso | `tool:polygonLasso` | شغال | - | - |
| Magnetic Lasso | - | ناقص | - | 4 |
| Object Selection | - | ناقص | - | 4 |
| Quick Selection | `tool:quickSelect` | ناقص | - | 4 |
| Selection Brush | - | ناقص | - | 4 |
| Magic Wand | `tool:wand` | جزئي | مقاس العينة | 4 |
| Crop | `tool:crop` | جزئي | نسب جاهزة، Straighten، تدوير الإطار | 4 |
| Perspective Crop | - | ناقص | - | 4 |
| Slice / Slice Select | - | ناقص | - | 8 |
| Frame | - | ناقص | - | 7 |
| Eyedropper | `tool:eyedropper` | جزئي | متوسط 3×3 وما فوق، وعينة من الطبقة الحالية | 3 |
| Color Sampler | - | ناقص | - | 3 |
| Ruler | - | ناقص | - | 4 |
| Note | - | ناقص | - | 9 |
| Count | - | ناقص | - | 9 |
| Spot Healing Brush | `tool:heal` | ناقص | - | 5 |
| Healing Brush | - | ناقص | - | 5 |
| Patch | - | ناقص | - | 5 |
| Content-Aware Move | - | ناقص | - | 5 |
| Remove | - | ناقص | - | 5 |
| Red Eye | - | ناقص | - | 5 |
| Brush | `tool:brush` | جزئي | محرك الفرش الكامل، وطرق دمج للفرشة، وتنعيم الخط | 5 |
| Pencil | - | ناقص | - | 5 |
| Color Replacement | - | ناقص | - | 5 |
| Mixer Brush | - | ناقص | - | 5 |
| Clone Stamp | `tool:stamp` | جزئي | Aligned، والنسخ من كل الطبقات، ولوحة Clone Source | 5 |
| Pattern Stamp | - | ناقص | - | 5 |
| History Brush | - | ناقص | - | 5 |
| Art History Brush | - | ناقص | - | 5 |
| Eraser | `tool:eraser` | جزئي | Erase to History | 5 |
| Background Eraser | - | ناقص | - | 5 |
| Magic Eraser | - | ناقص | - | 5 |
| Gradient | `tool:gradient` | جزئي | خطي ودائري بلونين بس: ناقص Angle وReflected وDiamond ومحرر التدرّج | 6 |
| Paint Bucket | `tool:bucket` | جزئي | الملء بباترن | 7 |
| Blur | `tool:blur` | جزئي | العينة من كل الطبقات | 5 |
| Sharpen | `tool:sharpen` | جزئي | حماية التفاصيل | 5 |
| Smudge | - | ناقص | - | 5 |
| Dodge | `tool:dodge` | جزئي | Shadows وMidtones وHighlights، وحماية الألوان | 5 |
| Burn | `tool:burn` | جزئي | نفس اللي فوق | 5 |
| Sponge | `tool:sponge` | جزئي | اختيار Saturate من الشريط (دلوقتي بـ Alt) | 5 |
| Pen / Freeform / Curvature Pen | - | ناقص | - | 4 |
| Add / Delete / Convert Point | - | ناقص | - | 4 |
| Path Selection / Direct Selection | - | ناقص | - | 4 |
| Horizontal Type | `tool:type` | جزئي | مؤشر جوه النص وتحديد جزء منه، وتنسيق لكل حرف | 7 |
| Vertical Type | - | ناقص | - | 7 |
| Type Mask | - | ناقص | - | 7 |
| Rectangle | `tool:rectangle` | جزئي | أركان مستقلة وتعديل على الصورة | 7 |
| Ellipse | `tool:ellipse` | شغال | - | - |
| Line | `tool:line` | جزئي | رؤوس أسهم | 7 |
| Triangle / Polygon / Star / Custom Shape | - | ناقص | - | 7 |
| Hand | `tool:hand` | شغال | - | - |
| Rotate View | - | ناقص | - | 3 |
| Zoom | `tool:zoom` | جزئي | السحب لتكبير متدرّج أو مستطيل | 3 |
| Foreground / Background (X, D) | - | شغال | - | - |
| Quick Mask (Q) | - | ناقص | الزرار ظاهر ومعطّل | 4 |
| Screen Modes (F) | - | ناقص | - | 3 |

## File

المصدر: من معرفة بقوايم Photoshop 28. صفحة رسمية واحدة بكل القوايم ما اتلقتش، فأي صف يتراجع على صفحته وقت بنائه.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| New… | `New…` | جزئي | قوالب جاهزة، دقة، عمق ولون | 3 |
| Open… | `Open…` | جزئي | بيوقف الواجهة، والصيغ الناقصة تحت | 1 |
| Open Recent | `Open Recent` | شغال | - | - |
| Browse in Bridge | - | مش عندنا | برنامج تاني عند Adobe، المقابل AssetDraft | - |
| Open As / Open as Smart Object | - | ناقص | - | 7 |
| Close | `Close` | شغال | - | - |
| Close All / Close Others | - | ناقص | - | 3 |
| Save | `Save` | جزئي | بيوقف الواجهة | 1 |
| Save As… | `Save As…` | جزئي | PSB وخيارات كل صيغة | 8 |
| Save a Copy… | `Save a Copy…` | جزئي | نفس اللي فوق | 8 |
| Revert | - | ناقص | - | 3 |
| Quick Export | `Export > Quick Export as PNG` | جزئي | بيوقف الواجهة | 1 |
| Export As… (JPEG, WebP, TIFF) | `Export > Export as JPEG…`<br>`Export > Export as WebP…`<br>`Export > Export as TIFF…` | جزئي | مقاسات ومعاينة وحجم الملف وجودة | 8 |
| Export Layers / Layer Comps / Paths | - | ناقص | - | 8 |
| Generate Image Assets | - | ناقص | - | 8 |
| Place على طبقة أو Frame | `Place on Layer…` | جزئي | بتتقص على شكل الطبقة وتتحرك جواها. ناقص أداة Frame نفسها، وإبراز الصف وقت السحب | 7 |
| Place Embedded / Place Linked | `Place…` | جزئي | بتدخل بكسلات مش Smart Object | 7 |
| Package | - | ناقص | - | 7 |
| Automate: Batch, Photomerge, HDR, Contact Sheet | - | ناقص | - | 9 |
| Scripts: Image Processor, Load Files into Stack | - | ناقص | - | 9 |
| Import / Export: Data Sets | - | ناقص | - | 9 |
| File Info | - | ناقص | - | 8 |
| Print… | `Print…` | ناقص | - | 9 |
| Exit | `Exit` | شغال | - | - |

## Edit

المصدر: زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Undo | `Undo` | شغال | - | - |
| Redo | `Redo` | شغال | - | - |
| Toggle Last State | - | جزئي | ‏Ctrl+Alt+Z بيتراجع خطوة، مش بيبدّل | 3 |
| Fade | - | ناقص | - | 6 |
| Cut | `Cut` | شغال | - | - |
| Copy | `Copy` | جزئي | بكسلات بس، مش طبقات | 9 |
| Copy Merged | `Copy Merged` | شغال | - | - |
| Paste | `Paste` | شغال | - | - |
| Paste Special: In Place, Into, Outside | - | ناقص | - | 4 |
| Clear | `Clear` | شغال | - | - |
| Search | `Search…` | جزئي | أوامر بس | 3 |
| Check Spelling / Find and Replace Text | - | ناقص | - | 7 |
| Fill… | `Fill with Foreground Color`<br>`Fill with Background Color` | جزئي | نافذة Fill بباترن وشفافية ودمج | 4 |
| Stroke… | `Stroke…` | ناقص | - | 4 |
| Content-Aware Fill… | `Content-Aware Fill…` | ناقص | - | 5 |
| Content-Aware Scale | - | ناقص | - | 5 |
| Puppet Warp / Perspective Warp | - | ناقص | - | 6 |
| Free Transform | `Free Transform` | جزئي | Skew وDistort وPerspective وWarp، ونقطة مرجعية، وأرقام في الشريط | 4 |
| Transform > Again, Scale, Rotate, Skew, Distort, Perspective, Warp | - | ناقص | - | 4 |
| Transform > Rotate 180° | `Transform > Rotate 180°` | شغال | - | - |
| Transform > Rotate 90° Clockwise | `Transform > Rotate 90° Clockwise` | شغال | - | - |
| Transform > Rotate 90° Counter Clockwise | `Transform > Rotate 90° Counter Clockwise` | شغال | - | - |
| Transform > Flip Horizontal | `Transform > Flip Horizontal` | شغال | - | - |
| Transform > Flip Vertical | `Transform > Flip Vertical` | شغال | - | - |
| Auto-Align / Auto-Blend Layers | - | ناقص | - | 9 |
| Define Brush / Pattern / Shape | - | ناقص | - | 5 |
| Purge | - | ناقص | - | 3 |
| Presets | - | ناقص | - | 8 |
| Color Settings / Assign Profile / Convert to Profile | - | ناقص | - | 2 |
| Keyboard Shortcuts… | `Keyboard Shortcuts…` | جزئي | قايمة بس، من غير تعديل | 3 |
| Menus / Toolbar customisation | - | ناقص | - | 3 |
| Preferences | - | ناقص | - | 3 |

## Image

المصدر: الضبط: [صفحة التصحيح في الدليل](https://helpx.adobe.com/photoshop/desktop/repair-retouch/remove-objects-fill-space/retouch-tools-overview.html) (الفهرس الجانبي). الباقي زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Mode | `Mode` | ناقص | 8-بت RGB بس | 2 |
| Brightness/Contrast | `Adjustments > Brightness/Contrast…`<br>`New Adjustment Layer > Brightness/Contrast` | شغال | - | - |
| Levels | `Adjustments > Levels…`<br>`New Adjustment Layer > Levels` | جزئي | قطّارات الأسود والرمادي والأبيض، وAuto | 6 |
| Curves | `Adjustments > Curves…`<br>`New Adjustment Layer > Curves` | جزئي | قطّارات، ورسم حر، وAuto | 6 |
| Exposure | `Adjustments > Exposure…`<br>`New Adjustment Layer > Exposure` | شغال | - | - |
| Vibrance | `Adjustments > Vibrance…`<br>`New Adjustment Layer > Vibrance` | شغال | - | - |
| Hue/Saturation | `Adjustments > Hue/Saturation…`<br>`New Adjustment Layer > Hue/Saturation` | جزئي | كل لون لوحده | 6 |
| Color Balance | `Adjustments > Color Balance…`<br>`New Adjustment Layer > Color Balance` | جزئي | Shadows وMidtones وHighlights | 6 |
| Black & White | `Adjustments > Black & White…`<br>`New Adjustment Layer > Black & White` | جزئي | Tint وAuto | 6 |
| Photo Filter | `Adjustments > Photo Filter…`<br>`New Adjustment Layer > Photo Filter` | شغال | - | - |
| Invert | `Adjustments > Invert`<br>`New Adjustment Layer > Invert` | شغال | - | - |
| Posterize | `Adjustments > Posterize…`<br>`New Adjustment Layer > Posterize` | شغال | - | - |
| Threshold | `Adjustments > Threshold…`<br>`New Adjustment Layer > Threshold` | شغال | - | - |
| Gradient Map | `Adjustments > Gradient Map…`<br>`New Adjustment Layer > Gradient Map` | جزئي | محرر التدرّج | 6 |
| Channel Mixer | - | ناقص | - | 6 |
| Color Lookup | - | ناقص | - | 6 |
| Selective Color | - | ناقص | - | 6 |
| Shadows/Highlights | - | ناقص | - | 6 |
| HDR Toning | - | ناقص | - | 6 |
| Desaturate | - | ناقص | - | 6 |
| Match Color | - | ناقص | - | 6 |
| Replace Color | - | ناقص | - | 6 |
| Equalize | - | ناقص | - | 6 |
| Clarity and Dehaze, Grain, Light (طبقات ضبط جديدة) | - | ناقص | مذكورة في فهرس الدليل الرسمي | 6 |
| Auto Tone / Auto Contrast / Auto Color | - | ناقص | - | 6 |
| Image Size… | `Image Size…` | جزئي | طرق الحساب والوحدات والدقة | 6 |
| Canvas Size… | `Canvas Size…` | جزئي | نسبي ولون الامتداد | 4 |
| Image Rotation > 180° | `Image Rotation > 180°` | شغال | - | - |
| Image Rotation > 90° CW | `Image Rotation > 90° Clockwise` | شغال | - | - |
| Image Rotation > 90° CCW | `Image Rotation > 90° Counter Clockwise` | شغال | - | - |
| Image Rotation > Arbitrary | - | ناقص | - | 4 |
| Flip Canvas Horizontal | `Image Rotation > Flip Canvas Horizontal` | شغال | - | - |
| Flip Canvas Vertical | `Image Rotation > Flip Canvas Vertical` | شغال | - | - |
| Crop | `Crop` | شغال | - | - |
| Trim… | `Trim…` | ناقص | - | 4 |
| Reveal All | - | ناقص | - | 4 |
| Duplicate… | `Duplicate…` | جزئي | بيدمج الطبقات بدل ما ينسخها | 3 |
| Apply Image / Calculations | - | ناقص | - | 4 |
| Variables | - | ناقص | - | 9 |
| Analysis | - | ناقص | - | 9 |

## Layer

المصدر: زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| New Layer | `New Layer` | جزئي | نافذة الاسم والدمج | 3 |
| New Group | `New Group` | شغال | - | - |
| Layer from Background / Background from Layer | - | ناقص | - | 4 |
| Layer via Copy | `Layer via Copy` | شغال | - | - |
| Layer via Cut | `Layer via Cut` | شغال | - | - |
| Duplicate Layer | `Duplicate Layer` | جزئي | النسخ لمستند تاني | 4 |
| Delete Layer | `Delete Layer` | شغال | - | - |
| Quick Export Layer | - | ناقص | - | 8 |
| Layer Style > Drop Shadow | `Layer Style > Drop Shadow…` | جزئي | Contour وأكتر من نسخة | 7 |
| Layer Style > Inner Shadow | `Layer Style > Inner Shadow…` | جزئي | Contour وأكتر من نسخة | 7 |
| Layer Style > Outer Glow | `Layer Style > Outer Glow…` | جزئي | Contour | 7 |
| Layer Style > Inner Glow | `Layer Style > Inner Glow…` | جزئي | Contour | 7 |
| Layer Style > Bevel & Emboss | `Layer Style > Bevel & Emboss…` | جزئي | Contour وTexture | 7 |
| Layer Style > Satin | `Layer Style > Satin…` | جزئي | Contour | 7 |
| Layer Style > Stroke | `Layer Style > Stroke…` | جزئي | Contour وملء بتدرّج وباترن وأكتر من نسخة | 7 |
| Layer Style > Color Overlay | `Layer Style > Color Overlay…` | جزئي | أكتر من نسخة | 7 |
| Layer Style > Gradient Overlay | `Layer Style > Gradient Overlay…` | جزئي | أكتر من نسخة | 7 |
| Layer Style > Pattern Overlay | - | ناقص | - | 7 |
| Blending Options, Blend If | - | ناقص | - | 7 |
| Layer Style > Copy Layer Style | `Layer Style > Copy Layer Style` | شغال | - | - |
| Layer Style > Paste Layer Style | `Layer Style > Paste Layer Style` | شغال | - | - |
| Layer Style > Clear Layer Style | `Layer Style > Clear Layer Style` | شغال | - | - |
| Layer Style > Hide All Effects | `Layer Style > Show or Hide Effects` | شغال | - | - |
| Layer Style > Create Layers | `Layer Style > Rasterize Layer Style` | جزئي | بيدمجهم في الطبقة بدل طبقات منفصلة | 7 |
| Layer Style > Global Light, Scale Effects | - | ناقص | - | 7 |
| New Fill Layer: Solid, Gradient, Pattern | - | ناقص | - | 7 |
| Layer Mask > Reveal All | `Layer Mask > Reveal All` | شغال | - | - |
| Layer Mask > Hide All | `Layer Mask > Hide All` | شغال | - | - |
| Layer Mask > Reveal Selection | `Layer Mask > Reveal Selection` | شغال | - | - |
| Layer Mask > Hide Selection, From Transparency | - | ناقص | - | 4 |
| Layer Mask > Apply | `Layer Mask > Apply` | شغال | - | - |
| Layer Mask > Delete | `Layer Mask > Delete` | شغال | - | - |
| Layer Mask > Disable | `Layer Mask > Turn On or Off` | شغال | - | - |
| Vector Mask | - | ناقص | - | 4 |
| Create Clipping Mask | `Clipping Mask` | شغال | - | - |
| Smart Objects | - | ناقص | - | 7 |
| Rasterize | `Rasterize` | شغال | - | - |
| Group Layers | `Group Layers` | شغال | - | - |
| Ungroup Layers | `Ungroup Layers` | شغال | - | - |
| Hide Layers | - | جزئي | بالعين بس، من غير أمر ولا Ctrl+, | 3 |
| Arrange > Bring to Front | `Arrange > Bring to Front` | شغال | - | - |
| Arrange > Bring Forward | `Arrange > Bring Forward` | شغال | - | - |
| Arrange > Send Backward | `Arrange > Send Backward` | شغال | - | - |
| Arrange > Send to Back | `Arrange > Send to Back` | شغال | - | - |
| Arrange > Reverse | - | ناقص | - | 4 |
| Align > Left Edges | `Align > Left Edges` | شغال | - | - |
| Align > Horizontal Centers | `Align > Horizontal Centers` | شغال | - | - |
| Align > Right Edges | `Align > Right Edges` | شغال | - | - |
| Align > Top Edges | `Align > Top Edges` | شغال | - | - |
| Align > Vertical Centers | `Align > Vertical Centers` | شغال | - | - |
| Align > Bottom Edges | `Align > Bottom Edges` | شغال | - | - |
| Distribute | - | ناقص | - | 4 |
| Combine Shapes | - | ناقص | - | 7 |
| Lock Layers | `Lock Layer` | شغال | - | - |
| Link Layers | - | ناقص | الزرار ظاهر ومعطّل | 4 |
| Merge Down | `Merge Down` | شغال | - | - |
| Merge Visible | - | ناقص | - | 4 |
| Stamp Visible | `Stamp Visible` | شغال | - | - |
| Flatten Image | `Flatten Image` | شغال | - | - |
| Matting | - | ناقص | - | 4 |

## Type

المصدر: زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Add Fonts | `Add Fonts from Draft Fonts…` | ناقص | مستني الخدمة نفسها | 9 |
| OpenType | `OpenType` | ناقص | - | 7 |
| Warp Text… | `Warp Text…` | ناقص | - | 7 |
| Rasterize Type Layer | `Rasterize Type Layer` | شغال | - | - |
| Convert to Shape | `Convert to Shape` | ناقص | - | 7 |
| Create Work Path | - | ناقص | - | 7 |
| Horizontal / Vertical | - | ناقص | - | 7 |
| Convert to Paragraph / Point Text | - | ناقص | - | 7 |
| Match Font | - | ناقص | - | 10 |
| Dynamic Text | - | ناقص | - | 7 |
| Language Options, Middle Eastern | - | جزئي | الشكل والاتجاه من المحرك، من غير خيارات | 7 |
| Paste Lorem Ipsum | - | ناقص | - | 7 |

## Select

المصدر: [صفحة أدوات التحديد](https://helpx.adobe.com/photoshop/desktop/make-selections/get-started-selections/selection-tools-overview.html) وفهرسها.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| All | `All` | شغال | - | - |
| Deselect | `Deselect` | شغال | - | - |
| Reselect | `Reselect` | شغال | - | - |
| Inverse | `Inverse` | جزئي | Shift+F7 كمان | 3 |
| All Layers / Deselect Layers / Find Layers / Isolate | - | ناقص | - | 4 |
| Color Range… | - | ناقص | - | 4 |
| Focus Area | - | ناقص | - | 10 |
| Subject | `Subject` | ناقص | - | 10 |
| Sky | - | ناقص | - | 10 |
| Select People | - | ناقص | - | 10 |
| Select and Mask… | `Select and Mask…` | ناقص | - | 4 |
| Modify > Border | `Modify > Border…` | شغال | - | - |
| Modify > Smooth | `Modify > Smooth…` | شغال | - | - |
| Modify > Expand | `Modify > Expand…` | شغال | - | - |
| Modify > Contract | `Modify > Contract…` | شغال | - | - |
| Modify > Feather | `Modify > Feather…` | شغال | - | - |
| Grow / Similar | - | جزئي | ‏Similar موجود في المحرك من غير صف في القايمة | 4 |
| Transform Selection | - | ناقص | - | 4 |
| Edit in Quick Mask Mode | - | ناقص | - | 4 |
| Load Selection | `Load Selection from Layer` | جزئي | من قناة محفوظة | 4 |
| Save Selection | - | ناقص | - | 4 |

## Filter

المصدر: [مرجع الفلاتر الرسمي](https://helpx.adobe.com/photoshop/using/filter-effects-reference.html). ‏Neural Filters وBlur Gallery من فهرس الدليل.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Last Filter | `Last Filter` | شغال | - | - |
| Convert for Smart Filters | - | ناقص | - | 7 |
| Neural Filters | - | مش عندنا | خدمة وموديلات Adobe. المقابل اللي ينفع على الجهاز في المرحلة 10 | 10 |
| Filter Gallery | `Filter Gallery…` | ناقص | - | 6 |
| Camera Raw Filter | `Camera Raw Filter…` | ناقص | - | 6 |
| Liquify | `Liquify…` | ناقص | - | 6 |
| Adaptive Wide Angle, Lens Correction, Vanishing Point | - | ناقص | - | 6 |
| Blur > Gaussian Blur | `Blur > Gaussian Blur…` | جزئي | بيوقف الواجهة | 1 |
| Blur > Motion Blur | `Blur > Motion Blur…` | ناقص | - | 6 |
| Blur > Average, Blur, Blur More, Box, Lens, Radial, Shape, Smart, Surface | - | ناقص | - | 6 |
| Blur Gallery: Field, Iris, Tilt-Shift, Path, Spin | - | ناقص | - | 6 |
| Distort: Displace, Pinch, Polar Coordinates, Ripple, Shear, Spherize, Twirl, Wave, ZigZag | `Distort` | ناقص | - | 6 |
| Noise: Add Noise, Despeckle, Dust & Scratches, Median, Reduce Noise | `Noise` | ناقص | - | 6 |
| Pixelate: Color Halftone, Crystallize, Facet, Fragment, Mezzotint, Mosaic, Pointillize | `Pixelate` | ناقص | - | 6 |
| Render: Clouds, Difference Clouds, Fibers, Lens Flare, Lighting Effects | - | ناقص | - | 6 |
| Sharpen > Unsharp Mask | `Sharpen > Unsharp Mask…` | جزئي | Threshold، وبيوقف الواجهة | 1 |
| Sharpen > Smart Sharpen | `Sharpen > Smart Sharpen…` | ناقص | - | 6 |
| Sharpen, Sharpen More, Sharpen Edges | - | ناقص | - | 6 |
| Stylize: Diffuse, Emboss, Extrude, Find Edges, Oil Paint, Solarize, Tiles, Trace Contour, Wind | `Stylize` | ناقص | - | 6 |
| Other: Custom, High Pass, Maximum, Minimum, Offset | - | ناقص | - | 6 |
| Video: De-Interlace, NTSC Colors | - | ناقص | - | 6 |
| Gallery > Artistic (13) | - | ناقص | - | 6 |
| Gallery > Brush Strokes (8) | - | ناقص | - | 6 |
| Gallery > Sketch (14) | - | ناقص | - | 6 |
| Gallery > Texture (6) | - | ناقص | - | 6 |

## View

المصدر: زي قسم File. المقارنة من [ملاحظات الإصدار](https://helpx.adobe.com/photoshop/desktop/whats-new/photoshop-on-desktop-release-notes.html).

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Zoom In | `Zoom In` | شغال | - | - |
| Zoom Out | `Zoom Out` | شغال | - | - |
| Fit on Screen | `Fit on Screen` | شغال | - | - |
| 100% | `100%` | شغال | - | - |
| 200% | `200%` | شغال | - | - |
| Print Size / Fit Layer(s) | - | ناقص | - | 3 |
| Proof Setup / Proof Colors / Gamut Warning | - | ناقص | - | 2 |
| Pattern Preview | - | ناقص | - | 7 |
| Quick Compare | - | ناقص | تفاصيله في «الجديد في الإصدار 28» | 3 |
| Screen Mode | - | ناقص | - | 3 |
| Extras | `Extras` | شغال | - | - |
| Show: Grid, Guides, Smart Guides, Edges | - | ناقص | - | 4 |
| Rulers | `Rulers` | جزئي | وحدات غير البكسل، ونقل الصفر | 4 |
| Snap | `Snap` | ناقص | - | 4 |
| Guides | `Guides` | ناقص | - | 4 |
| Flip View / Rotate View | - | ناقص | - | 3 |

## Plugins وWindow وHelp

المصدر: اللوحات من [فهرس الدليل](https://helpx.adobe.com/photoshop/desktop/repair-retouch/remove-objects-fill-space/retouch-tools-overview.html)، والباقي زي قسم File.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Browse Plugins | `Browse Plugins…` | ناقص | - | 9 |
| Adjustments | `Adjustments` | جزئي | قوالب جاهزة | 6 |
| Color | `Color` | جزئي | سلايدرات RGB وHSL وCMYK، وآخر الألوان | 3 |
| History | `History` | جزئي | لقطات، ومستند من خطوة | 5 |
| Layers | `Layers` | جزئي | بحث وفلترة، ربط، ألوان الصفوف | 4 |
| Properties | `Properties` | جزئي | حسب نوع كل طبقة بالكامل | 7 |
| Swatches | `Swatches` | جزئي | مجموعات، إضافة وحذف، .aco و.ase | 8 |
| Hide panels (Tab) | `Hide or Show Panels` | جزئي | ‏Shift+Tab للوحات بس | 3 |
| Channels | - | ناقص | التاب ظاهر ومعطّل | 4 |
| Paths | - | ناقص | التاب ظاهر ومعطّل | 4 |
| Gradients | - | ناقص | التاب ظاهر ومعطّل | 6 |
| Actions | - | ناقص | - | 9 |
| Brushes / Brush Settings | - | ناقص | - | 5 |
| Character / Paragraph / Glyphs / Styles | - | ناقص | - | 7 |
| Clone Source | - | ناقص | - | 5 |
| Histogram / Info / Navigator | - | ناقص | - | 3 |
| Layer Comps | - | ناقص | - | 7 |
| Libraries | - | ناقص | مرتبطة بالحساب | 9 |
| Patterns / Shapes / Styles | - | ناقص | - | 7 |
| Tool Presets | - | ناقص | - | 3 |
| Timeline / Measurement Log / Notes | - | ناقص | - | 9 |
| Version History | - | مش عندنا | قايمة على تخزين Adobe. عندنا الاسترجاع المحلي في المرحلة 3 | - |
| Contextual Task Bar | - | جزئي | الشريط موجود، وأزرار الذكاء معطّلة | 10 |
| Arrange documents, Workspaces | - | جزئي | مساحات عمل ثابتة، من غير حفظ ولا مستندين جنب بعض | 3 |
| Shortcuts help | `Keyboard Shortcuts…` | شغال | - | - |
| About | `About FotoDraft` | شغال | - | - |

## الجديد في الإصدار 28

المصدر: [ملاحظات الإصدار الرسمية](https://helpx.adobe.com/photoshop/desktop/whats-new/photoshop-on-desktop-release-notes.html)، والسلوك بالتفصيل من مراجعات [PiXimperfect](https://www.piximperfect.com/blog/photoshop-2027-new-features) و[PhotoshopCAFE](https://photoshopcafe.com/photoshop-2027-new-features/) و[Glyn Dewis](https://glyndewis.com/blog/photoshop-facelift-2026).

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| الواجهة الجديدة: أركان مدوّرة، تباين أعلى، واختيار الثيم ولون التمييز | `Appearance > Dark`<br>`Appearance > Darkest`<br>`Appearance > Light`<br>`Appearance > Blue Accent`<br>`Appearance > Amber Accent` | جزئي | كله من DraftUI. ناقص صفحته في Preferences، وشريط عنوان النافذة في Windows | 3 |
| مجموعة الأداة تفتح بالوقوف عليها، ومفتاح لإيقافها | - | ناقص | دلوقتي بالضغط | 3 |
| Quick Compare: يمين وشمال بخط يتسحب، فوق وتحت، أو تبديل بضغطة، والتكبير شغال جواه | - | ناقص | - | 3 |
| منتقي الألوان: آخر الألوان تحت الحقل، مشتركة مع Swatches، وHSL، ولصق كود Hex | - | ناقص | كود Hex بيتكتب في لوحة Color، والباقي لسه | 3 |
| قنوات Curves وألوان Hue/Saturation دواير ملوّنة بدل قايمة | - | ناقص | - | 6 |
| Edit Rotation | - | ناقص | سلوكه ما اتوصفش في الصفحة الرسمية، يتراجع وقت بنائه | 4 |
| Noise Gradient | - | ناقص | مع محرر التدرّج | 6 |
| Copy / Paste Character Style | - | ناقص | - | 7 |
| نص مؤقت من اختيارك بدل Lorem Ipsum | - | ناقص | - | 7 |
| Layer Cleanup: مسح الطبقات الفاضية وتسمية الطبقات بمعاينة | - | ناقص | - | 4 |
| فتح JPEG كطبقة عادية، ومستند جديد من غير Background | - | جزئي | الـ JPEG بيفتح طبقة عادية. ناقص الاختيار في Preferences | 3 |
| Select Subject وRemove tool على الجهاز | - | ناقص | - | 10 |
| ثلاث LUTs فوق بعض في Camera Raw، وGlow باتجاه، وترميم البشرة | - | ناقص | مع فلتر Camera Raw | 6 |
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

اتقرت بالكامل: الدروس 1 و11 و15 و22 و37. الباقي من عنوانه بس، فالإعدادات الداخلية لكل درس تتاخد منه لما نوصله. الموقع محفوظ الحقوق: بناخد منه إيه اللي البرنامج بيعمله، مش نصه ولا صوره.

**التخطيط:** ترتيب القوايم الحداشر، وشريط الإعدادات تحتها، والأدوات شمال، والتابات فوق الصورة، والشريط العائم تحتها، واللوحات يمين بعمود أيقونات، وشريط الحالة تحت: كله عندنا في نفس المكان. ترتيب الأدوات اللي عندنا نفس ترتيب الدرس 11. الناقص خانات: Frame وHistory Brush وAdjustment Brush وPen وPath Selection.

| Photoshop | عندنا | الحالة | الناقص أو السبب | المرحلة |
|---|---|---|---|---|
| Home Screen: الأخيرة وجديد وفتح (درس 3) | - | جزئي | موجودة لما مفيش ملف مفتوح. ناقص الرجوع ليها والملفات مفتوحة | 3 |
| قوالب مقاسات المستند الجديد (ورق، شاشة، سوشيال، فيديو) (درس 5) | - | ناقص | - | 8 |
| نافذة مستند عايمة، وترتيب النوافذ، وMatch Zoom / Location (درس 9–10) | - | ناقص | - | 3 |
| Edit Toolbar: ترتيب الشريط وتجميع الأدوات (درس 12) | - | ناقص | - | 3 |
| تعديل القوايم: إخفاء وتلوين (درس 23) | - | ناقص | - | 3 |
| Spring-loaded: ضغطة مطوّلة على حرف الأداة ترجّع اللي قبلها لما تسيب (درس 24) | - | ناقص | - | 3 |
| تكبير بحفظ التفاصيل (Preserve Details) (درس 30) | - | ناقص | - | 6 |
| ستايلات جاهزة للنص والصورة: لوحة Styles بالحفظ والتطبيق (درس 56) | - | ناقص | - | 7 |
| Refine Hair وتنقية اللون في Select and Mask (درس 74–75) | - | ناقص | - | 4 |
| Delete and Fill Selection في خطوة (درس 81) | - | ناقص | - | 5 |
| تنقيط وترقيم (درس 93) | - | ناقص | - | 7 |
| ستايلات الحروف والفقرات (درس 95) | - | ناقص | - | 7 |
| الخطوط المتغيرة والملونة والإيموجي (درس 99–100) | - | ناقص | - | 7 |
| نص على مسار ونص جوه شكل (درس 101) | - | ناقص | - | 7 |
| تدقيق إملائي، وبحث واستبدال في النص (درس 107) | - | ناقص | - | 7 |
| طرق تنعيم حواف النص (درس 108) | - | ناقص | - | 7 |
| استبدال الخطوط الناقصة عند الفتح (درس 110) | - | ناقص | - | 7 |
| كل صفحات Brush Settings: Shape وScattering وTexture وDual وColor وTransfer وPose (درس 116–120) | - | ناقص | - | 5 |
| رسم متماثل (Symmetry) (درس 133) | - | ناقص | - | 5 |
| Bitmap وHalftone وDuotone وIndexed (درس 135–137) | - | ناقص | - | 2 |
| قنوات Spot (درس 140) | - | ناقص | - | 2 |
| شكل حي: نقط ومقاطع في الحد ورؤوس أسهم (درس 143–145) | - | ناقص | - | 7 |
| كثافة الماسك ونعومته من Properties (درس 156) | - | جزئي | الكثافة موجودة. النعومة تتراجع وقت المرحلة 4 | 4 |
| ماسك لكل عنصر في الصورة (درس 162) | - | ناقص | - | 10 |
| ماسكات الإضاءة من القنوات (درس 164, 344) | - | ناقص | - | 4 |
| Light وRelight وColor and Vibrance وClarity and Dehaze وGrain كطبقات ضبط (درس 188–190) | - | ناقص | - | 6 |
| Adjustment Brush (درس 191) | - | ناقص | - | 6 |
| عرض HDR وتصديره (درس 201) | - | ناقص | - | 2 |
| Camera Raw: ‏Light وColor وEffects وCurve وDetail وCalibration وCrop وMasks وPresets وLens ومزامنة صور (درس 202–217) | - | ناقص | - | 6 |
| Content-Aware Fill بنافذته وContent-Aware Scale (درس 224, 228) | - | ناقص | - | 5 |
| Liquify على الوش: عين وأنف وبق (درس 238) | - | ناقص | - | 6 |
| Transform Again بنسخ متكررة، وSplit Warp (درس 244–245) | - | ناقص | - | 4 |
| Smart Objects: تعديل المحتوى واستبداله وربطه وتجميعه وفكه لطبقات (درس 249–252) | - | ناقص | - | 7 |
| Flame وTree وPicture Frame (درس 299) | - | ناقص | - | 6 |
| لف التصميم على أسطوانة، وMockup (درس 329–330) | - | ناقص | - | 7 |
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
| PSD فتح | - | جزئي | 16-بت بينزل 8، و32-بت بيترفض. النص وSmart Objects بكسلات | 8 |
| PSD حفظ | - | جزئي | النص والأشكال بكسلات، وجزء من الضبط | 8 |
| PSB فتح | - | جزئي | زي PSD | 8 |
| PSB حفظ | - | ناقص | - | 8 |
| JPEG, PNG, WebP, TIFF | - | جزئي | 8-بت، ومن غير بيانات وصفية | 8 |
| GIF, BMP, HEIC, AVIF, EXR, SVG, PDF, RAW | - | ناقص | اللي بيفتحه FFmpeg ما اتجربش هنا | 8 |
| 16-بت و32-بت | - | ناقص | - | 2 |
| CMYK, Lab, Grayscale, Indexed | - | ناقص | - | 2 |
