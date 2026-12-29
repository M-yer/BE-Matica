// The Ore UI page built from a launcher settings schema, and control events mapped back to settings.
#include "oreui.hpp"
#include "i18n.hpp"

#include <cassert>
#include <cstdio>
#include <nlohmann/json.hpp>

using namespace bematica::oreui;
using nlohmann::json;

int main() {
  const std::string schema = R"({"version":2,"default_category":"main",
    "categories":[{"id":"main","title":"BE-Matica","description":""},{"id":"settings","title":"Settings","description":""}],
    "nodes":[
      {"id":"file","key":"file","category":"main","title":"Structure","section":"","type":"choice","current_value":"b.mcstructure",
       "options":[{"value":"a.mcstructure","label":"a"},{"value":"b.mcstructure","label":"b"}]},
      {"id":"folder","key":"folder","category":"main","title":"Schematics folder","section":"","type":"text","current_value":"/sdcard/Download"},
      {"id":"refresh","key":"refresh","category":"main","title":"Refresh list","section":"","type":"button","action_value":"true"},
      {"id":"status","key":"","category":"main","title":"3 structures found","section":"","type":"info"},
      {"id":"autolock","key":"autolock","category":"settings","title":"Auto-lock","section":"Placement","type":"toggle","current_value":"false"},
      {"id":"pct","key":"autolock_pct","category":"settings","title":"Auto-lock at","section":"Placement","type":"slider_int",
       "current_value":"10","min_value":"1","max_value":"50","step":"1","unit":"%",
       "visible_when":[{"key":"autolock","op":"truthy","value":""}]}]})";

  const Page home = buildPage(schema, "");
  const json h = json::parse(home.spec);
  assert(h["type"] == "custom_form" && h["controls"].size() == 2 && h["controls"][1]["id"] == "$cat:settings");

  const Page main = buildPage(schema, "main");
  const json m = json::parse(main.spec);
  const auto &c = m["controls"];
  assert(c[0]["id"] == "$back");
  assert(c[1]["type"] == "dropdown" && c[1]["value"] == 1 && c[1]["items"].size() == 2);
  assert(c[2]["type"] == "textField" && c[2]["value"] == "/sdcard/Download");
  assert(c[3]["type"] == "button" && c[4]["type"] == "label");

  // autolock is off, so its slider is hidden
  const json s = json::parse(buildPage(schema, "settings").spec);
  assert(s["controls"].size() == 3 && s["controls"][1]["type"] == "header" && s["controls"][2]["type"] == "toggle");

  assert((toSetting(main, "file", Kind::Number, false, 0, "") == std::pair<std::string, std::string>{"file", "a.mcstructure"}));
  assert(!toSetting(main, "file", Kind::Number, false, 7, ""));
  assert((toSetting(main, "refresh", Kind::Button, false, 0, "")->second == "true"));
  assert((toSetting(main, "folder", Kind::String, false, 0, "/x")->second == "/x"));
  assert((toSetting(main, "autolock", Kind::Bool, true, 0, "")->second == "true"));
  assert((toSetting(main, "autolock_pct", Kind::Number, false, 25, "")->second == "25"));
  assert(!toSetting(main, "$back", Kind::Button, false, 0, ""));

  // Case-insensitive, whitespace-trimmed boolean and panel-style parsing (BUG-08).
  for (const char *t : {"true", "True", "TRUE", " 1 ", "on", "ON", "yes", "Yes"}) assert(parseBool(t));
  for (const char *f : {"false", "False", "0", "off", "no", "", "   ", "maybe"}) assert(!parseBool(f));
  assert(parsePanelStyle("flat") == 0 && parsePanelStyle("FLAT") == 0 && parsePanelStyle("0") == 0);
  assert(parsePanelStyle("minecraft") == 1 && parsePanelStyle("Minecraft") == 1 && parsePanelStyle("1") == 1);
  assert(parsePanelStyle("oreui") == 2 && parsePanelStyle("Ore UI") == 2 && parsePanelStyle("2") == 2);
  assert(!parsePanelStyle("unknown"));
  // Mixed-case "False" / "off" in schema current_value must be treated as falsy by buildPage().
  const std::string mixedCaseSchema = R"({"version":2,"default_category":"settings",
    "categories":[{"id":"settings","title":"Settings","description":""}],
    "nodes":[
      {"id":"a","key":"a","category":"settings","title":"A","section":"","type":"toggle","current_value":"False"},
      {"id":"b","key":"b","category":"settings","title":"B","section":"","type":"toggle","current_value":"True"},
      {"id":"c","key":"c","category":"settings","title":"C","section":"","type":"toggle","current_value":"off",
       "visible_when":[{"key":"a","op":"truthy","value":""}]}]})";
  const json mc = json::parse(buildPage(mixedCaseSchema, "settings").spec);
  assert(mc["controls"].size() == 3);  // $back, a (false), b (true); c hidden because a is "False"
  assert(mc["controls"][1]["value"] == false && mc["controls"][2]["value"] == true);

  // Back button follows the active language and falls back to English.
  bematica::i18n::setLang(bematica::i18n::Lang::Chinese);
  assert(json::parse(buildPage(schema, "settings").spec)["controls"][0]["label"] == "< 返回");
  bematica::i18n::setLang(bematica::i18n::Lang::Spanish);
  assert(json::parse(buildPage(schema, "settings").spec)["controls"][0]["label"] == "< Volver");
  bematica::i18n::setLang(bematica::i18n::Lang::English);
  assert(json::parse(buildPage(schema, "settings").spec)["controls"][0]["label"] == "< Back");

  std::puts("Ore UI tests passed");
}
