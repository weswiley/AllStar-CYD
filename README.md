# AllStar-CYD · Community Edition

Native AllScan touchscreen controller for the RockBase NM-CYD-C5.
This beta targets the ESP32-C5HR8 with 16 MB flash, 8 MB PSRAM,
320 × 240 ST7789 and XPT2046. Other CYD boards may have different pinouts.

[Shop for the RockBase NM-CYD-C5 (ESP32-C5) on Amazon](https://link.amazon/B00VOQy3Z) · **Affiliate link**

As an Amazon Associate I earn from qualifying purchases.

**[Open the USB web installer](https://weswiley.github.io/AllStar-CYD/)** · **[Update over Wi-Fi](#update-from-the-touchscreen)** · [Latest release](https://github.com/weswiley/AllStar-CYD/releases/latest)

Already running **v0.21.0 or later**? Get over-the-air (OTA) updates directly
from GitHub using **Settings → Updates**. No computer, browser or compiler required.

## Touchscreen preview

These screen renders use sample node numbers, call signs and release versions.

| Favorites | Manual entry |
| :---: | :---: |
| ![Four favorites with the linked node highlighted in green](screenshots/favorites.png) | ![Telephone keypad for entering a node number](screenshots/keypad.png) |
| **Tap an unlinked favorite** | **Tap a linked favorite** |
| ![Connect, Monitor and Cancel options for the selected favorite](screenshots/connect-monitor.png) | ![Disconnect and Cancel options for the same favorite after it connects](screenshots/disconnect-option.png) |
| **Connecting a favorite** | **Disconnecting a favorite** |
| ![Connecting to the highlighted favorite with two protected links](screenshots/connecting.png) | ![Disconnecting the highlighted favorite while skipping protected nodes](screenshots/disconnecting.png) |
| **Connected nodes** | **Settings** |
| ![Three connected nodes with two marked as protected](screenshots/links.png) | ![Settings with Updates beside Web setup](screenshots/settings.png) |

## Update from the touchscreen

**First time using OTA?** Boards running v0.20.0 or earlier need one
[USB upgrade](#install) to v0.21.0 or later. After that, the controller can
reach GitHub over Wi-Fi even when AllScan is offline.

1. Park the vehicle, connect steady power and join Wi-Fi with internet access.
2. Tap **Settings → Updates → Check**. If you see **Up to date**, tap **Back**.
3. If a newer release is available, compare **Installed** and **Available**.
   Tap **Back** to keep your version or **Install** to start the download.
4. Keep power connected through the automatic restart. Open **Settings → Updates**
   again to verify the installed version.

| Check GitHub | No newer release |
| :---: | :---: |
| ![Firmware updates screen with the installed version and Check button](screenshots/ota-check.png) | ![Up to date appears when no newer release is available](screenshots/ota-current.png) |
| **Review a newer version (example)** | **Installation progress** |
| ![Compare versions and choose Install or Back](screenshots/ota-confirm.png) | ![Installation at 65 percent with a reminder to keep power connected](screenshots/ota-installing.png) |

**What stays saved?** OTA writes only the new application and boot selection.
It leaves Wi-Fi settings, touchscreen calibration, saved AllScan login,
Tailscale enrollment and protected nodes in place. You choose when to check
and install.

**If the check or download fails**, verify internet access and tap **Check**
again. A failed download or checksum leaves the current firmware selected.
**No OTA release published** means the latest release has no OTA metadata.

Starting with v0.23.0, an interrupted firmware download gets up to three
automatic retries during the same installation. Keep the controller powered
while the retry counter is visible. If you are upgrading from v0.22.0,
its older updater still handles that download. Automatic retries apply to
the next update after v0.23.0 boots.

<details>
<summary>Firmware verification, rollback and USB recovery</summary>

The updater checks the board identifier, version, length, ESP32-C5 image
and SHA-256 digest before selecting the new boot slot. It trusts the GitHub
release publisher over HTTPS. The checksum is not a separate signature.
The inactive application slot receives the image. NVS, bootloader and
partition table stay in place. On a rollback-enabled bootloader, the new
firmware confirms boot from the UI loop after 15 seconds of uptime. A reset
before confirmation can roll back the update. A failed network login alone
does not trigger rollback.

After OTA, use the touchscreen for subsequent updates. The USB installer's
**Upgrade only** always writes the first slot and cannot switch back from
the second slot. Avoid a fresh install to troubleshoot a network error.

</details>

## Install

Use a USB data cable and desktop Chrome or Edge. Back up the board first
and close serial monitors. Select **New / fresh install** only for a matching
board whose previous firmware you are prepared to replace. The installer checks
the chip and flash size, but cannot identify the wiring or board model.
First installation writes the bootloader, partition table, OTA selector and
application. It does not sanitize the previous contents of flash. Use a clean
board or one you own and trust. Use **Upgrade only** only for this edition with
the same partition layout and active first application slot. The installer
does not intentionally erase NVS. An interrupted update can require USB recovery.

If the installer reports **Verified** but the screen stays black, unplug
and reconnect USB once without holding BOOT. Wait for calibration before
trying another installation. The installer pulses RTS after verification
to start the application on the NM-CYD-C5.

## Set up the radio

1. Calibrate the four corners and center. Join the temporary **CYD-Setup-XXXX**
   network with the Wi-Fi QR or numeric password on the screen. Stay connected
   without internet and visit **http://192.168.4.1/** within ten minutes.
   Use a private location. This local HTTP page is protected by setup Wi-Fi.
2. Enter WPA2/WPA3 Personal Wi-Fi and the local AllStar node number you control.
   Keep **Use Tailscale** off for direct access. Supply an HTTPS URL in the form
   `https://radio.example.org/allscan/`. Port 443 and AllScan TouchGUI are required.
3. For remote access, join the AllScan host to Tailscale and allow the controller
   to reach it on TCP 443. Turn on **Use Tailscale**, enter the server's Tailscale
   IPv4 address and choose a controller name. After reboot, scan the approval
   QR on the screen if prompted and authorize the device in the same tailnet.
   The firmware uses MicroLink, a third-party Tailscale client. No exit node,
   subnet routing, reusable auth key or direct fallback is required.
4. Leave **Advanced HTTPS trust** closed for normal setup. Publicly trusted
   HTTPS works automatically. If a self-signed certificate is presented,
   the controller displays the server and SHA-256 fingerprint. Check all
   64 digits against a trusted copy on the server before tapping **Trust**.
   If uncertain, tap **Cancel**. Restart to retry. The controller pins the
   exact certificate for this profile, including when connecting by IP.
   A changed pin requires approval again. **Replace** removes saved login
   information. Explicit PEM configuration remains available for private CAs.
   Never enter a private key.
5. Optionally enter your **AllScan username and password** together
   (up to 32 and 63 bytes respectively). This enables Vehicle Mode.
   Leave both empty to retain a saved login for an unchanged hub.
   Use the temporary Wi-Fi only in a private location. The setup page uses
   HTTP, so anyone with access to the setup network may pose a risk.
6. **Save & restart** tries Wi-Fi first. After authorization, **Tailnet ready**
   means the peer route is up. AllScan still needs a trusted certificate,
   a matching server name and a valid account. Check for **SIGNED IN**.
   If login fails, reopen **Web setup** and correct both fields.
7. Vehicle Mode restores a saved session or uses the encrypted login if
   the session is missing or expired at startup. Turning it off pauses
   automatic login. Use **Forget AllScan login** to remove it. Changing
   the hub, connection mode or TLS settings clears the prior login.
   A touchscreen login saves a session only. Remove an older web login
   before switching accounts.

The encryption key is stored on the device along with Wi-Fi and identity
data. Someone with physical access could recover the password. Use a
dedicated account and revoke access if the board is lost. Do not operate
while driving.

## Version 0.23.0 beta

The dashboard can reuse AllScan's HTTPS event stream across background
refreshes. It checks for fresh events from the configured hub and reconnects
if the feed stalls. Every control operation starts with fresh link and
permission checks. The background snapshot cannot authorize a command.

With enough internal heap, a separate HTTPS connection carries the permission
request and command. The live preflight stream can then confirm the final
link change. The controller only reuses a fully drained HTTP response on
the same interface for less than three seconds. It never replays a command
after a network failure. Serial timing lines distinguish new and reused
requests. Compare command acceptance and total elapsed times separately.

Tailscale can start as soon as the clock synchronizes. The controller checks
direct paths every two seconds instead of three and can request a handshake
immediately after a relay change. The shorter interval adds some network
traffic.

The OTA updater retries metadata reads and uses HTTP byte ranges to resume
a download. If the server returns the full file, the updater skips bytes
already written. The full SHA-256 and ESP image checks still have to pass
before the boot slot changes. A power cycle requires starting over.

## Version 0.22.0 beta

Opening a favorite, manual confirmation or group disconnect starts a
read-only permission request while you decide. A successful response can
be used for up to two seconds. After that, the controller checks again.
Cancel discards the request. No command is sent until you confirm, and the
controller still checks the current links and protected nodes first.

**Accepted - checking link** means AllScan accepted the command. The
controller waits for live status before reporting the result. If the
favorite enters the connecting state, the stream can stay open for up to
four seconds to avoid another HTTPS connection. A slow link that stays
pending may therefore take longer to reach the final read-only retry.
Serial logs measure acceptance and total elapsed time from the command tap.

## Version 0.21.0 beta

Adds manual GitHub release updates for the NM-CYD-C5 with the default
16 MB layout. The two 0x640000-byte app slots start at 0x10000 and 0x650000.
Maintainers publish by pushing a matching numeric version tag such as
`v0.21.0` after testing. The release workflow builds, checks the Web Flasher
and publishes `ota.txt`, `AllStar-CYD-C5.bin` and `notices.txt`. A push to
main alone only deploys the Web Flasher. The device uses the latest release
for metadata and the exact version tag for the application download.

## Version 0.20.0 beta

The NM-CYD-C5 uses a 153,600-byte RGB565 canvas in PSRAM. The UI transfers
adjacent changed 16-row strips together at 20 MHz and falls back to direct
drawing if allocation fails. The UI loop owns both the ST7789 and XPT2046
on shared SPI. Rotation remains a panel setting. Slow transfers of 100 ms
or more report row count and elapsed time on serial.

During a background read, page arrows, Links, favorite selection and manual
number entry can use the last completed snapshot. Wait for the fresh check
before choosing a command. A changed favorite list, active mask or protected
link mask cancels a pending selection. Commands retain the separate live
preflight. Menu taps queued during a poll expire after 1.5 seconds.

Some successful opens in testing on 0.19.1 exceeded its 3-second background
socket timeout. Tailscale background sockets now allow 5 seconds. Station
Wi-Fi requests power saving off to reduce wake latency at the cost of higher
power consumption. For slow or failed requests, compare Hub timing open
(connection including TLS), headers and body with Tailnet peerHint, local
and peer relay regions and Wi-Fi RSSI. The path hint reflects peer state
and cannot prove which route a packet took. No relay change is triggered
by an HTTP delay alone.

## Version 0.19.1 beta

A failed status or permission refresh with a valid session shows RETRYING.
Controls stay disabled until a successful check. The dashboard retries after
three seconds and also offers Retry. Rejected or expired sessions still
follow the login flow. The controller checks renewed cookies before closing
the stream. Background requests use shorter socket and first-event timeouts.
On the 320 x 240 display, automatic updates skip unchanged tiles and buttons.
Dashboard touch sampling uses a 5 ms loop delay with four samples per tap.

## Version 0.19.0 beta

The dashboard clears both bottom rows before drawing controls so text from
the previous screen cannot show through between buttons.

After a command, the controller follows the same AllScan status stream for
up to two seconds after the first pending update. A confirmed change ends
the wait immediately. If still pending, it makes one final read-only status
request. Each update replaces the link list and checks protected nodes.
Serial **Hub stream** lines report event timing from the start of the read.
The first-event behavior below describes the previous release.

## Version 0.18.0 beta

The controller can reuse a fully read HTTPS response's connection for a
subsequent GET within the same action. The permission check and live link
check still precede every control operation. Commands always use a fresh
connection and are never automatically replayed. Each live status stream
closes after its first nodes event. A partial stream read can return after
250 ms while the overall event timeout remains 12 seconds.

To compare timings, record the serial **Hub timing** lines at 115200 baud.
Each line identifies a request type, new or reused connection, opening
time (including sending the headers), time to response headers and body
processing time in milliseconds. **Hub control** includes the action name
and total worker time. Compare several successful runs over the same relay.
The original v0.17.0 measurements include one connect at 9324 ms and one
disconnect at 14004 ms. These are individual observations, not averages.

## Version 0.17.0 beta

Tap a favorite to show its controls below the grid. Yellow marks a selection
or pending link, green a connected favorite and teal a monitor link. The
controller ignores repeat taps during a request. After an unconfirmed
result, check **Links** before deciding whether to try again.

The native grid uses the most recent AllScan TouchGUI favorites. Before
sending a command the controller checks permission, favorites and current
links. It checks status immediately after the command, with up to two
extra reads if the transition is still pending. These reads never resend
commands. The last confirmation normally skips the duplicate TouchGUI
download. Serial output includes total worker time in milliseconds.

## Version 0.16.1 beta

Open **Settings → AllScan** to distinguish a saved web login from a
session alone. If the server rejects a restored session, Vehicle Mode
can try the saved web login once and recheck permissions. This retry
does not replay node commands. A session alone cannot renew a rejected
login. In that case, enter both AllScan fields in **Web setup** once.
Serial diagnostics report the dashboard sign-in state without credentials.

## Version 0.16.0 beta

With **Use Tailscale** enabled, AllScan stays on the tunnel. After the
control connection is established, the controller gives the hub handshake
32 seconds. If no usable session appears, it requests the hub's advertised
relay region when available and different. Further attempts rotate through
eligible regions in the Tailscale map at 60-second intervals. The controller
skips regions marked Avoid and nodes used only for STUN. If there is no
alternative, the current region stays selected.

**Switching relay** indicates an attempt. **Tailnet ready** requires a
working peer session and tunnel interface. A working session stops the
rotation. Bad credentials, certificate errors and HTTP failures do not
trigger a switch. Changing relay cannot fix a missing peer, expired device
authorization or denied access. Selection is in memory and starts over
on reboot. Enrollment and the saved server address remain unchanged.

## Version 0.15.0 beta

Tap **Settings** from Home or the dashboard. Browsing settings does not
restart the controller or start a setup network.

- **Display** adjusts brightness, flips the screen and starts touch calibration.
- **Wi-Fi** shows the saved network and IP. Choose another network or
  confirm **Forget network** to remove the Wi-Fi profile.
- **AllScan** toggles Vehicle Mode and favorite switching. Forgetting the
  saved AllScan login requires confirmation and disables Vehicle Mode.
- **Tailscale** shows connection status and any pending enrollment QR.
  **Configure** asks before restarting into Web setup.
- **Web setup** handles the server, credentials, trust and protected nodes.
  **Cancel** returns to Settings. **Restart** temporarily disconnects Wi-Fi.

## Version 0.14.0 beta

To mount the USB-C port on the opposite side, tap **Settings → Display →
Rotate** in the current release. The screen flips immediately and remembers
the position after power loss. Tap **Rotate** again to switch back. Vehicle
Mode can remain off. In v0.14.0, Rotate is under **Car ON** or **Car OFF**.

Alternatively, use **Web setup → Display → Rotate display 180°** and save.
Existing installations keep their original orientation by default.

Both positions use the full 320 × 240 landscape layout. The ST7789 uses
rotation 1 or 3. XPT2046 calibration stays in the original coordinates.
Flipped touch points and calibration targets map to (319 − x, 239 − y),
so switching orientations does not require recalibration.

## Version 0.13.0 beta

In **Web setup → Which nodes should stay connected?**, enter up to 32
exact node numbers separated by commas, spaces or new lines. For example,
enter `123451, 45678, 789012` to protect three independent links. Save
and restart. On a new installation, leaving this blank protects only
the local hub. No number range is inferred from the hub number.

When upgrading an existing configured controller, the old block of ten
remains protected. The web form lists the other nodes in that block so
you can review them. To stop protecting a number, delete it and check the
removal confirmation. Review the list if you switch to a different hub.

## Version 0.12.0 beta

Adds touchscreen certificate approval and optional setup login, removes the stale Tailscale waiting notice and
shortens the home title to fit alongside the Vehicle Mode button.

## Controls

Use the 2×2 favorites grid or numeric keypad. **Links** lists direct connections.
Protected links stay visible with a **Protected** label. The controller
skips these nodes during manual entry, favorite switching, monitoring and
disconnects. It never requests disconnect-all. This setting cannot prevent
a remote disconnection or reconnect a lost link.
Start with read-only status and verify your node and link list before operating.
The UI supports up to 32 favorites and a 32 KiB status event.

## Build and test

Use Git, Python with PlatformIO Core 6.2, and Node.js 22 with npm.
Run from the repository root.

```sh
pio run -e nm-cyd-c5
npm ci
python tools/package_web.py
node web/test.cjs
python -m http.server 8000 --bind 127.0.0.1 --directory docs
```

Open http://localhost:8000/ for a local installer. GitHub Actions builds from source and deploys the generated docs directory to GitHub Pages. The installer bundles esptool-js
locally and checks SHA-256 before writing, then verifies flash by MD5.
The manifest checks integrity and is not a signing mechanism.

MicroLink and Nayuki QR generator are pinned by commit in tools/dependencies.py.
The build allocates a distinct lwIP index to the tunnel. Large TLS allocations
prefer PSRAM. The relay preference is set in include/cyd_ml.h. Change it
for your deployment if needed. Third-party notices are in docs/notices.txt.

This is a community beta. Simulations do not validate physical flashing,
site-specific certificates, hotspot behavior or on-air operation.

