# CaelestiaGram area map (`SourceFiles/caelestia`)

This map covers CaelestiaGram's own modules under `Telegram/SourceFiles/caelestia/`, the dedicated settings section, the upstream hook points, and the local agent tooling for fast navigation and diagnostics.

## Modules

| File(s) | Responsibility |
| --- | --- |
| `caelestia_config.{h,cpp}` | Central JSON config in `tdata/caelestia_features.json` (`Config::Instance()`, `Bool`/`Int`/`String`/`Set`, `rpl` change streams), Ghost Mode helpers (`GhostKeys`, `GhostForPeer`, `AllowGhostRead`/`ConsumeGhostRead`), anti-recall/edit history flags, zalgo filter, inline math, URL tracking stripper, peer notes, snippets, decoy mode, rules matching, unread-badge hiding flags. |
| `caelestia_theme.{h,cpp}` | Material Design 3 `ThemeManager`: auto-syncs `~/.local/state/caelestia/scheme.json` when Caelestia Shell is installed, falls back to built-in palettes, manages floating panels / pill composer / expressive bubbles / adaptive chat accent, exposes MD3 surface/primary/container colors and `AttachCardOverlay`. |
| `caelestia_tabs.{h,cpp}` | Browser-style `ChatTabBar` widget with animated show/hide, scrolling, hover/close states, and context menu. |
| `caelestia_streamer.{h,cpp}` | Streamer Mode and `CAELESTIA_DEMO_MODE=1`: per-chat-type masking (private/bot/group/channel avatar/name/text), phone/username/ID masking, shown/hidden peer exceptions, redacted-bar and placeholder avatar painting, notification muting. |
| `caelestia_menu.{h,cpp}` | Extra message context-menu actions (`AddMessageMenuActions`), customizable quick-action row (`ApplyQuickActions`), Edit History viewer (`ShowEditHistoryBox`), and Deleted Log viewer (`ShowDeletedLogBox`). |
| `caelestia_navigation.{h,cpp}` | Sidebar menu layout customization (`ApplyMenuLayout` for ordering/hiding items) and navigation settings builder (`FillSettings`). |
| `caelestia_feed.{h,cpp}` | Channel Feed section (`FeedMemento`, `FeedSection`) with All/Unread/Media/Hidden filters. |
| `caelestia_html_export.{h,cpp}` | Exporting single or selected messages to standalone themed HTML files. |
| `caelestia_innovations.{h,cpp}` | Background innovations (`StartInnovations`, PipeWire audio ducking, undo send), smart search (`ShowSmartSearchBox`), per-peer scratchpad, code diff box, split view, phishing URL detector, decoy settings, auto-reply/VIP rules, EXIF stripping, ffmpeg media conversion. |
| `caelestia_e2ee.{h,cpp}` | Local passphrase-based E2EE message encryption/decryption (` 🔒cg1:` prefix) and key dialog (`ShowKeyBox`). |
| `caelestia_ai.{h,cpp}` | Local/custom OpenAI-compatible AI helpers: chat digest (`ShowChatDigestBox`) and message rewrite (`ShowRewriteBox`). |
| `caelestia_tools.{h,cpp}` | Command Palette (`Ctrl+Shift+P`), peer note / snippets / peer filter boxes, visited-peer history, system DND detection, message snooze scheduler, local Whisper transcription, and GitHub Releases updater (`kCaelestiaPatchRevision`, `ReleaseVersion`, `CheckForUpdates`). |
| `settings/sections/settings_caelestia.cpp` | CaelestiaGram settings section UI (~5.3k lines): appearance, fonts (`mono_font_family`), navigation bar (`caelestiaBar`), ghost/deleted/edit history, streamer mode, privacy/ads/AI, translate providers, updater. |

## Key upstream hook points

- **Ghost Mode & Anti-Recall:** `caelestia_config.{h,cpp}` queried from history/api/data layers; UI viewers in `caelestia_menu.cpp`.
- **Wide posts:** `HistoryView::Message::isCaelestiaWidePost()` in `history/view/history_view_message.cpp`, plus `history/view/media/history_view_photo.cpp`, `history_view_gif.cpp`, `history_view_media_grouped.cpp` and `core/application.cpp` (`wide_posts` / `feed_wide_posts`).
- **Hide Stories / Ads / Promo / AI:** `dialogs/dialogs_widget.cpp` (`hide_stories`), `data/components/sponsored_messages.cpp`, `data/components/promo_suggestions.cpp`, `api/api_peer_search.cpp` (`premium_no_ads`), `ui/controls/compose_ai_button_factory.cpp` (`disable_telegram_ai`).
- **Independent translation:** `lang/translate_provider.cpp` and `lang/translate_url_provider.cpp` (`translate_provider`, `translate_deepl_key`: Telegram, Google, Lingva, Yandex, DeepL).
- **Custom UI font:** upstream `Core::Settings::customFontFamily()` in `settings/sections/settings_chat.cpp` and `core/application.cpp`; monospace font (`mono_font_family`) is in `settings_caelestia.cpp`.
- **Multi-account limits:** upstream `Main::Domain::kMaxAccounts` (3) / `kPremiumMaxAccounts` (6) in `main/main_domain.{h,cpp}`.
- **Rich HTML copy/paste & editor:** `iv/iv_rich_message_html_export.{h,cpp}`, `iv/editor/iv_editor_clipboard_import.cpp`, `iv/editor/iv_editor_session.{h,cpp}`, `iv/editor/iv_editor_widget.cpp`, `chat_helpers/rich_paste_toast.{h,cpp}`, `history/history_widget.{h,cpp}`, `history/history_inner_widget.cpp`, `history/history_item_text.cpp`, `history/view/history_view_context_menu.cpp`, `history/view/controls/history_view_compose_controls.{h,cpp}`, and `Telegram/lib_ui/ui/text/text_html_tags.cpp` + `ui/widgets/fields/input_field.cpp`.

## Fast agent tooling

- **`jcodemunch` index:** repo ID `cipheroute/CaelestiaGram` (covers both `Telegram/SourceFiles/` and `Telegram/lib_ui/`; excludes `.deps/`, `build*/`, `out/`, `Telegram/ThirdParty/`, `Telegram/Resources/` via `.jcodemunch.jsonc`). Prefer `jcodemunch` symbol search / ranked context / callers over reading large 200-500 KB `.cpp` files whole.
- **Compiler-exact diagnostics:** `compile_commands.json` symlinks to `build-dev/compile_commands.json` (generated non-destructively without touching CMake or PCHs by `./scripts/gen-compdb.sh`, configured via `.clangd`). Run checks on demand inside `ai-tasks.slice`:
  ```bash
  systemd-run --user --scope --slice=ai-tasks.slice -- clangd --check=<path/to/file.cpp>
  ```
- **After CMake reconfigure:** re-run `./scripts/gen-compdb.sh` (inside `ai-tasks.slice`) to refresh `build-dev/compile_commands.json`.
- **Builds:** always build `build-dev` inside `caelestia-build.slice` with `-j"$(nproc)"` and `MemoryMax = MemAvailable - 1536M` per `.agents/rules/caelestia-build-resources.md`.
