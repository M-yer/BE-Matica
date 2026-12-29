// Host-side tests for language resolution, translations (EN/ES/PT/ZH) and English fallback.
#include "i18n.hpp"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using namespace bematica::i18n;

namespace {

int failures = 0;
#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
      ++failures;                                                      \
    }                                                                  \
  } while (0)

bool validUtf8(const char *s) {
  if (!s) return false;
  const auto *p = reinterpret_cast<const unsigned char *>(s);
  while (*p) {
    if (*p < 0x80) {
      ++p;
    } else if ((*p & 0xE0) == 0xC0) {
      if ((p[1] & 0xC0) != 0x80) return false;
      p += 2;
    } else if ((*p & 0xF0) == 0xE0) {
      if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80) return false;
      p += 3;
    } else if ((*p & 0xF8) == 0xF0) {
      if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) return false;
      p += 4;
    } else {
      return false;
    }
  }
  return true;
}

}  // namespace

int main() {
  // Every translation table row must have unique English keys, non-empty strings, and valid UTF-8 in all 4 languages.
  std::set<std::string> seen;
  CHECK(!entries().empty());
  for (const Entry &e : entries()) {
    CHECK(e.en && e.en[0] != '\0' && validUtf8(e.en));
    CHECK(e.es && e.es[0] != '\0' && validUtf8(e.es));
    CHECK(e.pt && e.pt[0] != '\0' && validUtf8(e.pt));
    CHECK(e.zh && e.zh[0] != '\0' && validUtf8(e.zh));
    CHECK(seen.insert(e.en).second);
  }

  // Locale mapping with English fallback.
  CHECK(langForLocale("en") == Lang::English);
  CHECK(langForLocale("en_US") == Lang::English);
  CHECK(langForLocale("es") == Lang::Spanish);
  CHECK(langForLocale("ES_MX") == Lang::Spanish);
  CHECK(langForLocale("pt-BR") == Lang::Portuguese);
  CHECK(langForLocale("pt_PT") == Lang::Portuguese);
  CHECK(langForLocale("zh") == Lang::Chinese);
  CHECK(langForLocale("zh_CN") == Lang::Chinese);
  CHECK(langForLocale("zh-Hans") == Lang::Chinese);
  CHECK(langForLocale("ZH-SG") == Lang::Chinese);
  CHECK(langForLocale("fr_FR") == Lang::English);
  CHECK(langForLocale("ja_JP") == Lang::English);
  CHECK(langForLocale("") == Lang::English);

  // Setting normalization.
  CHECK(normalizeSetting("auto") == "auto");
  CHECK(normalizeSetting("  EN-US ") == "en");
  CHECK(normalizeSetting("es_419") == "es");
  CHECK(normalizeSetting("pt-BR") == "pt");
  CHECK(normalizeSetting("zh_CN") == "zh");
  CHECK(normalizeSetting("简体中文") == "zh");
  CHECK(normalizeSetting("unknown_lang") == "auto");

  // Resolution combines explicit setting, auto + device locale, and English fallback.
  CHECK(resolve("en", "zh_CN") == Lang::English);
  CHECK(resolve("es", "en_US") == Lang::Spanish);
  CHECK(resolve("pt", "en_US") == Lang::Portuguese);
  CHECK(resolve("zh", "en_US") == Lang::Chinese);
  CHECK(resolve("auto", "zh_CN") == Lang::Chinese);
  CHECK(resolve("auto", "es-MX") == Lang::Spanish);
  CHECK(resolve("auto", "pt_BR") == Lang::Portuguese);
  CHECK(resolve("auto", "de_DE") == Lang::English);
  CHECK(resolve("auto", "") == Lang::English);
  CHECK(resolve("bogus", "zh_CN") == Lang::English);

  // Translation lookup and English fallback for unknown strings.
  CHECK(std::string(tr("Settings", Lang::English)) == "Settings");
  CHECK(std::string(tr("Settings", Lang::Spanish)) == "Ajustes");
  CHECK(std::string(tr("Settings", Lang::Portuguese)) == "Configurações");
  CHECK(std::string(tr("Settings", Lang::Chinese)) == "设置");
  for (Lang l : {Lang::English, Lang::Spanish, Lang::Portuguese, Lang::Chinese}) {
    CHECK(std::string(tr("Untranslated custom string", l)) == "Untranslated custom string");
    CHECK(std::string(tr("", l)) == "");
  }

  // Formatting with placeholders across languages (including reordered Chinese templates).
  CHECK(fmt("{0}% built", "42", {}, Lang::English) == "42% built");
  CHECK(fmt("{0}% built", "42", {}, Lang::Spanish) == "42% hecho");
  CHECK(fmt("{0}% built", "42", {}, Lang::Portuguese) == "42% pronto");
  CHECK(fmt("{0}% built", "42", {}, Lang::Chinese) == "已建 42%");
  CHECK(fmt("Layer {0}/{1}", "3", "12", Lang::Chinese) == "层 3/12");
  CHECK(fmt("Unknown {0} -> {1}", "a", "b", Lang::Chinese) == "Unknown a -> b");

  // Global active language state.
  setLang(Lang::Chinese);
  CHECK(currentLang() == Lang::Chinese);
  CHECK(std::string(tr("Lock HUD")) == "锁定 HUD");
  setLang(Lang::English);
  CHECK(currentLang() == Lang::English);
  CHECK(std::string(tr("Lock HUD")) == "Lock HUD");

  if (failures) return 1;
  std::puts("i18n_test: ok");
  return 0;
}
