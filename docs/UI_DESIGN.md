# تصميم الواجهة: كيف تبنيها أدوبي، وكيف نبنيها نحن

## ما وجدناه في بحث أدوبي (مصادر عامة)

| الطبقة عند أدوبي | ماهيتها | المقابل عندنا |
|---|---|---|
| **وحدات DVA المشتركة** (`dvacore.dll`، `dvaui.dll`، `dvaworkspace.dll`، `dvamediatypes.dll`…) | محرك أصلي C++ مشترك، وهذه الملفات موجودة بجانب Premiere و After Effects و Media Encoder و Audition | `QassimzDraftCore.dll` (المحرك + مساحات العمل) |
| **dvaworkspace** | منظومة اللوحات والـ docking ومساحات العمل | `engine/src/workspace/Workspace.cpp` |
| **UXP** (Unified Extensibility Platform) | لوحات وإضافات بـ HTML/CSS/JS، لكنها **ليست متصفحاً كاملاً**: محرك تخطيط يحوّل الـ HTML إلى عناصر أصلية، بملف manifest فيه الهوية والصلاحيات ونقاط الدخول (Panels / Commands) | `ui/panels/*/panel.json` + `index.html` + الجسر `qd_bridge_call` |
| **CEP** (الجيل السابق) | Chromium Embedded Framework + Node.js، ويتصل بالبرنامج عبر IPC | لا نحتاجه، نبدأ مباشرة بالنموذج الحديث |
| **Spectrum / Spectrum 2** | نظام التصميم: tokens وثيمات (Darkest / Dark / Light) ومكوّنات | `ui/tokens/md_tokens.json` (ملفكم) |
| **شريط Import · Edit · Export وشاشة البداية** | تجارب مبنية حول المهام | الشريط العلوي + مساحات العمل الست |

## قرارنا

1. **الأجزاء الثقيلة يرسمها المحرك أصلياً:** الشاشات (Program/Source)، والتايم لاين، والعدادات، والـ Waveforms، وذلك عبر `qd_render_frame` و `qd_render_timeline` و `qd_timeline_hit_test`.
2. **الأجزاء الخفيفة HTML:** الافتتاحية، والصفحة الرئيسية، وبرنامج Qassimz Draft الرئيسي، واللوحات الإضافية (Essential Graphics، Libraries، Learn…). تُعرض في WebView2 على ويندوز و WKWebView على ماك.
3. **مساحات العمل يملكها المحرك:** الواجهة ترسم المستطيلات التي يحسبها المحرك، وتمرر السحب والإفلات، فيتصرف كل برنامج بنفس الطريقة تماماً.
4. **كل الألوان والمقاسات من `md_tokens.json`:** ثلاثة ثيمات (darkest افتراضي، dark، light)، وألوان مقاطع التايم لاين، والمسافات، ومقاسات مساحات العمل.

## أسماء البرامج وألوانها

| البرنامج | الدور | اللون | الصيغة |
|---|---|---|---|
| **Qassimz Draft** | البرنامج الرئيسي (بديل Creative Cloud) | `#4069FD` + `#14B8A6` | — |
| **Effect Draft Pro** | مونتاج (بديل Premiere) | `#4069FD` | `.qdmovie` |
| **Motion Draft Pro** | موشن جرافيك ومؤثرات (بديل After Effects) | `#9B5CF6` | `.qdmotion` |
| **Foto Draft** | تصميم وتعديل صور (بديل Photoshop) | `#14B8A6` | `.qdphoto` |
| **Sound Draft** | صوت ومكساج (بديل Audition) | `#2D9D78` | `.qdsound` |

> الرموز الحالية في الافتتاحية مؤقتة وهندسية. الشعار النهائي يُصمَّم كمرحلة مستقلة.

## مساحات العمل الجاهزة (من `workspaceLayout` في ملف الـ tokens)

| البرنامج | مساحات العمل |
|---|---|
| Effect Draft Pro | Assembly، Editing، Color، Effects، Audio، Export |
| Motion Draft Pro | Standard، Animation، Effects |
| Foto Draft | Essentials، Painting، Photography |
| Sound Draft | Default، Mixing، Restoration |

مثال: مساحة **Editing** على شاشة 1920×1080 كما يحسبها المحرك فعلياً:

```
project 286px | source 653px | program 653px | effect_controls 325px     ← الصف العلوي 52%
tools 40px    | timeline 1830px                        | audio_meters 48px ← الصف السفلي 48%
```

## التصاميم

في canvas التصميم ("Qassimz Draft UI design"):
1. **Effect Draft Pro – Editing workspace**: الواجهة الكاملة.
2. **Qassimz Draft – App manager**: البرنامج الرئيسي.
3. **Splash screen**: الافتتاحية، ولونها قابل للتغيير لكل برنامج.

## واجهة الافتتاحية واللوحات كملفات حقيقية

- `ui/splash/index.html`: الافتتاحية التي تُشحن مع البرنامج.
- `ui/panels/project-insights/`: مثال لوحة HTML كاملة بـ `panel.json`، تقرأ المشروع عبر الجسر بصلاحية `project.read` فقط.

## التقنية المقترحة للهيكل الأصلي

**C++ + WebView2/WKWebView** للأجزاء الـ HTML، ونافذة أصلية لكل لوحة يرسمها المحرك، مع إمكانية استخدام **Qt 6** للهيكل إن أردتم (LGPL يسمح ببرنامج مغلق إذا رُبط ديناميكياً).

النصوص العربية في الأجزاء الأصلية تحتاج HarfBuzz + FreeType (مرحلة قادمة). أما في الأجزاء الـ HTML فالمتصفح يشكّل العربية تلقائياً.
