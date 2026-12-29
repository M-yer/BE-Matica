#include "oreui.hpp"

#include "i18n.hpp"
#include "../vendor/leviddui/LeviDDUI.h"

#include <dlfcn.h>
#include <nlohmann/json.hpp>

#include <cctype>
#include <cmath>
#include <mutex>

namespace bematica::oreui {

using nlohmann::json;

namespace {

std::string normLower(std::string_view v) {
  size_t a = 0, b = v.size();
  while (a < b && std::isspace(static_cast<unsigned char>(v[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(v[b - 1]))) --b;
  std::string out;
  out.reserve(b - a);
  for (size_t i = a; i < b; ++i) out += static_cast<char>(std::tolower(static_cast<unsigned char>(v[i])));
  return out;
}

constexpr const char *kHome = "", *kBack = "$back", *kCategoryPrefix = "$cat:";

std::string str(const json &j, const char *key) {
  const auto it = j.find(key);
  return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool truthy(const std::string &v) {
  const std::string n = normLower(v);
  return !n.empty() && n != "false" && n != "0" && n != "off" && n != "no";
}

// The launcher's visible_when rules, evaluated against the current values in the schema.
bool visible(const json &node, const std::map<std::string, std::string> &values) {
  const auto it = node.find("visible_when");
  if (it == node.end() || !it->is_array()) return true;
  for (const auto &c : *it) {
    const auto v = values.find(str(c, "key"));
    const std::string cur = v == values.end() ? "" : v->second, op = str(c, "op"), want = str(c, "value");
    const bool ok = op == "truthy"      ? truthy(cur)
                    : op == "falsy"     ? !truthy(cur)
                    : op == "not_equals" ? cur != want
                    : op == "contains"  ? cur.find(want) != std::string::npos
                                        : cur == want;
    if (!ok) return false;
  }
  return true;
}

double number(const std::string &s, double fallback) {
  char *end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  return end != s.c_str() ? v : fallback;
}

}  // namespace

bool parseBool(std::string_view value) {
  const std::string n = normLower(value);
  return n == "true" || n == "1" || n == "on" || n == "yes";
}

std::optional<int> parsePanelStyle(std::string_view value) {
  const std::string n = normLower(value);
  if (n == "flat" || n == "0") return 0;
  if (n == "minecraft" || n == "classic" || n == "1") return 1;
  if (n == "oreui" || n == "ore ui" || n == "2") return 2;
  return std::nullopt;
}

Page buildPage(const std::string &schemaJson, const std::string &category) {
  Page page;
  const json schema = json::parse(schemaJson, nullptr, false);
  json controls = json::array();
  std::string title = "BE-Matica";
  if (!schema.is_object()) return page;
  const json &nodes = schema.contains("nodes") ? schema["nodes"] : json::array();

  if (category == kHome) {
    for (const auto &c : schema.value("categories", json::array()))
      controls.push_back({{"type", "button"}, {"id", kCategoryPrefix + str(c, "id")}, {"label", str(c, "title")}});
  } else {
    std::map<std::string, std::string> values;
    for (const auto &n : nodes)
      if (n.contains("current_value")) values[str(n, "key")] = str(n, "current_value");
    for (const auto &c : schema.value("categories", json::array()))
      if (str(c, "id") == category) title = str(c, "title");
    controls.push_back({{"type", "button"}, {"id", kBack}, {"label", i18n::tr("< Back")}});
    std::string section;
    for (const auto &n : nodes) {
      if (str(n, "category") != category || !visible(n, values)) continue;
      const std::string type = str(n, "type"), key = str(n, "key").empty() ? str(n, "id") : str(n, "key");
      const std::string label = str(n, "title"), desc = str(n, "description"), unit = str(n, "unit");
      const std::string cur = n.contains("current_value") ? str(n, "current_value") : str(n, "default_value");
      const bool disabled = n.value("disabled", false);
      if (!str(n, "section").empty() && str(n, "section") != section) {
        section = str(n, "section");
        controls.push_back({{"type", "header"}, {"text", section}});
      }
      json c;
      if (type == "toggle") {
        c = {{"type", "toggle"}, {"id", key}, {"label", label}, {"value", truthy(cur)}};
      } else if (type == "slider_int" || type == "slider_float") {
        const double lo = number(str(n, "min_value"), 0), hi = number(str(n, "max_value"), 100);
        c = {{"type", "slider"}, {"id", key}, {"label", unit.empty() ? label : label + " (" + unit + ")"},
             {"min", lo}, {"max", hi}, {"step", number(str(n, "step"), 1)}, {"value", number(cur, lo)}};
      } else if (type == "choice") {
        json items = json::array();
        auto &values = page.choices[key];
        int selected = 0;
        for (const auto &o : n.value("options", json::array())) {
          if (str(o, "value") == cur) selected = static_cast<int>(values.size());
          items.push_back({{"label", str(o, "label")}, {"value", values.size()}});
          values.push_back(str(o, "value"));
        }
        if (values.empty()) continue;  // the game rejects an empty dropdown
        c = {{"type", "dropdown"}, {"id", key}, {"label", label}, {"items", items}, {"value", selected}};
      } else if (type == "text" || type == "multiline_text") {
        c = {{"type", "textField"}, {"id", key}, {"label", label}, {"value", cur}};
      } else if (type == "button") {
        page.buttons[key] = n.contains("action_value") ? str(n, "action_value") : "true";
        c = {{"type", "button"}, {"id", key}, {"label", label}};
      } else {  // info, and types BE-Matica does not use
        controls.push_back({{"type", "label"}, {"text", desc.empty() ? label : label + "\n" + desc}});
        continue;
      }
      if (!desc.empty() && type != "button") c["description"] = desc;
      if (disabled) c["disabled"] = true;
      controls.push_back(std::move(c));
    }
  }
  page.spec = json{{"type", "custom_form"}, {"title", title}, {"closeButton", true}, {"controls", controls}}.dump();
  return page;
}

std::optional<std::pair<std::string, std::string>> toSetting(const Page &page, const std::string &control, Kind kind,
                                                             bool b, double n, const std::string &s) {
  if (kind == Kind::Button) {
    const auto it = page.buttons.find(control);
    return it == page.buttons.end() ? std::nullopt : std::optional(std::pair(control, it->second));
  }
  if (const auto it = page.choices.find(control); it != page.choices.end()) {
    const auto i = static_cast<size_t>(std::llround(n));
    return kind == Kind::Number && i < it->second.size() ? std::optional(std::pair(control, it->second[i])) : std::nullopt;
  }
  if (kind == Kind::Bool) return std::pair(control, std::string(b ? "true" : "false"));
  if (kind == Kind::String) return std::pair(control, s);
  const double r = std::round(n);
  return std::pair(control, r == n ? std::to_string(static_cast<long long>(r)) : std::to_string(n));
}

// ---- runtime -------------------------------------------------------------------------------------------------------

namespace {

constexpr const char *kOwner = "bematica";

std::mutex gMu;
const LeviDduiApi *gApi = nullptr;
LeviDduiForm gForm = 0;
std::string gCategory, gSchema;
Page gPage;
std::function<void(const std::string &, const std::string &)> gHandler;

const LeviDduiApi *api() {
  if (gApi) return gApi;
  auto getApi = reinterpret_cast<const LeviDduiApi *(*)(uint32_t)>(dlsym(RTLD_DEFAULT, LEVI_DDUI_GETAPI_SYMBOL));
  if (!getApi)
    if (void *h = dlopen("libLeviDDUI.so", RTLD_NOW | RTLD_NOLOAD))
      getApi = reinterpret_cast<const LeviDduiApi *(*)(uint32_t)>(dlsym(h, LEVI_DDUI_GETAPI_SYMBOL));
  const LeviDduiApi *a = getApi ? getApi(LEVI_DDUI_ABI_VERSION) : nullptr;
  if (a && a->magic == LEVI_DDUI_API_MAGIC && a->structSize >= sizeof(LeviDduiApi)) gApi = a;
  return gApi;
}

// Callers hold gMu. Builds the page for gCategory and pushes it to the open form.
void publishLocked() {
  gPage = buildPage(gSchema, gCategory);
  if (gForm) api()->updateSpec(gForm, gPage.spec.c_str(), nullptr, 0);
}

void onEvent(void *, const LeviDduiEvent *e) {
  std::optional<std::pair<std::string, std::string>> change;
  {
    std::lock_guard lock(gMu);
    const std::string control = e->controlId ? e->controlId : "";
    if (e->type == LEVI_DDUI_EV_BUTTON && control.starts_with(kCategoryPrefix)) {
      gCategory = control.substr(std::string_view(kCategoryPrefix).size());
      return publishLocked();
    }
    if (e->type == LEVI_DDUI_EV_BUTTON && control == kBack) {
      gCategory = kHome;
      return publishLocked();
    }
    if (e->type == LEVI_DDUI_EV_BUTTON) {
      change = toSetting(gPage, control, Kind::Button, false, 0, "");
    } else if (e->type == LEVI_DDUI_EV_VALUE_CHANGED) {
      const Kind kind = e->valueKind == LEVI_DDUI_VALUE_BOOL     ? Kind::Bool
                        : e->valueKind == LEVI_DDUI_VALUE_NUMBER ? Kind::Number
                                                                 : Kind::String;
      change = toSetting(gPage, control, kind, e->boolValue != 0, e->numberValue, e->stringValue ? e->stringValue : "");
    }
  }
  // Outside gMu: the handler changes settings and calls refresh().
  if (change && gHandler) gHandler(change->first, change->second);
}

}  // namespace

bool available() { return api() != nullptr; }

void setHandler(std::function<void(const std::string &, const std::string &)> onSetting) {
  std::lock_guard lock(gMu);
  gHandler = std::move(onSetting);
}

bool open(const std::string &schemaJson) {
  std::lock_guard lock(gMu);
  if (!api()) return false;
  gSchema = schemaJson;
  gCategory = kHome;
  gPage = buildPage(gSchema, gCategory);
  if (!gForm) gForm = gApi->createForm(kOwner, gPage.spec.c_str(), onEvent, nullptr, nullptr, 0);
  else gApi->updateSpec(gForm, gPage.spec.c_str(), nullptr, 0);
  return gForm && gApi->showForm(gForm) >= 0;
}

void refresh(const std::string &schemaJson) {
  std::lock_guard lock(gMu);
  if (!gForm || schemaJson == gSchema) return;
  gSchema = schemaJson;
  if (gApi->isShowing(gForm) == 1) publishLocked();
}

void shutdown() {
  std::lock_guard lock(gMu);
  if (gApi) gApi->releaseOwner(kOwner);
  gForm = 0;
}

}  // namespace bematica::oreui
