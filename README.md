# XyGrib — DrCalambre fork

Companion fork of [frfa/XyGrib](https://github.com/frfa/XyGrib).

## Background: keeping XyGrib usable after the opengribs server went down

When the opengribs server went down in September 2026, XyGrib could no longer fetch
GFS and WW3 wave data through it. During the following weeks, the workaround was a
separate Bash script,
[GFS_NOAA_NOMADS_Downloader_for_XyGrib-72h_GRIB2_Forecast](https://github.com/DrCalambre/GFS_NOAA_NOMADS_Downloader_for_XyGrib-72h_GRIB2_Forecast),
which fetched the GRIB2 files with `filter_gfswave.pl` and respected NOMADS' request
pacing by hand. That script kept the wave forecast usable in XyGrib until this fork's
native provider took over.

## What this fork adds

XyGrib can download open weather and wave models straight from the agencies that publish
them, without relying on the legacy OpenGribs server.

### Models available in [frfa/XyGrib](https://github.com/frfa/XyGrib) `main`

| Source | Models |
|---|---|
| NOAA NOMADS | GFS, GFS-Wave (WW3) |
| DWD Open Data | ICON, ICON-EU, GWAM and EWAM waves |
| ECMWF Open Data | IFS 0.25°, including waves |
| Météo-France | AROME, ARPEGE, ARPEGE-EU, MFWAM waves |

### GFS and GFS-Wave details

- **Native NOMADS provider:** does internally what the external script used to do. No
  wrapper needed.
- **NOMADS pacing:** enforces the 10 s between fetches requested by NOMADS (SCN 21-32),
  with a visible countdown in the download dialog and a progress bar that advances
  during the waits.
- **Swell (surfaceType1=241):** makes WW3 swell height/period/direction readable, so
  "Swell" shows up in the MeteoTable instead of being discarded.
- **CSNOW / CFRZR:** downloads CSNOW (categorical snow) and CFRZR (categorical freezing
  rain) in the same NOMADS request; `sde` (snow depth) is displayed.
- **GFS 0.5°:** uses the correct NOMADS file name (`pgrb2full`) so the 0.5° grid is
  fetched with the bounding box instead of silently falling back to a much larger download.
- **CCSDS (`grid_ccsds`) decoding:** fixes `aecunpack.c`, which mixed up the libaec flags
  and produced garbage values on CCSDS-packed GRIB2 files.

## In review

- [#47](https://github.com/frfa/XyGrib/pull/47): **AROME + MFWAM 0.025°**, combining
  Météo-France's high-resolution atmosphere and waves in a single download. Not yet in
  `main`.

## Upstream status

Pull requests from this fork merged into `frfa/XyGrib` `main`. Other parts of `main`,
including the Qt 6 port, are the work of the maintainer and other contributors.

**GFS and GFS-Wave (NOMADS)**

- [#4](https://github.com/frfa/XyGrib/pull/4): native NOMADS GFS + GFS-Wave provider
- [#5](https://github.com/frfa/XyGrib/pull/5): CSNOW / CFRZR in the NOMADS filter URL
- [#6](https://github.com/frfa/XyGrib/pull/6): GFS 0.5° file name
- [#7](https://github.com/frfa/XyGrib/pull/7): NOMADS pacing and countdown
- [#8](https://github.com/frfa/XyGrib/pull/8): progress bar during the waits
- [#10](https://github.com/frfa/XyGrib/pull/10): CCSDS decoding in `aecunpack.c`

**Waves**

- DWD GWAM / EWAM: [#13](https://github.com/frfa/XyGrib/pull/13),
  [#14](https://github.com/frfa/XyGrib/pull/14),
  [#15](https://github.com/frfa/XyGrib/pull/15),
  [#16](https://github.com/frfa/XyGrib/pull/16),
  [#18](https://github.com/frfa/XyGrib/pull/18)
- ECMWF: [#29](https://github.com/frfa/XyGrib/pull/29)
- Météo-France MFWAM: [#43](https://github.com/frfa/XyGrib/pull/43)

**Fixes and improvements**

- Map drawing: [#11](https://github.com/frfa/XyGrib/pull/11),
  [#12](https://github.com/frfa/XyGrib/pull/12)
- Download dialog and providers: [#24](https://github.com/frfa/XyGrib/pull/24),
  [#25](https://github.com/frfa/XyGrib/pull/25),
  [#26](https://github.com/frfa/XyGrib/pull/26),
  [#27](https://github.com/frfa/XyGrib/pull/27),
  [#28](https://github.com/frfa/XyGrib/pull/28),
  [#35](https://github.com/frfa/XyGrib/pull/35),
  [#38](https://github.com/frfa/XyGrib/pull/38),
  [#40](https://github.com/frfa/XyGrib/pull/40),
  [#41](https://github.com/frfa/XyGrib/pull/41)

The missing `aecunpack.c` reported in
[issue #9](https://github.com/frfa/XyGrib/issues/9) is also fixed upstream.

This fork's `main` is `frfa/main` plus this README, `BUILD-WINDOWS.md` and screenshots.

## Acknowledgements

Much of what XyGrib `main` offers today is the work of
[savelov](https://github.com/savelov), including:

- the Qt 6 port ([#32](https://github.com/frfa/XyGrib/pull/32)) and Wayland support
  ([#33](https://github.com/frfa/XyGrib/pull/33))
- continuous integration ([#34](https://github.com/frfa/XyGrib/pull/34))
- smoother map dragging, panning and zooming
  ([#37](https://github.com/frfa/XyGrib/pull/37),
  [#42](https://github.com/frfa/XyGrib/pull/42),
  [#44](https://github.com/frfa/XyGrib/pull/44),
  [#45](https://github.com/frfa/XyGrib/pull/45),
  [#46](https://github.com/frfa/XyGrib/pull/46))
- fixes for map projection, ICON-EU, ECMWF downloads and more
  ([all pull requests](https://github.com/frfa/XyGrib/pulls?q=is%3Apr+author%3Asavelov))

Thanks as well to frfa for maintaining the project and reviewing these contributions.

## Data sources

Wave and ICON data from [Deutscher Wetterdienst (DWD)](https://opendata.dwd.de/),
CC BY 4.0. Other model data belongs to NOAA, ECMWF and Météo-France, under their
respective open-data terms.

## What about the script?

The script is **not deprecated**. It remains useful for automated, unattended tasks —
for example a cron (or anacron) job that refreshes a 72 h GRIB file on a schedule,
independent of the GUI. The native provider and the script now cover different needs:
interactive use inside XyGrib, and scheduled/headless fetching outside it.

## Build and test (Linux)

Tested on antiX (Debian 13 "trixie") with Qt 6.8.2.

### 1. Install dependencies (Debian / antiX / derivatives)

```bash
sudo apt update
sudo apt install build-essential git cmake \
    qt6-base-dev qt6-5compat-dev \
    libpng-dev libopenjp2-7-dev libnova-dev libproj-dev \
    zlib1g-dev libbz2-dev libaec-dev
```

### 2. Clone

```bash
git clone https://github.com/DrCalambre/XyGrib
cd XyGrib
```

### 3. Build

```bash
mkdir build
cd build
cmake ..
make -j$(nproc)
```

### 4. Run

```bash
./src/XyGrib
```

The binary is at `build/src/XyGrib`.

### Notes

- The `build/` directory is created inside the repository (untracked by git). Build out
  of tree with `cmake -S . -B /tmp/xygrib-build` if you prefer to keep the working tree
  clean.
- Everything listed above as merged is included in `main`.
  The older `feature/*` and `fix-swell-241` branches are no longer needed.

## ❤️ Support

If this release is useful to you, you can
[sponsor its development on GitHub](https://github.com/sponsors/DrCalambre) or
[buy me a coffee](https://cafecito.app/drcalambre).

---

## Upstream README (inherited, unchanged)

# XyGrib - Weather Forecast Visualization
Fork of zyGrib-8.0.1 under a new name and a new home https://opengribs.org

Changes in version 1.2.8
- Chinese translation added. Thanks to 张 树奎

Changes in version 1.2.6
- Macbook touchpad zooming of map issue fixed
- Belgium NMC opendata gribs can now be read by XyGrib
- GFS reflectivity added
- ECMWF ERA5 reanalysis data can now be read
- NOADD GFS Ensemble model can now be read
- Improvements in wave display
- utf-8 characters in file paths should be readable
- Many behind the scenes improvements and bug fixes

Changes in version 1.2.4
- New feature - Arome 0.025 deg regional model has been added covering all of France and neigbouring areas
- Grib grid only shown if there is weather display selected and if zoom factor allows it (no more black out)
- Many code improvements thanks to Didier
- Bug fixes including crashes on closing POI Editor or opening MeteoTable


Changes in version 1.2.2 :
- New feature - Gust color map that can show absolute gust velocity values or relative (delta) values above the wind speed. Absolute gust velocity is the default. This can be changed in the weather options sub-menu.
- Transparency added to lowest color values for Precipitation, CAPE, Reflectivity, Gust (delta) and Snow. This improves the color overlay displays.
- Functionality for viewing non-global model coverage is improved and now zooms on the shaded area.
- Cloud display problems with ICON gribs is fixed.
- Enforcement of minimum area for grib requests is fixed. "Bad Request" errors are no longer returned on very small area requests.
- Several other bugs were fixed and several code stability improvements were included.


Changes in version 1.2.0 :
- Major enhancement to Grib Server and to XyGrib with the addition of large area regional models. These include NAM (CONUS, Central America & Carribean, Pacific & Hawai), ICON-EU and Arpege-EU.
- ECMWF added to global models albeit a limited free public release of the model including some surface and altitude data at 0.5 deg resolution and 24hr temporal resolution.
- Bug fixes
- Many maintenance improvements on stability and speed (Thanks to Didier)


Changes in version 1.1.2 :
- Mainly bug fixes regarding the saving of settings and a few others
- New installer system applied now to Mac OS
- Native menu system now used on Mac OS (Thanks to Theeko)


Changes in version 1.1.1 :
- Build system changed from qmake to cmake (Thanks to Pavel Kalian)
- Major clean up and improvements to code and stability (Thanks to Didier)
- Jpeg2000 compression in Grib files is now working properly. Wave data on the grib server will included this compression soon. (Thanks to Didier)
- Application and data have been separated. The app goes to where application should be installed and static data goes to where applicaiton data needs should be located.
- New installer system for binaries. The installer downloads app and static data from an online repository. Installation includes optional install of high resolution maps. It also installs a maintenance tool that can be used to install updates, add/remove components or uninstall all.


Changes in version 1.1.0 :
- Interactive GRIB downloads is now from the OpenGribs' on-the-fly grib server with
  multiple models to choose from. These include: GFS, ICON and Arpege Global model
  and WW3, GWAM and EWAM wave models.
- Opened the filter logic of accepting only gribs from recognized sources. 
  Now any valid grib file can be read.
- Improvements in the use of alternate parameters for the same result such as
  Total Precipitation and Precipitation Rate.
- A startup check for new versions is now build-in. This can also be performed
  from the help menu group.
- Significant cleaning up of the code
- Hebrew language was added
- Select/Pan toggle (Thanks to Andrew Tseng)


Changes in version 1.0.1 :
- Addition of new meteorological parameter 'Composite Simulated Reflectivity'. This supports visualisation of severe convection
- Inclusion of DWD ICON gribs
- Addition of Grib2 handling for wave data
- Enabling of Gusts at both surface or 10 meters
- Name change of the application to XyGrib
- Inclusion of Norwegian Meteorological Institute and NRK Gribs
- Inclusion of German Hydrographic Office current gribs
- Switchable dark/light skin (in Options menu)
- Help points to Wiki (WIP)

