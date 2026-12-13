# برنامج Qassimz Draft الرئيسي، والتحديثات، والمثبّت

## الدور

برنامج **Qassimz Draft** هو بديل Creative Cloud: يثبّت البرامج ويحدّثها ويشغّلها، ويعرض الملفات الحديثة والإضافات والدروس.

| الجزء | التقنية |
|---|---|
| الواجهة | HTML في WebView2 (التصميم في canvas التصميم: "Qassimz Draft · App manager") |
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

`installer/QassimzDraft.iss` (Inno Setup 6):

```
C:\Program Files\Qassimz\
  Qassimz Draft\QassimzDraft.exe     ← البرنامج الرئيسي
  Common\
    QassimzDraftCore.dll             ← المحرك المغلق، مشترك بين كل البرامج
    ffmpeg\*.dll                     ← LGPL، مربوط ديناميكياً
    ui\splash\index.html             ← الافتتاحية (مستقلة)
    ui\tokens\md_tokens.json         ← الثيمات
    Panels\                          ← لوحات HTML المدمجة
    Plug-ins\                        ← إضافات المؤثرات
  Effect Draft Pro\  Motion Draft Pro\  Foto Draft\  Sound Draft\
%APPDATA%\Qassimz\                   ← إعدادات المستخدم ومساحات العمل والكاش
```

- يختار المستخدم البرامج التي يريد تثبيتها، والمحرك والبرنامج الرئيسي إلزاميان.
- يسجّل صيغكم الخاصة (`.qdmovie` `.qdmotion` `.qdphoto` `.qdsound`) لتفتح ببرنامجها.
- صيغ أدوبي (`.psd` و`.prproj`) تُضاف في قائمة "فتح باستخدام" فقط، ولا نأخذ البرنامج الافتراضي من المستخدم.
- يثبّت WebView2 تلقائياً إذا لم يكن موجوداً.

## الافتتاحية (Splash)

- `ui/splash/index.html`: ملف واحد لكل البرامج (`?app=effect|motion|foto|sound|hub`)، وكل برنامج بلونه.
- البرنامج يعرضها في WebView بلا إطار أثناء تحميل المحرك، ويحدّث حالتها من C++:
  `window.qdSplash.setStatus("Loading effects…", 0.42)`
- عند فتحها في متصفح عادي تعرض محاكاة لخطوات التحميل للمعاينة.
