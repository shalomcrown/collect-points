# Installing Point Collector

Pre-built packages for Linux, Windows, and Android are published on the [GitHub Releases page](https://github.com/shalomcrown/collect-points/releases/latest).

Each release includes:
- `point-collector-<version>-Linux.deb` — Debian/Ubuntu package (x86_64)
- `point-collector-<version>-win64.exe` — Windows installer (64-bit)
- `point-collector-<version>-arm64-v8a.apk` — Android package (ARM64)
- `SHA256SUMS.txt` — SHA-256 checksums for verifying downloads

---

## Linux (Debian / Ubuntu)

1. Download `point-collector-<version>-Linux.deb` from the [latest release](https://github.com/shalomcrown/collect-points/releases/latest).
2. Install it with `apt` so any missing Qt 6 dependencies are pulled in automatically:
   ```bash
   sudo apt install ./point-collector-<version>-Linux.deb
   ```
3. Launch **Point Collector** from your application menu or run `point-collector` in a terminal.

### External serial GPS permissions

To use a USB/serial GNSS receiver on Linux, your user needs access to serial ports (usually the `dialout` group):

```bash
sudo usermod -aG dialout "$USER"
```

Log out and back in for the group change to take effect.

---

## Windows (64-bit)

1. Download `point-collector-<version>-win64.exe` from the [latest release](https://github.com/shalomcrown/collect-points/releases/latest).
2. Double-click the installer and follow the prompts.
   - If Windows SmartScreen shows a warning ("Windows protected your PC") because the installer is not code-signed with a commercial certificate, click **More info → Run anyway**.
3. Launch **Point Collector** from the Start Menu.

---

## Android (ARM64)

1. On your Android device, open the [latest release](https://github.com/shalomcrown/collect-points/releases/latest) and download `point-collector-<version>-arm64-v8a.apk`.
2. Tap the downloaded APK to install it.
   - If prompted, allow your browser or file manager to **Install unknown apps**.
3. When you first open the app, grant **Location** permission if you plan to use the phone's internal GPS.

### External USB GNSS receivers

Connect the receiver with a USB-OTG cable/adapter and approve the Android USB permission prompt when it appears, then select **External serial device** in **Configure GPS…**.
