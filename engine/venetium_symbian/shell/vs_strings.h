// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The interface in the user's language: the phone's, if Venetium has it, or the
// one chosen in the settings. In the code its words are English; the others are
// in vs_l10n.inc (tools/make-l10n.py). Any thread.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_STRINGS_H_
#define VENETIUM_SYMBIAN_SHELL_VS_STRINGS_H_

#include <string>
#include <utility>
#include <vector>

namespace venetium {

// |text| (English, UTF-8) in the interface's language.
std::string Localized(const char* text);
std::u16string L(const char* text);
// With |value| for its %@ (or %d, %lu).
std::string Localized(const char* text, const std::string& value);
std::u16string L(const char* text, const std::u16string& value);

// Each {code, its name in itself}.
std::vector<std::pair<std::string, std::string>> Languages();
std::string LanguageName(const std::string& code);
// "" for the phone's.
std::string ChosenLanguage();
void SetChosenLanguage(const std::string& code);
std::string SystemLanguage();
std::string CurrentLanguage();
bool IsRightToLeft();

// For pages: the interface's, the phone's, then English ("ru-RU,ru,en-US,en").
std::string AcceptLanguages();

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_STRINGS_H_
