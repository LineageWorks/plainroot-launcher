#pragma once

#include "catalog.hpp"

#include <plainroot/toolkit/toolkit.h>

#include <array>
#include <string>
#include <vector>

namespace plainroot::launcher {

class Launcher {
 public:
  Launcher(plainroot_toolkit_application *app, bool picker, std::vector<std::string> choices);
  ~Launcher();
  bool initialize();
  bool show(Mode mode, bool toggle = false);
  void quit();
  int status() const { return status_; }

 private:
  static constexpr size_t result_limit = 32;
  struct Row {
    Launcher *owner = nullptr;
    size_t index = 0;
    plainroot_ui_widget *widget = nullptr;
  };
  struct FinderButton {
    Launcher *owner = nullptr;
    Mode mode = Mode::apps;
    plainroot_ui_widget *widget = nullptr;
  };

  bool build();
  void hide();
  void set_mode(Mode mode);
  void refresh();
  void move_selection(int delta);
  void select(size_t index);
  void update_selection();
  void show_message(const char *message);
  void redraw();

  plainroot_toolkit_application *app_;
  plainroot_toolkit_window *window_ = nullptr;
  plainroot_ui_context *context_ = nullptr;
  GAppInfoMonitor *monitor_ = nullptr;
  Catalog catalog_;
  const bool picker_;
  bool had_focus_ = false;
  Mode default_mode_;
  Mode active_mode_;
  std::vector<Entry> results_;
  size_t selected_ = 0;
  int status_;
  plainroot_ui_widget *search_ = nullptr;
  plainroot_ui_widget *result_view_ = nullptr;
  plainroot_ui_widget *message_ = nullptr;
  std::array<FinderButton, 4> finders_{};
  std::array<Row, result_limit> rows_{};
};

}  // namespace plainroot::launcher
