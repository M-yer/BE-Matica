#pragma once
// BE-Matica's menu as a native Ore UI screen, drawn by the optional LeviDDUI runtime mod. The page is built from the
// same settings schema the launcher menu shows, so both menus always offer the same controls.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bematica::oreui {

// Case-insensitive, whitespace-trimmed boolean parsing for launcher/DDUI/settings values ("true"/"1"/"on"/"yes").
bool parseBool(std::string_view value);
// Parses panel style choice values ("flat"/"0" -> 0, "minecraft"/"classic"/"1" -> 1, "oreui"/"ore ui"/"2" -> 2).
std::optional<int> parsePanelStyle(std::string_view value);

// One screen: the DDUI form spec, and what each control means for the settings.
struct Page {
  std::string spec;
  std::map<std::string, std::vector<std::string>> choices;  // dropdown control -> option values, by index
  std::map<std::string, std::string> buttons;              // button control -> value sent with its key
};

// `schemaJson` is pl::modmenu::ConfigSchemaBuilder::toJson(). An empty category is the home page (category buttons).
Page buildPage(const std::string &schemaJson, const std::string &category);

// What a control event means as a settings change (key, value); nullopt for navigation or unknown controls.
enum class Kind { Button, Bool, Number, String };
std::optional<std::pair<std::string, std::string>> toSetting(const Page &page, const std::string &control, Kind kind,
                                                             bool b, double n, const std::string &s);

// Runtime (needs the LeviDDUI mod; everything is a no-op without it).
bool available();
void setHandler(std::function<void(const std::string &key, const std::string &value)> onSetting);
bool open(const std::string &schemaJson);     // shows the home page; false without LeviDDUI or outside a world
void refresh(const std::string &schemaJson);  // re-publishes the open page when the settings changed
void shutdown();

}  // namespace bematica::oreui
