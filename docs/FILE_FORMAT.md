# صيغة ملفات EffectDraft

## الامتدادات

| البرنامج | الامتداد | النوع في manifest |
|---|---|---|
| FilmDraft Pro 2027 (مونتاج) | `.fdproj` (والقديم `.qdmovie` بيتفتح) | `movie` |
| MotionDraft Pro 2027 (موشن جرافيك): مشروع | `.mdproj` | `motion` |
| MotionDraft Pro: حزمة إفكتات / Animation preset / قالب مشروع / Motion Graphics Template | `.mdfx` / `.mdpreset` / `.mdtpl` / `.mdgt` | — |
| FotoDraft (تصميم صور) | `.qdphoto` | `photo` |
| AudioDraft (صوت) | `.qdsound` | `sound` |
| عام / أي برنامج | `.qdraft` | `generic` |

الامتدادات بتاعة MotionDraft جاية من تصميمه (`design/motiondraft-pro-2027/HANDOFF.md`)، وشكل أيقوناتها في `FileIcons` و`FxFileIcons`. و`.qdphoto` و`.qdsound` لسه هتتراجع لما تصميم FotoDraft وAudioDraft ييجي.

## البنية

الملف حاوية ZIP (نفس فكرة ‎.docx‎ و‎.sketch‎)، وبداخله:

```
mimetype         "application/x-qassimz-draft"   (أول ملف، بلا ضغط، لتعرّف النظام على النوع بسرعة)
manifest.json    إصدار الصيغة، النوع، البرنامج المُنشئ، تاريخ التعديل، هل الوسائط مُجمّعة
project.json     نموذج المستند كاملاً: التسلسلات، المسارات، المقاطع، المؤثرات، الكيفريمات
thumbnail.ppm    صورة مصغّرة لمتصفح الملفات وقائمة "الملفات الأخيرة"
media/...        (اختياري) الوسائط المُجمّعة عند "تجميع المشروع" (Collect / Package)
```

## مبادئ التصميم

1. **الحفظ الذري:** الكتابة تتم في ملف مؤقت ثم إعادة تسمية، فلا يتلف المستند لو انقطعت الكهرباء أثناء الحفظ.
2. **توافق للأمام:** القارئ يتجاهل الحقول والملفات التي لا يعرفها ولا يحذفها، فإصدار قديم يفتح ملفاً من إصدار أحدث مع تحذير.
3. **معرّفات ثابتة:** كل مقطع ومسار ومؤثر له `id` من 64 بت يبقى ثابتاً بعد الحفظ والفتح، وعليه يُبنى التراجع والتعاون لاحقاً.
4. **زمن دقيق:** الأزمنة تُحفظ ككسور `[num, den]` وليس أرقاماً عشرية.
5. **قابل للقراءة:** `project.json` نص JSON، فتصحيح الأخطاء والأدوات الخارجية والتحكم بالإصدارات كلها أسهل.

## مثال من project.json

```json
{
  "format": "qassimz-draft-project", "version": 1, "name": "FilmDraft Pro demo",
  "sequences": [{
    "name": "Main Edit", "width": 1280, "height": 720, "fps": [30, 1],
    "videoTracks": [{ "name": "V1", "clips": [{
        "kind": "media", "media": "clipA.mp4",
        "start": [0, 1], "duration": [4, 1], "sourceIn": [0, 1],
        "motion": { "scale": { "value": [1,1], "keys": [
            {"t": [0,1], "v": [1,1], "interp": "bezier", "ease": [0.42,0,0.58,1]},
            {"t": [4,1], "v": [1.15,1.15]} ] } },
        "effects": [{ "type": "filter.color", "params": { "saturation": {"value": 1.35} } }]
    }]}]
  }]
}
```

## خطط لاحقة للصيغة

- **ZIP64** للمشاريع الأكبر من 4 جيجابايت مع الوسائط المُجمّعة.
- **التشفير** الاختياري (AES-256) للمشاريع السرية.
- **Delta saves:** حفظ التغييرات فقط، لحفظ تلقائي سريع جداً في المشاريع الضخمة.
- صيغة صورة الطبقات (`.qdphoto`) تضيف `layers/<id>.qdimg` (بكسلات مضغوطة بلا فقد، مع tiles للصور الضخمة).
