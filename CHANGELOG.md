# Changelog

## [Unreleased]

## [1.0.2]

### Added

* ebook: fit-width continuous scroll, page HUD and progress sync, auto page mode by window width
* switch: add Switch 2 (drako3d) portlibs and build support
* music: redesign MusicView as a persistent bottom bar with stop control

### Fixed

* remote: harden RemotePlayer subscriptions and async listing
* switch/vita: fix frequent crashes by making the mbedtls RNG thread-safe (#321)
* auth: fix legacy `api_key` and `X-Emby-Token` headers for Jellyfin 12 (#322)
* download: fix transcoded downloads by requesting MP4 with file-size totals (#322)
* player: select transcoded and external tracks by mpv id, keep track selection across episodes and fix swapped gamma/hue initial values in the equalizer
* switch: use per-slot mpv fences to avoid a deko3d queue error crash
* ebook: rebuild the layout from `ebook_view.xml` and reflow on theme/font changes

## [1.0.1]

### Added

* i18n: add Italian and Polish translations, complete es/pt/ko wording and new install hints

### Fixed

* player: attach external audio/subtitle tracks via `loadfile` sub/audio-files options, auto-select them and honour the server's default tracks (#319)
* view: cancel pending next-page requests to avoid repeated loads
* view: fix exit crash by dropping pending sync tasks and guarding texture creation
* ui: fix theme SVG icon rendering

## [1.0.0]

### Added

* favorite: add a "Favorites" tab, grouped by media type (#298) @dragonflylee
* movie/series: complete detail page with metadata, crew, original title, tagline, tags, studios, provider links (IMDb/TMDB/TVDB) and stream info
* album: show track count, total duration and genres
* player: support remote control back and media keys (play/pause, prev, next, stop) as playback controls and bindable shortcuts
* player: make mpv `video-latency-hacks` configurable (#296) @NotTimm
* danmaku: smooth scrolling text with subpixel NanoVG rendering
* theme: load JSON theme files, tint icons and color the bottom bar by theme (#300, #309) @NotTimm
* psv: follow the player quality menu for max resolution (#295) @NotTimm

### Fixed

* http: reuse connections between requests to speed up image and API loading
* image: request artwork at the laid-out size, snapped to 32 px to reuse cache
* detail: keep poster and logo aspect ratio, add a 720p layout, route D-pad down from action buttons to the cast row and use a shorter card height for home video libraries
* player: map mpv track ids in the subtitle/audio selectors (#290) @NotTimm
* player: honour the server's default audio/subtitle track on direct play
* mpv: read the system language on Switch and Vita
* vita: report storage space via `sceAppMgrGetDevInfo` on `ux0:`

### Performance

* psv/mpv: pool CDRAM blocks for the hw decoder, render mpv frames before the UI frame on GXM (#288) and pass `BLOCK_FOR_TARGET_TIME=0` to all render backends @NotTimm

## [0.9.6]

### Added

* episodes: show duration beside episode titles (#286) @txemaleon
* movie: show runtime and estimated end time (#285) @txemaleon
* gallery: browse images with L/R paging, zoom (buttons or pinch) and drag to pan

### Fixed

* image: fix crash from revived callbacks of cancelled requests
* ebook: reuse borealis fonts in MuPDF to reduce binary size and share font memory
* remote: reload in place after editing, skip the test when unchanged
* player: keep progress slider pointer in sync with the finger while dragging
* websocket: abort blocking receive on exit so teardown no longer hangs the app

## [0.9.5]

### Added

* add resume download with HTTP range/ETag support and progress bar for cancelled items
* auto-download subtitles and fallback subtitle URL when `DeliveryUrl` is missing
* add configurable download path setting

### Fixed

* support the new Quick Connect API (#272) @Kaspian-TC
* PS4: fix bitmap subtitle bluescreen (#271) @OzoneH3
* image: keep texture owned by cache and trim near-white border bars causing smears (#243)
* websocket: harden receive loop, reconnect on normal close and fix teardownt
* compare versions numerically in update check
* keep nvtegra decode frames alive across hwaccel reinit
* svg: fix crash when toggling fullscreen on macOS (#165)
* danmaku: reset on-screen danmaku after seeking to prevent overlap (#163)

## [0.9.4]

### Added

* add eBook viewer with MuPDF support
* add local file gallery viewing
* add unplayed item count badge to media cards

### Fixed

* improve websocket receive loop to handle stop condition correctly
* PS4: improve shader handling of libmpv

## [0.9.3]

### Added

* add chapter select on player view
* add config for max nextup
* add soft keyboard support for trimui

### Fixed

* show 'Title - Language' in subtitle/audio track selector, matching Jellyfin style (#236)
* change seek parameter type from int64_t to double for improved precision
* remove unused lastProgress assignment in VideoProgressSlider constructor
* i18n: sync missing translation keys across all languages

## [0.9.2]

### Fixed

* improve server addition logic and handle connection errors
* Vita: resolve server hostnames without stalling on DNS
* Vita/PSV: update mount path for Memory Stock
* prevent sleep and dim screen idle during downloads

### Add

* add favorite functionality for movies and series
* add full-screen loading activity and XML layout

## [0.9.1]

### Fixed

* follow framebuffer size changes when docking mid-playback
* improvements media tab layout with new UI elements

### Add

* add Turkish localization @lexicalnerd
* add series download support
* support remote server manage with add/edit form

## [0.9.0]

### Fixed

* support multi source movie
* fix zh-Hant translations @dic1911
* update Portuguese from crowdin

### Add

* add offline download support @docmeth02

## [0.8.3]

### Fixed

* add home tab retry dialog when request failed
* deviceId/deviceName generate on linux
* optimize font load on desktop platform
* json parse failed when SeriesId is null

### Add

* bonus video view for series tab 

## [0.8.2]

### Fixed

* PS4: video freeze after fast fowarding
* thumb image for episodes on home page
* add refresh support for dashboard

### Add

* option of ui scale
* i18n: add spanish localization @Nyaran

## [0.8.1]

### Fixed

* stability improvement
* adjust dashboard view

### Add

* program tab for livetv

## [0.8.0]

### Fixed

* webdav client for clouddrive2
* refactor home tab for split media

### Add

* dashboard tab for view devices, activities etc.
* video profile add subtitle codec

## [0.7.7]

### Fixed

* switch: compatibility update for 21.0.0
* adjust direct play logic

### Add

* context menu for tag favorite

## [0.7.6]

### Fixed

* **login issue on jellyfin 10.11**
* switch: tls1.3 support by mbedtls
* ps4: av1 direct playback

## [0.7.5]

### Add

* add song/artist tab for music
* add keyboard action binding config
* support receive media files as args
* i18n: add russian localization @wildrun0

### Fixed

* ps4: image load thread config
* ps4: 5.1 audio is in slow motion

## [0.7.4]

### Fixed

* LiveTV not working

## [0.7.2]

### Fixed

* audio/sub selection when transcode
* vita: compress image texture
* resume play on movie tab
* linux/macos fixed zero-copy hwdec

## [0.7.1]

### Add

* add suggest/genres tab for collection

### Fixed

* series/movie view logo layout
* refactor media collection view
* image load for search sugguest 

## [0.7.0]

### Add

* refactor series view layout
* add people view of series/movie
* add Brazilian Portuguese localization (@brunorossetto)
* external drive support using [libusbhsfs](https://github.com/DarkMatterCore/libusbhsfs)

### Fixed

* exception catch under macOS
* remote load large file list
* use mpv watch-later for remote
* subtitle not display on vita

## [0.6.3]

### Fixed

* websocket close gracefully
* vita transcode audio codec
* upgrade ffmpeg 7.1.1

### Add

* player option for video rotate
* photo viewer support

## [0.6.2]

### Fixed

* strm format support
* search suggest include `MusicAlbum`
* improve image load speed
* optimize auto quality option

### Add

* **add mirror play support**
* add korean localization (@KimPig)
* add psvita gxm support
* custom vsync interval

## [0.6.1]

### Fixed

* ignore save resume on m3u playlist
* ignore save window stat when fullscreen
* websocket support on switch

## [0.6.0]

### Add

* add japanese localization (@yyoossk)
* add vietnamese localization (@tlover-code)
* support modify server url
* remote add ftp/sftp support
* remote add resume history

### Fixed

* loading osd when change episode
* update server info when check login
* audio load failed when proxy enabled
* navigate route of video view
* focus logic of lock button

## [0.5.3]

### Add

* save windows state when exit
* support touch input on linux (@xfangfang)
* support paste text to search input (@xfangfang)
* new option low quality
* new option subtitle fallback
* support custom user-agent in webdav browser
* http server support for remote

### Fixed

* support loading custom emoji font
* empty tab when search failed

## [0.5.2]

### Fixed

* disable update notify when user caneled
* decode danmaku failed
* filter missing when sync option off
* auto selected external subtitles

## [0.5.1]

### Add

* upgrade ffmpeg 7.0.1
* add highlight for current play track
* **add live tv support**
* add webdav file browser
* add option for swap abxy buttons (desktop only)

### Fixed

* network timeout for load video
* panic after cancel login
* abnormal focus when login after add server
* server list url display

## [0.5.0]

### Added

* [danmu plugin](https://github.com/cxfksword/jellyfin-plugin-danmu) integration
* video flip and subtitle sync support for player
* video equalizer setting
* add episode selector on player view
* add new option `Always on top` for desktop platform
* add Ukrainian localization (@skylegend509)
* add Czech localization (@miraficus)

### Fixed

* support `MusicView` and `PlayList`
* forward nsp add startup logo

## [0.4.5]

### Added

* add chapter point on progress bar
* touch gesture for volume/brightness

### Fixed

* collection display on new created user
* Scroll performance improvement @xfangfang

## [0.4.4]

### Added

* http proxy option for request
* sync filter setting with official media player
* setting entry from server add tab
* add more viewd badge

### Fixed

* osd lock touch gesture
* media filter of collection tab
* wrong toggle icon after seek when paused

## [0.4.3]

### Added

* add logout from setting tab
* player view add touch gesture
* upgrade ffmpeg 6.1.1

### Fixed

* series tab: viewd badge
* device name under macOS

## [0.4.2]

### Added

* add close button for series/collection
* add lock button for player view
* add close button for player view

### Fixed

* auto hide osd on loading end
* fix login disclaimer after switch server
* fix cannot trigger loading next page after refresh

## [0.4.1]

### Added

* add tap control for progress slider
* add volume control for video
* add login disclaimer display
* add play progress on more page

### Fixed

* server selection by joystick
* fix home tab auto refresh

## [0.4.0]

### Added

* **add music album support**
* add option of player_inmemory_cache
* add experimental support for deko3d backend

### Changed

* save video quality to config
* improve password input
* update ffmpeg to 6.1

### Fixed

* option for speed control
* osd show timeout

## [0.3.4]

### Added

* add option for open debug layer
* add support of clear search history 

### Fixed

* improve url check for server add
* fix osd navigate with dpad/analog stick

## [0.3.3]

### Added

* movie collection support
* add filter for media collection
* add speed up feature when pressed on
* add play/stop action when double click
* ci: add d3d11 backend for win32

### Fixed

* fix server list focus route

## [0.3.2]

### Added

* add new option forceDirectPlay
* support chapter select
* support subtitle/audio track selection on transcode play
* ci: add mingw64 workflow

### Fixed

* fix trancode codec type
* fix crash on exit when playing media
* switch: sub fallback font

## [0.3.1]

### Added

* switch: FFmpeg: support vp9 hwdec
* server list support user selection
* login quick connect support

### Fixed

* crash when http exception
* flac audio direct play

## [0.3.0]

### Added

* **switch: FFmpeg: Update to 6.0 with hwaccel backend**, Thanks to **averne**
* set mpv option `subs-fallback` to `yes`
* complete server list selector

### Fixed

* search result not update when delete charactor
* fix: setting selection which required restart
* fix searies tab layout
