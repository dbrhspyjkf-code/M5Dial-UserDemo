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

- `app_rfid_test` (launcher slot 2) is now a two-page tool: horizontal swipe (same gesture as the screensaver) flips READ / WRITE; encoder button quits. Both pages share a top READ|WRITE pill tab.
- READ page is unchanged behavior: mirrors `RFID_SERVICE::last_scanned_sn()` from the always-on boot scan service.
- WRITE page writes a fixed 16-byte payload (`WRITE_TEXT`, default "M5Dial") when a card is placed: SAK-dispatched via the new `rc522_tag_probe()` - MIFARE Classic (SAK 0x08/0x18) authenticates with factory transport key A and writes block 4 (first data block of sector 1; never block 0 or a sector trailer), NTAG/Ultralight (SAK 0x00/0x11) writes pages 4-7. Read-back verify before the green WRITE OK badge; unsupported SAKs (e.g. DESFire 0x20) are reported, not written.
- Driver additions in `components/esp-idf-rc522`: `rc522_tag_probe` (WUPA -> anticoll -> SELECT, returns UID+SAK, leaves tag selected), `rc522_mfc_auth/_write_block/_read_block`, `rc522_ntag_write_page/_read`. CRCs are appended in software via the RC522 CRC coprocessor (TxModeReg stays reset, same convention as the HLTA frame) - the scan path never SELECTs, so writing could not reuse it.
- CONCURRENCY RULE: the boot scan task polls the RC522 every 125ms; raw tag commands must only run through `RFID_SERVICE::pause_scan()` (pauses + waits 200ms for the in-flight poll to finish) ... `resume_scan()`. The write app holds the pause while on the WRITE page except during the 3s result window; onDestroy is a safety net that always resumes. While paused, phone-card tap-to-turn-off is naturally inactive.
- Same-card debounce: after a successful/failed write the SN is remembered; the IDLE probe skips rewriting until the field is seen empty once (otherwise the 3s result->IDLE loop would rewrite + double-beep forever while the card stays on the reader).
- Not yet verified on device (build-only, `idf.py build` OK 2026-10-16): needs a real MIFARE Classic card and an NTAG21x tag for on-hardware validation.
- 2026-10-16 on-device debugging session: app open / swipe / write-page entry / scan pause / 60ms probe loop all confirmed working via added diagnostics (every 3s `probe: no tag (ESP_ERR_NOT_FOUND)` heartbeat, `touch gesture:` lines). A small NTAG213 sticker could NOT be coupled by the M5Dial reader at ANY screen position (phone reads the sticker fine, and the M5Dial reads the phone fine -> reader + sticker both healthy, the pair just couples too weakly). PHYSICAL LIMIT, not fixable in firmware: small stickers have small antennas; validate WRITE with a full-size white card or keyfob instead. Note the sticker was NOT blank (carried a factory NDEF URL - "empty" tags still answer WUPA and show their SN on the READ page).

## Security

- Do not write Home Assistant tokens, WiFi passwords, or other secrets into this file, tests, logs, commits, or Codex memory.
- If a token must be updated, write only to the intended local config/secret location and avoid echoing it in command output.

## Suggested Next-Agent Startup

1. Read this file first.
2. Run `git status --short` and preserve unrelated user changes.
3. Read the important files listed above before editing.
4. Run `python3 test/test_reachy_dial_contract.py` before and after changes.
5. For firmware changes, build, flash, and verify with serial monitor on the real M5Dial.
