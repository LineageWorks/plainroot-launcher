#include "catalog.hpp"

#include <gio/gdesktopappinfo.h>
#include <fontconfig/fontconfig.h>
#include <libqalculate/Calculator.h>
#include <unicode/uchar.h>

#include <algorithm>
#include <charconv>
#include <climits>
#include <queue>
#include <set>
#include <utility>

namespace plainroot::launcher {
namespace {

std::string_view trim(std::string_view text) {
  while (!text.empty() && g_ascii_isspace(text.front())) text.remove_prefix(1);
  while (!text.empty() && g_ascii_isspace(text.back())) text.remove_suffix(1);
  return text;
}

std::string fold(std::string_view text) {
  if (text.empty()) return {};
  g_autofree char *normalized = g_utf8_normalize(text.data(), text.size(), G_NORMALIZE_ALL);
  g_autofree char *folded = normalized ? g_utf8_casefold(normalized, -1) : nullptr;
  std::string result;
  for (const char *p = folded; p && *p; p = g_utf8_next_char(p)) {
    if (!g_unichar_ismark(g_utf8_get_char(p)))
      result.append(p, g_utf8_next_char(p));
  }
  return result;
}

std::vector<std::string_view> words(std::string_view text) {
  std::vector<std::string_view> result;
  while (!(text = trim(text)).empty()) {
    const size_t end = text.find_first_of(" \t\r\n");
    result.push_back(text.substr(0, end));
    if (end == text.npos) break;
    text.remove_prefix(end);
  }
  return result;
}

Entry make_entry(std::string label, std::string value, std::string keywords = {}) {
  g_autofree char *key = g_utf8_collate_key(label.c_str(), -1);
  return {label, std::move(value), fold(label), fold(keywords), key ? key : label, {}};
}

int match(std::string_view text, std::string_view token) {
  if (text == token) return 128;
  if (text.starts_with(token)) return 104;
  if (const auto position = text.find(token); position != text.npos)
    return position && text[position - 1] == ' ' ? 86 : 66;
  const char *needle = token.data();
  const char *end = needle + token.size();
  unsigned skipped = 0;
  for (const char *ch = text.data(); ch && ch != text.data() + text.size(); ch = g_utf8_next_char(ch)) {
    if (g_utf8_get_char(ch) == g_utf8_get_char(needle)) {
      needle = g_utf8_next_char(needle);
      if (needle == end) return 36 - static_cast<int>(std::min(skipped, 24U));
    } else {
      ++skipped;
    }
  }
  return 0;
}

std::string unicode_value(UChar32 codepoint) {
  char text[8]{};
  const int length = g_unichar_to_utf8(codepoint, text);
  return {text, static_cast<size_t>(length)};
}

Entry unicode_entry(UChar32 codepoint, std::string_view name) {
  auto value = unicode_value(codepoint);
  char hex[16]{};
  g_snprintf(hex, sizeof(hex), "U+%04X", static_cast<unsigned>(codepoint));
  std::string keywords = hex;
  if (u_hasBinaryProperty(codepoint, UCHAR_EMOJI_PRESENTATION)) keywords += " emoji";
  auto entry = make_entry(value + "  " + std::string(name), value, keywords);
  entry.key = fold(name) + " " + entry.value;
  return entry;
}

std::optional<UChar32> parse_codepoint(std::string_view hex) {
  uint32_t result = 0;
  const auto parsed = std::from_chars(hex.data(), hex.data() + hex.size(), result, 16);
  if (parsed.ec != std::errc{} || parsed.ptr != hex.data() + hex.size() || !g_unichar_validate(result))
    return std::nullopt;
  return static_cast<UChar32>(result);
}

std::optional<Entry> named_character(UChar32 codepoint) {
  if (!u_isprint(codepoint) && !u_isUWhiteSpace(codepoint)) return std::nullopt;
  char name[256]{};
  UErrorCode error = U_ZERO_ERROR;
  const int size = u_charName(codepoint, U_UNICODE_CHAR_NAME, name, sizeof(name), &error);
  if (U_FAILURE(error) || !size) return std::nullopt;
  return unicode_entry(codepoint, {name, static_cast<size_t>(size)});
}

bool permitted_expression(std::string_view input) {
  if (input.empty() || input.size() > 192) return false;
  constexpr std::string_view operators = "0123456789+-*/^%().,";
  constexpr std::string_view names[] = {"abs", "acos", "asin", "atan", "ceil", "cos", "e", "exp",
      "floor", "ln", "log", "pi", "round", "sin", "sqrt", "tan"};
  while (!input.empty()) {
    if (g_ascii_isalpha(input.front())) {
      size_t length = 1;
      while (length < input.size() && g_ascii_isalpha(input[length])) ++length;
      if (std::ranges::find(names, input.substr(0, length)) == std::end(names)) return false;
      input.remove_prefix(length);
    } else {
      if (!g_ascii_isspace(input.front()) && operators.find(input.front()) == operators.npos)
        return false;
      input.remove_prefix(1);
    }
  }
  return true;
}

}  // namespace

Query parse_query(Mode fallback, std::string_view input) {
  input = trim(input);
  if (fallback == Mode::choices || input.empty()) return {fallback, input};
  switch (input.front()) {
    case '=': return {Mode::math, trim(input.substr(1))};
    case '.': return {Mode::unicode, trim(input.substr(1))};
    case '\'': return {Mode::fonts, trim(input.substr(1))};
    default: return {fallback, input};
  }
}

Catalog::Catalog(std::vector<std::string> choices) {
  choices_.reserve(choices.size());
  for (const auto &choice : choices)
    choices_.push_back(make_entry(choice, choice));
  if (!choices_.empty()) return;
  g_autofree char *path = g_build_filename(g_get_user_state_dir(), "plainroot", "launcher", "history.ini", nullptr);
  history_path_ = path;
  g_autoptr(GKeyFile) key_file = g_key_file_new();
  if (!g_key_file_load_from_file(key_file, path, G_KEY_FILE_NONE, nullptr)) return;
  g_auto(GStrv) keys = g_key_file_get_keys(key_file, "Launches", nullptr, nullptr);
  for (char **key = keys; key && *key; ++key) {
    const auto count = g_key_file_get_uint64(key_file, "Launches", *key, nullptr);
    if (count) launches_[*key] = std::min<uint64_t>(count, UINT_MAX);
  }
}

Catalog::~Catalog() = default;

void Catalog::refresh_apps() {
  if (!std::exchange(apps_dirty_, false)) return;
  apps_.clear();
  const auto clear_apps = [](GList *list) { g_list_free_full(list, g_object_unref); };
  const std::unique_ptr<GList, decltype(clear_apps)> applications(g_app_info_get_all(), clear_apps);
  for (auto *item = applications.get(); item; item = item->next) {
    auto *app = G_APP_INFO(item->data);
    if (!G_IS_DESKTOP_APP_INFO(app) || !g_app_info_should_show(app)) continue;
    const char *name = g_app_info_get_display_name(app);
    const char *id = g_app_info_get_id(app);
    if (!name || !*name || !id || !*id) continue;
    std::string keywords = id;
    for (const char *word : {g_app_info_get_executable(app), g_app_info_get_description(app)}) {
      if (word) keywords.append(" ").append(word);
    }
    for (auto words = g_desktop_app_info_get_keywords(G_DESKTOP_APP_INFO(app)); words && *words; ++words)
      keywords.append(" ").append(*words);
    auto entry = make_entry(name, id, std::move(keywords));
    entry.application = std::shared_ptr<GAppInfo>(G_APP_INFO(g_object_ref(app)), g_object_unref);
    apps_.push_back(std::move(entry));
  }
}

void Catalog::load_fonts() {
  if (std::exchange(fonts_loaded_, true)) return;
  const std::unique_ptr<FcPattern, decltype(&FcPatternDestroy)> pattern(FcPatternCreate(), FcPatternDestroy);
  const std::unique_ptr<FcObjectSet, decltype(&FcObjectSetDestroy)> fields(
      FcObjectSetBuild(FC_FAMILY, nullptr), FcObjectSetDestroy);
  if (!pattern || !fields) return;
  const std::unique_ptr<FcFontSet, decltype(&FcFontSetDestroy)> set(
      FcFontList(nullptr, pattern.get(), fields.get()), FcFontSetDestroy);
  if (!set) return;
  std::set<std::string> families;
  for (int index = 0; index < set->nfont; ++index) {
    FcChar8 *family = nullptr;
    if (FcPatternGetString(set->fonts[index], FC_FAMILY, 0, &family) == FcResultMatch)
      families.emplace(reinterpret_cast<const char *>(family));
  }
  fonts_.reserve(families.size());
  for (const auto &family : families)
    fonts_.push_back(make_entry(family, family));
}

void Catalog::load_unicode() {
  if (std::exchange(unicode_loaded_, true)) return;
  UErrorCode error = U_ZERO_ERROR;
  u_enumCharNames(0x20, 0x110000, [](void *data, UChar32 codepoint, UCharNameChoice,
          const char *name, int32_t length) -> UBool {
        if (!u_isprint(codepoint) || u_isUWhiteSpace(codepoint)) return true;
        try {
          static_cast<std::vector<Entry> *>(data)->push_back(
              unicode_entry(codepoint, {name, static_cast<size_t>(length)}));
          return true;
        } catch (...) {
          return false;
        }
      }, &unicode_, U_UNICODE_CHAR_NAME, &error);
}

std::optional<Entry> Catalog::calculate(std::string_view expression) {
  if (!permitted_expression(expression)) return std::nullopt;
  if (!calculator_) {
    calculator_ = std::make_unique<Calculator>();
    calculator_->useDecimalPoint();
  }
  EvaluationOptions options;
  options.parse_options.units_enabled = false;
  options.parse_options.unknowns_enabled = false;
  MathStructure result;
  int errors = 0;
  calculator_->beginTemporaryStopMessages();
  const bool completed = calculator_->calculate(&result, std::string(expression), 75, options);
  calculator_->endTemporaryStopMessages(&errors);
  if (!completed || errors || !result.isNumber() || !result.number().isReal() || result.isInfinite())
    return std::nullopt;
  auto value = result.print();
  return make_entry(value, value);
}

std::vector<Entry> Catalog::find(Mode mode, std::string_view text, size_t limit) {
  if (!limit) return {};
  const auto *entries = &apps_;
  switch (mode) {
    case Mode::apps:
      refresh_apps();
      break;
    case Mode::fonts:
      load_fonts();
      entries = &fonts_;
      break;
    case Mode::choices:
      entries = &choices_;
      if (text.empty())
        return {choices_.begin(), choices_.begin() + std::min(limit, choices_.size())};
      break;
    case Mode::math:
      if (auto result = calculate(text)) return {std::move(*result)};
      return {};
    case Mode::unicode:
      if (text.starts_with("u+") || text.starts_with("U+")) {
        if (const auto point = parse_codepoint(text.substr(2))) {
          if (auto result = named_character(*point)) return {std::move(*result)};
        }
        return {};
      }
      if (text.empty()) {
        std::vector<Entry> starter;
        for (const auto point : {0x1f600, 0x1f44d, 0x2764, 0x2713, 0x2605, 0x2192, 0x00a9, 0x00b0}) {
          if (auto character = named_character(point)) starter.push_back(std::move(*character));
          if (starter.size() == limit) break;
        }
        return starter;
      }
      load_unicode();
      entries = &unicode_;
      break;
  }

  const auto query = fold(text);
  const auto tokens = words(query);
  struct Hit {
    const Entry *entry;
    int score;
    unsigned launches;
  };
  const auto better = [](const Hit &a, const Hit &b) {
    if (a.score != b.score) return a.score > b.score;
    if (a.launches != b.launches) return a.launches > b.launches;
    return a.entry->sort_key < b.entry->sort_key;
  };
  std::priority_queue<Hit, std::vector<Hit>, decltype(better)> best(better);
  for (const auto &entry : *entries) {
    int score = 0;
    for (const auto token : tokens) {
      const int name = match(entry.key, token);
      const int keyword = match(entry.keywords, token);
      if (!name && !keyword) {
        score = -1;
        break;
      }
      score += std::max(name, keyword / 2);
    }
    if (score < 0) continue;
    const auto used = mode == Mode::apps ? launches_.find(entry.value) : launches_.end();
    const Hit hit{&entry, score, used == launches_.end() ? 0U : used->second};
    if (best.size() == limit) {
      if (!better(hit, best.top())) continue;
      best.pop();
    }
    best.push(hit);
  }
  std::vector<Entry> result(best.size());
  for (auto it = result.rbegin(); it != result.rend(); ++it) {
    *it = *best.top().entry;
    best.pop();
  }
  return result;
}

void Catalog::remember(const Entry &entry) {
  if (!entry.application || history_path_.empty()) return;
  auto &count = launches_[entry.value];
  if (count < UINT_MAX) ++count;
  g_autofree char *directory = g_path_get_dirname(history_path_.c_str());
  if (g_mkdir_with_parents(directory, 0700) != 0) return;
  g_autoptr(GKeyFile) key_file = g_key_file_new();
  for (const auto &[id, uses] : launches_)
    g_key_file_set_uint64(key_file, "Launches", id.c_str(), uses);
  gsize length = 0;
  g_autofree char *data = g_key_file_to_data(key_file, &length, nullptr);
  (void)g_file_set_contents_full(history_path_.c_str(), data, length,
      G_FILE_SET_CONTENTS_CONSISTENT, 0600, nullptr);
}

}  // namespace plainroot::launcher
