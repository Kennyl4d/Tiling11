#include "common.h"

namespace {

int g_lang = 0;  // index into kLangCodes, 0 = English

// Maps a BCP-47 name such as "it-IT", "pt-PT" or "zh-Hant-TW" to a supported language.
// Unsupported languages fall back to English. Same rules as Strings.cs in the settings app.
int LanguageIndex(std::wstring name) {
    name = ToLower(name);
    for (wchar_t& c : name) {
        if (c == L'_') c = L'-';
    }
    auto starts = [&](const wchar_t* prefix) {
        size_t n = wcslen(prefix);
        return name.compare(0, n, prefix) == 0 && (name.size() == n || name[n] == L'-');
    };
    auto find = [](const wchar_t* code) {
        for (int i = 0; i < kLangCount; ++i) {
            if (wcscmp(kLangCodes[i], code) == 0) return i;
        }
        return 0;
    };
    if (starts(L"zh")) {
        bool traditional = name.find(L"hant") != std::wstring::npos || name.find(L"-tw") != std::wstring::npos ||
                           name.find(L"-hk") != std::wstring::npos || name.find(L"-mo") != std::wstring::npos;
        return find(traditional ? L"zh_TW" : L"zh_CN");
    }
    if (starts(L"pt")) return find(L"pt_BR");
    static const wchar_t* const simple[] = {L"it", L"cs", L"de", L"es", L"fr", L"ja", L"ko", L"pl", L"ru", L"tr"};
    for (const wchar_t* code : simple) {
        if (starts(code)) return find(code);
    }
    return 0;
}

}  // namespace

void InitLanguage() {
    ULONG count = 0, size = 0;
    std::wstring first;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &size) && size > 0) {
        std::vector<wchar_t> buf(size);
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, buf.data(), &size) && count > 0) {
            first = buf.data();
        }
    }
    if (first.empty()) {
        wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
        if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0)) {
            first = name;
        }
    }
    g_lang = LanguageIndex(first);
}

const wchar_t* Tr(StringId id) { return kStrings[g_lang][id]; }

std::wstring TrFormat(StringId id, const std::wstring& arg0) {
    std::wstring s = Tr(id);
    size_t pos = s.find(L"{0}");
    if (pos != std::wstring::npos) s.replace(pos, 3, arg0);
    return s;
}
