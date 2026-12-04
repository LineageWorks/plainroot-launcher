project(
  'plainroot-launcher',
  'cpp',
  version: '0.1.0',
  license: 'GPL-3.0-or-later',
  license_files: ['LICENSE'],
  meson_version: '>= 1.3.0',
  default_options: ['warning_level=3', 'cpp_std=c++23', 'buildtype=debugoptimized'],
)

catalog_deps = [
  dependency('gio-unix-2.0', version: '>= 2.74'),
  dependency('fontconfig'),
  dependency('icu-uc'),
  dependency('libqalculate'),
]
launcher_deps = catalog_deps + [
  dependency('plainroot-toolkit', version: '>= 0.25.0'),
  dependency('plainroot-ui', version: '>= 0.39.0'),
  dependency('plainroot-i18n', version: '>= 0.1.0'),
]

executable(
  'plainroot-launcher',
  ['src/main.cpp', 'src/launcher.cpp', 'src/catalog.cpp'],
  dependencies: launcher_deps,
  install: true,
)

subdir('po')
install_data('data/org.plainroot.Launcher.desktop', install_dir: get_option('datadir') / 'applications')

catalog_test = executable(
  'plainroot-launcher-catalog-test',
  ['tests/catalog_test.cpp', 'src/catalog.cpp'],
  include_directories: include_directories('src'),
  dependencies: catalog_deps,
)
test('Launcher catalog', catalog_test)
