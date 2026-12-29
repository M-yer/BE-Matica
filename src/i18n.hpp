#pragma once
// Language setting and UI translations for English, Spanish, Portuguese and Simplified Chinese, with English as fallback.
// Pure C++ (no Android/launcher headers) so host unit tests can verify every lookup, fallback and locale mapping.

#include <span>
#include <string>
#include <string_view>

namespace bematica::i18n {

enum class Lang { English = 0, Spanish = 1, Portuguese = 2, Chinese = 3 };

struct Entry {
  const char *en;
  const char *es;
  const char *pt;
  const char *zh;
};

// Normalizes a persisted/UI language setting ("auto", "en", "es", "pt", "zh", or locale/name variants).
// Unknown values normalize to "auto".
std::string normalizeSetting(std::string_view value);

// Maps a system locale string (e.g. "es_MX", "pt-BR", "zh_CN", "zh-Hans", "en_US", "fr") to a supported language,
// falling back to English for anything else.
Lang langForLocale(std::string_view locale);

// Resolves a setting ("auto" / "en" / "es" / "pt" / "zh" / unknown) with the device locale, falling back to English.
Lang resolve(std::string_view setting, std::string_view deviceLocale);

// Active process-wide language (thread-safe). Defaults to English.
void setLang(Lang lang);
Lang currentLang();

// Looks up `key` (the English text) in `lang`. Missing entries or empty translations fall back to English (`en` or `key`).
const char *tr(const char *key, Lang lang);
const char *tr(const char *key);

// Formats a translated template containing `{0}` and optional `{1}` placeholders.
std::string fmt(const char *key, std::string_view a0, std::string_view a1 = {}, Lang lang = currentLang());

// Exposed for host tests to verify table integrity (no missing/empty entries, valid UTF-8, English fallback).
std::span<const Entry> entries();

}  // namespace bematica::i18n
