# خريطة الطريق

آخر تحديث: 20 ديسمبر 2026. الترتيب مبني على قد إيه كل خطوة بتعيد استخدام المحرك الموجود. مفيش مدد هنا: كل بند بيتوصف باللي محتاجه، ومرحلة ما بتبدأش قبل ما بوابة اللي قبلها تعدّي.

المرجع لحالة كل برنامج: [README](../README.md). والمرجع لمقابل كل حاجة في Adobe: [ADOBE_STRUCTURE_MAP.md](ADOBE_STRUCTURE_MAP.md).

---

## المرحلة 1: أول إصدار لـ FilmDraft Pro 2027

**البوابة:** أول إصدار موقّع ومنشور من `release.yml`، والمثبّت بيعدّي `check_dist.py`.

### التراخيص والتسليم
- [ ] مصدر FFmpeg الـ LGPL وFriBidi مع كل إصدار، بسطر configure والـ patches.
- [ ] مصدر FFmpeg GPL وx264 وx265 جوه أرشيف مصدر `draft-gpl-encoder` (GPL §3).
- [ ] ملف THIRD-PARTY-NOTICES بيتولّد من الرخص المثبّتة، وبوابة بتفشل لو DLL مشحونة ملهاش رخصة.
- [ ] EULA عربي وإنجليزي في المثبّت، بيسمح بالهندسة العكسية للأجزاء الـ LGPL.
- [ ] جملة FFmpeg LGPL جوه البرنامج (About).
- [ ] اسم المكتبة `EffectDraftCore.dll` (#151).
- [ ] شهادة توقيع الكود، والمثبّت والـ DLLs والـ updater موقّعين. (قرار المالك)
- [ ] مراجعة قانونية: OpenH264، وبراءات H.264 وHEVC وAAC، ورخصة خط ZT Nature، والعلامة التجارية، ورخصة After Effects SDK قبل شحن `qd-aex-host`. (قرار المالك)

### البرنامج
- [ ] الاستيراد بيمر على الفاحص المعزول، من غير ما الواجهة تقف (#75).
- [ ] Offline media وLink Media بنفس سلوك Premiere.
- [ ] Adjustment layers.
- [ ] الـ 32 مؤثر الناقصين من [FX_COVERAGE.md](FX_COVERAGE.md)، كل واحد بمسار CPU ومسار GPU مطابق.
- [ ] الأوامر اللي المحرك بيدعمها والواجهة لسه ما وصلتهاش، والشاشات اللي لسه من غير كود.
- [ ] العربي كامل: النصوص، وعكس الواجهة (#145).
- [ ] H.265 بمرمّزات كروت الشاشة، وبروكسي H.265.
- [ ] Beta مغلق، وتجميع تقارير الأعطال.

## المرحلة 2: برامج على المحرك الحالي

**البوابة:** أربع برامج شغالة على نفس المكتبة `EffectDraftCore.dll`.

- [ ] **DraftEncoder:** طابور تصدير في الـ SDK (`qd_export_queue_*`)، Watch folders، إعدادات مسبقة.
- [ ] **AssetDraft:** فهرس أصول مستقل عن المشروع على SQLite، بحث ووسوم وبيانات وصفية.
- [ ] **ColorDraft:** نموذج باليتة، مولّد ثيمات، تصدير CSS وJSON وASE.
- [ ] **AudioDraft:** دالة تسجيل `qd_audio_capture` على WASAPI، عرض طيفي، مكساج.
- [ ] **QuickDraft:** قوالب جرافيك في المحرك (زي MOGRT) فوق graph وanim وtext.
- [ ] **EffectDraft Space:** البرنامج نفسه فوق منطق `engine/hub`، بكتالوج تحديثات موقّع.

## المرحلة 3: توحيد المكتبات المنفصلة

**البوابة:** مكتبة صور ومؤثرات واحدة جوه Draft Core.

- [ ] قرار: `vfx_core_lib` يتنقل كوحدة جوه المحرك على GPU، أو MotionDraft Pro يتبني على وحدات المحرك الموجودة.
- [ ] نقل الفرش من `ps_engine` لـ Draft Core على Vulkan compute، وإنهاء الازدواج في PSD والطبقات والتاريخ.
- [ ] **MotionDraft Pro:** كومبوزيشن، shape layers، expressions، tracking، وربط حي مع FilmDraft (زي Dynamic Link).
- [ ] **FotoDraft** ثم **DrawDraft**.
- [ ] الذكاء الاصطناعي على الجهاز: ONNX Runtime عبر Windows ML، تحويل الكلام العربي لنص، أقنعة وتحديد.

## المرحلة 4: محركات جديدة

- [ ] **المتجهات:** نموذج مستند، Bézier، عمليات بوليانية، SVG وPDF ← VectorDraft ثم InterfaceDraft (محتاج تعاون حي على السحابة).
- [ ] **تخطيط الصفحات وPDF:** تضبيط عربي بالكشيدة، master pages، styles، IDML، PDF/X، توقيع ← LayoutDraft ثم DocumentDraft ثم PDFDraft.
- [ ] **3D:** OpenUSD وMaterialX وOpenPBR ← MaterialDraft ثم TextureDraft ثم ModelDraft ثم SceneDraft.
- [ ] **CharacterDraft:** تتبع وجه وجسم ومزامنة شفايف.

## المنصة (بالتوازي مع المراحل)

- [ ] الحسابات وتوقيع الجلسات على الخادم (قرار المالك: حسابات في v1 ولا لأ).
- [ ] التحديثات والتحميلات الموقّعة على effectdraft.com.
- [ ] تخزين سحابي ومكتبات مشتركة وروابط مراجعة.
- [ ] Draft Fonts بخطوط مرخّصة للتضمين.
- [ ] SDK رسمي للإضافات: الـ C API + OFX + لوحات HTML بالجسر.
- [ ] Windows على ARM64، ثم macOS (Metal وCore Audio وCore Text وطبقة واجهة جديدة).
