#include "launcher.hpp"

#include <plainroot/i18n/i18n.h>
#include <glib-unix.h>

#include <array>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#define _(message) plainroot_i18n_gettext_v1("plainroot-launcher", message)

namespace {

constexpr char application_id[] = "org.plainroot.Launcher";
using plainroot::launcher::Launcher;
using plainroot::launcher::Mode;

std::optional<Mode> finder_mode(std::string_view name) {
  if (name == "desktop") return Mode::apps;
  if (name == "math") return Mode::math;
  if (name == "unicode") return Mode::unicode;
  if (name == "font") return Mode::fonts;
  return std::nullopt;
}

int fail(const char *message, const char *detail = nullptr) {
  if (detail && *detail) std::fprintf(stderr, "plainroot-launcher: %s (%s)\n", message, detail);
  else std::fprintf(stderr, "plainroot-launcher: %s\n", message);
  return 1;
}

void usage(FILE *out) {
  std::fprintf(out, "%s\n\n", _("Usage: plainroot-launcher [OPTIONS]"));
  std::fprintf(out, "  -d, --daemon       %s\n", _("Start without opening a window."));
  std::fprintf(out, "  -t, --toggle       %s\n", _("Open or close the launcher."));
  std::fprintf(out, "  -f, --finder NAME  %s\n", _("Open a finder: desktop, math, unicode, or font."));
  std::fprintf(out, "  --quit             %s\n", _("Stop the running launcher."));
  std::fprintf(out, "  -m, --dmenu        %s\n", _("Read choices from standard input and print the selected line."));
}

bool read_choices(std::vector<std::string> &choices) {
  std::array<char, 4098> line{};
  while (std::cin.getline(line.data(), line.size())) {
    auto length = static_cast<size_t>(std::cin.gcount()) - (std::cin.eof() ? 0U : 1U);
    if (length && line[length - 1] == '\r') --length;
    if (!length) continue;
    if (choices.size() == 10000 || length > 4096 || !g_utf8_validate(line.data(), length, nullptr))
      return false;
    choices.emplace_back(line.data(), length);
  }
  return std::cin.eof() && !std::cin.bad();
}

int run(int argc, char **argv) {
  std::array<char, 512> error{};
  const plainroot_i18n_options_v1 i18n_options{sizeof(i18n_options), nullptr, nullptr};
  if (plainroot_i18n_initialize_v1(&i18n_options, error.data(), error.size()) != PLAINROOT_I18N_RESULT_OK ||
      plainroot_i18n_bind_domain_v1("plainroot-launcher", nullptr, error.data(), error.size()) != PLAINROOT_I18N_RESULT_OK)
    return fail(_("Could not initialize the launcher."), error.data());

  bool daemon = false;
  bool stop = false;
  bool picker = false;
  bool toggle = false;
  const char *finder = "desktop";
  for (int index = 1; index < argc; ++index) {
    const std::string_view argument = argv[index];
    if (argument == "-h" || argument == "--help") {
      usage(stdout);
      return 0;
    }
    if (argument == "-d" || argument == "--daemon") daemon = true;
    else if (argument == "--quit") stop = true;
    else if (argument == "--pick" || argument == "-m" || argument == "--dmenu") picker = true;
    else if (argument == "-t" || argument == "--toggle") toggle = true;
    else if ((argument == "-f" || argument == "--finder") && index + 1 < argc) finder = argv[++index];
    else {
      usage(stderr);
      return 2;
    }
  }
  const auto mode = finder_mode(finder);
  if (!mode || static_cast<int>(daemon) + static_cast<int>(stop) + static_cast<int>(picker) > 1 ||
      ((daemon || stop || picker) && (toggle || *mode != Mode::apps))) {
    usage(stderr);
    return 2;
  }
  std::vector<std::string> choices;
  if (picker && !read_choices(choices))
    return fail(_("Choose up to 10,000 UTF-8 lines with at most 4,096 bytes each."));
  if (picker && choices.empty()) return 1;

  g_autoptr(GApplication) bus = nullptr;
  if (!picker) {
    bus = g_application_new(application_id, G_APPLICATION_DEFAULT_FLAGS);
    g_autoptr(GError) bus_error = nullptr;
    if (!g_application_register(bus, nullptr, &bus_error))
      return fail(_("Could not connect to the launcher service."), bus_error->message);
    if (g_application_get_is_remote(bus)) {
      if (stop) g_action_group_activate_action(G_ACTION_GROUP(bus), "quit", nullptr);
      else if (!daemon)
        g_action_group_activate_action(G_ACTION_GROUP(bus), "show", g_variant_new("(sb)", finder, toggle));
      if (!g_dbus_connection_flush_sync(g_application_get_dbus_connection(bus), nullptr, &bus_error))
        return fail(_("Could not connect to the launcher service."), bus_error->message);
      return 0;
    }
    if (stop) return 0;
  }

  plainroot_toolkit_application_options_v1 options{};
  options.struct_size = sizeof(options);
  options.flags = picker ? 0U : static_cast<uint32_t>(PLAINROOT_TOOLKIT_APPLICATION_KEEP_ALIVE);
  const std::unique_ptr<plainroot_toolkit_application, decltype(&plainroot_toolkit_application_destroy)> app(
      plainroot_toolkit_application_create_v1(&options, error.data(), error.size()), plainroot_toolkit_application_destroy);
  if (!app) return fail(_("Could not initialize the launcher."), error.data());

  Launcher launcher(app.get(), picker, std::move(choices));
  if (!launcher.initialize()) return fail(_("Could not initialize the launcher."));
  if (bus) {
    const GActionEntry actions[]{
        {"quit", +[](GSimpleAction *, GVariant *, gpointer data) {
          static_cast<Launcher *>(data)->quit();
        }, nullptr, nullptr, nullptr, {}},
        {"show", +[](GSimpleAction *, GVariant *value, gpointer data) {
          const char *finder = nullptr;
          gboolean toggle = false;
          g_variant_get(value, "(&sb)", &finder, &toggle);
          if (const auto mode = finder_mode(finder)) {
            try {
              if (static_cast<Launcher *>(data)->show(*mode, toggle)) return;
            } catch (const std::exception &error) {
              fail(_("Could not open the launcher."), error.what());
              return;
            }
            fail(_("Could not open the launcher."));
          }
        }, "(sb)", nullptr, nullptr, {}},
    };
    g_action_map_add_action_entries(G_ACTION_MAP(bus), actions, G_N_ELEMENTS(actions), &launcher);
    g_signal_connect(bus, "activate", G_CALLBACK(+[](GApplication *, gpointer data) {
      try {
        if (static_cast<Launcher *>(data)->show(Mode::apps)) return;
      } catch (const std::exception &error) {
        fail(_("Could not open the launcher."), error.what());
        return;
      }
      fail(_("Could not open the launcher."));
    }), &launcher);
  }

  if (!daemon && !launcher.show(picker ? Mode::choices : *mode)) return fail(_("Could not open the launcher."));
  auto quit = +[](gpointer data) -> gboolean {
    static_cast<Launcher *>(data)->quit();
    return G_SOURCE_CONTINUE;
  };
  const unsigned sigint = g_unix_signal_add(SIGINT, quit, &launcher);
  const unsigned sigterm = g_unix_signal_add(SIGTERM, quit, &launcher);
  const auto result = plainroot_toolkit_application_run_v1(app.get(), error.data(), error.size());
  g_source_remove(sigint);
  g_source_remove(sigterm);
  if (bus) {
    g_signal_handlers_disconnect_by_data(bus, &launcher);
    g_action_map_remove_action(G_ACTION_MAP(bus), "quit");
    g_action_map_remove_action(G_ACTION_MAP(bus), "show");
  }
  if (result != PLAINROOT_TOOLKIT_RESULT_OK)
    return fail(_("The launcher stopped unexpectedly."), error.data());
  return launcher.status();
}

}  // namespace

int main(int argc, char **argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception &error) {
    return fail(_("The launcher stopped unexpectedly."), error.what());
  }
}
