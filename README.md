# Echo Show Button Webhooks (Magisk Module)

A lightweight, config-file-driven native C daemon (`echo_btn_daemon`) and Magisk module for **Amazon Echo Show** devices running **LineageOS** (tested on Echo Show 5 2nd Gen / `cronos`, LineageOS 18.1).

It fixes the top mute button acting as a screen-off power button and exposes all hardware buttons and GPIO switches directly to **Home Assistant** (or any HTTP endpoint) via `POST` webhooks—with **zero polling** (`poll()` on `/dev/input/event*`).

## Features

- **Fixes Mute Button Screen-Off Behavior:** Remaps `gpio-privacy-button` (`key 116`) to `WAKEUP` so pressing mute wakes the screen if off, never turns the screen off when on, and lets the hardware privacy latch toggle mic mute cleanly.
- **Zero-Recompile Config File:** Configure any combination of webhooks in `/data/adb/modules/echo_mute_button/echo_btn.conf` (or pass a custom config path as `argv[1]`). Leave any webhook commented out or empty to disable it.
- **Supported Events:**
  - `webhook_mute_press` — Mute/Privacy button single press
  - `webhook_mute_double_press` — Mute/Privacy button double press (within `double_press_ms`)
  - `webhook_volume_up` / `webhook_volume_up_double_press` / `webhook_volume_up_hold`
  - `webhook_volume_down` / `webhook_volume_down_double_press` / `webhook_volume_down_hold`
  - `webhook_mic_muted` / `webhook_mic_unmuted` — Hardware mic privacy latch (`gpio-privacy-state`, synced on boot + live changes)
  - `webhook_camera_closed` / `webhook_camera_open` — Physical camera shutter slider (`SW_CAMERA_LENS_COVER`, synced on boot + live changes)
- **Periodic State Polling (`poll_interval_s`):** Re-checks GPIO switch states every `poll_interval_s` seconds (default `30`, `0` to disable) and reports any state changes.
- **Optional Two-Way Home Assistant Mute Sync:** Set `ha_url`, `ha_token`, and `ha_mute_entity` in `echo_btn.conf` to periodically poll a Home Assistant switch/boolean and sync Android's OS-level mic mute (`FromApi`) to match (when the hardware privacy latch isn't engaged).
- **Live Config Reload:** Send `SIGHUP` (`killall -HUP echo_btn_daemon`) after editing `echo_btn.conf` to reload without rebooting.

## Installation

1. Download the latest flashable `.zip` from **Releases** (or build via `.github/workflows/build.yml`).
2. Flash the `.zip` in **Magisk Manager → Modules → Install from storage**.
3. Edit `/data/adb/modules/echo_mute_button/echo_btn.conf` with your Home Assistant webhook URLs.
4. Reboot (or run `killall -HUP echo_btn_daemon` if already running).

## Example `echo_btn.conf`

```ini
double_press_ms=600
long_press_ms=800

webhook_mute_press=http://homeassistant.local:8123/api/webhook/echo_interrupt
webhook_mute_double_press=http://homeassistant.local:8123/api/webhook/echo_refresh

webhook_volume_up=http://homeassistant.local:8123/api/webhook/echo_interrupt
# webhook_volume_up_double_press=
# webhook_volume_up_hold=
webhook_volume_down=http://homeassistant.local:8123/api/webhook/echo_interrupt
# webhook_volume_down_double_press=
# webhook_volume_down_hold=

webhook_mic_muted=http://homeassistant.local:8123/api/webhook/echo_mic_muted
webhook_mic_unmuted=http://homeassistant.local:8123/api/webhook/echo_mic_unmuted

# webhook_camera_closed=
# webhook_camera_open=
```

## Notes

- **Mute button hold:** Holding the mute/privacy button for ~8–10 seconds is handled at the hardware PMIC level for forced power-off, so hold is intentionally not exposed for the mute button.
- **Permissions:** Requires root (Magisk) to read `/dev/input/event*` and overlay `/system/usr/keylayout/gpio-privacy-button.kl`.
