// FilmDraft Pro 2027 - Arabic interface strings (boards RTL-Home, RTL-Main, RTL-Rules).
//
// Every pair here is read off the mirrored board: the English the left-to-right board draws at a place, and the
// Arabic the right-to-left board draws in the same place. Nothing is invented - a string the Arabic boards do not
// show has no entry, and it is drawn as it is, because the wording of it is the owner's decision and not ours.
// Media names, project names, file paths, numbers and effect names from third-party packs stay as written, which is
// what having no entry gives them.
#include <string>
#include <string_view>

#include "Editor.h"

namespace fd {

namespace {
struct Pair {
    std::string_view en, ar;
};
// Read off boards RTL-Home and RTL-Main, pair by pair.
// The owner's glossary (approved 20 December, page 1 of the string list): one Arabic word per concept, and every
// other entry follows these. A term corrected here is corrected everywhere it is used, because the table is the only
// place a word is decided.
constexpr Pair kGlossary[] = {
    {"Bin", "سلة"},
    {"Track", "مسار"},
    {"Marker", "علامة"},
    {"Keyframe", "إطار مفتاحي"},
    {"Timeline", "الخط الزمني"},
    {"Playhead", "مؤشر التشغيل"},
    {"Source Monitor", "شاشة المصدر"},
    {"Program Monitor", "شاشة البرنامج"},
    {"Reference Monitor", "الشاشة المرجعية"},
    {"Panel", "لوحة"},
    {"Workspace", "مساحة عمل"},
    {"Proxy", "نسخة وكيلة"},
    {"Cache", "ذاكرة مؤقتة"},
    {"Render", "تصيير"},
    {"Project", "مشروع"},
    {"Media", "وسائط"},
    {"Frame", "إطار"},
    {"Caption", "ترجمة"},
    {"Title", "عنوان"},
    {"Graphic", "رسم"},
    {"Transition", "انتقال"},
    {"Effect", "مؤثر"},
    {"Trim", "تشذيب"},
    {"Ripple", "إزاحة"},
    {"Roll", "تدوير"},
    {"Slip", "انزلاق"},
    {"Slide", "إزاحة أفقية"},
    {"Nest", "تضمين"},
    {"Subclip", "مقطع فرعي"},
    {"Multicam", "متعدد الكاميرات"},
    {"Adjustment Layer", "طبقة ضبط"},
    {"Scope", "مقياس"},
    {"Preset", "إعداد مسبق"},
    {"Matte", "قناع"},
    {"Mask", "قناع"},
    {"Gain", "كسب"},
    {"Loudness", "جهارة"},
    {"Bitrate", "معدل البت"},
};

constexpr Pair kStrings[] = {
    {"Anchor", "نقطة الارتكاز"},
    {"Audio", "الصوت"},
    {"Audio Clip Mixer", "خلاط صوت المقاطع"},
    {"Auto Reframe", "إعادة التأطير التلقائي"},
    {"Blend mode", "وضع الدمج"},
    {"Captions and Graphics", "الترجمة والرسومات"},
    {"Clean up dialogue right in the Properties panel, on this computer.", "نظّف الحوار من لوحة الخصائص مباشرة، على هذا الكمبيوتر."},
    {"Clip", "مقطع"},
    {"Color", "الألوان"},
    {"Crop", "قص"},
    {"Cut your video by editing its transcript.", "اقطع الفيديو بتحرير نصّه المفرّغ."},
    {"Edit", "تحرير"},
    {"Editing", "المونتاج"},
    {"Effect Controls", "التحكم بالمؤثرات"},
    {"Effects", "المؤثرات"},
    {"Ellipse", "بيضاوي"},
    {"Enhance Speech", "تحسين الكلام"},
    {"Essential Graphics", "الرسومات الأساسية"},
    {"Export", "تصدير"},
    {"File", "ملف"},
    {"Fit", "ملاءمة"},
    {"Full", "كاملة"},
    {"Graphics and Titles", "الرسومات والعناوين"},
    {"Help", "مساعدة"},
    {"History", "السجل"},
    {"Home", "الرئيسية"},
    {"Import", "استيراد"},
    {"Last opened", "آخر فتح"},
    {"Learn", "تعلّم"},
    {"Licence · perpetual", "الترخيص · دائم"},
    {"Lumetri Color", "ألوان Lumetri"},
    {"Make 9:16 and 1:1 versions that follow the subject.", "أنشئ نسخًا بنسبة 9:16 و1:1 تتبع الشخص."},
    {"Markers", "العلامات"},
    {"Masking", "الأقنعة"},
    {"Media Browser", "متصفح الوسائط"},
    {"Metadata", "البيانات الوصفية"},
    {"Name", "الاسم"},
    {"New in 2027", "الجديد في 2027"},
    {"New project", "مشروع جديد"},
    {"Normal", "عادي"},
    {"Object mask", "قناع العناصر"},
    {"Opacity", "العتامة"},
    {"Open more audio controls", "المزيد من عناصر التحكم بالصوت"},
    {"Open project", "فتح مشروع"},
    {"Pen", "قلم"},
    {"Pick up where you left off, or start something new.", "تابع من حيث توقفت، أو ابدأ شيئًا جديدًا."},
    {"Position", "الموضع"},
    {"Program: Episode 3 · Main", "البرنامج: Episode 3 · Main"},
    {"Project: Aswan Diaries", "المشروع: Aswan Diaries"},
    {"Projects", "المشاريع"},
    {"Properties", "الخصائص"},
    {"Recent", "الأحدث"},
    {"Rotation", "الدوران"},
    {"Saved", "محفوظ"},
    // Approved by the owner, 20 December 2026, in the board's register (standard Arabic with a light touch). The
    // strings that had no Arabic on the boards are here; nothing else is invented.
    {"No projects yet: start with New project, or open one.",
     "لا توجد مشاريع بعد — ابدأ بمشروع جديد، أو افتح مشروعًا موجودًا."},
    {"Missing", "مفقود"},
    {"Not saved", "غير محفوظ"},
    {"(no clips)", "(لا توجد مقاطع)"},
    {"(no sequences)", "(لا توجد تسلسلات)"},
    {"Double-click a clip in Project to open it here", "انقر مرتين على مقطع في المشروع ليفتح هنا"},
    {"Select a clip in the Timeline to see its properties", "اختر مقطعًا من الخط الزمني لعرض خصائصه"},
    {"Select a clip in the Timeline to see its effects", "اختر مقطعًا من الخط الزمني لعرض مؤثراته"},
    // The board writes these prefixes on the mirrored panels ("المصدر: Felucca_Wide.mov", "البرنامج: Episode 3").
    {"Source: ", "المصدر: "},
    {"Program: ", "البرنامج: "},
    {"Project: ", "المشروع: "},
    {"Timeline: ", "الخط الزمني: "},
    {"Reference: ", "المرجع: "},
    {"Reference Monitor", "الشاشة المرجعية"},
    {"This panel is coming next", "هذه اللوحة قادمة لاحقًا"},
    {"No media in this folder", "لا توجد وسائط في هذا المجلد"},
    {"No results for ", "لا توجد نتائج لـ "},
    {"Check the spelling, or search all bins.", "تحقق من التهجئة، أو ابحث في كل السلال."},
    {"Search all bins", "ابحث في كل السلال"},
    {"Media Offline", "الوسائط غير متاحة"},
    {"Import media to start", "استورد وسائط للبدء"},
    {"Drag files here, or use File › Import. Proxies and transcripts are made in the background.",
     "اسحب الملفات هنا، أو استخدم ملف › استيراد. تُنشأ النسخ الوكيلة والنصوص في الخلفية."},
    {"Drop media here to create a sequence", "أفلت الوسائط هنا لإنشاء تسلسل"},
    {"Scale", "الحجم"},
    {"Search", "بحث"},
    {"Search projects", "البحث في المشاريع"},
    {"Select a person or object with one click and track it through the shot.", "حدّد شخصًا أو عنصرًا بنقرة واحدة وتتبّعه طوال اللقطة."},
    {"Select object", "تحديد عنصر"},
    {"Sequence", "تسلسل"},
    {"Shared with you", "تمت مشاركتها معك"},
    {"Size", "الحجم"},
    {"Source: Felucca_Wide.mov", "المصدر: Felucca_Wide.mov"},
    {"Text-based editing", "المونتاج بالنص"},
    {"Time Remapping", "إعادة التوقيت"},
    {"Transform", "التحويل"},
    {"Updates until December 2027 · 2 of 3 devices", "تحديثات حتى ديسمبر 2027 · جهازان من 3"},
    {"View", "عرض"},
    {"Volume", "مستوى الصوت"},
    {"Welcome back", "مرحبًا بعودتك"},
    {"Window", "نافذة"},
    {"Yesterday", "أمس"},
    {"Batch Capture…", "التقاط دفعي…"},
    {"Capture…", "التقاط…"},
    {"Close", "إغلاق"},
    {"Close All Projects", "إغلاق كل المشاريع"},
    {"Close Project", "إغلاق المشروع"},
    {"Exit", "خروج"},
    {"FILE", "ملف"},
    {"Get Properties for", "إحضار الخصائص لـ"},
    {"Import Recent File", "استيراد ملف حديث"},
    {"Import from Media Browser", "استيراد من متصفح الوسائط"},
    {"Import…", "استيراد…"},
    {"Link Media…", "ربط الوسائط…"},
    {"Make Offline…", "جعلها غير متاحة…"},
    {"New", "جديد"},
    {"Open Project…", "فتح مشروع…"},
    {"Open Recent", "فتح الأحدث"},
    {"Project Manager…", "مدير المشاريع…"},
    {"Project Settings", "إعدادات المشروع"},
    {"Refresh All Projects", "تحديث كل المشاريع"},
    {"Revert", "استرجاع"},
    {"Save", "حفظ"},
    {"Save All", "حفظ الكل"},
    {"Save As…", "حفظ باسم…"},
    {"Save a Copy…", "حفظ نسخة…"},
    {"Clear", "مسح"},
    {"Copy", "نسخ"},
    {"Cut", "قص"},
    {"Delete", "حذف"},
    {"Deselect All", "إلغاء تحديد الكل"},
    {"Duplicate", "تكرار"},
    {"EDIT", "تحرير"},
    {"Edit Original", "تحرير الأصل"},
    {"Find Faces", "إيجاد الوجوه"},
    {"Find…", "بحث…"},
    {"Keyboard Shortcuts…", "اختصارات لوحة المفاتيح…"},
    {"Label", "تسمية"},
    {"Paste", "لصق"},
    {"Paste Attributes…", "لصق الخصائص…"},
    {"Paste Insert", "لصق وإدراج"},
    {"Preferences", "التفضيلات"},
    {"Redo", "إعادة"},
    {"Remove Attributes…", "إزالة الخصائص…"},
    {"Ripple Delete", "حذف مع الإزاحة"},
    {"Select All", "تحديد الكل"},
    {"Undo", "تراجع"},
    {"Analyze Content…", "تحليل المحتوى…"},
    {"Audio Options", "خيارات الصوت"},
    {"CLIP", "مقطع"},
    {"Create Multi-Camera Source Sequence…", "إنشاء تسلسل مصدر متعدد الكاميرات…"},
    {"Edit Subclip…", "تحرير مقطع فرعي…"},
    {"Enable", "تمكين"},
    {"Group", "تجميع"},
    {"Insert", "إدراج"},
    {"Make Subclip…", "إنشاء مقطع فرعي…"},
    {"Merge Clips…", "دمج المقاطع…"},
    {"Multi-Camera", "متعدد الكاميرات"},
    {"Nest…", "تضمين…"},
    {"Overwrite", "استبدال"},
    {"Rename…", "إعادة تسمية…"},
    {"Replace With Clip", "استبدال بمقطع"},
    {"Scene Edit Detection…", "كشف قطع المشاهد…"},
    {"Speed/Duration…", "السرعة/المدة…"},
    {"Synchronize…", "مزامنة…"},
    {"Ungroup", "فك التجميع"},
    {"Unlink", "فك الربط"},
    {"Video Options", "خيارات الفيديو"},
};

// What a board shows with a changing part in it: "Project: <name>" keeps its name in Latin, and only the label
// before it is Arabic, exactly as the board draws it.
struct Prefix {
    std::string_view en, ar;
};
constexpr Prefix kPrefixes[] = {
    {"Today, ", "اليوم، "},
    {"Project: ", "المشروع: "},
    {"Program: ", "البرنامج: "},
    {"Source: ", "المصدر: "},
};
}  // namespace

// The Arabic for an English string the boards translate, or the string itself when they do not. A label the board
// shows with a changing part in it ("Project: <name>") keeps the name in Latin and translates only the label, which
// is how the board draws it; that case returns a joined string, so the result is a std::string either way.
std::string arabicShown(std::string_view en) {
    // The glossary is looked up first: it is the word the owner settled for the concept, so it wins over any other
    // entry that happens to spell the same English word.
    for (const auto& p : kGlossary)
        if (p.en == en) return std::string(p.ar);
    for (const auto& p : kStrings)
        if (p.en == en) return std::string(p.ar);
    for (const auto& p : kPrefixes)
        if (en.size() > p.en.size() && en.substr(0, p.en.size()) == p.en)
            return std::string(p.ar) + std::string(en.substr(p.en.size()));
    return std::string(en);
}

// True when a string needs the Arabic font: it holds a letter the Arabic script uses. Numbers, file paths and media
// names are Latin and keep the interface font, which is the board's own rule.
bool hasArabic(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        unsigned cp = 0;
        int n = 0;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 3; }
        else { ++i; continue; }
        if (i + std::size_t(n) >= s.size()) break;
        for (int k = 1; k <= n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + std::size_t(k)]) & 0x3F);
        i += std::size_t(n) + 1;
        if ((cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) || (cp >= 0xFB50 && cp <= 0xFDFF) ||
            (cp >= 0xFE70 && cp <= 0xFEFF))
            return true;
    }
    return false;
}

}  // namespace fd
