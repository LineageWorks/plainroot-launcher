# Plainroot Launcher

Plainroot Launcher is a keyboard-first Wayland launcher and picker for
PlainrootDE. It uses Plainroot Toolkit for the window and session theme and GIO
to discover and launch visible desktop entries. It runs as one resident
process on the session bus. A centered overlay appears on compositors with
layer shell. Other Wayland compositors use a regular window.

## Use

Run `plainroot-launcher` to open the launcher. Type to search desktop entry
names and keywords. Up and Down change the selected result, Enter activates
it, and Escape dismisses the window. Results can also be clicked. The list
shows up to 32 matches per query. Frequently launched applications rank
higher when matches are otherwise equivalent.

Use the finder buttons or type one of these prefixes in the search field.

| Prefix | Finder | Enter |
| --- | --- | --- |
| | Desktop applications | Launch the selected application |
| `=` | Arithmetic and common math functions | Copy the result |
| `.` | Unicode and emoji names or a `U+…` code point | Copy the character |
| `'` | Installed font families | Copy the family name |

`plainroot-launcher --finder math` opens a specific finder directly.
Finder names are `desktop`, `math`, `unicode`, and `font`.

Bind `plainroot-launcher --toggle` to a compositor shortcut. For example, in a
Hyprland configuration using the Lua API:

```lua
hl.bind("SUPER + SPACE", hl.dsp.exec_cmd("plainroot-launcher --toggle"))
```

Run `plainroot-launcher --daemon` from your session's startup configuration to
initialize it without opening a window. Use `plainroot-launcher --quit` to
stop it. The locale is chosen when the resident process starts. Launch
counts live in `$XDG_STATE_HOME/plainroot/launcher/history.ini`, falling back
to `~/.local/state`.

For a one-shot picker, pipe in UTF-8 lines. It prints the original selected
line and exits with status 1 when dismissed without a selection.

```sh
printf '%s\n' 'First choice' 'Second choice' | plainroot-launcher --dmenu
```

## Build

The launcher uses Plainroot Toolkit, UI, and I18n, plus GIO, Fontconfig, ICU,
and libqalculate. Meson installs the executable, desktop entry, and
translations. With the Plainroot libraries installed:

```sh
meson setup build
meson compile -C build
meson test -C build
```

When this repository is checked out in the PlainrootDE Desktop workspace
and the sibling Plainroot API projects have been built:

```sh
just build
just --set locale en run
just test
```

The workspace build uses Desktop's build directory and uninstalled API
packages. Supported locale selectors are `system`, `en`, `de`, `ru`, `ar`,
and `he`.
