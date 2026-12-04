#pragma once

#include <gio/gio.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Calculator;

namespace plainroot::launcher {

enum class Mode { apps, math, unicode, fonts, choices };

struct Query {
  Mode mode;
  std::string_view text;
};

Query parse_query(Mode fallback, std::string_view input);

struct Entry {
  std::string label;
  std::string value;
  std::string key;
  std::string keywords;
  std::string sort_key;
  std::shared_ptr<GAppInfo> application;
};

class Catalog {
 public:
  explicit Catalog(std::vector<std::string> choices = {});
  ~Catalog();
  void invalidate_apps() { apps_dirty_ = true; }
  void refresh_apps();
  std::vector<Entry> find(Mode mode, std::string_view text, size_t limit);
  void remember(const Entry &entry);

 private:
  void load_fonts();
  void load_unicode();
  std::optional<Entry> calculate(std::string_view expression);

  std::vector<Entry> apps_;
  std::vector<Entry> fonts_;
  std::vector<Entry> unicode_;
  std::vector<Entry> choices_;
  std::unordered_map<std::string, unsigned> launches_;
  std::string history_path_;
  std::unique_ptr<Calculator> calculator_;
  bool apps_dirty_ = true;
  bool fonts_loaded_ = false;
  bool unicode_loaded_ = false;
};

}  // namespace plainroot::launcher
