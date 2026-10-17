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

## Security

- Do not write Home Assistant tokens, WiFi passwords, or other secrets into this file, tests, logs, commits, or Codex memory.
- If a token must be updated, write only to the intended local config/secret location and avoid echoing it in command output.

## Suggested Next-Agent Startup

1. Read this file first.
2. Run `git status --short` and preserve unrelated user changes.
3. Read the important files listed above before editing.
4. Run `python3 test/test_reachy_dial_contract.py` before and after changes.
5. For firmware changes, build, flash, and verify with serial monitor on the real M5Dial.
