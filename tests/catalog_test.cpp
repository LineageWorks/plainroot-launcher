#include "catalog.hpp"

#include <glib.h>

#include <filesystem>
#include <string>
#include <string_view>

using plainroot::launcher::Catalog;
using plainroot::launcher::Mode;
using plainroot::launcher::parse_query;

namespace {

void assert_first(Catalog &catalog, Mode mode, std::string_view query, const char *expected) {
  const auto matches = catalog.find(mode, query, 10);
  g_assert_false(matches.empty());
  g_assert_cmpstr(matches.front().value.c_str(), ==, expected);
}

void desktop(const std::filesystem::path &directory, const char *id, const char *name,
             const char *extra) {
  const auto path = directory / id;
  const std::string content = std::string("[Desktop Entry]\nType=Application\nName=") + name +
      "\nExec=true\n" + extra;
  g_assert_true(g_file_set_contents(path.c_str(), content.c_str(), content.size(), nullptr));
}

}  // namespace

int main() {
  g_autofree char *temporary = g_dir_make_tmp("plainroot-launcher-test-XXXXXX", nullptr);
  g_assert_nonnull(temporary);
  const std::filesystem::path root(temporary);
  const auto applications = root / "data/applications";
  std::filesystem::create_directories(applications);
  desktop(applications, "browser.desktop", "Café Browser", "Keywords=web;internet;\n");
  desktop(applications, "editor.desktop", "Text Editor", "");
  desktop(applications, "hidden.desktop", "Hidden", "NoDisplay=true\n");
  g_setenv("XDG_DATA_HOME", (root / "data").c_str(), true);
  g_setenv("XDG_DATA_DIRS", (root / "empty").c_str(), true);
  g_setenv("XDG_STATE_HOME", (root / "state").c_str(), true);
  {
    Catalog catalog;
    assert_first(catalog, Mode::apps, "cafe", "browser.desktop");
    assert_first(catalog, Mode::apps, "txed", "editor.desktop");
    assert_first(catalog, Mode::apps, "internet", "browser.desktop");
    g_assert_true(catalog.find(Mode::apps, "hidden", 10).empty());

    const auto editor = catalog.find(Mode::apps, "text editor", 1);
    g_assert_cmpuint(editor.size(), ==, 1);
    catalog.remember(editor.front());
    assert_first(catalog, Mode::apps, "", "editor.desktop");

    const auto expression = parse_query(Mode::apps, "  = 2 + 3 * 4 ");
    g_assert_true(expression.mode == Mode::math);
    assert_first(catalog, expression.mode, expression.text, "14");
    g_assert_true(catalog.find(Mode::math, "1 / 0", 10).empty());
    g_assert_true(catalog.find(Mode::math, "save(1)", 10).empty());
    g_assert_true(catalog.find(Mode::math, "sqrt(9)", 10).size() == 1);

    assert_first(catalog, Mode::unicode, "U+2605", "★");
    assert_first(catalog, Mode::unicode, "grinning face", "😀");
    g_assert_true(catalog.find(Mode::unicode, "U+D800", 10).empty());
    g_assert_true(parse_query(Mode::apps, "'serif").mode == Mode::fonts);
    g_assert_true(parse_query(Mode::apps, ".star").mode == Mode::unicode);
  }
  {
    Catalog catalog;
    assert_first(catalog, Mode::apps, "", "editor.desktop");
    Catalog picker({"First choice", "Another choice", "= 7"});
    assert_first(picker, Mode::choices, "", "First choice");
    assert_first(picker, Mode::choices, "anothr", "Another choice");
    g_assert_true(parse_query(Mode::choices, "= 7").mode == Mode::choices);
  }
  std::filesystem::remove_all(root);
}
