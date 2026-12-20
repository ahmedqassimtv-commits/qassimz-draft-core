// Draft Core engine (EffectDraft Space) - font lookup through fontconfig (Linux, macOS).
#include "FontLocator.h"

#include <fontconfig/fontconfig.h>

namespace qd::text::fonts_os {

void init() { FcInit(); }

std::string match(const std::string& family, int weight, bool italic) {
    FcPattern* pat = FcPatternCreate();
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
    FcPatternAddInteger(pat, FC_WEIGHT, FcWeightFromOpenType(weight));
    FcPatternAddInteger(pat, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern* m = FcFontMatch(nullptr, pat, &res);
    std::string path;
    FcChar8* file = nullptr;
    if (m && FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch) path = reinterpret_cast<char*>(file);
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(pat);
    return path;
}

std::vector<std::string> families() {
    std::vector<std::string> out;
    FcPattern* pat = FcPatternCreate();
    FcObjectSet* os = FcObjectSetBuild(FC_FAMILY, nullptr);
    FcFontSet* fs = FcFontList(nullptr, pat, os);
    for (int i = 0; fs && i < fs->nfont; ++i) {
        FcChar8* fam = nullptr;
        if (FcPatternGetString(fs->fonts[i], FC_FAMILY, 0, &fam) == FcResultMatch) out.emplace_back(reinterpret_cast<char*>(fam));
    }
    if (fs) FcFontSetDestroy(fs);
    FcObjectSetDestroy(os);
    FcPatternDestroy(pat);
    return out;
}

std::string fallback(char32_t c, int weight, bool italic) {
    FcPattern* pat = FcPatternCreate();
    FcCharSet* cs = FcCharSetCreate();
    FcCharSetAddChar(cs, FcChar32(c));
    FcPatternAddCharSet(pat, FC_CHARSET, cs);
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8*>("Noto Sans"));
    FcPatternAddInteger(pat, FC_WEIGHT, FcWeightFromOpenType(weight));
    FcPatternAddInteger(pat, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    std::string path;
    if (FcFontSet* set = FcFontSort(nullptr, pat, FcTrue, nullptr, &res)) {
        for (int i = 0; i < set->nfont && path.empty(); ++i) {
            FcCharSet* fcs = nullptr;
            FcChar8* file = nullptr;
            if (FcPatternGetCharSet(set->fonts[i], FC_CHARSET, 0, &fcs) == FcResultMatch && FcCharSetHasChar(fcs, FcChar32(c)) &&
                FcPatternGetString(set->fonts[i], FC_FILE, 0, &file) == FcResultMatch)
                path = reinterpret_cast<char*>(file);
        }
        FcFontSetDestroy(set);
    }
    FcCharSetDestroy(cs);
    FcPatternDestroy(pat);
    return path;
}

} // namespace qd::text::fonts_os
