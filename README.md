# Point Collector

Point Collector is a cross-platform (Linux, Windows, Android) map app for collecting WGS84 points. It draws a slippy map from online tile servers, shows your current GPS position, and can take position from an internal device (phone or laptop GPS) or an external GNSS receiver on a serial port.

Built with Qt 6 and C++20.

## Features

- Slippy map with pan, zoom, and tile caching.
- Fractional zoom from pinch gestures and the mouse wheel. Whole-level steps from the `+`/`−` buttons and double-tap. Maximum zoom is 21.
- Multiple tile sources (XYZ and WCS), managed from the menu.
- Current position marker with an accuracy circle.
- GPS source selection:
  - **Internal device**: Qt Positioning (Android location, desktop platform location).
  - **External serial device** (Linux and Android): NMEA 0183, u-blox UBX, Septentrio SBF, and NovAtel binary, with optional automatic baud-rate detection.

## Using the app

### Map

- **Pan**: drag with the mouse or one finger.
- **Zoom**: mouse wheel, two-finger pinch, double-click or double-tap, or the `+` and `−` buttons.
- **Center on GPS**: the crosshair button (top right, under the zoom buttons), or the Map menu on desktop / the menu on Android.
- **Center on Tel Aviv**: Map menu.
- **Map Point**: a red `+` marks the map centre. Pan the map so it sits on the spot you want, then press the **Map Point** button (under the GPS button) or choose **Add Map Point…** from the menu. On desktop you can also right-click the spot on the map.

### Map points

The Map Point dialog asks for a name (default `PT-NNN`) and shows the map coordinate, your current GPS coordinate, and the distance between them. The map point must be near the GPS fix: within 100 m, or twice the horizontal accuracy when that is smaller (minimum 5 m). If there is no GPS fix yet, the distance is not checked.

Choose how to save the point:

- **Use map coordinates**: saves the `+` position.
- **Use current coordinates**: saves the GPS position.

Each point stores the GPS details that were available when it was saved: horizontal and vertical accuracy, GPS type, UTC date and time, satellites used and in view, HDOP, and PDOP.

Points are kept in a local SQLite database (`points.db` in the app data folder). Saved points appear on the map with their names. **Saved Points…** (in the Map menu, or the menu on Android) lists them newest first. Select points to delete them, or choose **Export CSV…**. On desktop, export opens a save dialog. On Android, export opens the system share sheet.

### Tile sources

Open **Map → Configure Tile Sources…** (desktop) or the menu on Android. Choose the active source from **Map → Tile Source**. Custom sources are saved between runs.

### GPS source

Open **Map → Configure GPS…** (desktop) or the menu on Android.

- **Source**
  - *Internal device*: uses the device's own location service. On Android this asks for location permission the first time.
  - *External serial device*: reads NMEA, UBX, SBF, or NovAtel data from a serial port.
- **Serial device**: pick from the list (`/dev/serial/by-id/*`, `/dev/ttyUSB*`, `/dev/ttyACM*`), or type a path. Press **Refresh** after plugging in a receiver.
- **Detect baud rate automatically**: tries 921600 down to 4800, then back up, and locks onto the first rate that gives valid frames. Turn it off to use the rate under **Baud rate**.

The settings are saved and reused on the next start.

On Linux the user running the app needs read and write access to the serial port. On most distributions that means membership of the `dialout` group (`sudo usermod -aG dialout $USER`, then log out and back in).

## Building

### Prerequisites

Run the prerequisite installer once. It installs the compiler, CMake, Ninja, and the Qt SDKs for each target:

```bash
./install-prereqs.sh --mode linux      # Linux desktop
./install-prereqs.sh --mode windows    # Windows cross-build (MinGW, from Linux)
./install-prereqs.sh --mode android    # Android (NDK, SDK, Qt for Android, OpenSSL)
./install-prereqs.sh                   # everything
```

Settings for versions and paths are in `scripts/prereqs.env`.

### Linux

```bash
./scripts/run-tests.sh      # configure, build, and run the unit tests
./build-linux.sh            # release build, packaged as a .deb in dist/
```

To run the app directly from the debug build:

```bash
./build/linux-debug/point-collector
```

### Windows (cross-compiled from Linux)

```bash
./build-windows.sh          # Windows release and NSIS installer (output in dist/)
```

### Android

```bash
./build-android.sh          # signed APK and app bundle (output in dist/)
./install-apk.sh            # installs the newest APK onto a phone connected over USB
```

The Android build bundles OpenSSL 3 so HTTPS tile servers work. It is built once by `install-prereqs.sh --mode android`, using `scripts/build-android-openssl.sh`.

## Running the tests

```bash
./scripts/run-tests.sh
```

The unit tests cover geographic math, zoom behaviour, tile sources, overlay icons, the GNSS protocol parsers, GPS configuration, map point rules, and the points database and CSV export.

The serial-port test runs against a real receiver only when you point it at one:

```bash
POINT_COLLECTOR_GPS_DEVICE=/dev/ttyUSB0 POINT_COLLECTOR_GPS_BAUD=4800 \
    ./build/linux-debug/point_collector_tests --gtest_filter='SerialGpsReaderHardwareTest.*'
```

`POINT_COLLECTOR_GPS_BAUD` is optional. If set, the test also checks the detected rate.

## Project layout

- `src/`: application code.
  - `MapWidget`, `GeoCoord`, `TileCache`, `TileSource`: map rendering and tiles.
  - `LocalGpsService`: internal device GPS through Qt Positioning.
  - `GnssProtocol`: NMEA, UBX, SBF, and NovAtel frame parsing.
  - `SerialGpsReader`: serial port reading and baud-rate detection (Linux `termios`, Android `UsbManager`).
  - `GpsConfig`, `GpsConfigDialog`: GPS settings and their dialog.
- `tests/`: GoogleTest unit tests.
- `scripts/`: build and environment helpers.
- `android/`: Android manifest and resources.

## Third-party components

- **Hatanaka (CRINEX) decoder** (`src/hatanaka/`): a port of the CRX2RNX tool from RNXCMP by GSI Japan, used to read compressed RINEX observation files. When you use or redistribute this code, please cite:

  Hatanaka, Y. (2008). A Compression Format and Tools for GNSS Observation Data. *Bulletin of the GSI of Japan*, 55, 21–30.
