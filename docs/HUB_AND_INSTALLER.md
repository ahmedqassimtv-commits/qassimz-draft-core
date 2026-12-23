# برنامج EffectDraft Suite الرئيسي، والتحديثات، والمثبّت

## الدور

برنامج **EffectDraft Suite** هو بديل Creative Cloud: يثبّت البرامج ويحدّثها ويشغّلها، ويعرض الملفات الحديثة والإضافات والدروس.

| الجزء | التقنية |
|---|---|
| الواجهة | HTML في WebView2 (التصميم في canvas التصميم: "EffectDraft Suite · App manager") |
| المنطق الموثوق | داخل المحرك: `engine/src/hub/Hub.cpp` (الإصدارات، خطة التحديث، SHA-256) |
| الاتصال بينهما | `qd_bridge_call` (`hub.apps`) و `qd_hub_plan` و `qd_sha256_file` |

## صيغة ملف التحديثات (Feed)

يخدمه خادم التحديثات عبر HTTPS:

```json
{
  "format": "qassimz-draft-feed",
  "releases": [
    { "app": "effect-draft-pro", "version": "1.1.0", "channel": "stable",
      "url": "https://updates.qassimz.example/edp-1.1.0.zip",
      "sha256": "<64 hex>", "size": 412000000, "minEngine": "0.2.0",
      "notes": ["GPU rendering", "29 audio effects"] }
  ]
}
```

**قواعد الأمان المطبقة في الكود:**
- رابط غير `https` مرفوض.
- أي إصدار بدون `sha256` مرفوض، والملف المُنزّل يُتحقق منه بـ SHA-256 قبل التثبيت (التنفيذ مختبر بمتجهات FIPS 180-4 الرسمية).
- الإصدار الذي يتطلب محركاً أحدث يظهر بحالة `blocked` بدل أن يُثبَّت ويتعطل.
- قناة `beta` تحصل أيضاً على الإصدارات المستقرة الأحدث.

**يُضاف قبل الإطلاق التجاري:** توقيع رقمي للـ feed نفسه (Ed25519) حتى لو اختُرق الخادم، وتوقيع الملفات التنفيذية (Code Signing) لويندوز وماك.

## خطة التحديث

```
qd_hub_plan(installed, feed, "stable", "foto-draft,sound-draft")
→ [{"app":"effect-draft-pro","action":"update","from":"1.0.3","to":"1.1.0",...},
   {"app":"motion-draft-pro","action":"blocked","reason":"requires Draft Core 0.3.0"},
   {"app":"foto-draft","action":"install","to":"1.0.0"}]
```

## المثبّت (ويندوز)

`installer/QassimzDraft.iss` (Inno Setup 6) بيثبّت FilmDraft Pro 2027 في مجلده مباشرة:

```
C:\Program Files\FilmDraft Pro 2027\
  FilmDraftPro2027.exe              ← البرنامج (مرسوم بـ DraftUI)
  EffectDraftCore.dll               ← المحرك المغلق (واجهة C فقط)
  avcodec-*.dll avformat-*.dll ...  ← FFmpeg، LGPL، مربوط ديناميكياً
  qassimz-ipc-worker.exe            ← فك الترميز المعزول (AppContainer)
  worker-codecs\                    ← أكواده، كل واحد مثبّت ببصمة SHA-256
  draft-gpl-encoder.exe             ← عملية الترميز GPL المنفصلة، لو الإصدار شايلها
  Common\ui\tokens\                 ← الثيمات
  Common\licenses\                  ← رخصة كل مكوّن خارجي
%APPDATA% و %LOCALAPPDATA%\FilmDraft Pro\  ← الإعدادات والكاش والإضافات وتقارير الأعطال
```

- مكوّن واحد إلزامي النهارده (FilmDraft Pro 2027 مع المحرك). كل برنامج تاني بياخد مجلده ومكوّنه لما يتبني، وEffectDraft Suite هو اللي هيثبّت ويحدّث الكل.
- يسجّل صيغ المشاريع (`.fdproj` وكل صيغ [FILE_TYPES.md](FILE_TYPES.md)) وغيرها بأيقوناتها، لتفتح في FilmDraft Pro 2027.
- صيغ أدوبي (`.psd` و`.prproj`) تُضاف في قائمة "فتح باستخدام" فقط، ولا نأخذ البرنامج الافتراضي من المستخدم.
- يثبّت Visual C++ runtime لو ناقص.

## الافتتاحية (Splash)

الافتتاحية لوحة DraftUI (`draftui/boards/Splash.json`) يرسمها البرنامج نفسه وهو بيحمّل المحرك، وبتقول الخطوة الحقيقية اللي بتتحمّل.

## عملية الترميز المنفصلة (GPL) في التثبيت

يُثبَّت `draft-gpl-encoder.exe` **بجوار البرنامج**، لأن هذا هو المكان الذي يبحث فيه المحرك عنه
(ثم متغيّر `QD_GPL_ENCODER`، ثم `PATH`). هي عملية منفصلة: المحرك يشغّلها ويكتب الإطارات في أنبوب ويقرأ الملف النهائي،
ولا يربطها ولا يضمّن شيئاً منها. ترخيصها GPL لأنها تستخدم x264 وx265، وترخيص المحرك LGPL، ولذلك لا تدخل رابطه أبداً؛
البوابة `tools/ci/check_encoder_boundary.py` تثبت ذلك من ملفات البناء.

معها في `Common\licenses\encoder-gpl\` نصّ ترخيصها، وطريقة بنائها، و`encoder-gpl-source.zip` وهو مصدر النسخة نفسها
التي شُحنت، لأن GPL-2.0 المادة 3 تُلزم من يوزّع البرنامج بتوفير مصدره. التفصيل في `encoder-gpl/BUILD.md`.

الإصدار الذي لا يستطيع حملها (لا FFmpeg بـ GPL للهدف، أو سياسة متجر تمنع ملفاً GPL ثانياً) يُشحن بدونها، وحينها
تقول صفوف التصدير سببها كما هي اليوم: H.264 بـ OpenH264 بلا تحكم في الجودة، وH.265 معطّل بسبب مكتوب. لا يُشحن برنامج
لا يستطيع الترميز، ولا يُترك صفّ يدّعي تحكماً في الجودة ولا برنامج وراءه.
