# Point Collector

Point Collector is a cross-platform (Linux, Windows, Android) map app for collecting WGS84 points and specifically doing GPS averaging. It can connect to external GPS devices  especailly NovaTel, Spetentrio and u-BLox. These can be attached to your device (PC or phone), the app knows how to talk to them and can set the external GPS to fixed mode (if desired) after the averaging. 
During averaging, you can collect PPK data for later processing, externally or using the app itself.


Built with Qt 6 and C++20.

## Installation

Download the latest Linux (`.deb`), Windows (`.exe`), or Android (`.apk`) package from [GitHub Releases](https://github.com/shalomcrown/collect-points/releases/latest).

See [INSTALL.md](INSTALL.md) for step-by-step installation instructions for each operating system.

## Features

- Slippy map with pan, zoom, and tile caching.
- Fractional zoom from pinch gestures and the mouse wheel. Whole-level steps from the `+`/`−` buttons and double-tap. Maximum zoom is 21.
- Multiple tile sources (XYZ and WCS), managed from the menu.
- Current position marker with an accuracy circle.
- GPS source selection:
  - **Internal device**: Qt Positioning (Android location, desktop platform location).
  - **External serial device** (Linux and Android): NMEA 0183, u-blox UBX, Septentrio SBF, and NovAtel binary, with optional automatic baud-rate detection.
  - **A-GPS / Ephemeris upload**: sends u-blox MGA-INI time/position seed frames and optional AssistNow Online ephemeris to a connected u-blox receiver.
- Point collection methods:
  - **Map coordinates** (`+` reticle) and **current GPS coordinates**.
  - **Local averaging** and **device averaging**, recording final horizontal and vertical standard deviations.
  - **PPK raw observation recording** from external GNSS receivers.
- **RTK base setup**: fix a connected u-blox, NovAtel, or Septentrio receiver at a saved point and send RTCM 3 (or NovAtel native) corrections.
- **Projects**: organize points into named projects, switch between projects, or delete a project and its points.
- **Local PPK post-processing**:
  - In-process RTKLIB static/combined post-processing for raw receiver logs and RINEX files.
  - Built-in RINEX conversion and Hatanaka (CRINEX `.crx` / `.??d`) decompression.
  - Base station data from local files or public CORS downloads (NOAA CORS, IGS / BKG Data Center).
  - Interactive CORS station picker showing stations on the map with coverage circles and a distance-sorted table.
- Local SQLite database (`points.db`) with saved-points viewer, deletion, and CSV export (including averaging SD and PPK results).
- **Keep Screen On** toggle on Android.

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

- **Use map coordinates**: saves the `+` position (GPS fields are left empty).
- **Use current coordinates**: saves the current GPS position.
- **Local averaging / Device averaging**: averages fixes over time and stores the final horizontal and vertical standard deviations. Local averaging runs for the max time, and stops early only when both the SD and the receiver's horizontal accuracy are at or below **Stop early below**.
- **PPK recording**: records raw GNSS observations to a local file for post-processing.

Each GPS-based point stores the telemetry available when it was saved: horizontal and vertical accuracy, GPS type, UTC date and time, satellites used and in view, HDOP, and PDOP. Points are kept in a local SQLite database (`points.db` in the app data folder) and appear on the map with their names. Use **Saved Points…** to view, delete, or export points to CSV.

Heights from an external receiver are above sea level, and the geoid height the receiver used is saved with them (`undulation_m` in the CSV; add it to `alt` to get the ellipsoidal height). Older versions saved the ellipsoidal height for points averaged on a u-blox device. Those points are marked **(ellipsoidal)** in the list and `ellipsoidal` in the CSV's `alt_type` column.

### GPS averaging

GPS averaging is the main way to measure a stationary point accurately. Place the antenna on the point with as clear a view of the sky as possible, open the **Map Point** dialog, and under **Use GPS device (background)**:

1. Choose an averaging mode:
   - **Average on PC / Phone**: averages incoming fixes in the app and works with any GPS source (internal, serial, or TCP/UDP).
   - **Average on GPS device**: uses on-board survey-in / position averaging on supported u-blox or NovAtel receivers (with an option to keep the receiver in static/fixed mode when done).
2. Set the timing and stop criteria:
   - **Max time**: how long to collect. Accepts plain seconds (`120`), unit suffixes (`5m`, `1.5h`, `2d`, `1d 2h 30m`), or colon-separated time (`H:M`, `H:M:S`, `D:H:M:S` — two values are treated as `hours:minutes`).
   - **Stop early below**: local averaging stops before Max time only when **both** the horizontal standard deviation (SD) and the receiver's reported horizontal accuracy (HAcc) are at or below this threshold after the stability window has elapsed.
   - **Stability window**: minimum time before early stop is allowed (accepts the same duration formats as Max time).
3. Click **Start GPS Collection**. You can keep using the map while it runs, or use **Finish & Save** / **Cancel** on the top banner.

While collecting, the banner shows the live horizontal SD next to the receiver's HAcc. It warns when HAcc is worse than 3 m: because GNSS errors drift slowly, a short run can have a small SD while still being several metres off. The final coordinates, horizontal and vertical SD, HAcc, settings, duration, sample count, and stop reason are saved with the point and included in CSV exports.

### PPK recording and post-processing

For centimetre-level accuracy without a live RTK link, record raw GNSS observations and post-process them later against a base station:

1. **Record raw data**: connect an external u-blox, NovAtel, or Septentrio receiver, open **Map Point**, check **Collect PPK raw data** (with averaging or **None (PPK only)**), set **Max time** (longer occupations with an open sky give more reliable fixes), and click **Start GPS Collection**. The banner warns if no raw observations arrive within 10 seconds. Raw files are saved locally in the app data `ppk/` folder (and are not uploaded by cloud sync).
2. **Wait for base station files**: if you are downloading base data from a public CORS network (NOAA CORS, IGS / BKG, etc.), **you will usually need to wait until tomorrow (the next UTC day)** for the station's observation files to be uploaded and available for download. If you have your own local base station file, you can process immediately.
3. **Post-process in the app**: open **Map → Process PPK…** (desktop) or **Process PPK…** from the menu on Android:
   - Filter by project and check the points with raw PPK recordings to process.
   - Choose a base station source:
     - **Local Base File(s)**: select observation files (`.obs`, `.rnx`, `.??o`, `.crx`, `.??d`, `.ubx`, `.sbf`, `.gps`) and optional navigation files, with optional base position override.
     - **Public CORS Source**: choose a provider (NOAA CORS or IGS / BKG Data Center) and enter a 4-character station ID, or click **Select on Map…** to pick a nearby station from the map with coverage circles and a distance-sorted table.
   - Run the solver and check the quality column: `FIX` indicates an ambiguity-fixed solution, while `FLOAT` or `SINGLE` means the position is less certain. Click **Apply** to store the PPK coordinates, quality, horizontal/vertical SD, AR ratio, baseline length, and base name on each point.

### RTK base station

To use a saved point as a static RTK base, put the antenna on the point, connect the receiver, open **Saved Points…**, select the point, and click **Set as RTK Base…**.

1. Check the **ellipsoidal height**. Saved heights are above sea level, so the app converts them with the geoid height saved with the point, or the one the receiver reports now. If the point has no height, or the receiver has not reported a geoid height yet, enter the height above the WGS84 ellipsoid yourself. A NovAtel receiver must have a position fix first. A PPK result is used instead of the saved position when its quality is `FIX`.
2. Choose the **corrections**:
   - **RTCM 3 (any rover)**: works with u-blox, NovAtel, and Septentrio rovers that support RTCM 3 MSM.
   - **NovAtel native**: `NOVATELXOBS`, for NovAtel rovers only. Offered only on a NovAtel receiver.
   - **Do not change**: sets the fixed position and leaves the correction output as it is.
3. Choose the receiver **port** that feeds your radio or modem (NovAtel and Septentrio). A u-blox receiver sends on USB, UART1, and UART2.

| Base | RTCM 3 messages |
|------|-----------------|
| u-blox (F9P or similar) | 1005, 1074, 1084, 1094, 1124, 1230 |
| NovAtel OEM7 | 1006, 1008, 1033, 1230, 1074, 1084, 1094, 1114, 1124 |
| Septentrio | 1006, 1008, 1033, 1230, MSM4 for all constellations |

Limits:

- Older rovers that only understand the legacy 1004/1012 messages are not supported, because those must not be mixed with MSM.
- On NovAtel, the port chosen for RTCM 3 stops sending everything else. If the app is connected through that port, it stops getting positions until the receiver restarts.
- The app does not check that the receiver accepted the commands, so confirm that a rover receives corrections.
- The settings are not saved in the receiver and are lost when it restarts. The port's baud rate and your radio are not configured by the app.

### Account and sync

Signing in is optional. Open **Map → Account & Sync…** (desktop) or **Account & Sync…** from the menu on Android to create an account with an email and password, sign in, reset a password, or sync by hand.

While you are signed in, points sync between your devices through Cloud Firestore: at startup, shortly after a change, and every 5 minutes. Points are always saved on the device first, so collecting works offline and changes are sent later. If the same point was changed on two devices, the last one to sync wins, and a deletion always wins. Raw PPK files are not uploaded.

Points already on the device join the first account that syncs there. Signing out keeps them on the device.

Builds take the Firebase project settings from `firebase/google-services.json` (gitignored; without it the app builds with sign-in and sync turned off). Fetch it with:

```bash
npx -y firebase-tools@latest apps:sdkconfig ANDROID 1:950662488065:android:3905fa8631652f046c2000 --project point-collector-9baa2 --out firebase/google-services.json
```

The backend is configured by `firebase.json` and `firestore.rules`: Email/Password sign-in is deployed with `npx -y firebase-tools@latest deploy --only auth`, and the Firestore database (me-west1) with its rules and indexes with `npx -y firebase-tools@latest deploy --only firestore`.

### Projects

Open **Map → Open Project…** (desktop) or **Open Project…** from the menu on Android to create a project, switch the active project, or delete a project along with its points.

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

To speed up cold starts on a u-blox receiver, use **Upload A-GPS / Ephemeris** from the menu.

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

To test sign-in, sync and the Firestore security rules against local Firebase emulators (Java 25 and Node needed, no Firebase account):

```bash
./scripts/run-tests.sh
./scripts/test-firebase.sh
```

The unit tests cover geographic math, zoom behaviour, tile sources, overlay icons, the GNSS protocol parsers, GPS configuration, map point rules, the points database and CSV export, PPK post-processing, CORS downloads and station catalogs, and Hatanaka decoding.

The serial-port test runs against a real receiver only when you point it at one:

```bash
POINT_COLLECTOR_GPS_DEVICE=/dev/ttyUSB0 POINT_COLLECTOR_GPS_BAUD=4800 \
    ./build/linux-debug/point_collector_tests --gtest_filter='SerialGpsReaderHardwareTest.*'
```

`POINT_COLLECTOR_GPS_BAUD` is optional. If set, the test also checks the detected rate.

## Project layout

- `src/`: application code.
  - `MapWidget`, `GeoCoord`, `TileCache`, `TileSource`, `OverlayIcons`: map rendering, tiles, and overlays.
  - `LocalGpsService`: internal device GPS through Qt Positioning.
  - `GnssProtocol`: NMEA, UBX, SBF, and NovAtel frame parsing.
  - `SerialGpsReader`: serial port reading and baud-rate detection (Linux `termios`, Android `UsbManager`).
  - `GpsConfig`, `GpsConfigDialog`, `AgpsUploader`: GPS settings and u-blox A-GPS upload.
  - `MapPoint`, `MapPointDialog`, `PointCollectionJob`, `LocalPointAverager`, `PointDatabase`, `SavedPointsDialog`, `RtkBaseDialog`, `OpenProjectDialog`: point collection, averaging, RTK base setup, projects, SQLite storage, and CSV export.
  - `FirebaseAuth`, `PointSync`, `AccountDialog`: Firebase email/password sign-in and two-way point sync over the REST APIs. `firestore.rules` holds the security rules.
  - `RinexConverter`, `PpkProcessor`, `PpkProcessDialog`, `PpkFinishDialog`: RINEX conversion and local RTKLIB PPK post-processing.
  - `CorsDownloader`, `CorsStationDialog`, `HatanakaDecoder`, `src/hatanaka/`: public CORS downloads, station picker, and CRINEX decompression.
- `tests/`: GoogleTest unit tests.
- `scripts/`: build and environment helpers.
- `android/`: Android manifest and resources.

## Third-party components

- **Hatanaka (CRINEX) decoder** (`src/hatanaka/`): a port of the CRX2RNX tool from RNXCMP by GSI Japan, used to read compressed RINEX observation files. When you use or redistribute this code, please cite:

  Hatanaka, Y. (2008). A Compression Format and Tools for GNSS Observation Data. *Bulletin of the GSI of Japan*, 55, 21–30.

## License

Point Collector is licensed under the MIT License. See [LICENSE.md](LICENSE.md) for the full license text and third-party component licenses.
