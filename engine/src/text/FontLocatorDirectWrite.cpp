// Draft Core engine (EffectDraft Space) - font lookup through DirectWrite (Windows 8.1+).
#include "FontLocator.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwrite_2.h>
#include <wrl/client.h>

#include <cwchar>

using Microsoft::WRL::ComPtr;

namespace qd::text::fonts_os {
namespace {

ComPtr<IDWriteFactory2> g_factory;
ComPtr<IDWriteFontCollection> g_fonts;
ComPtr<IDWriteFontFallback> g_fallback;

// Missing families resolve to the first of these that is installed (Segoe UI covers Arabic).
const wchar_t* const kDefaultFamilies[] = {L"Segoe UI", L"Tahoma", L"Arial"};

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string narrow(const wchar_t* w, size_t len) {
    if (len == 0) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w, int(len), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, int(len), s.data(), n, nullptr, nullptr);
    return s;
}

DWRITE_FONT_STYLE style(bool italic) { return italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL; }

// Local file path (UTF-8) of a font, or empty if it is not backed by a local file.
std::string pathOf(IDWriteFont* font) {
    ComPtr<IDWriteFontFace> face;
    if (FAILED(font->CreateFontFace(&face))) return {};
    UINT32 count = 0;
    if (FAILED(face->GetFiles(&count, nullptr)) || count == 0) return {};
    ComPtr<IDWriteFontFile> file;
    count = 1;
    if (FAILED(face->GetFiles(&count, &file))) return {};
    const void* key = nullptr;
    UINT32 keySize = 0;
    ComPtr<IDWriteFontFileLoader> loader;
    ComPtr<IDWriteLocalFontFileLoader> local;
    if (FAILED(file->GetReferenceKey(&key, &keySize)) || FAILED(file->GetLoader(&loader)) ||
        FAILED(loader.As(&local)))
        return {};
    UINT32 len = 0;
    if (FAILED(local->GetFilePathLengthFromKey(key, keySize, &len))) return {};
    std::wstring path(size_t(len) + 1, L'\0');
    if (FAILED(local->GetFilePathFromKey(key, keySize, path.data(), len + 1))) return {};
    return narrow(path.c_str(), len);
}

std::string matchInFamily(const wchar_t* family, int weight, bool italic) {
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (!g_fonts || FAILED(g_fonts->FindFamilyName(family, &index, &exists)) || !exists) return {};
    ComPtr<IDWriteFontFamily> fam;
    ComPtr<IDWriteFont> font;
    if (FAILED(g_fonts->GetFontFamily(index, &fam)) ||
        FAILED(fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT(weight), DWRITE_FONT_STRETCH_NORMAL, style(italic), &font)))
        return {};
    return pathOf(font.Get());
}

// Minimal text source for IDWriteFontFallback::MapCharacters: one character, left-to-right.
class OneCharSource final : public IDWriteTextAnalysisSource {
public:
    explicit OneCharSource(char32_t c) {
        if (c >= 0x10000) {
            c -= 0x10000;
            m_text[0] = wchar_t(0xD800 + (c >> 10));
            m_text[1] = wchar_t(0xDC00 + (c & 0x3FF));
            m_len = 2;
        } else {
            m_text[0] = wchar_t(c);
            m_len = 1;
        }
    }
    UINT32 length() const { return m_len; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextAnalysisSource)) {
            *out = static_cast<IDWriteTextAnalysisSource*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }   // stack object
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 pos, const WCHAR** text, UINT32* len) override {
        *text = pos < m_len ? m_text + pos : nullptr;
        *len = pos < m_len ? m_len - pos : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 pos, const WCHAR** text, UINT32* len) override {
        *text = pos > 0 && pos <= m_len ? m_text : nullptr;
        *len = pos > 0 && pos <= m_len ? pos : 0;
        return S_OK;
    }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override {
        return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
    }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32, UINT32* len, const WCHAR** locale) override {
        *locale = L"";
        *len = m_len;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32, UINT32* len, IDWriteNumberSubstitution** sub) override {
        *sub = nullptr;
        *len = m_len;
        return S_OK;
    }

private:
    wchar_t m_text[3] = {};
    UINT32 m_len = 0;
};

} // namespace

void init() {
    if (g_factory) return;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2),
                                   reinterpret_cast<IUnknown**>(g_factory.GetAddressOf()))))
        return;
    g_factory->GetSystemFontCollection(&g_fonts, FALSE);
    g_factory->GetSystemFontFallback(&g_fallback);
}

std::string match(const std::string& family, int weight, bool italic) {
    init();
    std::string path = matchInFamily(widen(family).c_str(), weight, italic);
    for (const wchar_t* def : kDefaultFamilies) {
        if (!path.empty()) break;
        path = matchInFamily(def, weight, italic);
    }
    return path;
}

std::vector<std::string> families() {
    init();
    std::vector<std::string> out;
    if (!g_fonts) return out;
    const UINT32 n = g_fonts->GetFontFamilyCount();
    for (UINT32 i = 0; i < n; ++i) {
        ComPtr<IDWriteFontFamily> fam;
        ComPtr<IDWriteLocalizedStrings> names;
        if (FAILED(g_fonts->GetFontFamily(i, &fam)) || FAILED(fam->GetFamilyNames(&names))) continue;
        UINT32 idx = 0;
        BOOL found = FALSE;
        if (FAILED(names->FindLocaleName(L"en-us", &idx, &found)) || !found) idx = 0;
        UINT32 len = 0;
        if (FAILED(names->GetStringLength(idx, &len))) continue;
        std::wstring w(size_t(len) + 1, L'\0');
        if (FAILED(names->GetString(idx, w.data(), len + 1))) continue;
        out.push_back(narrow(w.c_str(), len));
    }
    return out;
}

std::string fallback(char32_t c, int weight, bool italic) {
    init();
    if (!g_fallback) return {};
    OneCharSource src(c);
    UINT32 mapped = 0;
    FLOAT scale = 1;
    ComPtr<IDWriteFont> font;
    HRESULT hr = g_fallback->MapCharacters(&src, 0, src.length(), g_fonts.Get(), L"Segoe UI", DWRITE_FONT_WEIGHT(weight),
                                           style(italic), DWRITE_FONT_STRETCH_NORMAL, &mapped, &font, &scale);
    if (FAILED(hr) || !font || mapped == 0) return {};
    return pathOf(font.Get());
}

} // namespace qd::text::fonts_os
