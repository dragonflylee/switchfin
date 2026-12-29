# AGENTS.md

Switchfin is a native C++17 Jellyfin client built on [borealis](https://github.com/xfangfang/borealis)
(`library/borealis` submodule). Targets Switch, PS Vita, PS4, Windows, macOS, Linux, Android. Playback via libmpv.

## Build & run

See [README "Development"](../README.md) for prerequisites. CMake requires **exactly one** platform flag.

- Windows (MinGW + D3D11): `cmake -B build -G 'MinGW Makefiles' -DPLATFORM_DESKTOP=ON -DUSE_D3D11=ON -DUSE_SYSTEM_GLFW=ON && cmake --build build -j$(nproc)`
- Switch: `cmake -B build_switch -DPLATFORM_SWITCH=ON -DUSE_DEKO3D=ON && cmake --build build_switch --target Switchfin.nro -j$(nproc)`
  For Switch 2 / drako3d use `-DPLATFORM_SWITCH2=ON` instead (implies `PLATFORM_SWITCH`).
- PSVita: `cmake -B build_vita -DPLATFORM_PSV=ON -DUSE_GXM=ON && cmake --build build_vita -j$(nproc)`
- PS4: `cmake -B build_ps4 -DPLATFORM_PS4=ON && cmake --build build_ps4 -j$(nproc)`

Other options: `USE_MUPDF`, `USE_WEBP`, `USE_BOOST_FILESYSTEM`, `USE_LIBROMFS`, `MPV_SW_RENDER`, `BUILTIN_NSP`,
`USE_LIBUSBHSFS`. **No unit tests** — verify by compiling the target and running the app.
Debug args (in `app/src/main.cpp`): `-d` verbose logs, `-v` debug overlay, `-t` MPV messages, `-o <file>` log file,
`-version`. Packaging: [scripts/](../scripts/README.md). Formatting: `.clang-format`.

## Architecture

`app/include/<dir>` and `app/src/<dir>` mirror each other (exceptions: `loading_activity.hpp` lives in
`app/src/activity/`, and `mupdf.cpp`/`version.cpp` have no header — `AppVersion` is in `utils/config.hpp`).
Platform assets (gradle/jni, `.rc.in`, `template.xml.in`, `.icns`, Vita/PS4 `sce_sys`) are in
`app/platform/{android,osx,ps4,vita,win32}`.

| Dir | Responsibility |
|-----|----------------|
| `activity/` | Full-screen `brls::Activity` pages plus `PlayerView`/`LoadingActivity`. |
| `api/` | `HTTP`, `websocket`, `analytics`, `discovery`; `jellyfin/` = endpoint constants + JSON DTOs. |
| `client/` | Non-Jellyfin backends (WebDAV, Apache dir index, local FS, AVIO); entry `remote::create()` (`namespace remote`). |
| `tab/` | Tab content: mostly `AttachedView`, some `brls::Box`; `Presenter` is an optional mixin defining `doRequest()`. |
| `view/` | Reusable borealis widgets (`VideoView`, `RecyclingGrid`, `MPVCore`, `AutoTabFrame`, …). |
| `utils/` | Singletons/helpers: `AppConfig`, `ThreadPool`, `DownloadManager`, `KeyBind`, `Dialog`, `Image`, `ThemeFile`, …. |

- Entry `app/src/main.cpp`: `AppConfig::instance().init()` → `brls::Application::init()` →
  `registerXMLView(...)` for every XML view → push an activity → `while (brls::Application::mainLoop());`.
- Base URL + token from `AppConfig` (`getUrl()`, `getToken()`); auth header via `AppConfig::getAuth()`.

## Adding UI

1. Derive `brls::Activity` (full screen), `AttachedView` (tab), or `brls::Box` (widget).
2. Inflate: `CONTENT_FROM_XML_RES("activity/x.xml")` inside the activity class, or
   `inflateFromXMLRes("xml/tabs/x.xml")` / `inflateFromXMLRes("xml/view/x.xml")` in the constructor.
   Small widgets may inline `R"xml(...)"` + `inflateFromXMLString(...)`.
3. Bind members with `BRLS_BIND(Type, member, "id")` — the string is the XML `id` attribute (may contain `/`).
4. Add `static brls::View* create();` and **register it in `main.cpp`**.
5. XML lives in `resources/xml/{activity,tabs,view}/`.

## Async & threading rules

- Never block the UI thread: network work via `brls::async(...)`, results back via `brls::sync(...)`.
- **Guard view lifetime**: `ASYNC_RETAIN` before launch, capture `[ASYNC_TOKEN]`, `ASYNC_RELEASE` at the top of
  **both** success and error callbacks. Counts must match.
- Prefer `jellyfin::getJSON/postJSON/deleteJSON` (`api/jellyfin.hpp`) — they already do async + parse + `brls::sync`.
- Report errors via `OnError`, usually `Dialog::show`/`Dialog::cancelable` (`utils/dialog.hpp`).
- `ThreadPool`/`Thread` and `HTTP`/`websocket` branch on `BOREALIS_USE_STD_THREAD` — keep both paths compiling.

## Conventions

- Files `snake_case.hpp/.cpp`; classes `CamelCase` + `Activity`/`Tab`/`View` suffix (many exceptions:
  `SongList`, `Playlist`, `MediaFolders`, `SuggestShow`, `VideoCardCell`).
- `#pragma once`; keep existing `/* Copyright ... */` headers. `Type* ptr`, `this->` for members, `override`.
- Namespaces: global app classes; `jellyfin` (API), `remote` (clients); `using namespace brls::literals;` for `_i18n`.
- Preserve intentional typos: `RecylingVideo` (`view/recyling_video.hpp`), `setTitie` (`view/video_view.hpp`).

## Internationalization

- Use `_i18n` with namespaced keys, e.g. `"home/resume"_i18n`. Lookup is a JSON pointer: `a/b` maps to
  `"a": { "b": ... }` in `main.json`, while `hints/<key>` maps to the top-level `<key>` in `hints.json`.
  `main.json` **also** has a `"hints"` object (`hints/hint1`, …) distinct from `hints.json` (`hints/ok`, …).
- Add new strings to **all** locales (at least `en-US`).

## Pitfalls

- Heavy `#ifdef`: `__SWITCH__`, `__PS4__`, `__PSV__`, `ANDROID`, `_WIN32`, `__APPLE__`, `__linux__`,
  `BOREALIS_USE_*`, `USE_*`, `MPV_SW_RENDER`, `TRIMUI` — ensure every target compiles.
- Don't edit `library/` (submodules: borealis, lunasvg) unless the task requires it.
- `AppConfig : brls::Singleton<AppConfig>` — access via `AppConfig::instance()`, persisted in `configDir()/config.json`.
