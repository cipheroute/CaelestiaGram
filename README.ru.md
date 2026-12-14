<p align="center">
  <img src="branding/caelestiagram-mark-transparent.png" alt="CaelestiaGram" width="128" />
</p>

<h1 align="center">CaelestiaGram</h1>

<p align="center">
  <strong>Быстрый и выразительный десктопный клиент Telegram в стиле Material Design 3 для Linux.</strong>
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPLv3-blue?style=flat-square" alt="Лицензия: GPLv3" /></a>
  <img src="https://img.shields.io/badge/Linux-Wayland%20%26%20X11-1793D1?style=flat-square&logo=linux&logoColor=white" alt="Linux: Wayland & X11" />
  <img src="https://img.shields.io/badge/C%2B%2B20-Qt6-41CD52?style=flat-square&logo=qt&logoColor=white" alt="C++20 & Qt6" />
  <img src="https://img.shields.io/badge/UI-Material%20Design%203-A8C7FA?style=flat-square" alt="Material Design 3" />
  <a href="https://github.com/cipheroute/CaelestiaGram/stargazers"><img src="https://img.shields.io/github/stars/cipheroute/CaelestiaGram?style=flat-square" alt="Звёзды на GitHub" /></a>
</p>

<p align="center">
  <a href="README.md">English</a> · <strong>Русский</strong>
</p>

<p align="center">
  <a href="#возможности">Возможности</a> ·
  <a href="#скриншоты">Скриншоты</a> ·
  <a href="#совместимость">Совместимость</a> ·
  <a href="#установка-linux">Установка</a> ·
  <a href="#сборка-из-исходников-linux">Сборка</a> ·
  <a href="#вдохновение-и-благодарности">Благодарности</a> ·
  <a href="#лицензия">Лицензия</a>
</p>

---

## Почему CaelestiaGram

**CaelestiaGram** сочетает нативную производительность C++20/Qt6 с цельным визуальным языком **Material Design 3**, пружинными анимациями и глубокой интеграцией с рабочим столом Linux. Клиент работает полностью нативно без накладных расходов Electron — мгновенный старт, плавные переходы и продуманная эргономика для ежедневной работы.

---

## Скриншоты

<p align="center">
  <img src="docs/screenshots/main-chat.png" alt="Основное рабочее пространство CaelestiaGram" width="920" />
</p>

<table align="center">
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/settings.png" alt="Настройки CaelestiaGram" /><br />
      <sub><strong>Настройки CaelestiaGram</strong> — динамическая палитра MD3 и быстрые действия</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/appearance.png" alt="Внешний вид и движок тем Material Design 3" /><br />
      <sub><strong>Внешний вид и тема</strong> — движок тем MD3 и живое превью</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/screenshots/privacy.png" alt="Приватность и режим призрака" /><br />
      <sub><strong>Приватность и защита</strong> — режим призрака, журнал удалённых и антитрекинг</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/screenshots/command-palette.png" alt="Палитра команд" /><br />
      <sub><strong>Палитра команд (Ctrl+Shift+P)</strong> — быстрые действия и пресеты с клавиатуры</sub>
    </td>
  </tr>
</table>

---

## Возможности

### Дизайн и анимации

| Возможность | Описание |
| --- | --- |
| **Material Design 3 и движок тем Caelestia** | Динамические цветовые палитры, единые поверхности, кастомные иконки приложения, обновлённая панель папок и аккуратные карточки настроек. |
| **Пружинные анимации и плавный интерфейс** | Плавные переходы между чатами, настройками и оверлеями; анимированное скрытие/показ `ChatTabBar`; мягкая прокрутка без микрофризов при первом открытии. |

### Рабочее пространство и продуктивность

| Возможность | Описание |
| --- | --- |
| **Вкладки чатов (`ChatTabBar`)** | Панель открытых чатов в стиле браузерных вкладок с плавным сворачиванием/разворачиванием и контекстным меню по ПКМ. |
| **Единая лента каналов (`Ctrl+Shift+F`)** | Чтение всех подписанных каналов в одной общей ленте. |
| **Палитра команд (`Ctrl+Shift+P`)** | Мгновенная навигация с клавиатуры по чатам, действиям и настройкам. |
| **Переключатель открытых чатов (`Ctrl+Shift+B`)** | Быстрый переход между активными диалогами и состоянием рабочего пространства. |
| **Эргономика для продвинутых пользователей** | Профили поведения, настраиваемая задержка отмены отправки, гибкая боковая панель/папки и аккуратное отображение топиков при любой ширине. |

### Приватность и безопасность

| Возможность | Описание |
| --- | --- |
| **Режим призрака (Ghost Mode)** | Детальный контроль над прочтением сообщений, онлайн-статусом и индикатором набора текста. |
| **Журнал удалённых и изменённых сообщений** | Локальное сохранение истории удалённых и отредактированных сообщений. |
| **Режим стримера (Streamer Mode)** | Мгновенная маскировка чувствительных чатов, имён и уведомлений на экране. |
| **Прозрачное E2EE и детали пиров** | Встроенный слой сквозного шифрования и подробная информация об ID пользователей/чатов и DC. |

### Умные функции и интеграция с Linux

| Возможность | Описание |
| --- | --- |
| **Локальный ИИ (Ollama)** | Приватный локальный ИИ-помощник, встроенный прямо в клиент. |
| **Ускорение медиа и перевод** | Повышенная скорость загрузки/выгрузки медиа и гибкий выбор провайдеров перевода. |
| **Приглушение звука через PipeWire** | Нативное приглушение фонового звука в Linux во время голосовых сообщений и звонков. |
| **IPC для рабочего стола и бэкапы** | Нативные IPC-хуки для оболочек Linux (Hyprland / Caelestia Shell) и экспорт/бэкап настроек в один клик. |

---

## Совместимость

- **Hyprland (Wayland):** основная среда разработки — активно тестируется и гарантированно работает плавно.
- **Caelestia Shell (опционально):** клиент работает как **с**, так и **без** установленного Caelestia Shell. При наличии оболочки палитра Material Design 3 автоматически подхватывается из `~/.local/state/caelestia/scheme.json`; без неё CaelestiaGram работает автономно со встроенными палитрами.
- **Другие WM / DE (Sway, KDE, GNOME, X11):** технически поддерживаются базовым стеком Qt6 / Telegram Desktop, но активно не тестировались — баг-репорты и PR приветствуются.

---

## Установка (Linux)

### Быстрая установка (готовый бинарник)

Для установки требуются `curl`, `tar`, `xz` (или `zstd`) и `sha256sum`:

```bash
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash
```

Кросс-дистрибутивные релизы для `x86_64` (`glibc 2.28+`: Ubuntu, Debian, Fedora, Mint, Arch) выходят в виде портативного архива `.tar.xz` (устанавливается через `install.sh` с лаунчером `~/.local/bin/caelestia-gram`) и единого `.AppImage` — оба формата поддерживают встроенное автообновление с проверкой SHA-256. Для других архитектур или более старых систем используйте сборку из исходников.

Во время установки скрипт спросит, включать ли **автоматическую проверку обновлений** с GitHub Releases (`[Y/n]`). Поведение можно задать флагами или переключить в любой момент в **Настройки → CaelestiaGram → Система, резервные копии и IPC**:

```bash
# Установить с включённой автопроверкой обновлений
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --autoupdate

# Установить без автообновлений (клиент не делает фоновых запросов)
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --no-autoupdate

# Установить конкретный тег релиза (префикс 'v' опционален, например v7.4.7.3 или 7.4.7.3)
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --version v7.4.7.3

# Собрать и установить локально из исходников (требуются тулчейн и каталог .deps/)
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --from-source

# Удалить клиент (папка с аккаунтом Telegram tdata не затрагивается)
curl -fsSL https://raw.githubusercontent.com/cipheroute/CaelestiaGram/main/scripts/install.sh | bash -s -- --uninstall
```

Перед установкой каждого обновления клиент проверяет контрольную сумму по `SHA256SUMS`.

### Arch Linux (PKGBUILD)

```bash
cd packaging/arch
makepkg -si
```

---

## Сборка из исходников (Linux)

### Требования и каталог `.deps/`

Перед сборкой (вручную через `scripts/build.sh` или через `install.sh --from-source`) необходимо подготовить:

- **Инструменты сборки:** `git`, `cmake`, `ninja`, `clang`, `clang++`, `mold`, `ccache`, а также системные пакеты разработки Qt6 и зависимостей Telegram Desktop.
- **Предсобранный каталог `.deps/`** (исключён из Git через `.gitignore` и не скачивается через `git clone --recursive`):
  - `.deps/td/install/lib/cmake/tde2e` (`tde2e`)
  - `.deps/wallet-engine-0.0.7/install` (`wallet_engine`)
  - `.deps/tg_owt-r500/usr/lib/cmake/tg_owt` (или системный `tg_owt`)

Скрипты `scripts/build.sh` и `install.sh --from-source` проверяют наличие тулчейна и `.deps/` перед запуском CMake.

### 1. Клонируйте репозиторий

```bash
git clone --recursive https://github.com/cipheroute/CaelestiaGram.git
cd CaelestiaGram
```

### 2. Опционально: укажите Telegram API credentials

Создайте файл `.env.local` в корне репозитория с ключами с [my.telegram.org](https://my.telegram.org):

```env
TDESKTOP_API_ID=your_api_id
TDESKTOP_API_HASH=your_api_hash
```

> Если `.env.local` отсутствует, `scripts/build.sh` автоматически использует `TDESKTOP_API_TEST=ON`.

### 3. Соберите проект

`scripts/build.sh` автоматически настраивает `ccache`, `mold` и лимиты памяти через `systemd` cgroup:

```bash
# Быстрая сборка для разработки (build-dev/)
./scripts/build.sh --fast

# Полная релизная сборка (build/)
./scripts/build.sh --release

# Фоновая сборка с низким приоритетом во время игр
./scripts/build.sh --gaming
```

---

## Ручная синхронизация с upstream

<details>
<summary>Работа с отдельным репозиторием и ручной перенос обновлений</summary>

CaelestiaGram и [`caelestia-lib_ui`](https://github.com/cipheroute/caelestia-lib_ui) поддерживаются как самостоятельные репозитории (`origin`) с чистой историей и синхронизируются с `upstream` вручную через патчи или cherry-pick:

```bash
# Основной репозиторий (ручной перенос коммитов или патчей из upstream)
git fetch upstream
git cherry-pick <commit>   # или: git apply <upstream.patch>

# Сабмодуль библиотеки UI
git -C Telegram/lib_ui fetch upstream
git -C Telegram/lib_ui cherry-pick <commit>
```

</details>

---

## Вдохновение и благодарности

- **[Caelestia Shell](https://github.com/caelestia-dots/shell)** — огромная благодарность проекту Caelestia Shell и его авторам за визуальное направление, эстетику Material Design 3 и экосистему, которые вдохновили создание CaelestiaGram.
- **Telegram Desktop & `lib_ui`** — открытая основа на C++/Qt6, на которой построен клиент.

---

## Лицензия

CaelestiaGram распространяется под лицензией **GNU General Public License v3.0** с исключением OpenSSL. Подробнее см. в файле [LICENSE](LICENSE).

Построено на открытой основе Telegram Desktop и `lib_ui`.
