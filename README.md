# Wallfold

A wallpaper picker for Linux and macOS: browse albums as cover flow, stack, deck, editorial and more, see each wallpaper live, set it with one key.

![Wallfold album picker](docs/poster.jpg)

- Switch between Cover flow, Strip, Stack, Deck, Diagonal, Dock, Editorial and One screen. Wallfold remembers the layout.
- Preview a picture full screen. Press Enter to set the original, or Space to shuffle the album.
- Step through the shuffle from a shortcut. Go back if you skipped a favorite.
- Keep your folders as they are. Wallfold builds covers and caches smaller previews.

![Switching layouts and previewing wallpapers](docs/demo.webp)

## Desktops

Tested on **KDE Plasma 6 (Wayland)**. Other Linux desktops and macOS have setters too, but they are untested for now. Reports and fixes are welcome.

## Build and install

Use Qt **6.9 or later**, CMake 3.21 or later and a C++17 compiler. Install the packages for your system. Run the Linux package commands as root.

**Arch Linux** ([Qt image formats](https://archlinux.org/packages/extra/x86_64/qt6-imageformats/))

```sh
pacman -Syu --needed base-devel git cmake ninja qt6-base qt6-declarative qt6-shadertools qt6-imageformats
```

There's also a [wallfold-git PKGBUILD](packaging/linux/PKGBUILD).

**Fedora 42+** ([Qt shader tools](https://packages.fedoraproject.org/pkgs/qt6-qtshadertools/qt6-qtshadertools-devel/))

```sh
dnf install git gcc-c++ cmake ninja-build qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtshadertools-devel qt6-qtimageformats qt6-qtwayland
```

**Ubuntu 25.10+**. Debian 13 and Ubuntu 25.04 ship Qt 6.8, which is too old.

```sh
apt update && apt install git build-essential cmake ninja-build qt6-base-dev qt6-declarative-dev \
  qt6-shadertools-dev qt6-image-formats-plugins qt6-wayland qml6-module-qtquick \
  qml6-module-qtquick-window qml6-module-qtquick-effects qml6-module-qtqml-workerscript
```

**macOS** with Xcode Command Line Tools and [Homebrew Qt](https://formulae.brew.sh/formula/qt)

```sh
brew install qt cmake ninja
```

**Build as your regular user** on any platform.

```sh
git clone https://github.com/ChiragM999/wallfold.git
cd wallfold
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$HOME/.local"
"$HOME/.local/bin/wallfold" --version
```

The build prints some QML compiler warnings. They are expected.

Put `~/.local/bin` on your desktop session's PATH. Linux also gets an app launcher. On macOS the bundle is `~/.local/wallfold.app`. Keep Homebrew Qt installed.

Set `-DWALLFOLD_TESTS=OFF` to skip tests or `-DWALLFOLD_RECORDER=ON` to build the [demo recorder](tools/record/README.md).

## First run

Put a few JPEG, PNG or WebP files in a `Wallpapers` folder inside your Pictures folder. Each subfolder is an album. Nested folders stay in that album. **All** includes loose pictures too. Hidden files and directories are skipped.

```sh
wallfold pick
```

Wallfold finds your Pictures folder from your desktop's settings (`XDG_PICTURES_DIR` on Linux) and tries its `Wallpapers` subfolder first, then a `Wallpapers` folder in your home folder. As a last resort it uses Pictures itself if it contains 1–2,000 images across all depths. It saves the first match in the config. Set `root` yourself for a bigger library or a different path.

Covers appear automatically. Smaller copies are made in the background. Run `wallfold index` after adding pictures to refresh the picker.

## Keys

| Key | Action |
| --- | --- |
| Left / Right | Move between cards |
| Enter | Open the album or set the focused wallpaper |
| Hold Ctrl | Hide the controls to peek |
| Space | Shuffle the focused album and set a wallpaper |
| Tab / Shift+Tab | Next or previous layout |
| A–Z | Jump to the next matching album in the album view or One screen |
| Up / Down | Change albums in One screen |
| Home / End | First or last card |
| Esc / Backspace | Back to albums, then exit. In One screen, exit directly. |

Scroll to browse. Click a card to focus it, then click again to open or set it.

## Global shortcuts

Bind `wallfold pick` to a free key combination. If your desktop can't find Wallfold, use the full executable path. Repeat with `wallfold next` or `wallfold prev` to rotate without opening the picker.

| Desktop | Where to bind |
| --- | --- |
| [KDE](https://docs.kde.org/stable_kf6/en/plasma-desktop/kcontrol/keys/index.html) | System Settings → Keyboard → Shortcuts → Add New. Choose the Wallfold app or add a command. |
| [GNOME](https://help.gnome.org/gnome-help/keyboard-shortcuts-set.html) | Settings → Keyboard → View and Customize Shortcuts → Custom Shortcuts. Add the command and set a shortcut. |
| sway | Add `bindsym $mod+Shift+w exec wallfold pick` to `~/.config/sway/config` and reload. |
| [Hyprland](https://wiki.hypr.land/configuring/core/binds/) | In Lua use `hl.bind("SUPER + SHIFT + W", hl.dsp.exec_cmd("wallfold pick"))`. In hyprlang use `bind = SUPER SHIFT, W, exec, wallfold pick`. |
| [macOS](https://support.apple.com/en-gb/guide/shortcuts-mac/apd163eb9f95/mac) | In Shortcuts, create a Run Shell Script action with `"$HOME/.local/bin/wallfold" pick`. Open Details and choose Add Keyboard Shortcut. Turn on Shortcuts → Settings → Advanced → Allow Running Scripts first. |

## Config

Edit `~/.config/wallfold/config.ini`. Only include what you want to change.

```ini
[paths]
root=~/path/to/your/wallpapers

[covers]
format=auto

[formats]
All=grid
```

Use absolute paths or start with `~/`. Double-quote paths containing commas. Linux respects absolute `XDG_CONFIG_HOME`, `XDG_CACHE_HOME` and `XDG_STATE_HOME` overrides.

| Section | Keys | Defaults |
| --- | --- | --- |
| `[paths]` | `root` | Discovered on first run |
| | `state` | `~/.local/state/wallfold/state.json` |
| | `previews`, `screens`, `covers` | Same-named folders inside `~/.cache/wallfold` |
| `[previews]` | `width`, `height`, `quality` | 1024, 576, 85 |
| `[screens]` | `width`, `height`, `quality` | 1920, 1080, 90 |
| `[covers]` | `width`, `height`, `quality` | 960, 540, 88 |
| | `format` | `auto` picks a stable style per album |
| `[backdrop]` | `width`, `height`, `quality` | 480, 270, 92. Stored with covers. |
| `[formats]` | Album name, including `All` | Inherit the cover format |
| `[setter]` | `backend` | Empty for automatic detection. Or one of `kde`, `gnome`, `cinnamon`, `mate`, `xfce`, `sway`, `hyprpaper`, `hyprpaper-legacy`, `awww`, `swww`, `lxqt`, `lxde`, `feh`, `portal`, `macos`. |
| | `command` | Empty. On Linux, overrides the backend. |

macOS uses `~/Library/Caches/wallfold` and `~/Library/Application Support/wallfold/state.json`. The config stays under `~/.config` or `XDG_CONFIG_HOME`.

Sizes are positive pixel counts. JPEG quality runs from 0 to 100. Cover formats are `auto`, `bento`, `slices`, `diagonal`, `collage` and `grid`. Use dedicated cache folders. Wallfold replaces old backdrops there.

A custom setter runs directly, without a shell. Include `{path}` in an argument. Wallfold substitutes the full image path after splitting the arguments. Escape double quotes as `\"` in the INI file to group words.

```ini
[setter]
command=feh --no-fehbg --bg-fill {path}
```

## CLI

| Command | What it does |
| --- | --- |
| `wallfold pick` or `wallfold album` | Open the picker |
| `wallfold album "Album name"` | Start a new shuffle in that album |
| `wallfold next` / `wallfold prev` | Advance the shuffle or go back in history |
| `wallfold index` | Make missing copies and refresh the picker before returning |
| `wallfold prepare` | Refresh the picker and start missing copies in the background |
| `wallfold -h` / `wallfold --help` / `wallfold --version` | Print usage or version |

## Licence

[GNU GPL version 3 or later](LICENSE).
