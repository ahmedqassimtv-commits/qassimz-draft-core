#!/usr/bin/env python3
"""Builds draft.qassimz.com: two static trees (/ar/ and /en/) from one content file.

    python3 website/build.py            ->  website/dist/   (upload this folder to the draft subdomain)

Edit CONFIG below for prices, contact address and download links; everything else is content.
"""
import html
import json
import os
import shutil
from pathlib import Path

ROOT = Path(__file__).parent
DIST = ROOT / "dist"
DOMAIN = "https://draft.qassimz.com"

CONFIG = {
    "contact": "hello@qassimz.com",          # TODO: the real support address
    "version": "0.4",
    # Monthly prices in USD; None = "announced at launch". Fill these in when you decide.
    "prices": {"single": None, "all": None, "student": None, "teams": None},
    # Installer URLs; None = "coming soon" (button disabled).
    "downloads": {"windows": None, "mac": None},
    "year": 2026,
}

APPS = [
    # slug, monogram, colour, name, (ar tagline, en tagline), status
    ("filmdraft-pro", "Fp", "#4069FD", "FilmDraft Pro 2027", ("مونتاج الفيديو الاحترافي", "Professional video editing"), "soon"),
    ("motiondraft-pro", "Mp", "#9B5CF6", "MotionDraft Pro", ("موشن جرافيك ومؤثرات بصرية", "Motion graphics and visual effects"), "planned"),
    ("fotodraft", "Fd", "#14B8A6", "FotoDraft", ("تصميم وتعديل الصور", "Photo editing and design"), "planned"),
    ("audiodraft", "Sd", "#2D9D78", "AudioDraft", ("تسجيل ومكساج الصوت", "Audio editing and mixing"), "planned"),
]

T = {
 "ar": {
  "dir": "rtl", "other": "en", "other_label": "English", "name": "قاسمز",
  "nav": [("products", "البرامج"), ("plans", "الأسعار"), ("download", "التحميل"), ("support", "الدعم"), ("developers", "للمطورين"), ("blog", "الأخبار")],
  "signin": "تسجيل الدخول", "get": "حمّل مجاناً", "learn": "اعرف أكتر", "menu": "القائمة",
  "soon": "قريباً", "planned": "في الطريق", "live": "متاح",
  "hero_eyebrow": "Draft Core 0.4 · محرك مكتوب بـ <bdi dir=\"ltr\">C++</bdi>",
  "hero_title": "برامج إبداع عربية<br>بمستوى عالمي.",
  "hero_lead": "FilmDraft Pro 2027 أول برنامج على محرك Draft Core: مونتاج سريع، بيشتغل على أي كرت شاشة، وبيعرف العربي من أول حرف. وبعده MotionDraft وFotoDraft وAudioDraft على نفس المحرك.",
  "hero_cta2": "شوف البرامج",
  "apps_title": "عيلة برامج واحدة", "apps_lead": "كل برنامج بيفتح شغل التاني جوّاه، والكل بيتحدث من مكان واحد: Draft Space.",
  "feat_title": "مبني من الأول صح",
  "features": [
    ("GPU", "أي كرت شاشة", "رندر على Vulkan لـ NVIDIA و AMD و Intel، والنتيجة مطابقة للمعالج بكسل ببكسل."),
    ("RTL", "عربي حقيقي", "حروف متصلة صح، تشكيل، لام ألف، وعربي وإنجليزي وأرقام في نفس السطر من غير ما يتلخبط."),
    ("LINK", "Draft Link", "حط مشروع موشن جوه المونتاج، عدّل فيه، والتغيير يظهر لوحده من غير تصدير."),
    ("XML", "بيفتح شغلك القديم", "استيراد وتصدير Premiere XML و FCPXML و EDL و OpenTimelineIO، وملفات Photoshop بطبقاتها."),
    ("HDR", "ألوان سينما", "Log الكاميرات (Sony و ARRI و Panasonic)، و ACES، و Rec.2020، و HDR بـ PQ و HLG."),
    ("FX", "مكتبة مؤثرات", "57 مؤثر فيديو، 9 انتقالات، 29 مؤثر صوت، وأسماؤها متربطة بمؤثرات أدوبي علشان مشاريعك تتنقل."),
  ],
  "stats": [("64+", "مؤثر وانتقال"), ("29", "مؤثر صوت"), ("4", "صيغ تبادل مع البرامج التانية"), ("5,826", "اختبار آلي ناجح")],
  "hub_title": "Draft Space: مكان واحد لكل حاجة",
  "hub_lead": "ثبّت البرامج، حدّثها، وافتح مشاريعك الأخيرة — زي Creative Cloud بالظبط، بس أخف. نافذة Draft Space نفسها جاية بعد FilmDraft Pro 2027.",
  "cta_title": "كن من أول المستخدمين", "cta_lead": "النسخة التجريبية من FilmDraft Pro 2027 لويندوز جاية. سيب إيميلك وهنبعتلك أول ما تنزل.",
  "waitlist": "سجّل اهتمامك",
  "plans_title": "خطط بسيطة", "plans_lead": "ادفع شهرياً أو سنوياً، وألغِ في أي وقت.",
  "plans_note": "الخطط دي مش للبيع لسه: مفيش حاجة بتتباع على الموقع دلوقتي، والأسعار هتعلن قبل الإطلاق.",
  "monthly": "شهري", "yearly": "سنوي", "announce": "يُعلن عند الإطلاق", "per_month": "/ شهرياً",
  "plans": [
    ("single", "برنامج واحد", "", ["برنامج واحد من اختيارك", "التحديثات كلها", "100 جيجا تخزين سحابي", "خطوط عربية مجانية"]),
    ("all", "كل البرامج", "الأفضل قيمة", ["كل البرامج", "Draft Link بين البرامج", "1 تيرا تخزين سحابي", "مكتبات مشتركة", "Draft Review للمراجعة"]),
    ("student", "طلاب ومعلمين", "خصم كبير", ["كل البرامج", "تحقق من البريد الجامعي", "100 جيجا تخزين"]),
    ("teams", "الشركات والفرق", "", ["كل البرامج لكل عضو", "لوحة إدارة التراخيص", "فواتير مركزية", "دعم بأولوية"]),
  ],
  "compare": "مقارنة الخطط", "choose": "اختار الخطة",
  "dl_title": "حمّل Draft Space", "dl_lead": "Draft Space بيثبّت ويحدّث كل البرامج. لسه مش متاح للتحميل: أول نسخة تجريبية هي FilmDraft Pro 2027 لويندوز.",
  "win": "ويندوز 10 / 11 (64-بت)", "mac": "مش في أول إصدار. أول إصدار ويندوز بس.",
  "req_title": "متطلبات التشغيل",
  "reqs": [("المعالج", "Intel أو AMD بدعم AVX2"), ("الذاكرة", "16 جيجا (8 حد أدنى)، 32 لمونتاج 4K"),
           ("كرت الشاشة", "أي كرت يدعم Vulkan 1.1 (NVIDIA و AMD و Intel)، و4 جيجا ذاكرة للـ 4K"), ("التخزين", "8 جيجا للتثبيت + SSD للوسائط")],
  "support_title": "مركز المساعدة", "support_lead": "شروحات، حلول مشاكل، وتواصل مع الفريق.",
  "help": [("ابدأ هنا", "أول مشروع مونتاج في 10 دقايق"), ("نقل مشاريعك", "من Premiere و Final Cut و DaVinci"), ("الحساب والفواتير", "الاشتراك، الإلغاء، الاسترداد"),
           ("التثبيت والتحديث", "مشاكل التحميل وتشغيل Draft Space"), ("الأداء وكروت الشاشة", "اختيار الكرت والرندر على GPU"), ("النصوص العربية", "الخطوط، الاتجاه، التشكيل")],
  "contact_title": "محتاج حد يرد عليك؟", "contact_lead": "ابعتلنا وهنرد خلال يومين عمل.",
  "dev_title": "للمطورين", "dev_lead": "ابني إضافات ولوحات بـ HTML و JavaScript، أو مؤثرات بـ C++ و GLSL.",
  "dev_items": [("لوحات HTML", "panel.json + صلاحيات + جسر JSON للمحرك"), ("Draft Core SDK", "C API ثابتة، 50+ دالة"), ("مؤثرات GPU", "شيدرات GLSL تتحول لـ SPIR-V"), ("Draft Exchange", "متجر الإضافات (قريباً)")],
  "blog_title": "الأخبار والإصدارات",
  "blog_note": "مفيش إصدار اتنشر لحد دلوقتي. اللي تحت ملاحظات تطوير على المحرك، مش إعلانات إصدار.",
  "posts": [
    ("draft-core-0-3", "2026-12-12", "Draft Core 0.3: نصوص عربية، ألوان سينما، وفتح مشاريع Premiere",
     "الإصدار ده بيضيف محرك نصوص عربي كامل، وإدارة ألوان احترافية، وصور ثابتة بكل الصيغ، واستيراد وتصدير مشاريع Premiere و Final Cut و EDL و OpenTimelineIO.",
     ["محرك نصوص بـ HarfBuzz و FriBidi: حروف متصلة، تشكيل، وعربي وإنجليزي في نفس السطر.",
      "ألوان: S-Log3 و LogC3 و V-Log و ACES و Rec.2020 و HDR، وملفات ICC من الكاميرات والموبايلات.",
      "صور: PNG و TIFF بـ 16 بت، و EXR بـ 32 بت، وتصدير Photoshop بطبقات وأسماء عربية.",
      "تبادل: Premiere XML و FCPXML و EDL و OTIO في الاتجاهين، ومتحقق منها بمكتبة OpenTimelineIO الرسمية."]),
    ("draft-core-0-2", "2026-11-20", "Draft Core 0.2: الرندر على كرت الشاشة",
     "رندر على Vulkan لكل أنواع الكروت، مكتبة 64 مؤثر وانتقال و29 مؤثر صوت، و Draft Link بين البرامج.",
     ["Vulkan compute مطابق للمعالج بكسل ببكسل.", "مكساج صوت بمسارات ومؤثرات.", "مساحات عمل و docking داخل المحرك."]),
  ],
  "read": "اقرأ", "back_blog": "كل الأخبار",
  "about_title": "عن قاسمز",
  "about": ["قاسمز مشروع لبناء برامج إبداع احترافية من الصفر، بمحرك خاص مكتوب بـ C++، تبدأ من العالم العربي وتنافس عالمياً.",
            "بنبني محرك واحد يشغّل كل البرامج: نفس التايم لاين، نفس المؤثرات، نفس الألوان. علشان كده المشروع بيتنقل بين المونتاج والموشن والصوت من غير تصدير.",
            "الكود مغلق المصدر، وبنستخدم مكتبات مفتوحة برخص تسمح بالاستخدام التجاري، ومذكورة كلها في صفحة التراخيص."],
  "signin_title": "تسجيل الدخول بحساب Qassimz ID", "email": "البريد الإلكتروني", "password": "كلمة المرور", "continue": "متابعة",
  "signin_note": "حسابات Qassimz ID هتفتح مع النسخة التجريبية. لحد كده، سجّل اهتمامك وهنبعتلك دعوة.",
  "no_account": "ماعندكش حساب؟", "create": "اعمل حساب",
  "account_title": "حسابي", "account_items": [("الخطة", "—"), ("البرامج المثبتة", "—"), ("التخزين السحابي", "—"), ("الأجهزة المفعّلة", "—")],
  "legal_privacy": "سياسة الخصوصية", "legal_terms": "شروط الاستخدام", "legal_licenses": "تراخيص الطرف الثالث",
  "draft_note": "مسودة أولية — لازم تتراجع من محامي قبل الإطلاق.",
  "privacy": ["بنجمع أقل قدر ممكن من البيانات: البريد والاسم لإنشاء الحساب، وبيانات الدفع عن طريق مزوّد دفع خارجي (مش بنخزن أرقام الكروت).",
              "تقارير الأعطال بتتبعت بس بعد موافقتك، ومفيهاش محتوى مشاريعك.",
              "ملفاتك على جهازك ملكك. التخزين السحابي اختياري، وتقدر تمسحه في أي وقت.",
              "تقدر تطلب نسخة من بياناتك أو حذفها بالكامل من صفحة الحساب أو بالتواصل معانا."],
  "terms": ["الترخيص شخصي وغير قابل للنقل، ومرتبط بحسابك.", "الاشتراك بيتجدد تلقائياً، وتقدر تلغيه في أي وقت ويفضل شغال لآخر الفترة المدفوعة.",
            "ممنوع الهندسة العكسية للمحرك أو إعادة توزيعه.", "المحتوى اللي بتعمله ملكك بالكامل."],
  "lic_lead": "برامجنا بتستخدم المكتبات المفتوحة دي، كل واحدة برخصتها:",
  "footer_tag": "برامج إبداع احترافية بمحرك عربي.",
  "foot_cols": [("البرامج", "products"), ("الشركة", "about"), ("الدعم", "support"), ("قانوني", "legal")],
  "rights": "© {y} Qassimz. جميع الحقوق محفوظة.", "made": "صُنع في مصر",
  "titles": {"index": "برامج إبداع احترافية", "products": "البرامج", "plans": "الأسعار والخطط", "download": "التحميل", "support": "الدعم",
             "developers": "للمطورين", "blog": "الأخبار", "about": "عن المشروع", "signin": "تسجيل الدخول", "account": "حسابي",
             "privacy": "سياسة الخصوصية", "terms": "شروط الاستخدام", "licenses": "التراخيص", "draft-space": "Draft Space"},
 },
 "en": {
  "dir": "ltr", "other": "ar", "other_label": "العربية", "name": "QASSIMZ",
  "nav": [("products", "Products"), ("plans", "Plans"), ("download", "Download"), ("support", "Support"), ("developers", "Developers"), ("blog", "News")],
  "signin": "Sign in", "get": "Download free", "learn": "Learn more", "menu": "Menu",
  "soon": "Coming soon", "planned": "Planned", "live": "Available",
  "hero_eyebrow": "Draft Core 0.4 · a C++ engine",
  "hero_title": "Creative software<br>built for everyone.",
  "hero_lead": "FilmDraft Pro 2027 is the first program on Draft Core: fast editing, runs on any GPU, and handles Arabic from the first letter. MotionDraft, FotoDraft and AudioDraft follow on the same engine.",
  "hero_cta2": "See the apps",
  "apps_title": "One family of apps", "apps_lead": "Every app opens the others' work inside it, and they all update from one place: Draft Space.",
  "feat_title": "Built right from the start",
  "features": [
    ("GPU", "Any graphics card", "Vulkan rendering on NVIDIA, AMD and Intel, matching the CPU result pixel for pixel."),
    ("RTL", "Real Arabic", "Correct letter joining, diacritics, ligatures, and Arabic, English and numbers on one line without breaking."),
    ("LINK", "Draft Link", "Drop a motion project into your edit, change it, and the edit updates by itself — no exporting."),
    ("XML", "Opens your old work", "Import and export Premiere XML, FCPXML, EDL and OpenTimelineIO, plus layered Photoshop files."),
    ("HDR", "Cinema colour", "Camera log (Sony, ARRI, Panasonic), ACES, Rec.2020, and HDR in PQ and HLG."),
    ("FX", "An effects library", "57 video effects, 9 transitions and 29 audio effects, mapped to Adobe effect names so projects move across."),
  ],
  "stats": [("64+", "effects and transitions"), ("29", "audio effects"), ("4", "interchange formats"), ("5,826", "automated checks passing")],
  "hub_title": "Draft Space: one place for everything",
  "hub_lead": "Install and update the apps and reopen recent projects — like Creative Cloud, only lighter. Draft Space's own window comes after FilmDraft Pro 2027.",
  "cta_title": "Be among the first", "cta_lead": "The FilmDraft Pro 2027 beta for Windows is on its way. Leave your email and we'll tell you when it lands.",
  "waitlist": "Register interest",
  "plans_title": "Simple plans", "plans_lead": "Pay monthly or yearly, cancel any time.",
  "plans_note": "The plans are not on sale yet. Nothing can be bought on this site today, and prices will be announced before launch.",
  "monthly": "Monthly", "yearly": "Yearly", "announce": "Announced at launch", "per_month": "/ month",
  "plans": [
    ("single", "Single app", "", ["Any one app", "All updates", "100 GB cloud storage", "Free Arabic fonts"]),
    ("all", "All apps", "Best value", ["FilmDraft, MotionDraft, FotoDraft and AudioDraft", "Draft Link between apps", "1 TB cloud storage", "Shared libraries", "Draft Review"]),
    ("student", "Students & teachers", "Big discount", ["All apps", "University email check", "100 GB storage"]),
    ("teams", "Business & teams", "", ["All apps for every seat", "Licence admin console", "Central billing", "Priority support"]),
  ],
  "compare": "Compare plans", "choose": "Choose plan",
  "dl_title": "Download Draft Space", "dl_lead": "Draft Space installs and updates every app. It is not downloadable yet: the first beta is FilmDraft Pro 2027 for Windows.",
  "win": "Windows 10 / 11 (64-bit)", "mac": "Not in the first release. Windows first.",
  "req_title": "System requirements",
  "reqs": [("Processor", "Intel or AMD with AVX2"), ("Memory", "16 GB (8 GB minimum), 32 GB for 4K"),
           ("Graphics", "Any Vulkan 1.1 GPU (NVIDIA, AMD, Intel), 4 GB VRAM for 4K"), ("Storage", "8 GB to install + SSD for media")],
  "support_title": "Help centre", "support_lead": "Guides, troubleshooting and a way to reach the team.",
  "help": [("Get started", "Your first edit in 10 minutes"), ("Move your projects", "From Premiere, Final Cut and DaVinci"), ("Account & billing", "Subscriptions, cancelling, refunds"),
           ("Install & update", "Download issues and Draft Space"), ("Performance & GPUs", "Choosing a card and GPU rendering"), ("Arabic text", "Fonts, direction, diacritics")],
  "contact_title": "Need a person?", "contact_lead": "Write to us and we'll reply within two working days.",
  "dev_title": "Developers", "dev_lead": "Build panels and plug-ins with HTML and JavaScript, or effects in C++ and GLSL.",
  "dev_items": [("HTML panels", "panel.json + permissions + a JSON bridge to the engine"), ("Draft Core SDK", "A stable C API, 50+ functions"), ("GPU effects", "GLSL shaders compiled to SPIR-V"), ("Draft Exchange", "Plug-in marketplace (coming soon)")],
  "blog_title": "News and releases",
  "blog_note": "Nothing has been released yet. What follows are development notes on the engine, not release announcements.",
  "posts": [
    ("draft-core-0-3", "2026-12-12", "Draft Core 0.3: Arabic text, cinema colour, and opening Premiere projects",
     "This release adds a complete Arabic text engine, professional colour management, still images in every format, and Premiere, Final Cut, EDL and OpenTimelineIO interchange.",
     ["Text engine on HarfBuzz and FriBidi: joined letters, diacritics, Arabic and English on one line.",
      "Colour: S-Log3, LogC3, V-Log, ACES, Rec.2020, HDR, and ICC profiles from cameras and phones.",
      "Stills: 16-bit PNG and TIFF, 32-bit EXR, and layered Photoshop export with Arabic layer names.",
      "Interchange: Premiere XML, FCPXML, EDL and OTIO both ways, validated with the official OpenTimelineIO library."]),
    ("draft-core-0-2", "2026-11-20", "Draft Core 0.2: rendering on the GPU",
     "Vulkan rendering on every GPU type, a library of 64 effects and transitions plus 29 audio effects, and Draft Link between apps.",
     ["Vulkan compute matching the CPU pixel for pixel.", "Audio mixing with tracks and inserts.", "Workspaces and docking inside the engine."]),
  ],
  "read": "Read", "back_blog": "All news",
  "about_title": "About QASSIMZ",
  "about": ["QASSIMZ builds professional creative software from scratch on its own C++ engine — starting in the Arab world and built to compete globally.",
            "One engine runs every app: the same timeline, effects and colour. That's why a project moves between editing, motion and audio without exporting.",
            "The code is closed source. We use open libraries under licences that allow commercial use, all listed on the licences page."],
  "signin_title": "Sign in with Qassimz ID", "email": "Email", "password": "Password", "continue": "Continue",
  "signin_note": "Qassimz ID accounts open with the beta. Until then, register your interest and we'll send you an invite.",
  "no_account": "No account yet?", "create": "Create one",
  "account_title": "My account", "account_items": [("Plan", "—"), ("Installed apps", "—"), ("Cloud storage", "—"), ("Activated devices", "—")],
  "legal_privacy": "Privacy policy", "legal_terms": "Terms of use", "legal_licenses": "Third-party licences",
  "draft_note": "First draft — must be reviewed by a lawyer before launch.",
  "privacy": ["We collect as little as possible: your email and name to create an account, and payment details through an external payment provider (we never store card numbers).",
              "Crash reports are sent only with your consent and never include your project content.",
              "Files on your computer are yours. Cloud storage is optional and you can delete it at any time.",
              "You can request a copy of your data, or its full deletion, from your account page or by contacting us."],
  "terms": ["Your licence is personal, non-transferable and tied to your account.", "Subscriptions renew automatically; cancel any time and keep access until the end of the paid period.",
            "Reverse engineering or redistributing the engine is not allowed.", "What you create is entirely yours."],
  "lic_lead": "Our programs use these open libraries, each under its own licence:",
  "footer_tag": "Professional creative software on an Arabic-first engine.",
  "foot_cols": [("Products", "products"), ("Company", "about"), ("Support", "support"), ("Legal", "legal")],
  "rights": "© {y} Qassimz. All rights reserved.", "made": "Made in Egypt",
  "titles": {"index": "Professional creative software", "products": "Products", "plans": "Plans and pricing", "download": "Download", "support": "Support",
             "developers": "Developers", "blog": "News", "about": "About", "signin": "Sign in", "account": "My account",
             "privacy": "Privacy policy", "terms": "Terms of use", "licenses": "Licences", "draft-space": "Draft Space"},
 },
}

APP_DETAIL = {
 "filmdraft-pro": {
  "ar": ("المونتاج من غير حدود", "تايم لاين بمسارات لا نهائية، رندر على كرت الشاشة، ومشاريع Premiere بتتفتح عنده.",
         [("تايم لاين احترافي", "قص، Trim، Razor، انتقالات، وتراجع بلا حدود."), ("ألوان", "Lumetri-style، Log الكاميرات، HDR، و LUT."),
          ("عناوين عربية", "نصوص متحركة بخطوط عربية سليمة."), ("صوت", "مكساج بمسارات و 29 مؤثر."), ("تصدير", "H.264/AAC وصور 16 بت و EXR و PSD.")]),
  "en": ("Editing without limits", "Unlimited tracks, GPU rendering, and it opens your Premiere projects.",
         [("A pro timeline", "Cut, trim, razor, transitions and unlimited undo."), ("Colour", "Lumetri-style grading, camera log, HDR and LUTs."),
          ("Arabic titles", "Animated text with correctly shaped Arabic."), ("Audio", "Track mixing with 29 effects."), ("Export", "H.264/AAC, 16-bit stills, EXR and PSD.")])},
 "motiondraft-pro": {
  "ar": ("الحركة والمؤثرات", "كومبوزيشن بالعقد، كيفريمات Bezier، وحي جوه المونتاج بـ Draft Link.",
         [("رسم عُقد", "ابني أي مؤثر من عقد بسيطة."), ("كيفريمات", "Bezier و Hold و Linear لكل خاصية."), ("Draft Link", "عدّل هنا، يتحدث في المونتاج.")]),
  "en": ("Motion and effects", "Node compositing, Bezier keyframes, and live inside your edit with Draft Link.",
         [("Node graph", "Build any effect from simple nodes."), ("Keyframes", "Bezier, hold and linear on every property."), ("Draft Link", "Change it here; your edit updates.")])},
 "fotodraft": {
  "ar": ("الصور بطبقاتها", "بيفتح ويحفظ ملفات Photoshop بطبقاتها وأسمائها العربية.",
         [("PSD", "قراءة وكتابة بالطبقات."), ("ألوان", "ICC و 16 بت و EXR."), ("أنماط دمج", "Multiply و Screen و Overlay وغيرهم.")]),
  "en": ("Photos, layer by layer", "Opens and saves Photoshop files with their layers and Arabic names.",
         [("PSD", "Layered read and write."), ("Colour", "ICC, 16-bit and EXR."), ("Blend modes", "Multiply, Screen, Overlay and more.")])},
 "audiodraft": {
  "ar": ("صوت نضيف", "مكساج، EQ، Compressor، Reverb، وتغيير الطبقة.",
         [("29 مؤثر", "EQ و Compressor و Limiter و Gate و DeEsser وغيرهم."), ("مكساج", "مسارات، Solo، Pan، و Master."), ("Edit in AudioDraft", "من المونتاج للصوت والعكس.")]),
  "en": ("Clean sound", "Mixing, EQ, compression, reverb and pitch shifting.",
         [("29 effects", "EQ, compressor, limiter, gate, de-esser and more."), ("Mixing", "Tracks, solo, pan and master."), ("Edit in AudioDraft", "From your edit to audio and back.")])},
}

LICENSES = [("FFmpeg", "LGPL 2.1"), ("FriBidi", "LGPL 2.1"), ("HarfBuzz", "MIT"), ("FreeType", "FreeType License"), ("fontconfig", "MIT"),
            ("Little CMS", "MIT"), ("zlib", "zlib"), ("Vulkan Loader", "Apache 2.0"), ("IBM Plex", "SIL OFL 1.1"), ("Noto Arabic fonts", "SIL OFL 1.1")]

e = html.escape

LICENSE_PAGE = {
 "en": {
  "ff_title": "FFmpeg",
  "ff_lead": "FFmpeg decodes and encodes the video and audio in FilmDraft Pro 2027. avcodec handles the codecs, avformat the containers, avfilter the filters, swscale and swresample the scaling and sample conversion, and avdevice capture. The DLLs sit beside the program, and the sandboxed media worker loads them at first use.",
  "ff_lic_title": "Licence",
  "ff_lic": "GNU Lesser General Public License, version 2.1. This build carries no GPL and no non-free components: no libx264, no libx265, no libfdk-aac. H.264 software encoding is OpenH264; HEVC encoding is hardware only.",
  "ff_build_title": "The exact build configuration",
  "ff_build": [
    "Source: the vcpkg port, compiled from source at the manifest's builtin-baseline d07e37a8b507a250a09696253b41e1a82df0240e. Nothing downloaded as a binary, nothing vendored.",
    "Manifest: default-features false, so the port's own defaults cannot add anything. Features: avcodec, avformat, avfilter, swscale, swresample, avdevice, nvcodec, amf, qsv, dav1d, svt-av1, openh264, vpx, opus, mp3lame, vorbis, webp, zlib.",
    "Licence flags: no --enable-gpl and no --enable-nonfree. The gpl, all-gpl, nonfree, all-nonfree and all features are not used.",
    "Linking: shared libraries (DLLs), never static, so each FFmpeg library stays a file the user can replace.",
    "Guards: .github/scripts/check_ffmpeg_licence.py fails the build if a GPL feature, a GPL dependency or a GPL configure flag appears, and engine/qcore-codec/tests/test_ffmpeg.cpp asserts that avutil_license() reports the LGPL and that FFmpeg is a loaded module rather than code inside the executable.",
  ],
  "ff_link_title": "How it is linked, and how you replace it",
  "ff_link": "The DLLs are ordinary files in the program's codec folder, and the media worker loads them at first use. LGPL 2.1 section 6(b) requires that the program work with a modified library the user installs, so replacement is a supported route, not a workaround: a compatible build dropped in place, with the REPLACEMENT.txt opt-in the app asks for, is loaded after the app checks that it is interface-compatible (same major and minor version, reports the LGPL, exports what the app calls). The app ships this route as its own help page.",
  "ff_src_title": "Where the source is published",
  "ff_src": "It is not published yet, and there is no address for it. No release has shipped FFmpeg. When one does, the source archive for the exact build, with a changes file for the port's patches and a build-instructions file carrying the configure line, will be published on the same server as the download, and this page will link to it. This page does not name an address, because there is not one yet.",
  "ff_text_title": "The licence text",
  "ff_text": "The full text of the GNU Lesser General Public License, version 2.1, ships with the program in the third-party licences folder, and is also here:",
  "ff_text_link": "LGPL-2.1.txt",
  "ff_notice_title": "The notice for the About box",
  "ff_notice": "This program uses FFmpeg (https://ffmpeg.org), licensed under the GNU Lesser General Public License, version 2.1, and linked as separate DLLs that you may replace with a compatible build.\nFFmpeg is Copyright (c) 2000-2026 the FFmpeg developers.\nThis build contains no GPL or non-free components: no libx264, no libx265, no libfdk-aac.\nThe licence text ships in the third-party licences folder.\nSource code for the FFmpeg build shipped with this release: not published yet. No release has shipped FFmpeg; when one does, the source archive and the build instructions will be published beside the download.",
 },
 "ar": {
  "ff_title": "FFmpeg",
  "ff_lead": "FFmpeg هو اللي بيفك ويضغط الفيديو والصوت في FilmDraft Pro 2027: avcodec للكوديك، avformat للحاويات، avfilter للمؤثرات، swscale و swresample للتحجيم وتحويل العينات، و avdevice للالتقاط. ملفات DLL بتقعد جنب البرنامج، وعامل الوسائط المعزول هو اللي بيحمّلها أول استخدام.",
  "ff_lic_title": "الرخصة",
  "ff_lic": "GNU Lesser General Public License الإصدار 2.1. البناء ده مفيهوش أي مكوّن GPL ولا non-free: لا libx264 ولا libx265 ولا libfdk-aac. ترميز H.264 بالبرنامج عن طريق OpenH264، وترميز HEVC هاردوير بس.",
  "ff_build_title": "إعدادات البناء بالظبط",
  "ff_build": [
    "المصدر: بورت ffmpeg في vcpkg، بيتبني من المصدر على الـ builtin-baseline المكتوب في المانيفست: d07e37a8b507a250a09696253b41e1a82df0240e. مفيش ملف ثنائي بيتنزّل، ومفيش نسخة متسوّرة جوه المستودع.",
    "المانيفست: default-features false، يعني إعدادات البورت الافتراضية مش بتضيف حاجة. الميزات: avcodec, avformat, avfilter, swscale, swresample, avdevice, nvcodec, amf, qsv, dav1d, svt-av1, openh264, vpx, opus, mp3lame, vorbis, webp, zlib.",
    "أعلام الرخصة: لا --enable-gpl ولا --enable-nonfree. ميزات gpl و all-gpl و nonfree و all-nonfree و all مش مستخدمة.",
    "الربط: مكتبات مشتركة (DLL)، مش ساكنة، فكل مكتبة من FFmpeg تفضل ملف يقدر المستخدم يغيّره.",
    "الحمايات: .github/scripts/check_ffmpeg_licence.py بيفشّل البناء لو ظهرت ميزة GPL أو تبعية GPL أو علم GPL في الـ configure، و engine/qcore-codec/tests/test_ffmpeg.cpp بيتأكد إن avutil_license() بيقول LGPL وإن FFmpeg موديول محمّل مش كود جوه الملف التنفيذي.",
  ],
  "ff_link_title": "إزاي مربوط، وإزاي تغيّره",
  "ff_link": "الـ DLL ملفات عادية في فولدر الكوديك بتاع البرنامج، وعامل الوسائط بيحمّلها أول استخدام. المادة 6(b) من LGPL 2.1 بتطلب إن البرنامج يشتغل مع مكتبة معدّلة المستخدم بيثبتها، فالاستبدال طريق مدعوم مش لفّة: نسخة متوافقة تتحط مكان الملف، مع ملف REPLACEMENT.txt اللي البرنامج بيطلبه، وتتحمّل بعد ما البرنامج يتأكد إنها متوافقة (نفس الإصدار الرئيسي والفرعي، بتقول LGPL، وبتصدّر اللي البرنامج بيناديه). الطريق ده شغّال كصفحة مساعدة جوه البرنامج.",
  "ff_src_title": "المصدر متنشر فين",
  "ff_src": "لسه مش متنشر، ومفيش عنوان ليه. مفيش إصدار خرج فيه FFmpeg لحد دلوقتي. أول ما يخرج إصدار، أرشيف المصدر بتاع البناء ده بالظبط، مع ملف تغييرات لباتشات البورت وملف تعليمات بناء فيه سطر الـ configure، هيتنشر على نفس السيرفر اللي عليه التحميل، والصفحة دي هتوصّل ليه. الصفحة مش كاتبة عنوان، لأنه لسه مفيش.",
  "ff_text_title": "نص الرخصة",
  "ff_text": "نص GNU Lesser General Public License الإصدار 2.1 كامل بييجي مع البرنامج في فولدر تراخيص الطرف التالت، وهو هنا كمان:",
  "ff_text_link": "LGPL-2.1.txt",
  "ff_notice_title": "الإشعار اللي بيتحط في About",
  "ff_notice": "البرنامج ده بيستخدم FFmpeg (https://ffmpeg.org) تحت GNU Lesser General Public License الإصدار 2.1، ومربوط كمكتبات DLL منفصلة تقدر تغيّرها بنسخة متوافقة.\nFFmpeg حقوقه محفوظة لأصحابها، FFmpeg developers، 2000-2026.\nالبناء ده مفيهوش أي مكوّن GPL ولا non-free: لا libx264 ولا libx265 ولا libfdk-aac.\nنص الرخصة بييجي في فولدر تراخيص الطرف التالت.\nمصدر الشيفرة لبناء FFmpeg اللي مع الإصدار ده: لسه مش متنشر. مفيش إصدار خرج فيه FFmpeg؛ أول ما يخرج، أرشيف المصدر وتعليمات البناء هيتنشروا جنب التحميل.",
 },
}


def licenses_inner(lang):
    t = T[lang]
    L = LICENSE_PAGE[lang]
    rows = "".join(f"<tr><td>{e(n)}</td><td class='mono'>{e(l)}</td></tr>" for n, l in LICENSES)
    items = "".join(f"<li>{e(i)}</li>" for i in L["ff_build"])
    return (
        f'<p>{e(t["lic_lead"])}</p><div class="tbl"><table><tbody>{rows}</tbody></table></div>'
        f'<h2>{e(L["ff_title"])}</h2><p>{e(L["ff_lead"])}</p>'
        f'<h3>{e(L["ff_lic_title"])}</h3><p>{e(L["ff_lic"])}</p>'
        f'<h3>{e(L["ff_build_title"])}</h3><ul>{items}</ul>'
        f'<h3>{e(L["ff_link_title"])}</h3><p>{e(L["ff_link"])}</p>'
        f'<h3>{e(L["ff_src_title"])}</h3><p>{e(L["ff_src"])}</p>'
        f'<h3>{e(L["ff_text_title"])}</h3><p>{e(L["ff_text"])} <a href="/assets/legal/LGPL-2.1.txt">{e(L["ff_text_link"])}</a></p>'
        f'<h3>{e(L["ff_notice_title"])}</h3><pre class="notice">{e(L["ff_notice"])}</pre>'
    )



def page_path(lang, slug):
    if slug == "index":
        return f"/{lang}/"
    return f"/{lang}/{slug}.html"


def icon(mono, color, size=""):
    return f'<span class="app-icon{size}" style="background:{color}" aria-hidden="true">{mono}</span>'


def layout(lang, slug, title, body, desc=""):
    t = T[lang]
    other = t["other"]
    nav = "".join(f'<a href="{page_path(lang, s)}"{" aria-current=page" if s == slug else ""}>{e(lbl)}</a>' for s, lbl in t["nav"])
    foot_links = {
        "products": [(a[3], a[0]) for a in APPS] + [("Draft Space", "draft-space")],
        "about": [(t["titles"]["about"], "about"), (t["titles"]["blog"], "blog"), (t["titles"]["developers"], "developers")],
        "support": [(t["titles"]["support"], "support"), (t["titles"]["download"], "download"), (t["titles"]["account"], "account")],
        "legal": [(t["legal_privacy"], "privacy"), (t["legal_terms"], "terms"), (t["legal_licenses"], "licenses")],
    }
    foot = "".join(f'<div><h4>{e(h)}</h4>' + "".join(f'<a href="{page_path(lang, s)}">{e(n)}</a>' for n, s in foot_links[k]) + "</div>"
                   for h, k in t["foot_cols"])
    full_title = f"{title} · {t['name']}" if slug != "index" else f"{t['name']} · {title}"
    return f"""<!DOCTYPE html>
<html lang="{lang}" dir="{t['dir']}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{e(full_title)}</title>
<meta name="description" content="{e(desc or t['hero_lead'])}">
<link rel="canonical" href="{DOMAIN}{page_path(lang, slug)}">
<link rel="alternate" hreflang="ar" href="{DOMAIN}{page_path('ar', slug)}">
<link rel="alternate" hreflang="en" href="{DOMAIN}{page_path('en', slug)}">
<link rel="alternate" hreflang="x-default" href="{DOMAIN}{page_path('en', slug)}">
<meta property="og:title" content="{e(full_title)}">
<meta property="og:description" content="{e(desc or t['hero_lead'])}">
<meta property="og:url" content="{DOMAIN}{page_path(lang, slug)}">
<meta name="theme-color" content="#0b0b0d">
<link rel="icon" href="/assets/favicon.svg" type="image/svg+xml">
<link rel="stylesheet" href="/assets/site.css">
</head>
<body>
<header class="nav"><div class="wrap">
<a class="brand" href="{page_path(lang, 'index')}"><span class="brand-mark">Qz</span><span>{e(t['name'])}</span></a>
<nav class="nav-links" id="nav">{nav}</nav>
<div class="nav-end">
<a class="lang" href="{page_path(other, slug)}" hreflang="{other}" lang="{other}">{t['other_label']}</a>
<a class="btn btn-ghost btn-sm" href="{page_path(lang, 'signin')}">{e(t['signin'])}</a>
<a class="btn btn-primary btn-sm" href="{page_path(lang, 'download')}">{e(t['get'])}</a>
<button class="menu-btn" aria-controls="nav" aria-expanded="false" onclick="var n=document.getElementById('nav');n.classList.toggle('open');this.setAttribute('aria-expanded',n.classList.contains('open'))">{e(t['menu'])}</button>
</div></div></header>
<main>
{body}
</main>
<footer><div class="wrap">
<div class="foot"><div><a class="brand" href="{page_path(lang, 'index')}"><span class="brand-mark">Qz</span><span>{e(t['name'])}</span></a><p class="muted">{e(t['footer_tag'])}</p></div>{foot}</div>
<div class="legal-bar"><span>{e(t['rights'].format(y=CONFIG['year']))}</span><span>{e(t['made'])} · draft.qassimz.com</span></div>
</div></footer>
</body>
</html>
"""


def status_badge(lang, s):
    return f'<span class="status {"soon" if s == "soon" else "live" if s == "live" else ""}">{e(T[lang][s])}</span>'


def app_cards(lang):
    out = []
    for slug, mono, color, name, tag, st in APPS:
        out.append(f'<a class="app-card" href="{page_path(lang, slug)}">{icon(mono, color)}<h3>{name}</h3><p>{e(tag[0 if lang == "ar" else 1])}</p>'
                   f'<div>{status_badge(lang, st)}</div><span class="more">{e(T[lang]["learn"])} ←</span></a>'.replace("←", "←" if lang == "ar" else "→"))
    return '<div class="apps">' + "".join(out) + "</div>"


def window_mock():
    clip = lambda w, c: f'<div class="clip" style="flex:{w};background:{c}"></div>'
    gap = lambda w: f'<div style="flex:{w}"></div>'
    return f"""<div class="window" aria-hidden="true"><div class="win-bar"><i></i><i></i><i></i><span>FilmDraft Pro 2027 — Main Edit</span></div>
<div class="win-body">
<div class="pane bins"><div class="pane-t">Project</div><div></div><div></div><div></div><div></div><div></div></div>
<div class="pane monitor"><div class="frame"><b>FilmDraft Pro 2027 — Draft Core</b></div></div>
<div class="pane props"><div class="pane-t">Effect controls</div><div></div><div></div><div></div><div></div><div></div><div></div><div></div></div>
<div class="pane timeline"><div class="pane-t">Timeline</div>
<div class="track">{gap(1)}{clip(6,'#9B5CF6')}{gap(8)}{clip(3,'#9B5CF6')}{gap(4)}</div>
<div class="track">{clip(8,'#4069FD')}{clip(9,'#5a7dfd')}{clip(5,'#4069FD')}</div>
<div class="track">{clip(22,'#2D9D78')}</div>
<div class="track">{gap(3)}{clip(10,'#1f7a5c')}{gap(9)}</div>
<div class="playhead"></div></div></div></div>"""


def build_index(lang):
    t = T[lang]
    feats = "".join(f'<div class="feature"><span class="k">{k}</span><h3>{e(h)}</h3><p>{e(p)}</p></div>' for k, h, p in t["features"])
    stats = "".join(f'<div class="stat"><b dir="ltr">{v}</b><span>{e(l)}</span></div>' for v, l in t["stats"])
    body = f"""<section class="hero"><div class="wrap">
<span class="eyebrow">{t['hero_eyebrow']}</span>
<h1>{t['hero_title']}</h1>
<p class="lead">{e(t['hero_lead'])}</p>
<div class="cta"><a class="btn btn-primary" href="{page_path(lang,'download')}">{e(t['get'])}</a><a class="btn btn-ghost" href="#apps">{e(t['hero_cta2'])}</a></div>
{window_mock()}
</div></section>
<section id="apps"><div class="wrap"><div class="section-head"><h2>{e(t['apps_title'])}</h2><p class="lead">{e(t['apps_lead'])}</p></div>{app_cards(lang)}</div></section>
<section><div class="wrap"><div class="stats">{stats}</div></div></section>
<section><div class="wrap"><div class="section-head"><h2>{e(t['feat_title'])}</h2></div><div class="features">{feats}</div></div></section>
<section><div class="wrap split">
<div><h2>{e(t['hub_title'])}</h2><p class="lead">{e(t['hub_lead'])}</p><div class="cta"><a class="btn btn-ghost" href="{page_path(lang,'draft-space')}">{e(t['learn'])}</a></div></div>
<div class="card">{hub_mock(lang)}</div></div></section>
<section><div class="wrap"><div class="card" style="text-align:center;padding:56px 24px">
<h2>{e(t['cta_title'])}</h2><p class="lead" style="margin-inline:auto">{e(t['cta_lead'])}</p>
<div class="cta" style="justify-content:center"><a class="btn btn-primary" href="mailto:{CONFIG['contact']}?subject=FilmDraft%20Pro%202027%20beta">{e(t['waitlist'])}</a></div>
</div></div></section>"""
    return layout(lang, "index", t["titles"]["index"], body)


def hub_mock(lang):
    rows = "".join(f'<div style="display:flex;align-items:center;gap:14px;padding:12px 0;border-bottom:1px solid var(--line)">{icon(m, c)}'
                   f'<div style="flex:1"><b>{n}</b><div class="tiny">{e(tg[0 if lang=="ar" else 1])}</div></div>{status_badge(lang, s)}</div>'
                   for _, m, c, n, tg, s in APPS)
    return f'<div class="pane-t" style="margin-bottom:4px">Draft Space</div>{rows}'


def build_products(lang):
    t = T[lang]
    body = f"""<section class="p-hero"><div class="wrap"><div class="section-head"><h1>{e(t['titles']['products'])}</h1><p class="lead">{e(t['apps_lead'])}</p></div>
{app_cards(lang)}</div></section>"""
    return layout(lang, "products", t["titles"]["products"], body)


def build_app(lang, app):
    slug, mono, color, name, tag, st = app
    t = T[lang]
    head, lead, items = APP_DETAIL[slug][lang]
    lis = "".join(f"<li><b>{e(a)}</b>{e(b)}</li>" for a, b in items)
    body = f"""<section class="p-hero"><div class="wrap split">
<div>{icon(mono, color)}<span class="tiny mono">{name}</span><h1>{e(head)}</h1><p class="lead">{e(lead)}</p>
<div class="cta"><a class="btn btn-primary" href="{page_path(lang,'download')}">{e(t['get'])}</a><a class="btn btn-ghost" href="{page_path(lang,'plans')}">{e(t['titles']['plans'])}</a></div>
<p style="margin-top:18px">{status_badge(lang, st)}</p></div>
<div>{window_mock() if slug == 'filmdraft-pro' else f'<div class="card"><ul class="list">{lis}</ul></div>'}</div>
</div></section>
<section><div class="wrap"><ul class="list" style="max-width:760px">{lis}</ul></div></section>"""
    return layout(lang, slug, name, body, lead)


def build_hub(lang):
    t = T[lang]
    body = f"""<section class="p-hero"><div class="wrap split">
<div><span class="app-icon" style="background:#e8e8e8;color:#0b0b0d" aria-hidden="true">D</span><h1>{e(t['hub_title'])}</h1><p class="lead">{e(t['hub_lead'])}</p>
<div class="cta"><a class="btn btn-primary" href="{page_path(lang,'download')}">{e(t['get'])}</a></div></div>
<div class="card">{hub_mock(lang)}</div></div></section>"""
    return layout(lang, "draft-space", "Draft Space", body, t["hub_lead"])


def price_text(lang, key):
    p = CONFIG["prices"].get(key)
    t = T[lang]
    if p is None:
        return f'<div class="price" style="font-size:20px">{e(t["announce"])}</div>'
    yearly = round(p * 10 / 12, 2)  # two months free on yearly
    return (f'<div class="price"><span data-m>${p}</span><span data-y hidden>${yearly}</span></div>'
            f'<div class="tiny">{e(t["per_month"])}</div>')


def build_plans(lang):
    t = T[lang]
    cards = ""
    for key, name, badge, feats in t["plans"]:
        lis = "".join(f"<li>{e(f)}</li>" for f in feats)
        cards += (f'<div class="plan{" featured" if key == "all" else ""}">' + (f'<span class="badge">{e(badge)}</span>' if badge else "") +
                  f'<h3>{e(name)}</h3>{price_text(lang, key)}<ul>{lis}</ul>'
                  f'<a class="btn {"btn-primary" if key == "all" else "btn-ghost"}" href="{page_path(lang,"signin")}">{e(t["choose"])}</a></div>')
    rows_ar = [("FilmDraft Pro 2027", 1, 1, 1, 1), ("MotionDraft / FotoDraft / AudioDraft", 0, 1, 1, 1), ("Draft Link", 0, 1, 1, 1), ("Draft Review", 0, 1, 0, 1),
               ("لوحة إدارة" if lang == "ar" else "Admin console", 0, 0, 0, 1)]
    hdr = "".join(f"<th>{e(p[1])}</th>" for p in t["plans"])
    trs = "".join(f"<tr><td>{e(r[0])}</td>" + "".join(f'<td class="{"yes" if v else "no"}">{"✓" if v else "—"}</td>' for v in r[1:]) + "</tr>" for r in rows_ar)
    has_prices = any(v is not None for v in CONFIG["prices"].values())
    toggle = (f'<div class="toggle" role="group"><button aria-pressed="true" data-b="m">{e(t["monthly"])}</button><button aria-pressed="false" data-b="y">{e(t["yearly"])}</button></div>'
              if has_prices else "")
    script = ("""<script>document.querySelectorAll('.toggle button').forEach(b=>b.onclick=()=>{document.querySelectorAll('.toggle button').forEach(x=>x.setAttribute('aria-pressed',x===b));
var y=b.dataset.b==='y';document.querySelectorAll('[data-m]').forEach(e=>e.hidden=y);document.querySelectorAll('[data-y]').forEach(e=>e.hidden=!y);});</script>""" if has_prices else "")
    body = f"""<section class="p-hero"><div class="wrap"><div class="section-head"><h1>{e(t['plans_title'])}</h1><p class="lead">{e(t['plans_lead'])}</p></div>
<div class="note">{e(t['plans_note'])}</div>
{toggle}<div class="plans">{cards}</div></div></section>
<section><div class="wrap"><h2>{e(t['compare'])}</h2><div class="tbl"><table><thead><tr><th></th>{hdr}</tr></thead><tbody>{trs}</tbody></table></div></div></section>{script}"""
    return layout(lang, "plans", t["titles"]["plans"], body, t["plans_lead"])


def dl_button(lang, key, label):
    url = CONFIG["downloads"].get(key)
    t = T[lang]
    if url:
        return f'<a class="btn btn-primary" href="{e(url)}">{e(t["get"])}</a>'
    return f'<span class="btn btn-ghost" aria-disabled="true">{e(t["soon"])}</span>'


def build_download(lang):
    t = T[lang]
    reqs = "".join(f"<tr><th>{e(a)}</th><td>{e(b)}</td></tr>" for a, b in t["reqs"])
    body = f"""<section class="p-hero"><div class="wrap">
<div class="section-head"><h1>{e(t['dl_title'])}</h1><p class="lead">{e(t['dl_lead'])}</p></div>
<div class="grid3">
<div class="tile"><h3>Windows</h3><p>{e(t['win'])}</p><div class="cta">{dl_button(lang,'windows','Windows')}</div></div>
<div class="tile"><h3>macOS</h3><p>{e(t['mac'])}</p></div>
</div></div></section>
<section><div class="wrap"><h2>{e(t['req_title'])}</h2><div class="tbl"><table><tbody>{reqs}</tbody></table></div>
<p class="tiny" style="margin-top:14px">Draft Core {CONFIG['version']} · Draft Space</p></div></section>"""
    return layout(lang, "download", t["titles"]["download"], body, t["dl_lead"])


def build_support(lang):
    t = T[lang]
    tiles = "".join(f'<div class="tile"><h3>{e(a)}</h3><p>{e(b)}</p></div>' for a, b in t["help"])
    body = f"""<section class="p-hero"><div class="wrap"><div class="section-head"><h1>{e(t['support_title'])}</h1><p class="lead">{e(t['support_lead'])}</p></div>
<div class="grid3">{tiles}</div></div></section>
<section><div class="wrap"><div class="card"><h2>{e(t['contact_title'])}</h2><p class="muted">{e(t['contact_lead'])}</p>
<div class="cta"><a class="btn btn-primary" href="mailto:{CONFIG['contact']}">{CONFIG['contact']}</a></div></div></div></section>"""
    return layout(lang, "support", t["titles"]["support"], body, t["support_lead"])


def build_developers(lang):
    t = T[lang]
    tiles = "".join(f'<div class="tile"><h3>{e(a)}</h3><p>{e(b)}</p></div>' for a, b in t["dev_items"])
    code = html.escape('{\n  "id": "com.example.insights",\n  "name": "Project Insights",\n  "entry": "index.html",\n  "apps": ["effect", "motion"],\n  "permissions": ["project.read"]\n}')
    call = html.escape('qd_bridge_call(project, \'{"id":1,"method":"timeline.get"}\', "project.read");')
    body = f"""<section class="p-hero"><div class="wrap"><div class="section-head"><h1>{e(t['dev_title'])}</h1><p class="lead">{e(t['dev_lead'])}</p></div>
<div class="grid3">{tiles}</div></div></section>
<section><div class="wrap split"><div><h3>panel.json</h3><pre><code>{code}</code></pre></div><div><h3>C API</h3><pre><code>{call}</code></pre></div></div></section>"""
    return layout(lang, "developers", t["titles"]["developers"], body, t["dev_lead"])


def build_blog(lang):
    t = T[lang]
    items = "".join(f'<a class="tile" href="{page_path(lang, "blog-" + s)}"><div class="post-meta">{d}</div><h3>{e(ti)}</h3><p>{e(ex)}</p></a>'
                    for s, d, ti, ex, _ in t["posts"])
    body = f"""<section class="p-hero"><div class="wrap"><div class="section-head"><h1>{e(t['blog_title'])}</h1></div><div class="note">{e(t['blog_note'])}</div><div class="grid3">{items}</div></div></section>"""
    return layout(lang, "blog", t["titles"]["blog"], body)


def build_post(lang, post):
    s, d, ti, ex, points = post
    t = T[lang]
    lis = "".join(f"<li>{e(p)}</li>" for p in points)
    body = f"""<section class="p-hero"><div class="wrap prose"><a class="tiny" href="{page_path(lang,'blog')}">{e(t['back_blog'])}</a>
<div class="post-meta" style="margin-top:20px">{d}</div><h1 style="font-size:clamp(30px,4vw,46px)">{e(ti)}</h1><p class="lead">{e(ex)}</p><ul>{lis}</ul></div></section>"""
    return layout(lang, "blog-" + s, ti, body, ex)


def build_about(lang):
    t = T[lang]
    ps = "".join(f"<p>{e(p)}</p>" for p in t["about"])
    body = f'<section class="p-hero"><div class="wrap prose"><h1>{e(t["about_title"])}</h1>{ps}</div></section>'
    return layout(lang, "about", t["titles"]["about"], body)


def build_signin(lang):
    t = T[lang]
    body = f"""<section><div class="wrap"><div class="card auth">
<span class="brand-mark" style="margin-bottom:18px">Qz</span><h2 style="font-size:26px">{e(t['signin_title'])}</h2>
<form onsubmit="return false"><label for="em">{e(t['email'])}</label><input id="em" type="email" autocomplete="email" disabled>
<label for="pw">{e(t['password'])}</label><input id="pw" type="password" autocomplete="current-password" disabled>
<button class="btn btn-primary" style="width:100%;margin-top:22px" disabled>{e(t['continue'])}</button></form>
<div class="note">{e(t['signin_note'])}</div>
<p class="tiny" style="margin-top:18px">{e(t['no_account'])} <a href="mailto:{CONFIG['contact']}?subject=Qassimz%20ID" style="color:var(--accent-ink)">{e(t['waitlist'])}</a></p>
</div></div></section>"""
    return layout(lang, "signin", t["titles"]["signin"], body)


def build_account(lang):
    t = T[lang]
    rows = "".join(f"<tr><th>{e(a)}</th><td>{e(b)}</td></tr>" for a, b in t["account_items"])
    body = f"""<section class="p-hero"><div class="wrap"><h1>{e(t['account_title'])}</h1><div class="tbl" style="max-width:640px"><table><tbody>{rows}</tbody></table></div>
<div class="note" style="max-width:640px">{e(t['signin_note'])}</div></div></section>"""
    return layout(lang, "account", t["titles"]["account"], body)


def build_legal(lang, kind):
    t = T[lang]
    if kind == "licenses":
        inner = licenses_inner(lang)
        title = t["legal_licenses"]
    else:
        inner = "".join(f"<p>{e(p)}</p>" for p in t[kind])
        title = t["legal_privacy"] if kind == "privacy" else t["legal_terms"]
    body = f'<section class="p-hero"><div class="wrap prose"><h1>{e(title)}</h1><div class="note">{e(t["draft_note"])}</div>{inner}</div></section>'
    return layout(lang, kind, title, body)


FAVICON = """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64"><rect width="64" height="64" rx="14" fill="#ececf1"/><text x="32" y="42" font-family="monospace" font-weight="700" font-size="22" text-anchor="middle" fill="#0b0b0d">Qz</text></svg>"""

ROOT_INDEX = """<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><title>QASSIMZ</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<link rel="alternate" hreflang="ar" href="/ar/"><link rel="alternate" hreflang="en" href="/en/">
<script>var l=(navigator.languages&&navigator.languages[0]||navigator.language||'en').toLowerCase();location.replace(l.indexOf('ar')===0?'/ar/':'/en/');</script>
<meta http-equiv="refresh" content="2;url=/en/"></head><body style="background:#0b0b0d;color:#eee;font-family:sans-serif">
<p><a href="/ar/" style="color:#9fb4ff">العربية</a> · <a href="/en/" style="color:#9fb4ff">English</a></p></body></html>"""


def main():
    if DIST.exists():
        shutil.rmtree(DIST)
    (DIST / "assets").mkdir(parents=True)
    shutil.copy(ROOT / "src" / "site.css", DIST / "assets" / "site.css")
    shutil.copytree(ROOT / "src" / "fonts", DIST / "assets" / "fonts")
    (DIST / "assets" / "legal").mkdir()
    for f in sorted((ROOT / "src" / "legal").glob("*.txt")):
        shutil.copy(f, DIST / "assets" / "legal" / f.name)
    (DIST / "assets" / "favicon.svg").write_text(FAVICON)
    (DIST / "index.html").write_text(ROOT_INDEX)
    pages = []
    for lang in ("ar", "en"):
        d = DIST / lang
        d.mkdir()
        out = {
            "index": build_index(lang), "products": build_products(lang), "plans": build_plans(lang), "download": build_download(lang),
            "support": build_support(lang), "developers": build_developers(lang), "blog": build_blog(lang), "about": build_about(lang),
            "signin": build_signin(lang), "account": build_account(lang), "draft-space": build_hub(lang),
            "privacy": build_legal(lang, "privacy"), "terms": build_legal(lang, "terms"), "licenses": build_legal(lang, "licenses"),
        }
        for app in APPS:
            out[app[0]] = build_app(lang, app)
        for post in T[lang]["posts"]:
            out["blog-" + post[0]] = build_post(lang, post)
        for slug, content in out.items():
            (d / ("index.html" if slug == "index" else slug + ".html")).write_text(content, encoding="utf-8")
            pages.append(page_path(lang, slug))
    urls = "".join(f"<url><loc>{DOMAIN}{p}</loc></url>" for p in pages)
    (DIST / "sitemap.xml").write_text(f'<?xml version="1.0" encoding="UTF-8"?><urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">{urls}</urlset>')
    (DIST / "robots.txt").write_text(f"User-agent: *\nAllow: /\nSitemap: {DOMAIN}/sitemap.xml\n")
    (DIST / "404.html").write_text(ROOT_INDEX)
    print(f"built {len(pages)} pages into {DIST}")


if __name__ == "__main__":
    main()
