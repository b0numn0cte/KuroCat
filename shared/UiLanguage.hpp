// UiLanguage.hpp — UI language shared by the Windows & Linux ports and the shared skin parsers.
//
// The interface is always Russian. Call sites still pass three variants (Chinese, English, Russian)
// and every helper returns the Russian one, so no screen, message or error text can appear in
// another language. The macOS port follows the same rule (AppLanguage / L() in Sources/CatPhysics.swift).
//
// Each port stores its former user choice in its own settings; the value is ignored and pinned to
// Russian, and it is mirrored into currentLanguage() so header-only code (SkinSpec.hpp,
// KeyboardSkinSpec.hpp, SkinLibrary.hpp) resolves its messages the same way without app state.
#pragma once

namespace kuro_i18n {

enum : int { LANG_ZH = 0, LANG_EN = 1, LANG_RU = 2, LANG_COUNT = 3 };

/// Any stored or passed value maps to Russian.
inline int clampLanguage(int) { return LANG_RU; }

/// The language header-only code should use. Always Russian.
inline int& currentLanguage() {
    static int lang = LANG_RU;
    return lang;
}

/// Always returns the Russian variant; `zh` and `en` are kept only so existing call sites compile.
template <typename CharT>
inline const CharT* pick(int, const CharT*, const CharT*, const CharT* ru) {
    return ru;
}

/// Same as pick(currentLanguage(), ...).
template <typename CharT>
inline const CharT* tr(const CharT* zh, const CharT* en, const CharT* ru) {
    return pick(currentLanguage(), zh, en, ru);
}

} // namespace kuro_i18n
