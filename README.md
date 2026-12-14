<p align="center">
  <img src="branding/caelestiagram-mark-transparent.png" alt="CaelestiaGram" width="128" />
</p>

<h1 align="center">CaelestiaGram</h1>

<p align="center">
  <strong>A fast, expressive, Material Design 3 Telegram desktop client built for Linux power users.</strong>
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPLv3-blue?style=flat-square" alt="License: GPLv3" /></a>
  <img src="https://img.shields.io/badge/Linux-Wayland%20%26%20X11-1793D1?style=flat-square&logo=linux&logoColor=white" alt="Linux: Wayland & X11" />
  <img src="https://img.shields.io/badge/C%2B%2B20-Qt6-41CD52?style=flat-square&logo=qt&logoColor=white" alt="C++20 & Qt6" />
  <img src="https://img.shields.io/badge/UI-Material%20Design%203-A8C7FA?style=flat-square" alt="Material Design 3" />
  <a href="https://github.com/cipheroute/CaelestiaGram/stargazers"><img src="https://img.shields.io/github/stars/cipheroute/CaelestiaGram?style=flat-square" alt="GitHub Stars" /></a>
</p>

<p align="center">
  <strong>English</strong> · <a href="README.ru.md">Русский</a>
</p>

<p align="center">
  <a href="#features">Features</a> ·
  <a href="#screenshots">Screenshots</a> ·
  <a href="#compatibility">Compatibility</a> ·
  <a href="#installation-linux">Installation</a> ·
  <a href="#building-from-source-linux">Building</a> ·
  <a href="#inspiration--credits">Credits</a> ·
  <a href="#license">License</a>
</p>

---

## Why CaelestiaGram

**CaelestiaGram** combines native C++20/Qt6 performance with a cohesive **Material Design 3** visual language, spring-driven motion, and deep Linux desktop integration. Everything runs natively without Electron overhead — responsive on launch, ultra-smooth in motion, and built around power-user workflows.

---

## Screenshots

<p align="center">
  <img src="docs/screenshots/main-chat.png" alt="CaelestiaGram Main Workspace" width="920" />
</p>

<table align="center">
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/settings.png" alt="CaelestiaGram Settings" /><br />
      <sub><strong>CaelestiaGram Settings</strong> — Dynamic MD3 palette &amp; quick actions</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/appearance.png" alt="Material Design 3 & Theme Engine" /><br />
      <sub><strong>Appearance &amp; Theme</strong> — MD3 theme engine &amp; live preview</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/privacy.png" alt="Privacy & Ghost Mode" /><br />
      <sub><strong>Privacy &amp; Protection</strong> — Ghost mode, deleted log &amp; anti-tracking</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/command-palette.png" alt="Command Palette" /><br />
      <sub><strong>Command Palette (Ctrl+Shift+P)</strong> — Keyboard-first actions &amp; presets</sub>
    </td>
  </tr>
</table>

---

## Features

### Design & Motion

| Feature | Description |
| --- | --- |
| **Material Design 3 & Caelestia Theme Engine** | Dynamic color palettes, unified surface elevation, custom app icons, refined folder rail, and cohesive settings cards. |
| **Expressive Motion & Ultra-Smooth UI** | Spring-physics transitions across chats, settings, and overlays; smooth animated `ChatTabBar` show/hide; elastic scrolling without first-open micro-stutters. |

### Workspace & Productivity

| Feature | Description |
| --- | --- |
| **Chat Tabs (`ChatTabBar`)** | Browser-style tab strip for open chats with smooth animated collapse/expand and right-click context menu. |
| **Unified Channel Feed (`Ctrl+Shift+F`)** | Read all subscribed channels in a single streamlined feed. |
| **Command Palette (`Ctrl+Shift+P`)** | Instant keyboard-first navigation across chats, actions, and settings. |
| **Open Chats Switcher (`Ctrl+Shift+B`)** | Quick switcher for active conversations and workspace state. |
| **Power-User Ergonomics** | Behavior profiles, configurable undo-send delay, customizable sidebar/folders, and clean forum topic layouts across all widths. |

### Privacy & Security

| Feature | Description |
| --- | --- |
| **Ghost Mode** | Granular control over read receipts, online status, and typing indicators. |
| **Deleted & Edited Message History** | Preserve a local history of deleted and edited messages. |
| **Streamer Mode** | Instantly mask sensitive chats, names, and notifications on screen. |
| **Transparent E2EE & Peer Details** | Built-in end-to-end encryption layer and detailed user/chat ID & DC inspection. |

### Smart Features & Linux Integration

| Feature | Description |
| --- | --- |
| **Local AI (Ollama)** | Private on-device AI assistance integrated directly inside the client. |
| **Extreme Media Boost & Translation** | Accelerated media downloads/uploads and flexible translation providers. |
| **PipeWire Audio Ducking** | Native Linux audio ducking during voice messages and calls. |
| **Desktop IPC & Backups** | Native IPC hooks for Linux shells (Hyprland / Caelestia Shell) and one-click settings export/backup. |

---

## Compatibility

- **Hyprland (Wayland):** Primary development environment — actively tested and verified to work smoothly.
- **Caelestia Shell (Optional):** Works both **with** and **without** Caelestia Shell installed. When present, dynamic Material Design 3 palettes are picked up automatically from `~/.local/state/caelestia/scheme.json`; without it, CaelestiaGram runs standalone with built-in palettes.
- **Other WMs / DEs (Sway, KDE, GNOME, X11):** Technically supported by the underlying Qt6 / Telegram Desktop stack, but not actively tested — bug reports and PRs are welcome.

---

## Installation (Linux)

### Quick install (prebuilt binary)

Requires `curl`, `tar`, `xz` (or `zstd`), and `sha256sum`:

```bash
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash
```

Cross-distro releases on `x86_64` (`glibc 2.28+`: Ubuntu, Debian, Fedora, Mint, Arch) ship as both a portable `.tar.xz` archive (installed by `install.sh` with a `~/.local/bin/caelestia-gram` wrapper) and a standalone `.AppImage` — both with SHA-256 verified built-in auto-updates. For non-`x86_64` architectures or older base systems, build from source instead.

During installation, the script asks whether to enable **automatic update checks** from GitHub Releases (`[Y/n]`). You can also set it non-interactively or toggle it anytime in **Settings → CaelestiaGram → System, backups & IPC**:

```bash
# Enable automatic update checks without prompting
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --autoupdate

# Disable automatic update checks (zero background update requests)
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --no-autoupdate

# Install a specific release tag (leading 'v' is optional, e.g. v7.4.7.3 or 7.4.7.3)
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --version v7.4.7.3

# Build and install directly from source (requires toolchain + .deps/ prepared)
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --from-source

# Uninstall (keeps your Telegram tdata account folder untouched)
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --uninstall
```

All downloaded updates are verified against `SHA256SUMS` before replacing the binary.

### Arch Linux (PKGBUILD)

```bash
cd packaging/arch
makepkg -si
```

---

## Building from Source (Linux)

### Prerequisites & `.deps/`

Before building (either manually with `scripts/build.sh` or via `install.sh --from-source`), make sure you have:

- **Build toolchain:** `git`, `cmake`, `ninja`, `clang`, `clang++`, `mold`, `ccache`, plus Qt6 and Telegram Desktop system development packages.
- **Prebuilt `.deps/` libraries** (excluded from Git via `.gitignore` and not cloned by `git clone --recursive`):
  - `.deps/td/install/lib/cmake/tde2e` (`tde2e`)
  - `.deps/wallet-engine-0.0.7/install` (`wallet_engine`)
  - `.deps/tg_owt-r500/usr/lib/cmake/tg_owt` (or a system-installed `tg_owt`)

Both `scripts/build.sh` and `install.sh --from-source` verify the toolchain and `.deps/` paths upfront before running CMake.

### 1. Clone the repository

```bash
git clone --recursive https://github.com/cipheroute/CaelestiaGram.git
cd CaelestiaGram
```

### 2. Optional: configure Telegram API credentials

Create a `.env.local` file in the repository root with your API credentials from [my.telegram.org](https://my.telegram.org):

```env
TDESKTOP_API_ID=your_api_id
TDESKTOP_API_HASH=your_api_hash
```

> If `.env.local` is omitted, `scripts/build.sh` automatically falls back to `TDESKTOP_API_TEST=ON`.

### 3. Build

`scripts/build.sh` manages `ccache`, `mold`, and RAM-aware `systemd` cgroup budgets automatically:

```bash
# Fast development build (build-dev/)
./scripts/build.sh --fast

# Full release build (build/)
./scripts/build.sh --release

# Low-priority background build while gaming
./scripts/build.sh --gaming
```

---

## Manual Upstream Sync

<details>
<summary>Standalone repository workflow for merging upstream updates</summary>

CaelestiaGram and [`caelestia-lib_ui`](https://github.com/cipheroute/caelestia-lib_ui) are maintained as standalone repositories (`origin`) with a clean history and synced manually with upstream (`upstream`) via patches or cherry-picks:

```bash
# Root repository (apply upstream commits or diff patches manually)
git fetch upstream
git cherry-pick <commit>   # or: git apply <upstream.patch>

# UI library submodule
git -C Telegram/lib_ui fetch upstream
git -C Telegram/lib_ui cherry-pick <commit>
```

</details>

---

## Inspiration & Credits

- **[Caelestia Shell](https://github.com/caelestia-dots/shell)** — Huge thanks to the Caelestia Shell project and its authors for the visual direction, Material Design 3 aesthetics, and ecosystem that directly inspired CaelestiaGram.
- **Telegram Desktop & `lib_ui`** — The open-source C++/Qt6 foundation powering the core client.

---

## License

CaelestiaGram is licensed under the **GNU General Public License v3.0** with the OpenSSL exception. See [LICENSE](LICENSE) for details.

Built on the open-source foundation of Telegram Desktop and `lib_ui`.
