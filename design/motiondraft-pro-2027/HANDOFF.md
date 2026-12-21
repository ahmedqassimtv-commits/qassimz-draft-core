# MotionDraft Pro 2027 — UI handoff

Dec 17, 2026 · EffectDraft

## نظرة عامة

هذا الملف يسلّم تصميم واجهة MotionDraft Pro 2027 كاملًا لمن سيبنيها بـQt/QML فوق المحرك الموجود. المحرك يدعم كل الوظائف، والمطلوب هو بناء الواجهة كما هي في الكانفس.

- **الكانفس:** [MotionDraft Pro 2027](https://claude.ai/artifact/Q2w9DsRwX6kcEmTUSEM3s2). كل لوحة فيه ملف مستقل `project/<Name>.dc.html`، والصفحات تجمع اللوحات حسب القسم.
- **مرجع التخطيط:** Adobe After Effects فقط. أماكن البانلات والقوائم والاختصارات وأعمدة التايم لاين تتبع أفتر إفكتس.
- **الهوية:** مأخوذة من لوجو MotionDraft Pro: المربع المجيندا `#D65BFF` بالقطعين المائلين (المسار `M0 0H240V240H0Z M240 66L96 102H240Z M0 174L144 138H0Z`). النص فوق المجيندا دائمًا `#22082B`.
- **الخطوط:** Barlow للواجهة، وAzeret Mono للأرقام والتايم كود، وVazirmatn بديلًا للعربي.
- **المقاسات:** من ملف التوكنز desktop-medium: نص 12 و14 بكسل، وارتفاع العناصر 24 و32، وأيقونات 16 إلى 18، وزوايا 4 و8.
- **البراند:** لوجو EffectDraft يظهر بالأبيض في ركن شاشة الافتتاح فقط، ولا يظهر داخل الواجهة. شعار البرنامج المجيندا يظهر في شريط القوائم وHome وAbout.
- **الشعار:** "Every effect starts as a draft." · "كل أثرٍ يبدأ بمسودة."
- **ممنوع:** نسخ أي أصول أو أيقونات من Apple أو Adobe. كل الأيقونات هنا مرسومة خصيصًا للبرنامج. أسماء البرامج الخارجية في القوائم مستبدلة ببرامج EffectDraft (FotoDraft وModelDraft وDraftEncoder وEffectDraft Suite وPlanar Track).

## الألوان والخطوط والمقاسات

كل القيم هنا تذهب إلى `Theme.qml` كخصائص ثابتة، ولا تُكتب الألوان داخل المكونات مباشرة. لوحة `C-Tokens` في صفحة Components تعرضها كلها، و`C-TokensLight` تعرض مقابلها في الثيم الفاتح.

| الاسم | القيمة | الاستخدام |
| --- | --- | --- |
| pasteboard | `#111111` | خلفية النافذة والفراغ بين البانلات وحقول الإدخال |
| bar | `#1B1B1B` | شريط القوائم وشريط الأدوات |
| panel | `#1E1E1E` | جسم كل بانل |
| raised | `#222222` | رؤوس الأقسام والصفوف المرفوعة |
| control | `#2C2C2C` | الأزرار الثانوية والقوائم المنبثقة |
| controlHover | `#3A3A3A` | hover على الأزرار والقوائم |
| border | `#FFFFFF14` | الفواصل الرفيعة |
| text | `#DBDBDB` | النص العادي |
| textStrong | `#F2F2F2` | العناوين والقيم المهمة |
| textMuted | `#AFAFAF` | التسميات |
| textFaint | `#8A8A8A` | التلميحات والرؤوس الصغيرة |
| accent | `#D65BFF` | الحالة النشطة، القيم القابلة للسحب، التايم كود، مؤشر الوقت (CTI)، التركيز، منطقة العمل |
| accentHover | `#E08BFF` | hover على الأزرار المجيندا |
| accentPressed | `#B84EE6` | الضغط على الأزرار المجيندا |
| onAccent | `#22082B` | النص والأيقونات فوق المجيندا |
| panelShortcut | `#2EC4B0` | اختصارات البانل في نافذة الاختصارات |
| modifier | `#8067FF` | مفتاح التعديل المضغوط في نافذة الاختصارات فقط |
| positive | `#099D59` | نجاح، العدّاد الأخضر، الكاش المحسوب على المسطرة |
| warning | `#E8C23A` | العدّاد الأصفر |
| negative | `#DF3422` و`#E5484D` | خطأ، ملف مفقود، خطأ في الـexpression، العدّاد الأحمر |

**الخطوط:** Barlow بأحجام 11 و12 (الواجهة) و13 (تبويبات مساحات العمل) و14 و18 و22 (العناوين). Azeret Mono بحجم 12 للتايم كود في فوتر الـComposition، و15 للتايم كود في التايم لاين، و10.5 إلى 11 في الجداول والقيم.

**المقاسات:**

| العنصر | القيمة (px) |
| --- | --- |
| ارتفاع العناصر S / M | 24 / 32 |
| شريط القوائم / شريط الأدوات | 28 / 40 |
| شريط تبويبات البانل | 30 |
| الأيقونات S / M | 16 / 18 |
| الزوايا S / M / L | 4 / 6 / 8 |
| الفراغ بين البانلات | 4 |
| صف الطبقة في التايم لاين | 21 |
| عمود الطبقات (بدون / مع Parent & Link) | 492 / 602 |
| عمود المفاتيح (switch) | 16 لكل مفتاح، 8 مفاتيح |
| فوتر الـComposition | 30 |
| صف الخاصية: تسمية / قيمة | 96 / 84 |

**ألوان الـlabels:** 14 لونًا بترتيب أفتر إفكتس. كل لون له درجتان: لون شريط الطبقة في التايم لاين ومربع الـlabel، ودرجة أغمق للطبقة المطفأة ولخلفية الـkeyframes. الألوان قابلة للتغيير من Preferences › Labels، والافتراضي لكل نوع طبقة هناك أيضًا.

| اللون | الطبقة | الدرجة الأغمق | النص فوقه |
| --- | --- | --- | --- |
| Red | `#D0585A` | `#7A2B2C` | `#FFFFFF` |
| Yellow | `#D9C44A` | `#6E621C` | `#1D1A08` |
| Aqua | `#5FB6B0` | `#285D59` | `#0C1F1D` |
| Pink | `#D98AA8` | `#7A3B54` | `#22080F` |
| Lavender | `#9A8FD6` | `#4A4388` | `#FFFFFF` |
| Peach | `#E0A67A` | `#7A4F2E` | `#22140A` |
| Sea Foam | `#8FBF9A` | `#3F6848` | `#0D1F12` |
| Blue | `#5A7FE0` | `#2A3F80` | `#FFFFFF` |
| Green | `#4AA44C` | `#1F5A20` | `#FFFFFF` |
| Purple | `#A24FC0` | `#52226A` | `#FFFFFF` |
| Orange | `#E8920D` | `#7A4B06` | `#1F1302` |
| Fuchsia | `#E86AD3` | `#7A2A6C` | `#22061E` |
| Cyan | `#3DA2A5` | `#1A5456` | `#FFFFFF` |
| Sandstone | `#A89677` | `#5A4F3C` | `#FFFFFF` |

## جرد الكانفس

الكانفس فيه 341 لوحة على 16 صفحة. كل لوحة ملف مستقل تحت `project/`، وملف `project/canvas.json` يحدد مكانها وصفحتها.

**Opening · splash, file icons, Home**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `Splash.dc.html` | Opening screen | 720×440 |
| `Home.dc.html` | Home | 1440×900 |
| `FirstRun.dc.html` | First run · setup on first launch, step 2 of 4: pick a workspace | 1200×660 |
| `About.dc.html` | About MotionDraft Pro | 760×400 |
| `Account-SignIn-Licence.dc.html` | Account · sign in, activate a computer (3 of 3 used), trial ended | 1400×600 |
| `FileIcons.dc.html` | .mdproj project file icons | 1440×900 |
| `FxFileIcons.dc.html` | Effect and template files · .mdfx .mdpreset .mdtpl .mdgt | 1440×900 |

**Workspaces · Default, Animation, Effects, Motion Tracking, Text, Render, Essential Graphics**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `Main.dc.html` | Default workspace · composition, timeline, Properties | 1440×900 |
| `Animation.dc.html` | Animation workspace · Graph Editor (speed graph) with easy ease | 1440×900 |
| `Effects.dc.html` | Effects workspace · Effect Controls, Effects & Presets, effects on an adjustment layer | 1440×900 |
| `Tracking.dc.html` | Motion Tracking workspace · tracking a point on the felucca sail | 1440×900 |
| `Text.dc.html` | Text workspace · editing a title, Character and Paragraph, a text animator | 1440×900 |
| `Render.dc.html` | Render workspace · Render Queue rendering one comp, one queued | 1440×900 |
| `EssentialGraphics.dc.html` | Essential Graphics · building a Motion Graphics Template for FilmDraft Pro | 1440×900 |

**Panels · every panel**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `Progress.dc.html` | Progress panel · background tasks: proxies, Roto Brush, Content-Aware Fill, renders | 940×700 |
| `EffectControls.dc.html` | Effect Controls panel · effects, curves, levels, menu and states | 1120×760 |
| `EffectsPresets.dc.html` | Effects & Presets panel · categories, search, panel menu | 1000×760 |
| `ProjectList.dc.html` | Project panel · list with every column, proxy and missing footage | 1140×450 |
| `CompViews.dc.html` | Composition panel · 4 views, 3D gizmo, region of interest, transparency | 1260×620 |
| `LayerPanel.dc.html` | Layer panel · masks and Roto Brush | 1300×480 |
| `CharParaAlign.dc.html` | Character, Paragraph and Align panels | 1000×480 |
| `InfoAudioPreview.dc.html` | Info, Audio and Preview panels | 1000×530 |
| `TrackerPanel.dc.html` | Tracker panel, Warp Stabilizer and a track point | 1300×530 |
| `ContentAwareFill.dc.html` | Content-Aware Fill panel | 380×520 |
| `MotionTools.dc.html` | Wiggler, Smoother, Motion Sketch and Mask Interpolation | 1330×400 |
| `PaintBrushes.dc.html` | Paint and Brushes panels | 700×440 |
| `PropertiesPanel.dc.html` | Properties panel · text, shape, camera and footage layers | 1300×620 |
| `Flowchart.dc.html` | Composition Flowchart and Mini-Flowchart | 1180×370 |
| `Libraries.dc.html` | Libraries panel | 360×580 |

**Settings · keyboard shortcuts**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `Shortcuts.dc.html` | Keyboard Shortcuts · the After Effects key map | 1520×860 |

**Dialogs · composition, layers, keyframes, footage, project, render, save**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `CrashRecovery.dc.html` | Crash recovery · pick the recovered state, the auto-save or the last saved version | 900×600 |
| `ExportQueue.dc.html` | Render notifications and queue status | 1060×560 |
| `CompSettings.dc.html` | Composition Settings · Basic, Advanced and 3D Renderer | 1440×640 |
| `SolidCamLight.dc.html` | Solid, Camera and Light settings | 1440×640 |
| `LayerDialogs.dc.html` | Layer dialogs · Pre-compose, Time Stretch, Auto-Orientation, Layer Settings | 1500×460 |
| `KeyframeDialogs.dc.html` | Keyframe dialogs · Velocity, Interpolation, Sequence Layers, Keyframe Assistant | 1500×460 |
| `InterpretFootage.dc.html` | Interpret Footage · Main Options and Color | 1000×640 |
| `ProjectSettings.dc.html` | Project Settings · rendering, colour and expressions | 1160×600 |
| `RenderOutput.dc.html` | Render Settings and Output Module Settings | 1060×680 |
| `CollectFiles.dc.html` | Collect Files and missing footage | 960×520 |
| `SaveAlerts.dc.html` | Save changes, Increment and Save, opening a template | 1020×420 |
| `ImportFile.dc.html` | Import File · footage, a layered PSD and an image sequence | 1140×480 |

**Preferences · all 20 pages**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `Prefs-General.dc.html` | Preferences · General | 1000×700 |
| `Prefs-Previews.dc.html` | Preferences · Previews | 1000×700 |
| `Prefs-Display.dc.html` | Preferences · Display | 1000×700 |
| `Prefs-Import.dc.html` | Preferences · Import | 1000×700 |
| `Prefs-Output.dc.html` | Preferences · Output | 1000×700 |
| `Prefs-GridsAndGuides.dc.html` | Preferences · Grids & Guides | 1000×700 |
| `Prefs-Labels.dc.html` | Preferences · Labels | 1000×700 |
| `Prefs-MediaAndDiskCache.dc.html` | Preferences · Media & Disk Cache | 1000×700 |
| `Prefs-VideoPreview.dc.html` | Preferences · Video Preview | 1000×700 |
| `Prefs-Appearance.dc.html` | Preferences · Appearance | 1000×700 |
| `Prefs-NewProject.dc.html` | Preferences · New Project | 1000×700 |
| `Prefs-AutoSave.dc.html` | Preferences · Auto-Save | 1000×700 |
| `Prefs-MemoryAndPerformance.dc.html` | Preferences · Memory & Performance | 1000×700 |
| `Prefs-AudioHardware.dc.html` | Preferences · Audio Hardware | 1000×700 |
| `Prefs-AudioOutputMapping.dc.html` | Preferences · Audio Output Mapping | 1000×700 |
| `Prefs-Type.dc.html` | Preferences · Type | 1000×700 |
| `Prefs-ScriptingAndExpressions.dc.html` | Preferences · Scripting & Expressions | 1000×700 |
| `Prefs-ThreeD.dc.html` | Preferences · 3D | 1000×700 |
| `Prefs-Notifications.dc.html` | Preferences · Notifications | 1000×700 |
| `Prefs-StartupAndRepair.dc.html` | Preferences · Startup & Repair | 1000×700 |

**Menus · menu bar and right-click menus**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `MenuBarAll.dc.html` | Menu bar · every menu, with Layer › New and File › New open | 3260×1060 |
| `ContextMenus.dc.html` | Right-click menus · layer, keyframe, property, viewer, project item | 1460×640 |

**States · timeline interactions, shapes, command palette, empty and loading**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `States.dc.html` | Empty, offline and loading states | 1380×640 |
| `TimelineStates.dc.html` | Timeline interactions · drag, trim, parent, keyframes, work area, solo, expression error, stretch, markers | 1420×620 |
| `ShapeTools.dc.html` | Shape tools · drawing a lower-third box, shape contents and the Add menu | 1440×900 |
| `CommandPalette.dc.html` | Command palette (Ctrl + K) · effects, commands, panels and help in one search (new in 2027) | 1440×900 |

**Effects · inside the app: library, panel, presets, manager, install, applied stack**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `FxInstall.dc.html` | Installing an effects pack · confirm, progress, done, error | 1700×620 |
| `FxManager.dc.html` | Effects Manager · installed packs, update, disable, uninstall | 1300×780 |
| `FxMissing.dc.html` | Missing effects on open | 640×400 |
| `FxStates.dc.html` | Applied effects · the stack in the timeline and Effect Controls, saving a preset | 1340×640 |
| `FxLibrary.dc.html` | Effects Library · browse effects with live previews on the selected layer | 1440×880 |
| `FxPanel.dc.html` | Effects & Presets panel · categories open, every effect with its badges | 420×900 |
| `Presets.dc.html` | Animation presets · text presets previewing on hover | 1300×560 |

**Effects · every video effect, one board each (98)**

98 لوحة باسم `FX-<name>.dc.html`، مقاس كل واحدة 1200×760. القائمة الكاملة في جدول الكتالوج تحت قسم الإفكتات.

**Effects · audio effects and expression controls, one board each (17)**

17 لوحة باسم `FX-<name>.dc.html`، مقاس كل واحدة 1200×760. القائمة الكاملة في جدول الكتالوج تحت قسم الإفكتات.

**Details · keyframes, graph editor, expressions, layer types, 3D, masks, roto, docking, sizes, motion, tooltips, scopes**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `Tooltips.dc.html` | Tooltips · simple, shortcut, description, disabled reason, hover info | 1560×280 |
| `Docking.dc.html` | Panel docking · drop zones, floating, resize, maximize, minimum sizes | 1560×650 |
| `Responsive.dc.html` | Window sizes · compact, standard, wide, scaling rules | 1560×600 |
| `Motion.dc.html` | Motion spec · durations and easing | 1200×900 |
| `Keyframes.dc.html` | Keyframes · interpolation types, states and the motion path | 1080×520 |
| `GraphEditorDetail.dc.html` | Graph Editor · speed graph and value graph with bezier handles | 1340×340 |
| `Expressions.dc.html` | Expressions · editor, language menu and error | 1300×660 |
| `LayerTypes.dc.html` | Layer types · every kind of layer and Layer › New | 1300×520 |
| `ThreeD.dc.html` | 3D · gizmo for move, rotate, scale, camera tools, axis modes, lights | 1340×320 |
| `MasksMattes.dc.html` | Masks and track mattes | 700×470 |
| `RotoPuppet.dc.html` | Roto Brush, Refine Edge and the Puppet tool | 1340×300 |
| `Scopes.dc.html` | Lumetri Scopes · parade, waveform, histogram and vectorscope computed from a real frame | 1600×940 |

**Themes · light theme and Arabic right-to-left**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `RTL-Rules.dc.html` | Arabic and right-to-left rules | 900×560 |
| `C-TokensLight.dc.html` | Light theme tokens | 900×700 |
| `Light-Main.dc.html` | Light theme · Default workspace | 1440×900 |
| `Light-Home.dc.html` | Light theme · Home | 1440×900 |
| `RTL-Main.dc.html` | Arabic · right to left · Default workspace | 1440×900 |
| `RTL-Home.dc.html` | Arabic · right to left · Home | 1440×900 |

**Components · one board per QML component, with states**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `C-Tokens.dc.html` | Colours, type and sizes | 1200×640 |
| `C-Logo.dc.html` | Logo in the app | 1000×380 |
| `C-Button.dc.html` | Button | 1000×440 |
| `C-Field.dc.html` | Field and Dropdown | 1200×440 |
| `C-Key.dc.html` | Keyboard key | 1000×220 |
| `C-Menu.dc.html` | Menu bar and menu | 900×520 |
| `C-Panel.dc.html` | Panel frame | 1100×340 |
| `C-Slider.dc.html` | Slider and property row | 1100×360 |
| `C-Tabs.dc.html` | Tabs | 1200×360 |
| `C-Toggle.dc.html` | Checkbox, Switch, Radio | 1000×340 |
| `C-ToolButton.dc.html` | Tool button and tools panel | 1000×380 |
| `C-LabelColors.dc.html` | Label colours | 1200×440 |
| `C-MeterScroll.dc.html` | Audio meter and scrollbars | 1100×360 |
| `C-Ruler.dc.html` | Time ruler, current-time indicator and markers | 1200×330 |
| `C-LayerRow.dc.html` | Layer row and layer bar | 1200×440 |
| `C-Switches.dc.html` | Layer switches | 1200×470 |
| `C-Keyframe.dc.html` | Keyframe glyphs | 1000×440 |
| `C-ViewerFooter.dc.html` | Composition panel footer | 1000×470 |
| `C-Transport.dc.html` | Preview controls | 1000×380 |

**Icons · each icon alone, 5 sizes and 6 states (112)**

112 لوحة باسم `Icon-<name>.dc.html`، مقاس كل واحدة 360×200: الأيقونة بخمسة مقاسات (16 و20 و24 و32 و48) وست حالات.

**Library · Icon and Photo building blocks**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `Icon.dc.html` | Icon (component) | 40×40 |
| `Photo.dc.html` | Photo (component · frame) | 600×400 |

## المكوّنات وملفات QML

كل لوحة في صفحة Components تقابل ملف QML أو أكثر. ابنِ هذه المكوّنات أولًا، ثم ركّب منها الشاشات، ولا تعِد رسم أي عنصر داخل شاشة.

| اللوحة | ملفات QML | الحالات | المقاسات والقواعد |
| --- | --- | --- | --- |
| `C-Tokens` | `Theme.qml` (singleton) | — | كل الألوان والخطوط والمقاسات في القسم السابق |
| `C-Logo` | `AppLogo.qml` | 16 / 20 / 24 / 32 / 48 / 64 / 96 | رمز MotionDraft بـ`#D65BFF`، بدون مربع خلفه داخل البرنامج. ثلاث تركيبات: شريط القوائم، Home، شاشة الافتتاح |
| `C-Button` | `Button.qml` | default, hover, pressed, disabled | الأنواع: primary (مجيندا والنص `#22082B`)، secondary، outline، dialog، مع أيقونة. hover `#E08BFF` وpressed `#B84EE6`. ارتفاع 24 أو 32 |
| `C-Field` | `TextField.qml`, `ComboBox.qml`, `SearchField.qml` | default, hover, focus, disabled, open | ارتفاع 24، زاوية 4، تعبئة `#111111`، حلقة التركيز 1.5 px مجيندا. القائمة المفتوحة: العنصر المختار مجيندا بعلامة صح |
| `C-Toggle` | `CheckBox.qml`, `Switch.qml`, `RadioButton.qml` | off, on, mixed, disabled | المربع 14، الـswitch بمقاس 26×14 |
| `C-Slider` | `PropertyRow.qml`, `ScrubValue.qml`, `Section.qml` | default, keyframed, hover, editing | صف 24: ساعة الإيقاف، التسمية، القيمة المجيندا بخط منقط تحتها. السحب يمين ويسار يغيّرها، والنقر يفتح حقل كتابة، وAlt مع النقر على الساعة يفتح الـexpression |
| `C-Tabs` | `PanelTab.qml`, `WorkspaceTab.qml`, `CompTab.qml` | active, inactive, hover, closable, overflow | تبويب البانل 30، تحته خط مجيندا 1 px، وقائمة ≡ بجانب النشط. تبويبات مساحات العمل في شريط الأدوات، والنشطة مجيندا |
| `C-Panel` | `Panel.qml`, `PanelGroup.qml` | default, focused | تعبئة `#1E1E1E`، زاوية 4، فراغ 4. البانل المركّز عليه يأخذ إطارًا مجيندا 1 px |
| `C-Menu` | `MenuBar.qml`, `Menu.qml`, `MenuItem.qml` | item, hover, checked, submenu, separator, disabled | الشريط 28، العنصر 24، تعبئة القائمة `#2C2C2C`، hover مجيندا والنص `#22082B`، الاختصار بـAzeret Mono |
| `C-ToolButton` | `ToolButton.qml`, `ToolsBar.qml` | default, hover, active, disabled, has-group, group-open | الزر 28، الأيقونة 16. المثلث الصغير في الركن يعني مجموعة أدوات، والضغط المطوّل يفتحها. الأداة النشطة مجيندا |
| `C-Transport` | `PreviewControls.qml` | default, hover, on, playing | أزرار بانل Preview: أول إطار، إطار سابق، تشغيل، إطار تالي، آخر إطار، loop، صوت، ومعها Frame Rate وSkip وResolution وFull Screen |
| `C-ViewerFooter` | `CompFooter.qml` | — | صف 30: الزوم، Fit، الدقة، شبكة الشفافية، إظهار الأقنعة، الشبكات، التايم كود المجيندا، Snapshot، القنوات، ثم يمينًا الـRenderer والكاميرا وعدد الـviews والـFlowchart |
| `C-Ruler` | `TimeRuler.qml`, `CurrentTimeIndicator.qml`, `Marker.qml`, `WorkArea.qml` | — | رأس الـCTI مدبّب 11×15 مجيندا، وطرفا منطقة العمل مجيندا، وشريط الكاش الأخضر تحت المسطرة، والماركرز 8×9 بألوان الـlabels |
| `C-LayerRow` | `LayerRow.qml`, `LayerBar.qml` | default, selected, solo, shy, locked, disabled, expanded | صف 21: A/V، الـlabel، الرقم، أيقونة النوع، الاسم، المفاتيح، Mode وTrkMat وParent & Link. الشريط بلون الـlabel، والمحدد أفتح بإطار |
| `C-Switches` | `LayerSwitches.qml` | on, off, n/a | 8 مفاتيح بالترتيب: Shy، Collapse، Quality، Effect، Frame Blending، Motion Blur، Adjustment Layer، 3D Layer |
| `C-Keyframe` | `Keyframe.qml` | linear, ease, auto bezier, continuous, hold, roving, selected | المعين للخطي، الساعة الرملية للـease، الدائرة للـauto bezier، المربع للـhold. المحدد أبيض |
| `C-LabelColors` | `LabelColors.qml` | 14 لونًا | لون الطبقة والدرجة الأغمق ولون النص فوقه |
| `C-MeterScroll` | `AudioMeter.qml`, `ZoomScrollBar.qml` | playing, clipped, silent, hover | العدّاد أخضر حتى −12، أصفر حتى −6، أحمر حتى 0 |
| `C-Key` | `ShortcutKey.qml` | application, panel, both, unassigned, modifier | الارتفاع 60، والعروض 60 / 75 / 115 / 120 / 153 / 450، والفراغ 5 |

## الأيقونات

الحزمة `MotionDraftPro-Icons.zip` فيها 112 أيقونة واجهة و130 أيقونة إفكتات، كل واحدة SVG ومعها 30 ملف PNG. كلها مرسومة خصيصًا للبرنامج على شبكة 24 × 24 بخط 1.5 px وأطراف دائرية.

| المجلد | المحتوى |
| --- | --- |
| `svg/` | ملف لكل أيقونة واجهة باسم kebab-case، واللون `currentColor` عشان يتلوّن من QML |
| `effects/` | أيقونة لكل إفكت وexpression control (115) و15 أيقونة واجهة للإفكتات (fx، المفضلة، الحزمة، الـpreset، GPU، 32-bit، YUV…) |
| `png/default/` | باللون `#DBDBDB` للواجهة الداكنة |
| `png/active/` | باللون `#D65BFF` للحالة النشطة أو المختارة |
| `png/onlight/` | باللون `#1B1B1B` للخلفيات الفاتحة |
| `png/effects/…` | نفس الألوان الثلاثة لأيقونات الإفكتات |
| `icons.qrc` | قائمة كل الـSVG تحت البادئة `/icons` |
| `README.txt` | شرح مختصر للمجلدات |

- **المقاسات:** كل PNG بمقاسات 16 و20 و24 و32 و48، وكل مقاس عادي و`@2x`. اسم الملف `<name>_<size>.png` أو `<name>_<size>@2x.png`.
- **الاستخدام في QML:** `Image { source: "qrc:/icons/svg/stopwatch.svg" }`، أو مكوّن `Icon.qml` يأخذ الاسم والمقاس واللون ويلوّن الـSVG.
- **الأيقونات المملوءة:** play وstep-back وstep-fwd وdot مملوءة باللون، والباقي خطوط فقط.
- **الحالات:** كل لوحة `Icon-<name>` تعرض ست حالات: عادي `#DBDBDB`، وhover `#F2F2F2` على `#2C2C2C`، ونشط `#22082B` على المجيندا، ومختار مجيندا، ومعطّل `#6D6D6D`، وثيم فاتح `#1B1B1B`.
- **الأسماء:** اسم الـglyph في التصميم بصيغة camelCase (مثل `motionBlur`)، والملف بصيغة kebab-case (`motion-blur.svg`).

## الشاشات الأساسية وسلوكها

النافذة الرئيسية 1440 × 900 كمقاس مرجعي، وتتمدد مع الشاشة. أعلاها شريط قوائم 28 px (File وEdit وComposition وLayer وEffect وAnimation وView وWindow وHelp)، ثم شريط أدوات 40 px، ثم مساحة العمل.

**شريط الأدوات:** زر Home، ثم الأدوات بمجموعاتها (Selection، Hand، Zoom | Orbit وPan وDolly للكاميرا | Pan Behind، Shape، Pen، Type | Brush، Clone Stamp، Eraser | Roto Brush، Puppet)، ثم خيارات الأداة النشطة (Fill وStroke للأشكال مثلًا)، ثم Snapping، ثم تبويبات مساحات العمل Default وAnimation وEffects وMotion Tracking وText وRender مع قائمة » للباقي، ثم البحث في المساعدة. الأداة النشطة ومساحة العمل النشطة مجيندا.

| الشاشة | الملف | التخطيط | السلوك المطلوب |
| --- | --- | --- | --- |
| شاشة الافتتاح | `Splash` | 720 × 440، فن بنفس أسلوب FilmDraft: رمز MotionDraft مكبّر جدًا يمينًا ومقصوص عند الحواف، مضاء بضوء مجيندا ناعم أقوى في المنتصف، وقطعاه المائلان يظهران كفواصل داكنة، ويتلاشى ناحية اليسار والأسفل، واللمعة تنبض ببطء، اللوجو والاسم، "2027 Version 27.0.1"، سطر التحميل وشريط تقدّم، سطر الحقوق، لوجو EffectDraft الأبيض أسفل اليمين | سطر التحميل يعرض ما يحمّله المحرك فعلًا، والشريط يتبع نسبة التقدم الحقيقية |
| Home | `Home` | قائمة جانبية (Home، Learn، Projects، Shared with you)، ترحيب، New project وOpen project، جدول المشاريع الأخيرة بصور حقيقية، عمود "New in 2027"، بطاقة الترخيص | المشاريع من سجل المحرك. نقرة مزدوجة تفتح المشروع |
| أول تشغيل | `FirstRun` | 4 خطوات، والخطوة 2 هي اختيار مساحة العمل | يحفظ الاختيار في Preferences |
| Default | `Main` | يسار: Project. وسط: Composition وفوقه تبويبات الـcomps وشريط المسار (breadcrumb). يمين: Properties ثم بانلات مطوية (Info، Audio، Preview، Effects & Presets، Libraries). أسفل: Timeline بعرض النافذة | لوحة تفاعلية: النقر على طبقة يحددها ويغيّر Properties حسب نوعها. فتح خاصية يظهر قيمها والـkeyframes |
| Animation | `Animation` | Timeline بالـGraph Editor مفتوح (speed graph) مع Easy Ease، وPreview وEffects & Presets يمينًا | الـgraph يُرسم من keyframes المحرك. F9 يطبق Easy Ease |
| Effects | `Effects` | Effect Controls يسارًا، Composition، Effects & Presets يمينًا، والإفكتات على adjustment layer | السحب من Effects & Presets على طبقة أو على Effect Controls يضيف الإفكت |
| Motion Tracking | `Tracking` | Layer panel بنقطة تتبع على شراع المركب، Tracker يمينًا بأزرار التحليل | التحليل في المحرك، والواجهة ترسم مسار النقطة إطارًا بإطار |
| Text | `Text` | Composition بعنوان قيد التحرير، Character وParagraph يمينًا، وtext animator في التايم لاين | الكتابة مباشرة على الـcomp، والتنسيق على الحروف المحددة |
| Render | `Render` | Render Queue بعنصر يعمل وآخر في الانتظار، والتقدم والوقت المتبقي | Render يبدأ القائمة، وQueue in DraftEncoder يرسلها لبرنامج التصدير |
| Essential Graphics | `EssentialGraphics` | بانل Essential Graphics لبناء قالب Motion Graphics لـFilmDraft Pro | Export Motion Graphics Template يحفظ ملف `.mdgt` يفتحه FilmDraft |

**الـComposition panel:**

- **الأعلى:** تبويبات الـcomps المفتوحة، ثم شريط المسار (comp أب › comp ابن) وزر الـNavigator.
- **الصورة:** الطبقة المحددة بمقابض الإطار الثمانية ونقطة الارتكاز ومسار الحركة بنقاط الإطارات وkeyframes الـPosition بلون الـlabel.
- **الفوتر (`C-ViewerFooter`):** الزوم، Fit، الدقة (Full و1/2 و1/3 و1/4 وCustom وAuto)، شبكة الشفافية، الأقنعة، الشبكات، التايم كود مجيندا، Snapshot، القنوات، ثم الـRenderer وActive Camera و1 View والـFlowchart.
- **الأوضاع:** 4 views وgizmo الـ3D ومنطقة الاهتمام في لوحة `CompViews`.

**التايم لاين:**

- **الأعلى:** تايم كود 15 px مجيندا وتحته عدد الإطارات والمعدل، ثم البحث، ثم أزرار Mini-Flowchart وDraft 3D وShy وFrame Blending وMotion Blur وGraph Editor.
- **عمود الطبقات:** A/V (العين، الصوت، Solo، القفل)، الـlabel، الرقم، أيقونة النوع، Layer Name، المفاتيح الثمانية، Mode، TrkMat، Parent & Link.
- **المسطرة:** ثوانٍ بعلامة كل ثانية، الماركرز، طرفا منطقة العمل المجيندا، وشريط الكاش الأخضر.
- **الطبقات:** شريط بلون الـlabel لكل طبقة، والـkeyframes على صفوف الخصائص المفتوحة. المحدد أفتح.
- **الأسفل:** Frame Render Time وToggle Switches / Modes وشريط الزوم.
- **التفاعلات:** في لوحة `TimelineStates`.

## البانلات والنوافذ والقوائم والحالات

### البانلات

كل بانل يتبنى من `Panel.qml` ويقبل الإرساء والفصل والتكبير. التبويب النشط تحته خط مجيندا، وقائمة ≡ بجانبه.

| البانل | اللوحة | المحتوى والسلوك |
| --- | --- | --- |
| Project | `Main`، `ProjectList` | معاينة العنصر المحدد أعلاه (الاسم، المقاس، المدة، المعدل، عدد مرات الاستخدام)، ثم القائمة بأعمدة Name وLabel وType وSize وFrame Rate وIn وOut وMedia Duration وFile Path، والفرز من رأس العمود. الـproxy بمربع، والملف المفقود بأيقونة تحذير. أسفله: Interpret Footage، مجلد جديد، comp جديد، إعدادات المشروع، عمق الألوان، حذف |
| Effect Controls | `EffectControls` | الإفكتات على الطبقة المحددة بترتيبها، كل إفكت بزر fx وReset وقائمة. الخصائص بساعات الإيقاف والقيم المجيندا، وCurves وLevels بالرسم الكامل |
| Effects & Presets | `EffectsPresets`، `FxPanel` | Animation Presets ثم الفئات، بالبحث والشارات. السحب على طبقة يضيف الإفكت |
| Properties | `PropertiesPanel` | يتغير حسب نوع الطبقة: Text (الخط والحجم والتعبئة والحد)، Shape (Fill وStroke والمسار)، Camera (Zoom وDepth of Field)، Footage (Transform والصوت) |
| Layer | `LayerPanel` | الطبقة وحدها بأقنعتها وRoto Brush، وفوتر بخيار View |
| Character / Paragraph / Align | `CharParaAlign` | الخط والوزن والحجم والـleading والـtracking والألوان، والمحاذاة والهوامش، وAlign to Selection أو Composition |
| Info / Audio / Preview | `InfoAudioPreview` | لون البكسل تحت المؤشر وموقعه، العدّاد الصوتي، أزرار المعاينة وإعدادات Frame Rate وSkip وResolution |
| Tracker | `TrackerPanel` | Track Camera وWarp Stabilizer وTrack Motion وStabilize Motion، وأزرار التحليل للأمام والخلف، وApply |
| Content-Aware Fill | `ContentAwareFill` | Fill Target وObject وSurface وEdge Blend، وGenerate Fill Layer |
| Wiggler / Smoother / Motion Sketch / Mask Interpolation | `MotionTools` | كل أداة بحقولها وزر Apply أو Start Capture |
| Paint / Brushes | `PaintBrushes` | الألوان والشفافية والمدة وخيارات Clone، ومكتبة الفُرَش بالحجم والصلابة |
| Flowchart | `Flowchart` | الـcomps والطبقات كعقد متصلة، والـMini-Flowchart بـTab |
| Libraries | `Libraries` | ألوان وخطوط وجرافيكس مشتركة من EffectDraft Suite |
| Progress | `Progress` | المهام الخلفية: proxies، Roto Brush، Content-Aware Fill، الـrenders، بنسبة كل مهمة والوقت المتبقي |
| Lumetri Scopes | `Scopes` | محسوبة من إطار حقيقي (قسم التفاصيل) |

### النوافذ

| النافذة | اللوحة | الحقول الأساسية |
| --- | --- | --- |
| Composition Settings | `CompSettings` | تبويبات Basic وAdvanced و3D Renderer: القالب، العرض والارتفاع وربط النسبة، الـpixel aspect، المعدل، الدقة، Start Timecode، المدة، لون الخلفية، الـmotion blur |
| Solid / Camera / Light | `SolidCamLight` | الـSolid بالمقاس واللون، الكاميرا بالنوع وZoom وDepth of Field، الضوء بالنوع واللون والشدة والظلال |
| Pre-compose / Time Stretch / Auto-Orientation / Layer Settings | `LayerDialogs` | خيارات نقل الخصائص، معامل التمدد والمدة الجديدة، اتجاه الطبقة، اسم الطبقة |
| Keyframe Velocity / Interpolation / Sequence Layers / Keyframe Assistant | `KeyframeDialogs` | السرعة والـinfluence لكل طرف، نوع الاستيفاء الزمني والمكاني، التداخل بين الطبقات، Easy Ease وExponential Scale |
| Interpret Footage | `InterpretFootage` | Main Options (Alpha، Frame Rate، Fields، Loop) وColor |
| Project Settings | `ProjectSettings` | الـRenderer، مساحة الألوان وعمقها، محرك الـexpressions |
| Render Settings / Output Module | `RenderOutput` | الجودة والدقة والمعدل والنطاق الزمني، والصيغة والقنوات والصوت |
| Collect Files | `CollectFiles` | ما يُجمع، الحجم المقدّر، والملفات المفقودة |
| Save changes / Increment and Save | `SaveAlerts` | Don't Save، Cancel، Save، وفتح قالب |
| Import File | `ImportFile` | الملفات، ملف بطبقات (Composition أو Footage)، وتسلسل صور |
| Crash recovery | `CrashRecovery` | الحالة المسترجعة أو الحفظ التلقائي أو آخر حفظ، وتقرير العطل |
| Render notifications | `ExportQueue` | تقدّم الـrender، الانتهاء مع Show in folder، الفشل مع Retry |
| Preferences | 20 لوحة في صفحة Preferences | الجدول التالي |
| About | `About` | الإصدار، الترخيص، الـrenderer، الحقوق، Copy system info |

**Preferences (20 صفحة):**

| الملف | ما تعرضه | المقاس |
| --- | --- | --- |
| `Prefs-General.dc.html` | Preferences · General | 1000×700 |
| `Prefs-Previews.dc.html` | Preferences · Previews | 1000×700 |
| `Prefs-Display.dc.html` | Preferences · Display | 1000×700 |
| `Prefs-Import.dc.html` | Preferences · Import | 1000×700 |
| `Prefs-Output.dc.html` | Preferences · Output | 1000×700 |
| `Prefs-GridsAndGuides.dc.html` | Preferences · Grids & Guides | 1000×700 |
| `Prefs-Labels.dc.html` | Preferences · Labels | 1000×700 |
| `Prefs-MediaAndDiskCache.dc.html` | Preferences · Media & Disk Cache | 1000×700 |
| `Prefs-VideoPreview.dc.html` | Preferences · Video Preview | 1000×700 |
| `Prefs-Appearance.dc.html` | Preferences · Appearance | 1000×700 |
| `Prefs-NewProject.dc.html` | Preferences · New Project | 1000×700 |
| `Prefs-AutoSave.dc.html` | Preferences · Auto-Save | 1000×700 |
| `Prefs-MemoryAndPerformance.dc.html` | Preferences · Memory & Performance | 1000×700 |
| `Prefs-AudioHardware.dc.html` | Preferences · Audio Hardware | 1000×700 |
| `Prefs-AudioOutputMapping.dc.html` | Preferences · Audio Output Mapping | 1000×700 |
| `Prefs-Type.dc.html` | Preferences · Type | 1000×700 |
| `Prefs-ScriptingAndExpressions.dc.html` | Preferences · Scripting & Expressions | 1000×700 |
| `Prefs-ThreeD.dc.html` | Preferences · 3D | 1000×700 |
| `Prefs-Notifications.dc.html` | Preferences · Notifications | 1000×700 |
| `Prefs-StartupAndRepair.dc.html` | Preferences · Startup & Repair | 1000×700 |

### القوائم

- **شريط القوائم (`MenuBarAll`):** File وEdit وComposition وLayer وEffect وAnimation وView وWindow وHelp، بكل عنصر واختصاره والعناصر المختارة والقوائم الفرعية، ومفتوح فيها Layer › New وFile › New. أسماء الأوامر هي نفسها في نافذة الاختصارات.
- **قوائم الكليك يمين (`ContextMenus`):** الطبقة، والـkeyframe (Keyframe Interpolation وEasy Ease وToggle Hold)، والخاصية (Add Expression)، والـviewer، وعنصر الـProject.

### الحالات

- **`States`:** مشروع فاضي، وcomp فاضي بمنطقة سحب مجيندا متقطعة، وملف مفقود بالألوان الاختبارية، وبحث بلا نتائج، وبانل يحمّل.
- **`TimelineStates`:** سحب طبقة، trim لطرف الطبقة، ربط Parent بالـpick whip، تحديد keyframes بالمستطيل، تحريك منطقة العمل، Solo، خطأ expression بالشريط الأحمر، تمدد زمني، ماركرز.
- **`ShapeTools`:** رسم صندوق lower third بالأشكال، ومحتوى الشكل، وقائمة Add.
- **`CommandPalette`:** Ctrl + K للبحث في الأوامر والإفكتات والبانلات والمساعدة (جديد في 2027).

## اختصارات الكيبورد

الإعداد الافتراضي اسمه "MotionDraft Pro Default" ويتبع اختصارات أفتر إفكتس. نافذة `Shortcuts` تعرض الكيبورد كاملًا: مفاتيح البرنامج مجيندا، ومفاتيح البانل `#2EC4B0`، والمفتاح المشترك مقسوم قطريًا، وغير المستخدم `#3D3D3D`.

| المفتاح | الأمر | المفتاح | الأمر |
| --- | --- | --- | --- |
| F1 | MotionDraft Pro Help… | H | Hand Tool |
| F3 | Effect Controls | J | Previous Keyframe |
| F9 | Easy Ease | K | Next Keyframe |
| \` | Maximize or Restore Frame | L | Show Audio Levels |
| 1 | Orbit Camera (Shift) | Z | Zoom Tool |
| 2 | Pan Camera (Shift) | V | Selection Tool |
| 3 | Dolly Camera (Shift) | B | Work Area Start |
| Tab | Mini-Flowchart | N | Work Area End |
| Q | Shape Tools | M | Show Mask Path |
| W | Rotation Tool | , | Zoom Out |
| E | Show Effects | . | Zoom In |
| R | Show Rotation | Space | Play / Stop Preview |
| T | Show Opacity | = | Zoom In Time |
| Y | Pan Behind Tool | - | Zoom Out Time |
| U | Show Keyframed | 0 (Num) | Preview (alternate) |
| I | Go to Layer In | Delete | Clear |
| O | Go to Layer Out | Home | Go to Start |
| P | Show Position | End | Go to End |
| \[ | Move In to Time | Page Up | Previous Frame |
| \] | Move Out to Time | Page Down | Next Frame |
| A | Show Anchor Point | Up | Nudge Up 1 px |
| S | Show Scale | Left | Nudge Left 1 px |
| F | Show Mask Feather | Down | Nudge Down 1 px |
| G | Pen Tool | Right | Nudge Right 1 px |

اختصارات Ctrl وShift وAlt الكاملة مكتوبة جنب كل أمر في لوحة `MenuBarAll`. محرر الاختصارات يحفظ ملف `.mdkeys`.

## الربط بالمحرك

الواجهة لا تحسب شيئًا بنفسها: تعرض حالة المحرك وترسل له الأوامر. أسماء الأوامر تطابق أسماء عناصر القوائم في `MenuBarAll`، لذلك يكفي جدول واحد من الأوامر يشترك فيه القوائم والاختصارات والأزرار.

| الشاشة أو المكوّن | يقرأ من المحرك | يرسل للمحرك |
| --- | --- | --- |
| شاشة الافتتاح | نص الخطوة الحالية، نسبة التحميل، رقم الإصدار | — |
| Home | المشاريع الأخيرة (صورة، اسم، مسار، تاريخ، حجم)، حالة الترخيص | فتح مشروع، مشروع جديد |
| Project | شجرة المجلدات والعناصر وبياناتها وحالة الملف المفقود والـproxy ولون الـlabel | استيراد، إنشاء comp، إعادة تسمية، نقل، حذف، Interpret Footage |
| Composition | الإطار الحالي (texture) بالدقة المختارة، التايم كود، مقابض الطبقة المحددة، مسار الحركة، الأقنعة | سحب الطبقة ومقابضها، الرسم بالأدوات، الزوم والدقة والـviews، Snapshot |
| التايم لاين | الطبقات (النوع، الاسم، الـlabel، المفاتيح، Mode، TrkMat، Parent، In وOut)، الخصائص وقيمها وkeyframes كل خاصية، الماركرز، منطقة العمل، حالة الكاش لكل إطار | نقل، trim، split، ترتيب، تبديل المفاتيح، ربط Parent، إضافة أو حذف keyframe، تغيير الاستيفاء، Easy Ease |
| Graph Editor | منحنيات السرعة والقيمة لكل خاصية | سحب الـkeyframes ومقابض Bezier |
| Effect Controls وProperties | الإفكتات على الطبقة المحددة وخصائصها | تغيير قيمة، keyframe، Reset، إيقاف إفكت، إعادة ترتيب، حفظ preset |
| Expressions | نص الـexpression ونتيجته أو رسالة الخطأ بسطرها | نص جديد، تشغيل أو إيقاف |
| Tracker وRoto Brush وContent-Aware Fill | نقاط التتبع لكل إطار، الحدود المحسوبة، التقدم | تحليل للأمام أو للخلف، Apply، Generate |
| Preview | حالة التشغيل، المعدل الفعلي، الإطارات المحسوبة | تشغيل، إيقاف، loop، الدقة |
| Render Queue | العناصر وإعداداتها وتقدّمها والوقت المتبقي وسبب الفشل | Render، Pause، Stop، Queue in DraftEncoder |
| Lumetri Scopes | بيانات الـwaveform والـvectorscope للإطار الحالي | نوع الـscope |
| Preferences والنوافذ | القيم الحالية لكل إعداد، قوائم الأجهزة، الذاكرة، حجم الكاش | القيم الجديدة عند OK فقط، وCancel لا يغيّر شيئًا |

**قواعد الأداء للواجهة:**

- التايم كود والـCTI يتحدثان مع كل إطار أثناء المعاينة.
- شريط الكاش الأخضر يتحدث كلما حسب المحرك إطارًا.
- المهام الطويلة (Roto Brush، Content-Aware Fill، التتبع، الـrender) تعمل في الخلفية، والواجهة تبقى قابلة للاستخدام وتعرض التقدم في Progress والإشعارات.
- خطأ الـexpression يظهر بشريط أحمر على الخاصية وعلى الطبقة، ولا يوقف الـcomp.

## الإفكتات

فيه 115 إفكت: 98 إفكت فيديو في 15 فئة، و10 إفكت صوت، و7 expression controls. كل واحد له لوحة مستقلة فيها أيقونته الخاصة، ومساره في قائمة Effect، وشارات GPU و32-bit وYUV، ووصف، ومعاينة قبل وبعد على صورة حقيقية، وكل كنترولز Effect Controls بقيمها الافتراضية.

### داخل البرنامج (صفحة Effects · inside the app)

| اللوحة | المحتوى |
| --- | --- |
| `FxPanel` | بانل Effects & Presets: الفئات مفتوحة، وكل إفكت بأيقونته وشاراته |
| `FxLibrary` | مكتبة الإفكتات: فئات يسارًا، وشبكة بطاقات بمعاينة حية على الطبقة المحددة، وتفاصيل الإفكت يمينًا مع Apply |
| `Presets` | Animation Presets للنصوص بمعاينة عند المرور |
| `FxManager` | مدير الإفكتات: الحزم المتسطّبة، التشغيل والإيقاف، التحديث، الإزالة، التثبيت من ملف `.mdfx` |
| `FxInstall` | تثبيت حزمة: التأكيد، التقدم، النجاح، خطأ عدم التوافق |
| `FxStates` | الإفكتات المطبّقة: الـstack في التايم لاين وEffect Controls، وحفظ preset |
| `FxMissing` | رسالة الإفكتات المفقودة عند فتح مشروع |

### خارج البرنامج (لوحتا `FileIcons` و`FxFileIcons` في صفحة Opening)

| الامتداد | النوع | السلوك |
| --- | --- | --- |
| `.mdproj` | مشروع MotionDraft Pro | يفتح المشروع |
| `.mdfx` | حزمة إفكتات | النقر المزدوج يفتح نافذة التثبيت في Effects Manager |
| `.mdpreset` | Animation preset | يُستورد إلى Effects & Presets › Animation Presets |
| `.mdtpl` | قالب مشروع | يفتح نسخة جديدة من القالب |
| `.mdgt` | Motion Graphics Template | يفتح في Essential Graphics عند FilmDraft Pro |

لكل امتداد أيقونة macOS داكنة وفاتحة، وأيقونة Windows، ومقاسات من 128 إلى 16 px.

### الكتالوج الكامل

عمود الكنترولز = عدد الخصائص القابلة للتعديل في Effect Controls.

| الإفكت | الفئة | النوع | الشارات | الكنترولز | اللوحة |
| --- | --- | --- | --- | --- | --- |
| Camera Lens Blur | Blur & Sharpen | Video effect | GPU | 1 | `FX-camera-blur` |
| Directional Blur | Blur & Sharpen | Video effect | GPU, 32-bit | 2 | `FX-directional-blur` |
| Fast Box Blur | Blur & Sharpen | Video effect | GPU, 32-bit | 4 | `FX-fast-box-blur` |
| Gaussian Blur | Blur & Sharpen | Video effect | GPU, 32-bit, YUV | 3 | `FX-gaussian-blur` |
| Radial Blur | Blur & Sharpen | Video effect | GPU | 4 | `FX-radial-blur` |
| Sharpen | Blur & Sharpen | Video effect | GPU, 32-bit, YUV | 1 | `FX-sharpen` |
| Unsharp Mask | Blur & Sharpen | Video effect | GPU, 32-bit | 3 | `FX-unsharp-mask` |
| Invert | Channel | Video effect | GPU, 32-bit, YUV | 2 | `FX-invert` |
| Minimax | Channel | Video effect | GPU, 32-bit | 5 | `FX-minimax` |
| Set Matte | Channel | Video effect | GPU, 32-bit | 6 | `FX-set-matte` |
| Black & White | Color Correction | Video effect | GPU, 32-bit, YUV | 1 | `FX-black-white` |
| Brightness & Contrast | Color Correction | Video effect | GPU, 32-bit, YUV | 2 | `FX-brightness-contrast` |
| Change to Color | Color Correction | Video effect | GPU, 32-bit | 7 | `FX-change-to-color` |
| Color Balance | Color Correction | Video effect | GPU, 32-bit | 3 | `FX-color-balance` |
| Colorama | Color Correction | Video effect | GPU | 6 | `FX-colorama` |
| Curves | Color Correction | Video effect | GPU, 32-bit | 3 | `FX-curves` |
| Exposure | Color Correction | Video effect | GPU, 32-bit | 5 | `FX-exposure` |
| Hue/Saturation | Color Correction | Video effect | GPU, 32-bit | 6 | `FX-hue-saturation` |
| Leave Color | Color Correction | Video effect | GPU | 3 | `FX-color-pass` |
| Levels | Color Correction | Video effect | GPU, 32-bit | 7 | `FX-levels` |
| Lumetri Color | Color Correction | Video effect | GPU, 32-bit | 21 | `FX-lumetri-color` |
| Photo Filter | Color Correction | Video effect | GPU, 32-bit | 4 | `FX-photo-filter` |
| Tint | Color Correction | Video effect | GPU, 32-bit, YUV | 3 | `FX-tint` |
| Tritone | Color Correction | Video effect | GPU, 32-bit | 4 | `FX-tritone` |
| Vibrance | Color Correction | Video effect | GPU, 32-bit | 2 | `FX-vibrance` |
| Bulge | Distort | Video effect | GPU, 32-bit | 7 | `FX-bulge` |
| Corner Pin | Distort | Video effect | GPU, 32-bit | 4 | `FX-corner-pin` |
| Displacement Map | Distort | Video effect | GPU, 32-bit | 7 | `FX-displacement-map` |
| Mesh Warp | Distort | Video effect | GPU | 4 | `FX-mesh-warp` |
| Mirror | Distort | Video effect | GPU, 32-bit | 2 | `FX-mirror` |
| Offset | Distort | Video effect | GPU, 32-bit | 2 | `FX-offset` |
| Optics Compensation | Distort | Video effect | GPU | 7 | `FX-lens-distortion` |
| Polar Coordinates | Distort | Video effect | GPU, 32-bit | 2 | `FX-polar-coordinates` |
| Transform | Distort | Video effect | GPU, 32-bit, YUV | 10 | `FX-transform-fx` |
| Turbulent Displace | Distort | Video effect | GPU, 32-bit | 8 | `FX-turbulent-displace` |
| Twirl | Distort | Video effect | GPU, 32-bit | 3 | `FX-twirl` |
| Warp Stabilizer | Distort | Video effect | GPU | 14 | `FX-warp-stabilizer` |
| Wave Warp | Distort | Video effect | GPU | 8 | `FX-wave-warp` |
| 4-Color Gradient | Generate | Video effect | GPU, 32-bit | 13 | `FX-four-color-gradient` |
| Audio Spectrum | Generate | Video effect | GPU | 10 | `FX-audio-spectrum` |
| Audio Waveform | Generate | Video effect | GPU | 9 | `FX-audio-waveform` |
| Beam | Generate | Video effect | GPU, 32-bit | 10 | `FX-beam` |
| Cell Pattern | Generate | Video effect | GPU, 32-bit | 8 | `FX-cell-pattern` |
| Checkerboard | Generate | Video effect | GPU, 32-bit | 6 | `FX-checkerboard` |
| Circle | Generate | Video effect | GPU, 32-bit | 8 | `FX-circle-fx` |
| Fill | Generate | Video effect | GPU, 32-bit | 7 | `FX-fill` |
| Gradient Ramp | Generate | Video effect | GPU, 32-bit | 7 | `FX-gradient` |
| Grid | Generate | Video effect | GPU, 32-bit | 8 | `FX-grid` |
| Lens Flare | Generate | Video effect | GPU | 4 | `FX-lens-flare` |
| Stroke | Generate | Video effect | GPU, 32-bit | 9 | `FX-stroke` |
| Write-on | Generate | Video effect | GPU, 32-bit | 8 | `FX-write-on` |
| Advanced Spill Suppressor | Keying | Video effect | GPU | 2 | `FX-spill-suppressor` |
| Extract | Keying | Video effect | GPU, 32-bit | 4 | `FX-extract` |
| Key Cleaner | Keying | Video effect | GPU | 4 | `FX-key-cleaner` |
| Linear Color Key | Keying | Video effect | GPU, 32-bit | 6 | `FX-linear-color-key` |
| Screen Key | Keying | Video effect | GPU, 32-bit | 10 | `FX-screen-key` |
| Matte Choker | Matte | Video effect | GPU | 6 | `FX-matte-choker` |
| Refine Soft Matte | Matte | Video effect | GPU | 6 | `FX-refine-soft-matte` |
| Simple Choker | Matte | Video effect | GPU, 32-bit | 2 | `FX-simple-choker` |
| Add Grain | Noise & Grain | Video effect | GPU | 4 | `FX-film-grain` |
| Fractal Noise | Noise & Grain | Video effect | GPU, 32-bit | 13 | `FX-fractal-noise` |
| Median | Noise & Grain | Video effect | GPU, 32-bit | 2 | `FX-median` |
| Noise | Noise & Grain | Video effect | GPU, 32-bit | 3 | `FX-noise` |
| Remove Grain | Noise & Grain | Video effect | GPU | 8 | `FX-remove-grain` |
| Bevel Alpha | Perspective | Video effect | GPU, 32-bit | 4 | `FX-bevel-alpha` |
| Drop Shadow | Perspective | Video effect | GPU, 32-bit | 6 | `FX-drop-shadow` |
| Radial Shadow | Perspective | Video effect | GPU, 32-bit | 7 | `FX-radial-shadow` |
| Card Dance | Simulation | Video effect | GPU | 7 | `FX-card-dance` |
| Caustics | Simulation | Video effect | GPU | 8 | `FX-caustics` |
| Particle Playground | Simulation | Video effect | GPU | 10 | `FX-particle-playground` |
| Shatter | Simulation | Video effect | GPU | 10 | `FX-shatter` |
| Wave World | Simulation | Video effect | GPU | 7 | `FX-wave-world` |
| Cartoon | Stylize | Video effect | GPU, 32-bit | 9 | `FX-cartoon` |
| Emboss | Stylize | Video effect | GPU | 4 | `FX-emboss` |
| Find Edges | Stylize | Video effect | GPU | 2 | `FX-find-edges` |
| Glow | Stylize | Video effect | GPU, 32-bit, YUV | 10 | `FX-glow` |
| Mosaic | Stylize | Video effect | GPU, 32-bit | 3 | `FX-mosaic` |
| Motion Tile | Stylize | Video effect | GPU, 32-bit | 7 | `FX-motion-tile` |
| Posterize | Stylize | Video effect | GPU, 32-bit | 1 | `FX-posterize` |
| Roughen Edges | Stylize | Video effect | GPU, 32-bit | 7 | `FX-roughen-edges` |
| Scatter | Stylize | Video effect | GPU, 32-bit | 3 | `FX-scatter` |
| Strobe Light | Stylize | Video effect | GPU | 7 | `FX-strobe-light` |
| Texturize | Stylize | Video effect | GPU, 32-bit | 4 | `FX-texturize` |
| Numbers | Text | Video effect | GPU | 9 | `FX-numbers` |
| Timecode | Text | Video effect | GPU, 32-bit | 8 | `FX-timecode-fx` |
| Echo | Time | Video effect | — | 5 | `FX-echo` |
| Pixel Motion Blur | Time | Video effect | GPU | 4 | `FX-pixel-motion-blur` |
| Posterize Time | Time | Video effect | — | 1 | `FX-posterize-time` |
| Time Displacement | Time | Video effect | GPU | 4 | `FX-time-displacement` |
| Timewarp | Time | Video effect | GPU | 6 | `FX-timewarp` |
| Block Dissolve | Transition | Video effect | GPU, 32-bit | 5 | `FX-block-dissolve` |
| Card Wipe | Transition | Video effect | GPU | 8 | `FX-card-wipe` |
| Gradient Wipe | Transition | Video effect | GPU, 32-bit | 5 | `FX-gradient-wipe` |
| Iris Wipe | Transition | Video effect | GPU, 32-bit | 6 | `FX-iris-wipe` |
| Linear Wipe | Transition | Video effect | GPU, 32-bit | 3 | `FX-linear-wipe` |
| Radial Wipe | Transition | Video effect | GPU, 32-bit | 5 | `FX-radial-wipe` |
| Venetian Blinds | Transition | Video effect | GPU, 32-bit | 4 | `FX-venetian-blinds` |
| Apply Color LUT | Utility | Video effect | GPU, 32-bit | 2 | `FX-apply-color-lut` |
| Backwards | Audio | Audio effect | — | 1 | `FX-backwards` |
| Bass & Treble | Audio | Audio effect | — | 2 | `FX-bass-treble` |
| Delay | Audio | Audio effect | 32-bit | 3 | `FX-delay` |
| Flange & Chorus | Audio | Audio effect | — | 7 | `FX-flange-chorus` |
| High-Low Pass | Audio | Audio effect | — | 4 | `FX-high-low-pass` |
| Modulator | Audio | Audio effect | — | 4 | `FX-modulator` |
| Parametric EQ | Audio | Audio effect | 32-bit | 11 | `FX-parametric-eq` |
| Reverb | Audio | Audio effect | — | 6 | `FX-reverb` |
| Stereo Mixer | Audio | Audio effect | — | 5 | `FX-stereo-mixer` |
| Tone | Audio | Audio effect | — | 4 | `FX-tone` |
| Angle Control | Expression Controls | Expression control | — | 1 | `FX-angle-control` |
| Checkbox Control | Expression Controls | Expression control | — | 1 | `FX-checkbox-control` |
| Color Control | Expression Controls | Expression control | — | 1 | `FX-color-control` |
| Dropdown Menu Control | Expression Controls | Expression control | — | 2 | `FX-dropdown-control` |
| Layer Control | Expression Controls | Expression control | — | 1 | `FX-layer-control` |
| Point Control | Expression Controls | Expression control | — | 1 | `FX-point-control` |
| Slider Control | Expression Controls | Expression control | — | 1 | `FX-slider-control` |

## تفاصيل السلوك والثيمات

| اللوحة | المحتوى |
| --- | --- |
| `Keyframes` | أشكال الـkeyframe حسب الاستيفاء (Linear وEasy Ease وAuto Bezier وContinuous Bezier وHold وRoving)، وحالاتها، ومسار الحركة في الـComposition |
| `GraphEditorDetail` | الـspeed graph والـvalue graph بمقابض Bezier، وأزرار الـGraph Editor |
| `Expressions` | محرر الـexpression بالترقيم والألوان، وقائمة اللغة، ورسالة الخطأ بالشريط الأحمر |
| `LayerTypes` | كل أنواع الطبقات بأيقوناتها (footage، comp، solid، text، shape، null، camera، light، adjustment) وقائمة Layer › New |
| `ThreeD` | gizmo النقل والدوران والتحجيم، وأدوات الكاميرا، وأوضاع المحاور، والأضواء |
| `MasksMattes` | الأقنعة بأوضاعها (Add، Subtract، Intersect…) وFeather، والـtrack mattes |
| `RotoPuppet` | Roto Brush وRefine Edge وPuppet pins |
| `Docking` | سحب البانل وأماكن الإسقاط، والبانل العائم، وتغيير الحجم (خط مجيندا عند الفاصل)، والتكبير بمفتاح \`، وأقل مقاس لكل بانل |
| `Responsive` | 1280×720 و1920×1080 و2560×1440، وقواعد التحجيم، وأقل مقاس للنافذة 1024×640 |
| `Tooltips` | بسيط، مع اختصار، مع وصف، سبب التعطيل، معلومات المرور. يظهر بعد 600 ms، وأقصى عرض 280 px |
| `Motion` | مدة كل حركة ومنحناها: القوائم 80 ms، والنوافذ 140 ms، والإشعارات 200 ms، وتكبير البانل 160 ms. تبديل مساحة العمل والـCTI والعدّادات بلا حركة |
| `Scopes` | محسوبة من إطار حقيقي: Y = 0.2126R + 0.7152G + 0.0722B (Rec. 709)، وCb = (B − Y) / 1.8556، وCr = (R − Y) / 1.5748. الـwaveform لكل عمود يجمع عدد البكسلات عند كل قيمة، والسطوع = 1 − e^(−كثافة × مُعامل). الـvectorscope رسم لـCb وCr بمقياس لوغاريتمي مع خط لون البشرة. في المحرك يُحسب على الـGPU لكل إطار |
| `Light-Main`، `Light-Home`، `C-TokensLight` | الثيم الفاتح لمساحة Default وHome، وجدول كل لون في الداكن ومقابله في الفاتح |
| `RTL-Main`، `RTL-Home`، `RTL-Rules` | الواجهة بالعربي من اليمين لليسار، وقواعد ما ينعكس وما يبقى |

**قاعدة العربي:** تنعكس القوائم وشريط الأدوات وترتيب البانلات (Project وProperties يتبادلان الجانبين) والنوافذ والنماذج. ويبقى من اليسار لليمين كل ما يخص الوقت: التايم لاين بالكامل، والمسطرة، والـCTI، والـGraph Editor، وأزرار Preview، والتايم كود، وكذلك الأرقام والإحداثيات ومسارات الملفات وأسماء الطبقات اللاتينية. في QML يكفي `LayoutMirroring.enabled` على النافذة، مع `LayoutMirroring.enabled: false` على هذه الأجزاء.

**قاعدة الثيم:** كل الألوان من `Theme.qml`، والتبديل من Preferences › Appearance. ألوان الـlabels والعدّادات وصورة الـComposition لا تتغير بين الثيمين.

## الصور الحقيقية

**قاعدة الصور:** كل صورة في الواجهة صورة حقيقية، ولا يوجد أي رسم يدوي. المكوّن `Photo` يعرض 11 مشهدًا: felucca وdrone وmarket وvillage وdesert وnight وinterview وinterior وcafe وriver، وtitle (العنوان فوق صورة). الصور مرفوعة كـassets في الكانفس (`/_blob/...`)، ومصدرها Pexels تحت رخصة Pexels (مجانية للاستخدام التجاري). في المحرك تُستبدل بإطارات الطبقات الحقيقية. الـScopes محسوبة من نفس الصور، وملفاتها في `assets/scopes/`.

## الملفات المسلّمة وملاحظات

| الملف | المحتوى |
| --- | --- |
| [كانفس MotionDraft Pro 2027](https://claude.ai/artifact/Q2w9DsRwX6kcEmTUSEM3s2) | 341 لوحة في 16 صفحة. المرجع البصري لكل شاشة |
| `MotionDraftPro-Icons.zip` | 112 أيقونة للواجهة و130 للإفكتات: SVG وPNG بخمسة مقاسات وثلاثة ألوان، و`icons.qrc` |
| `MotionDraftPro-2027-Handoff.zip` | هذا الملف، وكل اللوحات، والصور، والـscopes، والأيقونات |

**ترتيب العمل المقترح للمنفّذ:**

1. `Theme.qml` من قسم الألوان والمقاسات، وإضافة الخطوط الثلاثة وملف الأيقونات `icons.qrc`.
2. المكوّنات الـ19 بترتيب جدول المكوّنات، ومقارنة كل واحد بلوحته.
3. النافذة الرئيسية: شريط القوائم، شريط الأدوات، نظام البانلات القابلة للإرساء.
4. مساحة Default كاملة (`Main`)، لأنها تجمع الـComposition والتايم لاين وProperties وProject.
5. باقي مساحات العمل والبانلات، ثم النوافذ والـPreferences، ثم القوائم، ثم الحالات.
6. الإفكتات: البانل والمكتبة ثم لوحة كل إفكت.
7. شاشة الافتتاح وHome وAbout، ثم الثيم الفاتح والعربي.

**ملاحظات:**

- **المحتوى التجريبي:** أسماء مثل "Aswan Titles" و"THE NILE" والأرقام محتوى للعرض فقط. في البرنامج تأتي كلها من المحرك.
- **الثيم:** الداكن هو الافتراضي، والفاتح مرسوم لـDefault وHome مع جدول الألوان كاملًا.
- **البراند:** لوجو EffectDraft أبيض في شاشة الافتتاح فقط، واسم الشركة نصًا في سطر الحقوق ونافذة About. للدعم: support@effectdraft.com.
