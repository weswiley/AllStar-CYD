# AllStar-CYD · Community Edition

Native AllScan touchscreen controller for the RockBase NM-CYD-C5.
This beta targets the ESP32-C5HR8 with 16 MB flash, 8 MB PSRAM,
320 × 240 ST7789 and XPT2046. Other CYD boards may have different pinouts.

**[Open the USB web installer](https://weswiley.github.io/AllStar-CYD/)**

## Install

Use a USB data cable and desktop Chrome or Edge. Back up the board first
and close serial monitors. Select **First installation** only for a matching
board whose previous firmware you are prepared to replace. The installer checks
the chip and flash size, but cannot identify the wiring or board model.
First installation writes the bootloader, partition table, OTA selector and
application. It does not sanitize the previous contents of flash. Use a clean
board or one you own and trust. Use **Update** only for this edition with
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
4. HTTPS checks the public CA bundle by default. For a private certificate,
   enter the DNS name on the certificate and paste a trusted public CA or
   self-signed PEM certificate (up to 2301 bytes). Verify it independently.
   Never paste a private key. This is often necessary when accessing by IP.
5. **Save & restart** tries the new Wi-Fi before committing the profile.
   If the hub is unreachable, check the URL, certificate name, clock and
   firewall. Reopen **Settings → Web setup** to change networks or modes.
   Changing the hub or transport clears the saved AllScan session.
6. Sign in on the device. Vehicle Mode can restore a valid saved session.
   Store the device securely. NVS stores Wi-Fi and device identity data.
   The session encryption key is on the same device. Revoke the session
   and the tailnet device if hardware is lost. Do not operate while driving.

## Controls

Use the 2×2 favorites grid or numeric keypad. **Links** lists direct connections.
Node numbers sharing the hub's prefix before the last digit are protected.
For example, hub 123450 protects 123450 through 123459. Switching favorites
only targets eligible favorites. The device never requests disconnect-all.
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

