# بنية أدوبي كاملة ← نظيرها في Qassimz Draft

الهدف: نفس هيكل أدوبي بالظبط، مكوّن قصاد مكوّن، بأسمائنا وكودنا (من غير نسخ أي كود أو شعار من أدوبي).
الحالة: ✅ موجود ويعمل · 🟡 موجود جزئياً · ⬜ لسه.

## 1. البرامج نفسها

| أدوبي | Qassimz Draft | الحالة |
|---|---|---|
| Creative Cloud Desktop | **Qassimz Draft** (البرنامج الرئيسي) | 🟡 المنطق في المحرك (Hub) + التصميم. التطبيق نفسه لسه |
| Premiere Pro | **FilmDraft Pro** | 🟡 برنامج ويندوز على DraftUI قيد التطوير؛ ما نعتبرهوش إصدار جاهز |
| After Effects | **MotionDraft Pro** | ⬜ مخطط |
| Photoshop | **FotoDraft** | ⬜ (قراءة/كتابة PSD جاهزة) |
| Audition | **AudioDraft** | ⬜ (مكتبة الصوت جاهزة) |
| Media Encoder | **DraftEncoder**: طابور رندر منفصل يشتغل من غير واجهة | ⬜ (التصدير موجود في المحرك) |
| Bridge | **AssetDraft**: متصفح ملفات وبيانات وصفية وتقييم | ⬜ |
| Character Animator / Illustrator / InDesign | خارج المرحلة الأولى | — |

## 2. الطبقات المشتركة داخل كل برنامج (DVA عند أدوبي)

| أدوبي | Qassimz Draft | الحالة |
|---|---|---|
| dvacore (زمن، خيوط، ملفات) | `qd/core` | ✅ |
| dvamediatypes / Mercury Playback Engine | `qd/render` + `qd/gpu` (Vulkan) | ✅ رندر · ⬜ تشغيل فوري |
| dvaui / dvaworkspace (اللوحات والـ docking) | `qd/workspace` | ✅ المنطق · ⬜ رسم أصلي |
| Importer/Exporter plugins | `qd/media` (FFmpeg) + `qd/interop` | ✅ |
| Lumetri / Color management | `qd/color` + مؤثرات اللون | 🟡 |
| Essential Graphics / Titler | `qd/text` + `fx.generate.text` | ✅ المحرك · ⬜ لوحة Essential Graphics |
| Effects SDK (AE plugin API) | `NodeRegistry` + C API | 🟡 داخلي · ⬜ SDK للمطورين |

## 3. الربط بين البرامج

| أدوبي | Qassimz Draft | الحالة |
|---|---|---|
| Dynamic Link (AE يشتغل frame server لـ Premiere، و AELib بيرندر جوه Premiere) | **Draft Link**: المحرك نفسه يرندر مرجع لمشروع تاني جوه FilmDraft Pro 2027، من غير ما البرنامج التاني يكون مفتوح | ✅ في المحرك؛ مش دليل إن تطبيق MotionDraft Pro موجود |
| Send to Media Encoder | Send to DraftEncoder | ⬜ |
| Edit in Audition / Edit in Photoshop | Edit in AudioDraft / FotoDraft (Draft Link لنفس الملف) | ⬜ |
| Productions (مشاريع مشتركة) | مشاريع متعددة الملفات بنفس الـ MediaPool | ⬜ |

## 4. خدمات الخلفية (Creative Cloud services)

| أدوبي | Qassimz Draft | الحالة |
|---|---|---|
| Adobe Desktop Service / Core Service (تثبيت وتحديث) | **qd-service**: تحميل، تحقق SHA-256، تثبيت، رجوع لإصدار سابق | 🟡 خطة التحديث + SHA-256 في المحرك · ⬜ الخدمة نفسها |
| Content Synchronizer (CoreSync) | **qd-sync**: مزامنة الملفات مع السحابة | ⬜ |
| Libraries Synchronizer + CC Libraries | **Draft Libraries**: ألوان، خطوط، أنماط نص، عناصر جرافيك مشتركة بين البرامج | ⬜ |
| CCXProcess (محتوى وقوالب) | **qd-content**: تحميل القوالب والـ presets عند الحاجة | ⬜ |
| AdobeIPCBroker (تواصل بين البرامج) | قناة IPC محلية (named pipes) بين البرامج والخدمة | ⬜ |
| CEF Helper (واجهة HTML) | WebView2 (ويندوز) / WKWebView (ماك) | 🟡 الجسر + اللوحات · ⬜ الهيكل الأصلي |
| Crash reporter (CRDaemon) | **qd-crash**: تقارير أعطال برضا المستخدم | ⬜ |
| Notification client | إشعارات من البرنامج الرئيسي | ⬜ |
| Adobe Genuine Service | — لا نحتاجه: التفعيل يتم بتوقيع رقمي للترخيص | — |

## 5. الحساب والتراخيص والسحابة

| أدوبي | Qassimz Draft | الحالة |
|---|---|---|
| Adobe ID / IMS (OAuth) | **Qassimz ID**: تسجيل دخول OAuth 2.0 + PKCE على `draft.qassimz.com` | 🟡 صفحات الموقع · ⬜ السيرفر |
| Licensing / Activation | ترخيص موقّع (Ed25519) يتجدد كل فترة، ويشتغل أوفلاين لمدة | ⬜ |
| Plans & billing | خطط: برنامج واحد / كل البرامج / طلاب / شركات | 🟡 صفحة الأسعار · ⬜ الدفع |
| Admin Console (للشركات) | لوحة إدارة فرق وتوزيع تراخيص | ⬜ |
| Creative Cloud storage | Qassimz Cloud | ⬜ |
| Adobe Fonts | خطوط مجانية مرخّصة (Noto، IBM Plex، خطوط عربية OFL) تتزامن من البرنامج الرئيسي | ⬜ |
| Adobe Stock | — لاحقاً | — |
| Frame.io (مراجعة وتعليقات) | **Draft Review**: رابط مراجعة بتعليقات على التايم لاين | ⬜ |
| Behance / Portfolio | — خارج النطاق | — |

## 6. الإضافات والمطورين

| أدوبي | Qassimz Draft | الحالة |
|---|---|---|
| UXP (HTML/JS لوحات) | لوحات HTML بـ `panel.json` + صلاحيات + `qd_bridge_call` | ✅ |
| CEP (قديم) | — لا نحتاجه | — |
| ExtendScript / scripting | JavaScript عبر نفس الجسر | ⬜ |
| C++ Effects SDK | Draft Core SDK (مؤثرات C++ و GLSL) | ⬜ |
| Adobe Exchange (متجر الإضافات) | **Draft Exchange** على الموقع | ⬜ |
| Developer console | `draft.qassimz.com/developers` | 🟡 صفحة في الموقع |

## 7. الموقع (adobe.com ← draft.qassimz.com)

| adobe.com | draft.qassimz.com | الحالة |
|---|---|---|
| الرئيسية + صفحة لكل برنامج | ✅ | ✅ |
| الأسعار والخطط | ✅ | ✅ (واجهة؛ الدفع محتاج سيرفر) |
| Download / Creative Cloud app | ✅ صفحة التحميل | ✅ (روابط مكانها لما الملفات تبقى جاهزة) |
| Account / Sign in | ✅ صفحات تسجيل الدخول والحساب | 🟡 واجهة · ⬜ سيرفر |
| HelpX (الدعم) | ✅ مركز المساعدة | ✅ |
| Blog / Release notes | ✅ | ✅ |
| Legal (الخصوصية، الشروط، التراخيص) | ✅ | ✅ (مسودة؛ محتاجة مراجعة محامي) |

## ترتيب البناء المقترح

1. **Qassimz ID + التراخيص** (السيرفر): بدونهم مفيش بيع.
2. **qd-service + تطبيق Qassimz Draft**: التحميل والتحديث الحقيقي.
3. **FilmDraft Pro 2027** (الهيكل الأصلي + التشغيل الفوري).
4. **DraftEncoder** (سهل: المحرك فيه التصدير بالفعل).
5. **Draft Libraries + Fonts + Sync**.
6. MotionDraft Pro ← FotoDraft ← AudioDraft ← AssetDraft ← Draft Review.
