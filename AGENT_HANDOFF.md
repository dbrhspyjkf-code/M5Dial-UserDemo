# Agent Handoff

## Project

`/Users/leenzhou/Projects/M5Dial-UserDemo`

ESP-IDF M5Dial firmware. Current active work is the Reachy app integration.

## Current Reachy App Scope

- The old AC app was replaced by a Reachy app.
- Reachy app pages are ordered: Chat, Video, Audio, Mode, System.
- Reachy suppresses the idle screen while running; exiting Reachy restores normal idle behavior.
- Launcher Reachy app index is `6`.
- Launcher should default to Reachy after boot.

## Important Files

- `main/apps/app_reachy/app_reachy.cpp`
- `main/apps/app_reachy/app_reachy.h`
- `main/apps/app_reachy/gui/gui_reachy.cpp`
- `main/apps/app_reachy/gui/gui_reachy.h`
- `main/apps/utilities/reachy_client/reachy_client.cpp`
- `main/apps/utilities/reachy_client/reachy_client.h`
- `main/apps/launcher/launcher.cpp`
- `main/apps/utilities/smooth_menu/src/simple_menu/simple_menu.cpp`
- `main/apps/utilities/smooth_menu/src/simple_menu/simple_menu.h`
- `test/test_reachy_dial_contract.py`

## Verified Commands

```sh
python3 test/test_reachy_dial_contract.py
```

```sh
. /Users/leenzhou/esp-idf-v5.1.3/export.sh >/tmp/m5dial_idf_export.log && idf.py build
```

```sh
. /Users/leenzhou/esp-idf-v5.1.3/export.sh >/tmp/m5dial_idf_export.log && idf.py -p /dev/cu.usbmodem11401 flash
```

```sh
. /Users/leenzhou/esp-idf-v5.1.3/export.sh >/tmp/m5dial_idf_export.log && timeout 90s idf.py -p /dev/cu.usbmodem11401 monitor
```

## Last Verified State

2026-08-17:

- All pending work (Codex screensaver, timer beep, night idle, NTP fallback,
  TP fix, smooth_menu goToItem, Reachy app) committed as 8 topic commits
  (c136a8b..0713b4b) on top of a496aec.
- sdkconfig NimBLE HID leftovers from the abandoned BLE-scroll experiment
  reverted (CONFIG_BT_NIMBLE_HID_SERVICE / NVS_PERSIST back to unset).
- `python3 test/test_reachy_dial_contract.py` passed with 15 tests.
- `idf.py build` + flash on `/dev/cu.usbmodem11401` OK; boot log shows
  WiFi connect, NTP sync, `launcher: onCreate`, no assert/reboot loop.
- Note: `esptool chip-id --after no-reset` leaves the chip in ROM download
  mode; always use `--after hard-reset` when probing the device.

2026-08-14 (previous agent):

- `python3 test/test_reachy_dial_contract.py` passed with 15 tests.
- `idf.py build` passed.
- Firmware was flashed to `/dev/cu.usbmodem11401`.
- Serial monitor showed pressing the default launcher item opens Reachy: `launcher: selected 6`.
- First Reachy open showed `frame buffer ready capacity=30720`.
- Video page showed repeated `frame ok bytes=...`.
- After exiting and reopening Reachy, the app again showed `frame buffer ready capacity=30720` and Video again showed repeated `frame ok bytes=...`.
- No reboot occurred during the final Video preview verification.

## Reachy UI Behavior

- Chat page shows the latest user/assistant turn.
- Chat page encoder adjusts volume.
- If MIC is disabled and volume is adjusted on Chat, the app enables MIC first.
- Page changes use touch edge swipes only, not encoder rotation.
- Video page hides the backend `Video ON/OFF` flag.
- Audio page includes Volume, MIC enable, and VAD controls.
- Volume and VAD use the edge ring progress indicator.
- Mode page supports XIAOZHI/QWEN and QWEN voice selection.
- Applying mode changes asks for restart confirmation.

## Video Preview Pitfalls

- `/api/conversation/video` returning `video_enabled=false` only means backend video upload is off. It must not block local preview.
- Local preview should fetch `/api/camera/frame` regardless of `video_enabled`.
- `/api/camera/frame` was verified to return JPEG frames from the Reachy/YRobot backend.
- Do not append JPEG chunks with `std::vector::insert()` in the HTTP callback; this can trigger a large contiguous realloc and reset the M5Dial.
- Do not allocate the JPEG frame buffer lazily when entering the Video page; the heap can already be fragmented.
- Current implementation prepares a reusable JPEG buffer in `AppReachy::onCreate()`.
- JPEG buffer size is `30 * 1024`. The previous 32KB version worked on first open but failed after exiting/reopening Reachy because the heap could not provide enough margin.
- If a frame exceeds the buffer, the app should show frame fail/preview waiting, not restart.
- Video rendering uses LovyanGFX `drawJpg(..., -1.0f, -1.0f)` fit scaling instead of custom JPEG size parsing.

## Launcher Default Pitfall

- `Simple_Menu::update()` previously forced the selector back to item `0` on first update, which made the launcher default to TV.
- The fix added `Simple_Menu::goToItem()` and removed the forced first-item reset.
- Launcher calls `goToItem(DEFAULT_SELECTED_APP)` with `DEFAULT_SELECTED_APP = 6`.

## DeepSeek App: GLM + DeepSeek Dual Pages (2026-09-20)

- Launcher slot 4 (`WiFi_Scan`) is a two-page read-only viewer: GLM Coding Plan quota and DeepSeek balance.
- Both fetch directly over HTTPS from the vendors (`open.bigmodel.cn/api/monitor/usage/quota/limit`, `api.deepseek.com/user/balance`) with keys from the gitignored `main/apps/app_wifi_scan/deepseek_config.h` (same keys as `~/.hermes/.env` on the Mac / the codex-usage widget). The old hermes proxy hop is gone; it masked an unavailable (negative-balance) DeepSeek account as `Unreachable`.
- GLM parsing mirrors the widget: `CREDIT_LIMIT` items with `nextResetTime` within 24h are the 5h window, the rest weekly. `nextResetTime` is epoch-ms beyond int32 - parsed via `valuedouble`.
- Encoder rotation or horizontal swipe (>=50px) flips pages; tap on a failed page refetches only that source; encoder button quits.
- Chinese labels use `GUI_FONT_CN_SMALL`; reset countdowns are relative and suppressed when the clock predates 2020 (NTP not synced).
- Verified on device: both pages render, both TLS handshakes validated, contract tests in `test/test_quota_dial_contract.py` pass, commit `12ee736`.
- 2026-09-23 reboot fix (commit `db9fd4f`): with the ir_bridge boot init (RMT TX+RX), core 0 has ZERO free CPU interrupt slots, and the first mbedtls RSA op abort()s (`Failed to allocate RSA interrupt 261`). On-device probe: core 0 ret=261, core 1 ret=0. The app's HTTPS fetches now run in a task pinned to APP_CPU (core 1). NOTE for every future HTTPS caller: any TLS from a core-0 task will hit the same abort while the IR bridge holds its RMT channels - pin to core 1 or make the IR channels lazy (create/delete per use) before adding more core-0 interrupts.
- Known noise: each app close may report `launcher: memory leak: 0-776` - variable size matches TCP TIME_WAIT residue of the two direct HTTPS connections, not a deterministic code leak (a constant leak would be identical every session). Free mem stays ~83KB.

## RFID App: READ + WRITE Two Pages (2026-10-16)

- FINAL ARCHITECTURE (commit 2c6a7bb): driver migrated to abobija/rc522 v3.5.2 vendored at `components/abobija-rc522` (the old in-tree UID-only fork is deleted). rfid_service drives it with a hand-built driver handle that reuses the HAL-installed shared I2C0 bus (stock `rc522_i2c_create` would call `i2c_driver_install` on an already-installed port; the custom install is a no-op and `reset` returns `RC522_ERR_RST_PIN_UNUSED` so the library soft-resets). Component CMake REQUIRES adjusted to IDF 5.1 names (`driver` instead of the 5.3+ `esp_driver_*` split).
- `app_rfid_test` (launcher slot 2): swipe flips READ / WRITE; encoder button quits. READ mirrors `RFID_SERVICE::last_scanned_sn()`. WRITE arms a write via `request_write(payload16)`; the scan event handler (PICC already selected) runs the whole write: NTAG family refined via `rc522_nxp_get_type` (GET_VERSION) first - the generic `MIFARE_UL` type FAILS the write gate-check; then MIFARE Classic -> block 4 with transport key A, NTAG/Ultralight -> 4 user pages (page 4+); read-back verified; result + double-beep/low-buzz. App polls `write_result_ready()`, shows the result 3s, re-arms. No pause/resume choreography - writes serialize with scanning inside the event task. Same-card debounce is free (PICC state machine only re-fires on re-entry).
- SN compatibility: `_legacy_sn()` reproduces the OLD fork's CL1 5-byte packing (UID+BCC, CT-prefixed for 7/10-byte UIDs) so configured phone-card SNs (`RFID_PHONE_CARD_SN`) keep matching.
- On-device verified 2026-10-16: NTAG215 write + read-back verified (pages 4-7, "M5Dial"), phone HCE detected, tap-to-off path intact, boot stable.
- Postmortem of the failed in-tree approach: the old fork could not get ANY CRC-carrying standard frame (SELECT) answered on this v1.0-silicon chip despite byte-perfect frames (CRC cross-checked with crcmod, HLTA-trace byte order), verified FIFO loads, default mode registers, per-stage probe logs and register dumps - WUPA/anticoll (no-CRC short frames) always worked. Rather than chase the silicon quirk further, the stack was replaced.
- Hardware limit remains: small NTAG stickers (the NTAG213 sticker tried first) do not couple with the M5Dial coil at any position - reader and sticker both individually healthy. Use full-size cards/keyfobs. "Empty" stickers still answer WUPA and show SN on READ.

## SONOS/HomePod Album-Art Reboot Fix (2026-10-17)

- Entering SONOS rebooted the device with `bignum: Failed to allocate RSA
  interrupt 261` -> `abort() on core 0`. Same core-0 interrupt-exhaustion
  pitfall as DeepSeek (2026-09-23): MA's current track (QQ Music) serves
  `entity_picture` as an external `https://y.qq.com/...` URL, and the art
  fetch ran TLS on the core-0 main task.
- ALL album-art fetch+decode now runs in a task pinned to APP_CPU via
  `ALBUM_ART::draw_via_app_cpu()` (`album_art_stream.h`). Both AppSonos and
  AppHomePod use it. Any future HTTPS caller must do the same.
- The runtime heap fragments down to ~8 KB largest free block (total free
  ~65 KB) inside the Sonos poll loop. Two consequences, both measured:
  - mbedtls's dynamic RX buffer (~13.5 KB per `esp_mbedtls_add_rx_buffer`)
    cannot allocate during an HTTPS art stream -> https covers are fully
    downloaded into a lazily-reserved 16 KB staging buffer, the client is
    CLOSED, and only then is the JPEG decoded from memory.
  - http covers (LAN HA art; QQ covers rewritten device-side from
    `https://...R500x500...` (130 KB) to `http://...R150x150...` (~9-14 KB),
    verified on the CDN) stream-decode directly - only the ~4 KB decoder
    workspace is transient.
- `CONFIG_HEAP_ABORT_WHEN_ALLOCATION_FAILS` disabled (factory-demo leftover
  from the init commit, never a project decision): allocation failures now
  return NULL and the art path degrades to "no cover" instead of rebooting.
- `Stream::begin` no longer sends the HA bearer token to absolute external
  URLs (it was leaking the token to y.qq.com).
- The uncommitted 2026-10-14 HomePod `/api/image-proxy` rewrite was reverted
  at the user's request: the endpoint never existed on the Orange Pi HA
  (404), so it only silently suppressed covers.
- Verified on device: SONOS entry renders the QQ cover in ~0.5 s, no reboot,
  `sonos_art: album art rendered` in the log; contract tests updated to pin
  the core-1 art requirement (`xTaskCreatePinnedToCore` + `ART_APP_CPU = 1`
  in album_art_stream.h).
- Ops notes: a plain pyserial open can glitch the S3 USB-Serial-JTAG DTR/RTS
  lines and drop the chip into ROM download mode - always set `dtr=False,
  rts=False` before `open()`. Never leave a serial reader running across an
  `idf.py flash` (it blocks esptool and can silently brick the app partition
  mid-write, fixed by a full reflash).

## Sonos: idle shows "HOME ASSISTANT OFFLINE" + can't quit (2026-10-22)

- Reported symptom: with nothing playing, Sonos app shows `HOME ASSISTANT
  OFFLINE` and the dial button does not return to the launcher.
- Two independent defects:
  1. `/api/states/media_player.ke_ting` returns **404 "Entity not found."**
     The native Sonos integration entity is gone from HA (`/api/states` lists
     only `media_player.ke_ting_2`, i.e. Music Assistant; `qi_ju_shi_2`,
     `xiaomi_esprh1_0bc4_play_control`). With the speaker idle, MA reports
     `state: idle`, which the old fallback rejected (it only accepted
     playing/paused), so `media.ok` never became true -> 3 failed polls ->
     "HOME ASSISTANT OFFLINE".
  2. `_handle_encoder_button()` returned early whenever
     `state != State::POLLING`, so on the error screen the press was
     swallowed and `destroyApp()` was never called. Every other app quits
     unconditionally (`app_temp_demo`, `app_wifi_scan`, `app_homepod`).
- Fixes (all verified by build + contract tests, flashed 2026-10-22):
  - `sonos_config.h` (gitignored): `SONOS_ENTITY_ID` -> `media_player.ke_ting_2`;
    `SONOS_MA_ENTITY_ID` commented out (same entity, so no split needed). The
    queue browser keeps working: `music_assistant/get_queue?return_response`
    on `media_player.ke_ting_2` returns 200 with 53 items. Restore the split
    only if the Sonos integration comes back.
  - `_refresh_state()` uses `is_playback_state()` for source priority and
    accepts a readable `idle`/`off` state from either entity; `unavailable`/
    `unknown` -> recoverable `SPEAKER OFFLINE`.
  - `MediaPlayerState::http_status` (new) distinguishes 404 (`ENTITY NOT
    FOUND`, a config problem) from an unreachable HA.
  - Encoder press quits from **every** state (queue list still plays the
    highlighted item). On the error screen, tapping the bottom strip
    (`STATUS_EXIT_TOP_Y = 190`, where `<` is drawn) also quits; a tap
    elsewhere retries.
  - `_handle_poll()` now retries while in `ERROR` and restores the player
    view by itself (cover reload forced, because the status screen painted
    over the cover canvas).
- Device verification pending human interaction: open Sonos with nothing
  playing and confirm the player view (last track) instead of the offline
  screen, then press the dial to go back.

## Speaker App: Sonos + HomePod merged, Pod app removed (2026-10-22)

- Request: one app, dial left/right flips between the Sonos and HomePod
  pages "like the Sonos/HomePod switching in ai-passport"; the standalone
  Pod app must go away.
- Reference read from `/Users/leenzhou/Projects/folo-ai-passport-xiaozhi`
  (`main/display/home/player_app.{h,cc}`): one `PlayerApp` with two player
  configs, per-player state, commands routed to the current tab. That board
  has three buttons and switches tabs on a **double OK click**; the M5Dial
  has a dial, so the analogue here is dial rotation.
- Gesture mapping, final (2026-10-22 afternoon): page switching is a
  **double click of the encoder button** (same idea as the ai-passport
  player's double-OK tab switch), and the **dial is volume** again, exactly
  as it was before the merge. A vertical swipe is kept as a coarse volume
  alternative (~`VOLUME_STEP` per 25px, up = louder). Horizontal swipes keep
  their meaning: left opens the MA queue, right goes back.
  The first cut of this feature used a dial page carousel and moved volume to
  the vertical swipe; the user rejected that and asked for double click, so
  the dial-volume code was restored unchanged.
- `AppSonos` is now the only speaker app and is page-parameterised:
  `SONOS::Page { SONOS, HOMEPOD }` + `SONOS::PageCfg` + `PAGE_CFGS[]` in the
  cpp (`label`, `base_url`, `token`, `entity_id`, `alt_entity_id`,
  `has_queue`). Every HA call goes through `_page()`, so state, control,
  volume, artwork and playback commands all follow the visible page.
  `_switch_page()` flushes a pending volume change to the page being left,
  clears page-scoped state, then re-reads state and artwork.
- Button timing: a press must be told apart from the first half of a double
  click, so `_handle_encoder_button()` waits `DOUBLE_CLICK_MS = 350` after the
  release before acting. A single click still quits from every state (or
  plays the highlighted queue item in the queue list); a double click flips
  pages from every state, including the error screen. The cost is a ~350ms
  delay before the launcher appears.
- Only the Sonos page has a queue (`_page().has_queue`); the HomePod page
  ignores left swipes.
- Page indicator (final): the active page name ("SONOS" / "HOMEPOD") shares
  the bottom status line with the volume HUD - it is shown by default and
  replaced by "VOL nn%" while the user adjusts volume, then painted back when
  the HUD times out (`VOLUME_REGION_*` restore + `_activePageLabel()`).
  The first attempt drew a 20px theme-colour band across the top of the
  player page; the user rejected it because it covered the top of the album
  artwork and cut through the cover's own white title text (2026-10-22).
  Do not put anything across the cover again - the only safe overlay area is
  the bottom metadata block.
- HomePod-only behaviour carried over: `performer_from()` (album-artist
  fallback) and `is_airplay_source_label()` (never show the AirPlay source
  string as the singer).
- Config: the retired `homepod_config.h` only held entity ids on the same HA
  instance, so they moved into `sonos_config.h` as `SONOS_POD_ENTITY_ID`
  (+ optional `SONOS_POD_ALT_ENTITY_ID`). Both speaker entities were stale
  (Sonos: `media_player.ke_ting`, HomePod: `media_player.qi_ju_shi`); the
  live ids are `media_player.ke_ting_2` and `media_player.qi_ju_shi_2`.
- Removed: `main/apps/app_homepod/` (app, GUI, config), its launcher include
  and `case 10`, `icon_homepod.h`, the `i == 10` "POD" word-mark branch, and
  `ICON_NUM` is now 10. The Sonos chip is relabelled **SPEAKER**.
  `file(GLOB_RECURSE APP_SRCS)` needs `idf.py reconfigure` after deleting a
  directory, otherwise ninja still wants the old .cpp.
- Contract tests: `test_homepod_app_reads_media_state_and_debounces_volume_updates`
  was replaced by
  `test_merged_player_app_flips_between_sonos_and_homepod_pages`, which pins
  the page table, double-click page switching (and that `_handle_encoder()`
  contains no `_switch_page`), dial/vertical-swipe volume, the Sonos-only
  queue, the tab renderer and the removed Pod app. 18 tests pass.
- On-device verification pending human interaction: double-click the button
  to flip pages, single-click to exit (expect the ~350ms decision window),
  dial for volume, and confirm the queue still opens from the Sonos page.

## Silent playback: muted speaker swallows volume (2026-10-22)

- Symptom: Sonos page showed playing, volume changed, progress moved, **no
  sound**. `media_player.ke_ting_2` reported `state: playing`,
  `volume_level: 0.25`, `is_volume_muted: True`; the Arc itself answered
  UPnP `GetMute` with `1` on `192.168.1.171:1400`.
- Fix: `MediaPlayerState` now parses `is_volume_muted` (`http_status`-style
  additive field) and `HA_CLIENT::set_mute()` posts
  `media_player/volume_mute`. `AppSonos::_push_volume()` clears the mute
  *before* applying the volume when the user asked for more
  (`volume_up_intent`, set by the dial's clockwise detents and by an upward
  swipe), then sends `volume_set`. Lowering volume leaves the mute alone, so
  a deliberately silenced speaker does not start making noise.
- The bottom status line now shows **MUTED** in red when muted (it otherwise
  shows the page name / volume percentage), so "volume does nothing" is
  visible instead of looking like a broken app. `GUI_Sonos` tracks which of
  the three statuses is on screen (`status_kind`) so the region restore
  repaints when the mute alone changes.
- Verified against the live speaker (2026-10-22): device mute via UPnP →
  HA `volume_mute false` → device `CurrentMute 0`; then `volume_set 0.25` →
  `CurrentVolume 25`. So the order unmute-then-volume is what works.
  Two cautions: MA's own `players/cmd/volume_mute false` (and one earlier HA
  attempt) left the player reporting `muted: true` with `volume 0`, so the
  HA `media_player/volume_mute` route is the one to keep; and a mute that
  keeps coming back means something else (TV remote / Sonos app / another
  controller) is re-muting the device, not this firmware.

## "Touch stops the music, shows TV Audio + mute" (2026-10-22)

- Symptom: on the Sonos page, interacting with the M5Dial twice cut the
  music and the screen showed `TV Audio` with a mute indicator, repeatedly.
- Evidence gathered against the live system:
  - While it happens, HA reports for `media_player.ke_ting_2`:
    `state: playing`, `app_id: tv`, `source: TV`,
    `media_content_id: homeTheater-input`, **`media_title: "TV Audio"`**,
    `active_queue: null`. The Arc answers UPnP `GetTransportInfo` with
    `x-sonos-htastream:RINCON_804AF273361501400:spdif` (its HDMI input) and
    `GetMute = 1`.
  - Reproduced the opposite direction: from the MA queue, HA
    `volume_set`, `media_next_track` and `media_play` all return 200 and the
    Arc keeps streaming from `192.168.1.200:8097/...`. **The app's own
    commands do not switch the Arc to its TV input**; the switch comes from
    the TV side over HDMI-CEC (the TV was muted, which is the "X" icon).
  - While the Arc is on the TV input, `media_play_pause` / `media_next_track`
    on the MA entity return **HTTP 500** ("no queue to act on"), which the app
    used to turn into a full error screen ("PLAYBACK UPDATE FAILED").
- Fixes:
  - `MediaPlayerState` now parses `app_id` and `source`;
    `HA_CLIENT::select_source()` posts `media_player/select_source`.
  - `_data.external_input` = `app_id == "tv"` (only for pages that own a
    queue source, `PageCfg::queue_source`). In that state the player renders
    as *not playing* (no fake progress ring, play icon instead of pause) and
    the bottom status line shows **TV INPUT** in red (priority: volume HUD >
    TV INPUT > MUTED > page name).
  - Any control tap while the TV owns the speaker calls `_reclaim_queue()`:
    `select_source("Music Assistant Queue")` + `media_play`, i.e. the queue
    comes back to the Arc in one tap.
  - A failed playback control no longer sets `State::ERROR`; the message is
    logged and the next poll happens immediately.
  - Applied `queue_source = "Music Assistant Queue"` to the Sonos page only;
    the HomePod page has `""` (AirPlay is a legitimate source there).
- To stop it at the source, the TV/CEC side has to change (disable HDMI-CEC
  auto source switching on the TV, or stop the Arc from following TV audio).
  Firmware cannot prevent the TV from grabbing the amp, only survive it.
- Second report (2026-10-22 13:56, "music died again, TV Audio, TV INPUT"):
  - `_reclaim_queue()` now also clears the mute. Verified on the Arc: a plain
    select_source + media_play resumed the queue while `CurrentMute` was
    still 1, i.e. the reclaim would have played silently - the TV hands its
    own mute down over CEC. Controls also stay on screen while
    `external_input`, so the play button is always the way back.
  - HA history of `media_player.ke_ting_2` (13:13-14:00) shows the mute
    appeared at 13:56:48 with **no volume change and no source change** in the
    same sample (vol 0.35 throughout, src Music Assistant Queue), so the mute
    is injected from outside the app. `number.xiaomi_esprh1_0bc4_volume`
    mirrored the Arc volume 1:1 (25/30/35 right after the test writes), which
    confirms the TV treats the Arc as its CEC audio system.
  - A controlled experiment showed the app's own commands never switch the
    Arc: from the queue, `media_play`, `media_pause`, `volume_set`,
    `media_next_track` all return 200 and the device URI stays on the MA
    stream; only pausing clears the URI (`app_id` stays `music_assistant`).
  - A 5-minute sampler is kept in the session workbench
    (`arc_trace.py` -> `arc_trace.log`): it polls the Arc's UPnP URI/mute and
    the HA entity every 2s, logging only changes, read-only. Run it before
    asking the user to reproduce, then read the log to see what changed
    first.
- Verified after the change: `select_source` returns 200, HA flips to
  `app_id: music_assistant`, `media_play` returns 200 and the device streams
  the queue again. Firmware built, 18 contract tests pass, flashed.

## Idle dim: home screen / screensaver only (2026-10-22)

- Request: the 2-minute dim must not fire while an app is open (Sonos and
  every other app); only the home screen and the screensaver should dim.
- `IDLE_SCREEN::tick(hal, allow_dim = true)`:
  - `main.cpp` keeps `tick(&hal)` (launcher + screensaver) -> dim allowed.
  - `Launcher::_simple_app_manager` now calls
    `tick(_data.hal, false)` -> activity is still tracked (so the dim timer
    restarts when the app closes) and a leftover DIM state is lifted, but the
    brightness is never lowered.
  - `!allow_dim && s_state == DIM -> setBrightness(ON)` handles the edge where
    the screen was dimmed before the app took over.
  - The night auto-off (00:00-07:00, 60s, `setBrightness(0)`) still applies
    inside apps - it is a separate behaviour from the 2-minute dim. If that
    should stop in apps too, gate the `NIGHT_IDLE_MS` branch on `allow_dim`.
  - Reachy keeps its `suppress_idle_screen` path (tick not called at all).
- Contract test `test_idle_dim_only_on_home_and_screensaver` pins the
  signature, both call sites and the DIM-lift branch. 19 tests pass.

## HomePod page: queue browser enabled, MA onboarding needed (2026-10-22)

- Request: the HomePod page should work like the Sonos page - swipe left for
  the song list, dial to select, button to play.
- Discovery (2026-10-22, live):
  - MA 2.10.0-dev has six player queues, and only `客厅`
    (`RINCON_804AF273361501400`) has items. `players/all` has no 起居室
    player, so there is no MA queue for the HomePod page to browse.
  - `media_player.qi_ju_shi_2` (起居室) reports `app_id: com.apple.Music`,
    `app_name: AirMusic`, i.e. Apple Music over AirPlay. HA exposes the
    current track and transport, not the Apple Music up-next list.
  - `music_assistant/get_queue` on that entity answers **500**.
  - mDNS from the LAN: 起居室 **does advertise `_raop._tcp`**
    (`464E4403A588@起居室`, plus `_airplay._tcp`), so MA's AirPlay (RAOP/AP1)
    provider should be able to see it. MA's airplay provider is enabled and
    `loaded` with empty config, yet discovers nothing - the usual cause is
    MA running in Docker without host networking (no mDNS).
- Firmware change: `PAGE_CFGS[1].has_queue` is now `true`, so the HomePod page
  opens the same queue browser (`_open_queue` -> `music_assistant/get_queue`
  on `_page().entity_id` -> MA `player_queues/items` -> `play_index`). With no
  MA queue it shows `MA QUEUE UNAVAILABLE`, i.e. an honest message rather than
  a dead swipe. Contract test asserts the HomePod page has `has_queue = true`.
- Resolved the same evening: the user added the HomePod to MA. It shows up as
  player `ap464e4403a588` (provider `airplay`, name 起居室) with a real queue
  (44 items, `current_index` 27), and HA exposes it as
  `media_player.qi_ju_shi` (`app_id: music_assistant`). The old Apple
  Music/AirPlay entity `media_player.qi_ju_shi_2` still exists.
  Config now:
  - `SONOS_POD_ENTITY_ID = media_player.qi_ju_shi` (MA player: state + queue)
  - `SONOS_POD_ALT_ENTITY_ID = media_player.qi_ju_shi_2` (direct AirPlay
    fallback while the MA player idles)
  Verified against the live system: `music_assistant/get_queue` ->
  `queue_id ap464e4403a588`; MA `player_queues/items` (offset 19, limit 16)
  returns 16 parsed items; MA `player_queues/play_index` index 27 returned
  200, the queue switched to `playing`, and HA reported
  `playing / app: music_assistant / 父亲写的散文诗 / vol 0.24`. So the whole
  swipe -> list -> dial -> button-play flow has working endpoints on the
  HomePod page.
- **Reversal (2026-10-22 19:00): MA cannot actually drive the HomePod.**
  With MA reporting `playing` (queue elapsed advancing, `active_source` =
  its own queue), the device's own entity `media_player.qi_ju_shi_2` stayed
  on `paused / com.apple.Music / 一生中最爱` and never reported an incoming
  AirPlay session; only volume commands landed (0.28 -> 0.06 echoed by both
  entities). `players/cmd/play`, `players/cmd/select_source` and stopping the
  built-in player all returned 200 and changed nothing (the stop even made
  MA go idle). HomePod is AirPlay-2-only; MA's `airplay` provider is
  RAOP/AirPlay 1, so the queue plays silence.
  Consequences, now in the code:
  - `SONOS_POD_ENTITY_ID` is back to `media_player.qi_ju_shi_2` (the
    HomePod's own player) and `SONOS_POD_ALT_ENTITY_ID` is commented out.
  - `PAGE_CFGS[1].has_queue = false`; `_open_queue()` shows
    `NO MA QUEUE HERE` on that page instead of silently doing nothing.
  - The MA player `ap464e4403a588` may still exist in MA; it is not usable as
    an output until MA supports AirPlay 2 or an AirPlay1->AP2 bridge
    (e.g. AirConnect) sits in front of the HomePod.
- Note: that MA player reports `is_volume_muted: None`, so the mute handling
  (parse -> bool) leaves `muted` false there; the MUTED status simply never
  shows on the HomePod page, which is correct for an AirPlay target.

## Sonos covers blank: Apple artwork + runtime staging malloc (2026-10-22)

- Symptom: several tracks on the Sonos page, never any album art.
- Root cause, two layers:
  1. MA now fills `entity_picture` from its iTunes artwork provider, so the
     URL is Apple's CDN (`is1-ssl.mzstatic.com/image/thumb/.../1000x1000bb.jpg`,
     ~220 KB over HTTPS) instead of the old QQ `https://y.qq.com/music/photo_new`
     path the firmware already rewrote to a 150x150 http rendition. The
     existing `https cover too large` guard would have rejected it anyway.
  2. The real blocker in the log was `album_art: no https staging buffer`:
     the 16 KB staging buffer was only malloc'd lazily on first use (inside
     the player poll loop), when the heap is fragmented to a few KB, so every
     cover failed and `_data.art_key.clear()` retried every 3 s forever.
- Fixes:
  - `album_art_stream.h`: Apple mzstatic thumbnails are rewritten to
    `150x150bb.jpg` (11.5 KB, verified against the live CDN: 150x150 11.5 KB,
    200x200 17.3 KB, 300x300 31 KB, 1000x1000 223 KB), mirroring the QQ
    rewrite. Decode memory also scales with width, so a small rendition is
    required, not just a smaller download.
  - The staging buffer is now reserved at boot: `ALBUM_ART::reserve_staging()`
    is called from `main.cpp` right after `hal.init()`, before WiFi/services
    fragment the heap. Boot log confirms `main: album-art staging buffer:
    16384 B`. The fetch path reuses that buffer via `detail::staging()`.
  - 19 contract tests pass (incl. the mzstatic rewrite + the boot-time
    reservation).
- If a cover is still blank, the log names the reason: `https cover too
  large`, `https decode failed: total=`, `streaming decode failed`, or
  `album-art JPEG decode failed` (wrap of any of the above).
- Follow-up from the serial log (2026-10-22 19:32, first real trace after the
  fixes): the cover *does* load, but only on the second attempt:
  `19:32:24 album-art HTTP status: -1` -> `JPEG decode failed`, then
  `19:32:27 album art rendered`. So the first HTTPS attempt after entering
  the app (or changing track) fails while the TLS client reallocates its RX
  buffer on the freshly fragmented heap; the failure path closes the client,
  and the retry 3 s later succeeds. That is why switching tracks quickly
  never shows a cover.
  `fetch_draw_task` now runs the whole fetch+decode as `fetch_draw_once()`
  twice (150 ms apart) instead of waiting for the next 3 s poll, and logs
  `artwork unavailable after retry` if both fail. 19 tests pass.

## Speeding up the Sonos page (2026-10-22)

- Report after the cover fix: artwork appears, but content updates feel much
  slower than the ai-passport player.
- Cause: `_handle_poll()` did `_refresh_state()` -> `_refresh_album_art_snapshot()`
  -> `_render()`. The cover is a ~200 KB LAN download (HA proxy) plus a JPEG
  decode, so the *new title/artist* waited for the artwork on every track
  change; the ai-passport player paints them first and drops the cover in
  afterwards. `POLL_MS` was also 3000.
- Fixes:
  - Metadata is painted first (`_render()` as soon as the state changed), then
    the cover is fetched and a second render follows.
  - `POLL_MS` 3000 -> 2000 for a snappier track change.
  - While rewriting the handler: `old_muted` / `old_external_input` change
    detection was missing (an earlier edit never applied), so MUTED / TV INPUT
    did not repaint when that state changed on its own; it is now part of
    `metadata_changed`.
  - Contract test asserts `_render()` precedes `_refresh_album_art_snapshot()`
    in `_handle_poll()` and that `POLL_MS = 2000`.
- Network note: HA's media proxy answers in ~30 ms / 207 KB from the LAN
  (6 MB/s), so transfer time is not the bottleneck; TLS to the external CDN
  was. MA's `imageproxy` endpoint rejects `?path=&size=` (400), so resizing
  has to happen on the decoder (LovyanGFX already decimates 1/4 for 1000px
  source into a 240px target using a fixed 3900 B pool).

## Final cover-art pipeline on the Sonos page (2026-10-22)

- Measured end to end on the device after the last change:
  `AppSonos: onCreate` 19:46:54 -> `album art rendered` 19:46:55 (**~1.2 s**),
  next entry 19:47:29 -> 19:47:33 (~4 s, DNS for the CDN host adds latency on
  that attempt). Before this it was **19 s** (19:43:58 -> 19:44:17) because the
  cover was the 207 KB original from HA's proxy over a link that was doing
  ~11 KB/s at that moment.
- What made it fast, in order of impact:
  1. Apple's artwork CDN answers **plain HTTP with no redirect** and serves
     any rendition (`http://.../150x150bb.jpg` -> 200, 8.7 KB vs 207 KB for
     `1000x1000bb.jpg`, verified with curl). `album_art_stream.h` now rewrites
     mzstatic URLs to `http://.../150x150bb.jpg`; no TLS handshake (the source
     of the earlier `HTTP status: -1` / `ESP_ERR_HTTP_CONNECT` failures) and no
     staging buffer.
  2. `_handle_poll()` paints metadata before fetching the cover, so a track
     change shows the new title/artist immediately; the cover follows.
  3. `POLL_MS` 3000 -> 2000.
- Source selection in `_refresh_state()`: a rewritable CDN is used directly
  (small + plain http); anything else falls back to HA's
  `entity_picture_local` proxy (plain http on the LAN, LGFX decimates the
  original with a fixed 3.9 KB pool).
- CDN coverage is deliberately source-agnostic, so switching MA between Apple
  and QQ does not change behaviour:
  - Apple `mzstatic.com/image/thumb/`: rendition -> `150x150bb.jpg`
    (207 KB -> 8.7 KB) and https -> http.
  - QQ `y.qq.com` / `y.gtimg.cn`: any `R<w>x<h>` in the file name ->
    `R150x150` (61.7 KB -> 8.3 KB) and https -> http. The match is on the
    host, not on `/music/photo_new/`, so `http://` URLs and the gtimg alias
    are covered too.
  - Everything else (e.g. NetEase `p*.music.126.net`, Tidal, Spotify art):
    no rewrite, so the HA proxy is used - correct but heavier (original
    size). Add a rewrite there if a source with such artwork becomes the
    default.
- Residual latency: the CDN path resolves `is1-ssl.mzstatic.com` on every
  fetch (a fresh client each time), which is the 1-3 s tail seen on some
  tracks. If that becomes annoying: cache the resolved IP, or prefer the LAN
  proxy when the payload is already small. Keep `fetch_draw_task`'s 2-attempt
  retry either way.

## MA QUEUE view: slow / "MA QUEUE UNAVAILABLE" (2026-10-22)

- Two separate causes, both memory/bandwidth, not the UI:
  1. `get_music_assistant_queue()` allocated its 8 KB response buffer with
     `heap_caps_malloc` at call time. On the fragmented heap that fails
     ("music assistant queue: insufficient memory for response", seen in a
     real log at 19:34) and the queue page shows `MA QUEUE UNAVAILABLE`.
     Now `HA_CLIENT::reserve_queue_buffer()` reserves it at boot (called from
     `main.cpp` next to the art staging hook), the function reuses it, and
     only a *temporary* fallback buffer is ever freed.
  2. The item list came from MA `player_queues/items`, whose JSON is ~5.7 KB
     per item (full `media_item` payload). 16 items = ~92 KB over WiFi, i.e.
     several seconds. `MUSIC_ASSISTANT_QUEUE_MAX_ITEMS` is now 10 (~57 KB);
     the dial only shows five rows at a time.
- Both fetches now log their duration: `queue_id found, current=.. (N ms)` and
  `items: N parsed of M seen (N ms)`, so the next report can be tuned with
  real numbers instead of guesses.
- Measured after the fixes (2026-10-22 20:02): queue header 115-167 ms,
  items 311-433 ms -> the queue opens in ~0.5 s instead of failing or taking
  seconds; cover renders ~1.4 s after entry (one failed streaming attempt,
  then the retry). The last polish buffers chunked (no Content-Length)
  responses too, so the first attempt decodes from memory and the cover
  should land in ~0.7 s with no "streaming decode failed" line.
- If the queue still feels slow at 10 items, the next step is a paged window
  (fetch ~6 items centred on the selection and extend when the user scrolls
  past the edge) instead of shrinking the list further.

## Cover retry starving the dial (2026-10-22 evening)

- Symptom: after the cover work, turning the dial did nothing and no cover
  appeared. Serial log: repeated `album_art: streaming decode failed` about
  every 1.5 s, plus earlier `Connection failed, sock < 0` / `Allocation
  failed`.
- Cause: the cover fetch runs synchronously in the main loop. On the weak
  link `esp_http_client_read()` returned 0 between TCP segments, tjpgd read
  that as end-of-file and the decode failed; `_data.art_key.clear()` then made
  the next poll retry immediately, so the loop spent nearly all its time
  blocking on a doomed fetch and never processed encoder/touch input.
- Fixes:
  - `Stream::read()` retries a few times (20 ms apart) when a read comes back
    empty but the transfer is not complete, instead of reporting EOF.
  - Small http covers (the 9-14 KB CDN renditions) are downloaded into the
    boot-reserved 16 KB staging buffer and decoded from memory; only payloads
    that do not fit (the ~200 KB LAN proxy original) still stream.
  - `_refresh_album_art()` backs off 5 s between attempts
    (`ART_RETRY_BACKOFF_MS`) and stops after 3 failures for the same track
    (`ART_MAX_FAILURES_PER_TRACK`); a new track resets both. The dial stays
    responsive even when the network is down - worst case the cover stays
    blank.
- Boot log now confirms both reservations:
  `main: album-art staging buffer: 16384 B` and
  `main: queue-header buffer: 8192 B`.

## Sharper covers + the abort they caused (2026-10-22 20:0x)

- Request: covers looked soft. `album_art_stream.h` now asks Apple for
  **240x240bb.jpg** (1:1 with the panel, 21.3 KB; the old 150x150 was
  upscaled). QQ renders R300x300 (25.8 KB) when the staging buffer can hold
  it, otherwise R150 (`STAGE_FITS_QQ300`): QQ has no R240 rendition.
- Regression found on device: **abort() on core 0 from the launcher**,
  backtrace resolved to `operator new -> __cxa_throw -> abort` at
  `launcher.cpp:1134` (`new AppSonos`). Cause: I had reserved 32 KB for the
  staging buffer on the *heap* at boot; `AppSonos` needs ~20 KB contiguous
  (GUI_Sonos alone carried a 12.9 KB restore array) and with 33 KB free but
  fragmented the allocation threw bad_alloc, which aborts under
  `-fno-exceptions`.
- Fixes:
  - Cover staging and the queue-header buffer are now **link-time .bss
    arrays** (function-local statics), not heap reservations. Static storage
    cannot fragment and costs the same DRAM.
  - Staging sized 24 KB (holds Apple 240x240, not QQ R300).
  - `GUI_Sonos::_restore_buffer` stays a member so it is freed with the app.
  - `idf.py size`: D/IRAM 148819 used / 197037 remain; heap at app entry is
    back to ~42.5 KB (was 52.8 KB before the staging buffers, 29.8 KB with
    the 32 KB variant). DeepSeek/GLM need TLS on core 1 (~35 KB contiguous),
    so do not raise the staging buffer without checking this number.
- Verified on device: `free mem: 42480`, `AppSonos: onCreate`,
  `album art rendered` 0.86 s later, no abort, no retry warnings.

## Cover/queue robustness pass (2026-10-22 22:0x)

- Symptoms reported after the first commit: first entry into Sonos aborted
  (black screen + reboot), cover sometimes missing, entering the queue slow or
  `MA QUEUE UNAVAILABLE`, queue header showing "white dots" in the top
  corners, heavy flicker while scrolling the queue, and the dial lagging at
  app entry.
- Root causes and fixes:
  1. **Abort on entry**: `new AppSonos` carried a 12.9 KB restore array, and
     the 24 KB cover staging was heap-reserved, so the object allocation threw
     `bad_alloc` (aborts under `-fno-exceptions`). Staging and the
     queue-header buffer are now link-time `.bss` arrays, and the restore
     buffer allocates lazily *and* falls back to 10.2 KB.
  2. **Socket/TIME_WAIT exhaustion**: every cover/queue fetch opened and closed
     its own TCP connection while `CONFIG_LWIP_MAX_SOCKETS=10` and
     `CONFIG_LWIP_TCP_MSL=60000` (TIME_WAIT = 120 s) held sockets for minutes;
     retries every 400 ms made it worse, so *new* connections failed with
     `sock < 0` (cover and queue) while the persistent HA client kept working.
     Now `MAX_SOCKETS=16`, `MAX_ACTIVE_TCP=24`, `TCP_MSL=3000` (in both
     `sdkconfig` and `sdkconfig.defaults`) and cover retries are one attempt
     per poll (2.5 s).
  3. **Artwork chain**: 240x240 (sharp, 1:1 canvas) -> 150x150 (small, usually
     survives a bad link) -> HA LAN proxy, one source per poll, 1.5 s request
     timeout, a heap guard that skips the attempt below 16 KB free, and the
     previous cover kept on screen until a new one decodes. The chosen URL is
     logged (`album_art: cover url: ...`).
  4. **Restore buffer shared with cover staging**: `GUI_Sonos` now uses
     `ALBUM_ART::staging_buffer()` as its scratch tile (they never overlap:
     staging is only written inside `draw_via_app_cpu`, which blocks the
     caller). Frees 12.9 KB of heap per app open and cannot fail.
  5. **Round-panel clipping**: the queue header drew "QUEUE" at x=14 and the
     counter right-aligned at x=226 on a *circular* 240 px panel, so only
     slivers were visible ("white dots"). The header is a centred `n/total`
     at y=14 now, and the bottom hints moved from y=215 to y=200.
  6. **Queue payload**: 10-item window (~57 KB instead of 92 KB) and the
     header response buffer is static, which took the open time to ~0.5 s.
- Verified on device after the pass: `restore buffer: 6480 px (shared, queue
  strips)`, `album art rendered (source 0)`, queue `queue_id found (64 ms)` +
  `items 10 parsed (311 ms)`, no repeated `sock < 0`, user reports the UI is
  smooth. 19 contract tests pass.

## Security

- Do not write Home Assistant tokens, WiFi passwords, or other secrets into this file, tests, logs, commits, or Codex memory.
- If a token must be updated, write only to the intended local config/secret location and avoid echoing it in command output.

## Suggested Next-Agent Startup

1. Read this file first.
2. Run `git status --short` and preserve unrelated user changes.
3. Read the important files listed above before editing.
4. Run `python3 test/test_reachy_dial_contract.py` before and after changes.
5. For firmware changes, build, flash, and verify with serial monitor on the real M5Dial.
