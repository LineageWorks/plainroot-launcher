#include "launcher.hpp"

#include <plainroot/i18n/i18n.h>
#include <plainroot/ui/style.h>
#include <glib/gstdio.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <unistd.h>
#include <utility>

#define _(message) plainroot_i18n_gettext_v1("plainroot-launcher", message)

namespace plainroot::launcher {
namespace {

bool add(plainroot_ui_widget *parent, plainroot_ui_widget *child) {
  return plainroot_ui_widget_add_child_v1(parent, child) == PLAINROOT_UI_RESULT_OK;
}

std::string_view placeholder(Mode mode) {
  switch (mode) {
    case Mode::apps: return _("Search applications");
    case Mode::math: return _("Calculate an expression");
    case Mode::unicode: return _("Search Unicode or emoji");
    case Mode::fonts: return _("Search installed fonts");
    case Mode::choices: return _("Filter choices");
  }
  return {};
}

bool copy_text(plainroot_toolkit_application *app, std::string_view text) {
  g_autofree char *path = nullptr;
  const int fd = g_file_open_tmp("plainroot-launcher-XXXXXX", &path, nullptr);
  if (fd < 0) return false;
  g_unlink(path);
  const auto length = text.size();
  while (!text.empty()) {
    const auto count = write(fd, text.data(), text.size());
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) {
      close(fd);
      return false;
    }
    text.remove_prefix(static_cast<size_t>(count));
  }
  const bool copied = plainroot_toolkit_application_set_clipboard_file_v1(
      app, fd, length, nullptr, 0) == PLAINROOT_TOOLKIT_RESULT_OK;
  close(fd);
  return copied;
}

constexpr std::string_view stylesheet = R"(
  .launcher-card { border-radius: 24px; padding: 0px; }
  .launcher-close { padding: 0px; border-radius: 20px; }
  .launcher-result { padding: 0px 12px; border-radius: 11px; }
)";

}  // namespace

Launcher::Launcher(plainroot_toolkit_application *app, bool picker, std::vector<std::string> choices)
    : app_(app), catalog_(std::move(choices)), picker_(picker),
      default_mode_(picker ? Mode::choices : Mode::apps), active_mode_(default_mode_),
      status_(picker ? 1 : 0) {}

Launcher::~Launcher() {
  if (monitor_) {
    g_signal_handlers_disconnect_by_data(monitor_, this);
    g_object_unref(monitor_);
  }
  if (window_) (void)plainroot_toolkit_window_destroy(window_);
  if (context_) plainroot_ui_context_destroy(context_);
}

bool Launcher::initialize() {
  if (!build()) return false;
  if (!picker_) {
    monitor_ = g_app_info_monitor_get();
    g_signal_connect(monitor_, "changed", G_CALLBACK(+[](GAppInfoMonitor *, gpointer data) {
      auto &launcher = *static_cast<Launcher *>(data);
      launcher.catalog_.invalidate_apps();
      if (launcher.window_ && launcher.active_mode_ == Mode::apps) launcher.refresh();
    }), this);
    catalog_.refresh_apps();
  }
  return true;
}

bool Launcher::build() {
  const char *language = plainroot_i18n_language_tag_v1();
  const plainroot_toolkit_font_resolver_options_v1 font_options{sizeof(font_options), nullptr, language, nullptr};
  auto *fonts = plainroot_toolkit_font_set_create_v1(&font_options);
  if (!fonts) return false;
  const bool rtl = plainroot_i18n_get_layout_direction_for_tag_v1(language) == PLAINROOT_I18N_LAYOUT_DIRECTION_RTL;
  plainroot_ui_context_options_v5 options{};
  options.struct_size = sizeof(options);
  options.base.struct_size = sizeof(options.base);
  options.base.base.struct_size = sizeof(options.base.base);
  options.base.base.base.struct_size = sizeof(options.base.base.base);
  auto &base = options.base.base.base.base;
  base.struct_size = sizeof(base);
  base.language = language;
  base.text_direction = rtl ? PLAINROOT_UI_TEXT_RTL : PLAINROOT_UI_TEXT_LTR;
  context_ = plainroot_toolkit_ui_context_create_with_fonts_v1(fonts, &options);
  plainroot_toolkit_font_set_destroy(fonts);
  if (!context_) return false;

  auto *card = plainroot_ui_card_create_v1(context_, PLAINROOT_UI_CARD_ELEVATED, 0);
  auto *inset = plainroot_ui_padding_create_v1(context_, 16, 12, 16, 12, 0);
  auto *column = plainroot_ui_box_create_v1(context_, PLAINROOT_UI_AXIS_VERTICAL, 8, 0);
  auto *header = plainroot_ui_box_create_v1(context_, PLAINROOT_UI_AXIS_HORIZONTAL, 8, 0);
  const std::string_view title = _("Launcher");
  auto *heading = plainroot_ui_label_create_v1(context_, title.data(), title.size(), PLAINROOT_UI_COLOR_ON_SURFACE_V3, 1);
  const std::string_view close_label = _("Close launcher");
  auto *close_button = plainroot_ui_icon_button_create_v1(context_, PLAINROOT_UI_ICON_CLOSE,
      close_label.data(), close_label.size(), 0, [](void *data, plainroot_ui_widget *) {
        static_cast<Launcher *>(data)->hide();
      }, this);
  const std::string_view hint = picker_ ? _("Filter choices") : _("Search");
  search_ = plainroot_ui_search_field_create_v1(context_, "", 0, hint.data(), hint.size(), 1024, 0,
      [](void *data, plainroot_ui_widget *) { static_cast<Launcher *>(data)->refresh(); }, this);
  message_ = plainroot_ui_label_create_v1(context_, "", 0, PLAINROOT_UI_COLOR_ON_SURFACE_VARIANT_V3, 0);
  result_view_ = plainroot_ui_vertical_scroll_area_create_v1(context_, 0, 0, 1);
  auto *results = plainroot_ui_box_create_v1(context_, PLAINROOT_UI_AXIS_VERTICAL, 4, 0);
  if (!add(card, inset) || !add(inset, column) || !add(column, header) ||
      !add(header, heading) || !add(header, close_button) || !add(column, search_) ||
      plainroot_ui_context_set_stylesheet_v1(context_, stylesheet.data(), stylesheet.size()) != PLAINROOT_UI_RESULT_OK ||
      plainroot_ui_widget_set_style_classes_v1(card, "launcher-card", 13) != PLAINROOT_UI_RESULT_OK ||
      plainroot_ui_widget_set_style_classes_v1(close_button, "launcher-close", 14) != PLAINROOT_UI_RESULT_OK ||
      plainroot_ui_widget_set_tooltip_v1(close_button, close_label.data(), close_label.size()) != PLAINROOT_UI_RESULT_OK ||
      plainroot_ui_label_set_typography_v1(heading, PLAINROOT_UI_LABEL_TITLE_MEDIUM) != PLAINROOT_UI_RESULT_OK ||
      plainroot_ui_text_field_set_submit_callback_v1(search_, [](void *data, plainroot_ui_widget *) {
        auto &launcher = *static_cast<Launcher *>(data);
        launcher.select(launcher.selected_);
      }, this) != PLAINROOT_UI_RESULT_OK ||
      plainroot_ui_widget_set_input_callbacks_v1(search_, [](void *data, plainroot_ui_widget *,
          const plainroot_ui_event_v1 *event, uint8_t *handled) {
        if (event->type == PLAINROOT_UI_EVENT_KEY_DOWN && !event->modifiers) {
          auto &launcher = *static_cast<Launcher *>(data);
          switch (event->key) {
            case PLAINROOT_UI_KEY_UP: launcher.move_selection(-1); break;
            case PLAINROOT_UI_KEY_DOWN: launcher.move_selection(1); break;
            case PLAINROOT_UI_KEY_PAGE_UP: launcher.move_selection(-5); break;
            case PLAINROOT_UI_KEY_PAGE_DOWN: launcher.move_selection(5); break;
            default: return PLAINROOT_UI_RESULT_OK;
          }
          *handled = PLAINROOT_UI_EVENT_HANDLED;
        }
        return PLAINROOT_UI_RESULT_OK;
      }, nullptr, nullptr, this) != PLAINROOT_UI_RESULT_OK)
    return false;

  if (!picker_) {
    auto *modes = plainroot_ui_wrap_create_v1(context_, 6, 4, 0);
    if (!add(column, modes)) return false;
    const std::array<std::string_view, 4> names{_("Apps"), _("Math"), _("Unicode"), _("Fonts")};
    constexpr std::array values{Mode::apps, Mode::math, Mode::unicode, Mode::fonts};
    for (size_t index = 0; index < finders_.size(); ++index) {
      auto &finder = finders_[index];
      finder.owner = this;
      finder.mode = values[index];
      finder.widget = plainroot_ui_chip_create_v2(context_, PLAINROOT_UI_CHIP_FILTER,
          names[index].data(), names[index].size(), 0, 0, 0, [](void *data, plainroot_ui_widget *) {
            const auto &choice = *static_cast<FinderButton *>(data);
            choice.owner->set_mode(choice.mode);
          }, &finder);
      if (!add(modes, finder.widget)) return false;
    }
  }

  if (!add(column, message_) || !add(column, result_view_) || !add(result_view_, results)) return false;
  for (size_t index = 0; index < rows_.size(); ++index) {
    auto &row = rows_[index];
    row.owner = this;
    row.index = index;
    row.widget = plainroot_ui_button_create_v1(context_, "", 0, 0, [](void *data, plainroot_ui_widget *) {
      const auto &binding = *static_cast<Row *>(data);
      binding.owner->select(binding.index);
    }, &row);
    if (!add(results, row.widget) ||
        plainroot_ui_widget_set_minimum_size_v1(row.widget, 0, 44) != PLAINROOT_UI_RESULT_OK ||
        plainroot_ui_button_set_text_alignment_v1(row.widget, PLAINROOT_UI_ALIGN_START) != PLAINROOT_UI_RESULT_OK ||
        plainroot_ui_widget_set_style_classes_v1(row.widget, "launcher-result", 15) != PLAINROOT_UI_RESULT_OK ||
        plainroot_ui_widget_set_visible_v1(row.widget, false) != PLAINROOT_UI_RESULT_OK)
      return false;
  }
  return plainroot_ui_context_set_root_v1(context_, card) == PLAINROOT_UI_RESULT_OK;
}

bool Launcher::show(Mode mode, bool toggle) {
  if (window_) {
    if (toggle) hide();
    else if (mode != default_mode_) set_mode(mode);
    return true;
  }
  set_mode(mode);
  auto dismiss = +[](void *data, plainroot_toolkit_window *) -> int {
    static_cast<Launcher *>(data)->hide();
    return 1;
  };
  uint32_t width = 444;
  uint32_t height = 426;
  for (size_t index = 0; index < plainroot_toolkit_application_output_count_v1(app_); ++index) {
    plainroot_toolkit_output_v1 output{};
    output.struct_size = sizeof(output);
    if (plainroot_toolkit_application_get_output_v1(app_, index, &output) != PLAINROOT_TOOLKIT_RESULT_OK) continue;
    if (output.width_logical > 48) width = std::min(width, output.width_logical - 32);
    if (output.height_logical > 48) height = std::min(height, output.height_logical - 32);
  }
  std::array<char, 512> error{};
  plainroot_toolkit_layer_window_options_v1 layer{};
  layer.struct_size = sizeof(layer);
  layer.namespace_name = "org.plainroot.Launcher";
  layer.layer = PLAINROOT_TOOLKIT_LAYER_OVERLAY;
  layer.width = width;
  layer.height = height;
  layer.keyboard_interactivity = PLAINROOT_TOOLKIT_LAYER_KEYBOARD_EXCLUSIVE;
  layer.transparent = 1;
  layer.ui_context = context_;
  const auto layer_result = plainroot_toolkit_window_create_layer_v1(
      app_, &layer, dismiss, this, &window_, error.data(), error.size());
  if (layer_result != PLAINROOT_TOOLKIT_RESULT_OK) {
    plainroot_toolkit_window_options_v1 options{};
    options.struct_size = sizeof(options);
    options.title = _("Launcher");
    options.app_id = "org.plainroot.Launcher";
    options.initial_width = width;
    options.initial_height = height;
    options.ui_context = context_;
    (void)plainroot_ui_context_theme_color_v5(context_, PLAINROOT_UI_COLOR_SURFACE_V3, options.clear_color);
    if (plainroot_toolkit_window_create_v1(app_, &options, dismiss, this, &window_, error.data(), error.size()) !=
        PLAINROOT_TOOLKIT_RESULT_OK) {
      std::fprintf(stderr, "plainroot-launcher: %s\n", error.data());
      return false;
    }
  }

  had_focus_ = false;
  const plainroot_toolkit_shortcut_v1 escape{
      sizeof(escape), "launcher.close", nullptr, PLAINROOT_TOOLKIT_KEY_ESCAPE, 0, 0,
      [](void *data, plainroot_toolkit_application *, plainroot_toolkit_window *, const char *) {
        static_cast<Launcher *>(data)->hide();
      }, this};
  (void)plainroot_toolkit_window_set_shortcuts_v1(window_, &escape, 1);
  (void)plainroot_toolkit_window_set_keyboard_focus_callback_v1(window_, [](void *data, plainroot_toolkit_window *,
      uint32_t focused) {
    auto &launcher = *static_cast<Launcher *>(data);
    if (focused) {
      launcher.had_focus_ = true;
    } else if (launcher.had_focus_) {
      launcher.hide();
    }
  }, this);
  return true;
}

void Launcher::hide() {
  had_focus_ = false;
  if (window_) (void)plainroot_toolkit_window_destroy(std::exchange(window_, nullptr));
  if (picker_) quit();
}

void Launcher::quit() {
  plainroot_toolkit_application_quit(app_);
}

void Launcher::set_mode(Mode mode) {
  default_mode_ = mode;
  const auto hint = placeholder(mode);
  (void)plainroot_ui_widget_set_accessible_name_v1(search_, hint.data(), hint.size());
  (void)plainroot_ui_widget_set_text_v1(search_, "", 0);
  (void)plainroot_ui_widget_accessibility_perform_action_v1(search_, PLAINROOT_UI_ACCESSIBILITY_ACTION_FOCUS);
  refresh();
}

void Launcher::refresh() {
  const char *text = nullptr;
  uint32_t length = 0;
  if (plainroot_ui_text_field_get_text_v1(search_, &text, &length) != PLAINROOT_UI_RESULT_OK) return;
  const auto query = parse_query(default_mode_, {text, length});
  active_mode_ = query.mode;
  results_ = catalog_.find(query.mode, query.text, result_limit);
  selected_ = 0;
  for (const auto &finder : finders_) {
    if (finder.widget)
      (void)plainroot_ui_chip_set_selected_v1(finder.widget, finder.mode == active_mode_);
  }
  for (const auto &row : rows_) {
    const bool present = row.index < results_.size();
    if (present) {
      const auto &label = results_[row.index].label;
      (void)plainroot_ui_widget_set_text_v1(row.widget, label.data(), label.size());
    }
    (void)plainroot_ui_widget_set_visible_v1(row.widget, present);
  }
  (void)plainroot_ui_scroll_area_set_offset_v1(result_view_, 0, 0);
  (void)plainroot_ui_widget_set_visible_v1(result_view_, !results_.empty());
  if (results_.empty()) {
    show_message(query.mode != Mode::math ? _("No matches")
        : query.text.empty() ? _("Enter an expression") : _("Invalid expression"));
  } else {
    show_message(nullptr);
  }
  update_selection();
  redraw();
}

void Launcher::move_selection(int delta) {
  if (results_.empty()) return;
  selected_ = static_cast<size_t>(std::clamp(static_cast<int>(selected_) + delta, 0,
                                             static_cast<int>(results_.size()) - 1));
  update_selection();
  plainroot_ui_rect_v1 viewport{};
  plainroot_ui_rect_v1 row{};
  viewport.struct_size = sizeof(viewport);
  row.struct_size = sizeof(row);
  if (plainroot_ui_widget_bounds_v1(result_view_, &viewport) == PLAINROOT_UI_RESULT_OK &&
      plainroot_ui_widget_bounds_v1(rows_[selected_].widget, &row) == PLAINROOT_UI_RESULT_OK) {
    float x = 0;
    float y = 0;
    (void)plainroot_ui_scroll_area_get_offset_v1(result_view_, &x, &y);
    if (row.y < viewport.y)
      y += row.y - viewport.y;
    else if (row.y + row.height > viewport.y + viewport.height)
      y += row.y + row.height - viewport.y - viewport.height;
    (void)plainroot_ui_scroll_area_set_offset_v1(result_view_, x, std::max(0.0F, y));
  }
  redraw();
}

void Launcher::update_selection() {
  for (size_t index = 0; index < results_.size(); ++index)
    (void)plainroot_ui_button_set_style_v1(rows_[index].widget,
        index == selected_ ? PLAINROOT_UI_BUTTON_STYLE_FILLED_TONAL : PLAINROOT_UI_BUTTON_STYLE_FLAT);
}

void Launcher::select(size_t index) {
  if (index >= results_.size() || !window_) return;
  const auto &entry = results_[index];
  if (picker_) {
    if (std::fputs(entry.value.c_str(), stdout) == EOF || std::putchar('\n') == EOF || std::fflush(stdout) == EOF) {
      show_message(_("Could not write the selection."));
      redraw();
      return;
    }
    status_ = 0;
  } else if (entry.application) {
    g_autoptr(GError) error = nullptr;
    if (!g_app_info_launch(entry.application.get(), nullptr, nullptr, &error)) {
      show_message(_("Could not launch the application."));
      redraw();
      return;
    }
    catalog_.remember(entry);
  } else if (!copy_text(app_, entry.value)) {
    show_message(_("Could not copy the result."));
    redraw();
    return;
  }
  hide();
}

void Launcher::show_message(const char *message) {
  (void)plainroot_ui_widget_set_text_v1(message_, message, message ? std::strlen(message) : 0);
  (void)plainroot_ui_widget_set_visible_v1(message_, message != nullptr);
}

void Launcher::redraw() {
  if (window_) (void)plainroot_toolkit_window_request_redraw(window_);
}

}  // namespace plainroot::launcher
