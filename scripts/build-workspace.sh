#!/usr/bin/env bash
set -euo pipefail

launcher_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
desktop_root="$(dirname -- "$launcher_root")"
source "$desktop_root/scripts/workspace-paths.sh"

build_root="$(workspace_build_root "$desktop_root")"
launcher_build="$build_root/plainroot-launcher"
pkg_dirs=()
for project in "${API_PROJECTS[@]}"; do
  pkg_dirs+=("$API_BUILD_ROOT/$project/meson-uninstalled")
done
pkg_path="$(IFS=:; printf '%s' "${pkg_dirs[*]}")"
if ! plainroot_meson_ninja_tree_ready "$launcher_build"; then
  plainroot_meson_configure "$launcher_root" "$launcher_build" \
    --prefix "${PLAINROOT_PREFIX:-/usr}" -Dpkg_config_path="$pkg_path"
fi
meson compile -C "$launcher_build"

if [[ "${1:-}" == --test ]]; then
  shift
  use_workspace_libraries "$build_root"
  test_runner="$(plainroot_shared_script "$desktop_root" bin/meson-tests)"
  exec "$test_runner" "$launcher_build" "$@"
fi
