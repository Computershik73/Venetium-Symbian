// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_strings.h"

#include <string.h>

#include <algorithm>
#include <string_view>
#include <unordered_map>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/no_destructor.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "venetium_symbian/shell/vs_store.h"

namespace venetium {

namespace {

#include "venetium_symbian/shell/vs_l10n.inc"

struct Language {
  const char* code;
  const char* name;
  const char* tag;  // the pages' (Accept-Language)
};

constexpr Language kLanguages[] = {
    {"en", "English", "en-US"},
    {"ru", "Русский", "ru-RU"},
    {"uk", "Українська", "uk-UA"},
    {"be", "Беларуская", "be-BY"},
    {"kk", "Қазақ тілі", "kk-KZ"},
    {"uz", "Oʻzbekcha", "uz-UZ"},
    {"de", "Deutsch", "de-DE"},
    {"fr", "Français", "fr-FR"},
    {"es", "Español", "es-ES"},
    {"it", "Italiano", "it-IT"},
    {"pt", "Português", "pt-BR"},
    {"pl", "Polski", "pl-PL"},
    {"cs", "Čeština", "cs-CZ"},
    {"ro", "Română", "ro-RO"},
    {"hu", "Magyar", "hu-HU"},
    {"bg", "Български", "bg-BG"},
    {"el", "Ελληνικά", "el-GR"},
    {"tr", "Türkçe", "tr-TR"},
    {"nl", "Nederlands", "nl-NL"},
    {"vi", "Tiếng Việt", "vi-VN"},
    {"id", "Bahasa Indonesia", "id-ID"},
    {"th", "ไทย", "th-TH"},
    {"hi", "हिन्दी", "hi-IN"},
    {"zh-Hans", "简体中文", "zh-CN"},
    {"zh-Hant", "繁體中文", "zh-TW"},
    {"ja", "日本語", "ja-JP"},
    {"ko", "한국어", "ko-KR"},
    {"ar", "العربية", "ar"},
    {"fa", "فارسی", "fa-IR"},
    {"he", "עברית", "he-IL"},
};

const Language* LanguageFor(std::string_view code) {
  for (const Language& language : kLanguages) {
    if (base::EqualsCaseInsensitiveASCII(language.code, code)) {
      return &language;
    }
  }
  return nullptr;
}

// The interface's words as they are now.
struct Current {
  std::string code;
  // English to the language's own.
  std::unordered_map<std::string_view, std::string_view> words;
};

base::Lock& GetLock() {
  static base::NoDestructor<base::Lock> lock;
  return *lock;
}

Current& Now() {
  GetLock().AssertAcquired();
  static base::NoDestructor<Current> current;
  if (current->code.empty()) {
    const std::string chosen = Store::Get().language();
    current->code = LanguageFor(chosen) ? LanguageFor(chosen)->code : SystemLanguage();
    current->words.clear();
    for (const Words& words : kWords) {
      if (current->code != words.code || current->code == "en") {
        continue;
      }
      const char* key = kKeys;
      const char* word = words.words;
      for (int i = 0; i < kWordCount; ++i) {
        const std::string_view k(key), w(word);
        current->words[k] = w;
        UNSAFE_TODO(key += k.size() + 1);
        UNSAFE_TODO(word += w.size() + 1);
      }
    }
  }
  return *current;
}

template <class String>
String With(String text, const String& value, std::initializer_list<const char*> marks) {
  for (const char* mark : marks) {
    const String wide(mark, UNSAFE_TODO(mark + strlen(mark)));
    const size_t at = text.find(wide);
    if (at != String::npos) {
      text.replace(at, wide.size(), value);
      break;
    }
  }
  return text;
}

}  // namespace

std::string Localized(const char* text) {
  base::AutoLock hold(GetLock());
  const auto& words = Now().words;
  const auto it = words.find(text);
  return std::string(it == words.end() ? std::string_view(text) : it->second);
}

std::u16string L(const char* text) {
  return base::UTF8ToUTF16(Localized(text));
}

std::string Localized(const char* text, const std::string& value) {
  return With(Localized(text), value, {"%@", "%d", "%lu"});
}

std::u16string L(const char* text, const std::u16string& value) {
  return With(L(text), value, {"%@", "%d", "%lu"});
}

std::vector<std::pair<std::string, std::string>> Languages() {
  std::vector<std::pair<std::string, std::string>> all;
  for (const Language& language : kLanguages) {
    all.emplace_back(language.code, language.name);
  }
  return all;
}

std::string LanguageName(const std::string& code) {
  const Language* language = LanguageFor(code);
  return language ? language->name : code;
}

std::string ChosenLanguage() {
  return Store::Get().language();
}

void SetChosenLanguage(const std::string& code) {
  Store::Get().set_language(code);
  base::AutoLock hold(GetLock());
  Now().code.clear();
}

// The program tells it at the start (--vs-language=ru).
std::string SystemLanguage() {
  const std::string told = base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII("vs-language");
  if (const Language* language = LanguageFor(told)) {
    return language->code;
  }
  if (told.starts_with("zh")) {
    return "zh-Hans";
  }
  const Language* language = LanguageFor(told.substr(0, told.find('-')));
  return language ? language->code : "en";
}

std::string CurrentLanguage() {
  base::AutoLock hold(GetLock());
  return Now().code;
}

bool IsRightToLeft() {
  const std::string code = CurrentLanguage();
  return code == "ar" || code == "fa" || code == "he";
}

std::string AcceptLanguages() {
  std::vector<std::string> tags;
  auto add = [&tags](const std::string& tag) {
    for (const std::string& each : {tag, tag.substr(0, tag.find('-'))}) {
      if (!each.empty() && std::ranges::find(tags, each) == tags.end()) {
        tags.push_back(each);
      }
    }
  };
  add(LanguageFor(CurrentLanguage())->tag);
  add(LanguageFor(SystemLanguage())->tag);
  add("en-US");
  return base::JoinString(tags, ",");
}

}  // namespace venetium
