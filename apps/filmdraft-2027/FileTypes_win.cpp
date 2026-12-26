#include "FileTypes_win.h"

#include <windows.h>
#include <shlobj.h>

#include <array>
#include <string>

namespace fd {
namespace {
struct Type {
    const wchar_t *extension, *id, *name;
    int icon;     // of FilmDraftPro2027.rc.in
    bool opens;   // a double click opens it
};
// The names and ids are the installer's (installer/QassimzDraft.iss).
constexpr std::array<Type, 7> kTypes{{{L".fdproj", L"Project", L"FilmDraft Pro Project", 201, true},
                                      {L".fdkeys", L"Keys", L"FilmDraft Pro Keyboard Shortcuts", 202, false},
                                      {L".fdpreset", L"ExportPreset", L"FilmDraft Pro Export Preset", 203, false},
                                      {L".fdfx", L"EffectsPack", L"FilmDraft Pro Effects Pack", 204, false},
                                      {L".fdfxp", L"EffectPreset", L"FilmDraft Pro Effect Preset", 205, false},
                                      {L".fdlook", L"Look", L"FilmDraft Pro Colour Look", 206, false},
                                      {L".fdgt", L"GraphicsTemplate", L"FilmDraft Pro Graphics Template", 207, false}}};
const std::wstring kFamily = L"EffectDraft.FilmDraftPro.", kClasses = L"Software\\Classes\\";

std::wstring value(HKEY root, const std::wstring& key) {
    std::array<wchar_t, 1024> text{};
    DWORD bytes = DWORD(sizeof(wchar_t) * text.size());
    return RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, text.data(), &bytes) == ERROR_SUCCESS ? std::wstring(text.data()) : std::wstring();
}
// true: it was not so before
bool put(const std::wstring& key, const std::wstring& text) {
    if (value(HKEY_CURRENT_USER, key) == text) return false;
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, REG_SZ, text.c_str(), DWORD((text.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
}  // namespace

void showFileTypesInExplorer() {
    std::array<wchar_t, 32768> path{};
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    if (length == 0 || length >= path.size()) return;
    const std::wstring program(path.data(), length);
    bool changed = false;
    for (const Type& t : kTypes) {
        const std::wstring id = kFamily + t.id;
        if (!value(HKEY_LOCAL_MACHINE, kClasses + id).empty()) continue;  // installed: the installer keeps it
        const std::wstring taken = value(HKEY_CURRENT_USER, kClasses + t.extension);
        if (!taken.empty() && taken != id) continue;  // the person, or another program, chose something else
        changed |= put(kClasses + id, t.name);
        changed |= put(kClasses + id + L"\\DefaultIcon", L"\"" + program + L"\",-" + std::to_wstring(t.icon));
        if (t.opens) changed |= put(kClasses + id + L"\\shell\\open\\command", L"\"" + program + L"\" \"%1\"");
        changed |= put(kClasses + t.extension, id);
    }
    if (changed) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
}  // namespace fd
