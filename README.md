# Unifico

The launcher for [Open Doctrines](https://github.com/Pr1nted/Open-Doctrines).
It installs and updates the game, keeps several versions side by side, signs
you in once, and keeps track of your worlds, mods, servers and achievements.

![Unifico](docs/screenshots/overview.png)

It is a single C++ program of about 3.5 MB, built on raylib, for every
system Open Doctrines ships on:

| System | Builds |
|---|---|
| macOS | arm64, x64 |
| Windows | x64, x86, arm64 |
| Linux | x64, arm64, x86, armv7, riscv64 |
| FreeBSD 14 | x64, arm64 |
| OpenBSD 7.7 | x64, arm64 |
| NetBSD 10 | x64, arm64 |
| OpenIndiana (illumos) | x64 |

## What it does

| | |
|---|---|
| **Play** | The newest installed version, or any other, with one button. A Stop button while it runs, or the launcher hides until the game closes (your choice). |
| **Installations** | Every release, installed or removed with one click. Each one is checked against GitHub's SHA-256 before it unpacks. Shows disk use per version, plus launch options: extra arguments, environment variables, a memory limit, and whether to open the console. |
| **Already have the game?** | Point it at a copy you installed yourself. It plays that copy in place, with its worlds, and never deletes it. |
| **Worlds** | Rename, duplicate, export, import, delete, copy to another version, or play a world directly. Export or import a whole `.odstate`. |
| **Mods** | Turn installed mods on and off, remove them, install from a file or from the community directory. Directory downloads are checked against the author's declared checksum. |
| **Achievements** | The same collection the game shows. Only grants signed by the account service count, and each one is verified locally (see *Achievements* below). |
| **Servers** | The servers each version has joined, and an invite-code box. Starting one launches the game straight into it. |
| **Account** | Sign in once. Every version you start opens already signed in, and a sign-in made inside the game is picked up afterwards. The account's standing is shown too: every ban, timeout or restriction it has had, why, and when it ends. |
| **Admin** | For accounts with the developer badge only: write and edit the news board, work through the report queue, and look somebody up to time them out, ban or pardon them. The service checks the badge on every request; the launcher holds no secret. |
| **Settings** | The launcher's own settings, plus each version's `config.json` as a form. Keys the game adds later appear here without a launcher release. Also a disk-use report, privacy settings, and **Uninstall everything**. |
| **Tools** | The map translator ([open-dragoman](https://github.com/Pr1nted/dragoman), linked in): `.odmap` ↔ Greater Diplomacy 5 ↔ Unciv. Plus logs, the console, and downloading a log file. |
| **TempleOS edition** | One Play button. It checks that QEMU is installed and starts, fetches the TempleOS live CD and the game's TempleOS release, puts the game on a small FAT32 disk, boots QEMU and types its way into the game, watching the screen to know when each prompt is ready. Every step is also a button, for when the automatic start gets stuck. |
| **News** | The announcement board the game's main menu shows, from the same service. |

### Other games

Hover the empty end of the games list and a **More games** button appears. Each
game is turned on separately, and one that cannot run on this computer says why
instead of offering a switch. Open Doctrines runs on systems these do not.

Each is managed like Open Doctrines: every version listed with its notes, several
kept side by side, one chosen to play, each removable, saves shared between them.
Nothing from any of them is bundled.

| | Versions come from | Runs as | Where it does not run |
|---|---|---|---|
| **Unciv** (MPL-2.0) | its GitHub releases, checked against their SHA-256 | its own Java build on Windows and Linux x64; the `.jar` on a Java you install elsewhere | BSDs, 32-bit, RISC-V |
| **Greater Diplomacy 5** (GPL-3.0) | its itch.io devlog. itch keeps only the newest build, for Windows and macOS; older versions come from the commit that set `version.txt` | the itch build, or source in a Python environment shared by versions with the same requirements | BSDs, 32-bit, RISC-V. Linux has no build and no support from its author: it runs from source, and the page says so |
| **Greater Diplomacy 4** | its author's two public documents, which index every version on Google Drive | one HTML file, offline. In a window of its own with a Chromium browser, otherwise in the default browser | nowhere |

GD5 keeps player data inside its program folder, so the launcher moves it into the
chosen version at launch and back out at exit, recording what it did so a crash
loses nothing (`uother::carryIn`, `carryOut`).

```bash
Unifico --game-install gd5 v45     # install without a window; newest if no version is given
Unifico --game-run gd5 30          # start what is selected, and report whether it lasted
```

Set `UNIFICO_HOME` to try this in a throwaway home.

## Achievements

A grant is an Ed25519 statement by the Open Doctrines account service. The
launcher, like the game, holds only the public keys (`-DOD_ACHIEVEMENT_KEYS`),
so it can check a grant but never make one. Unsigned or altered entries,
whether in a file or an imported `.odstate`, are ignored. The full design is
in Open Doctrines' `docs/achievements.md`.

## TempleOS

TempleOS 5.03 reads two filesystems: its own RedSea, and FAT32. A second CD in
ordinary ISO9660 mounts, and then answers every request with "File System Not
Supported". So the game goes on a 64 MB FAT32 hard disk that the launcher
writes itself (`utemple::writeFat32`), with no system tools needed. It is
rebuilt at every boot. The unattended start answers the two boot questions,
then runs `Mount` (drive letter `C`, probe, drive 1), `Cd("C:/");`, and
`#include "ODGame"` followed by `ODStart;`. The shell holds an `#include` until
the next statement arrives, so the two lines go together.

```bash
Unifico --templeos-disk <folder> <out.img>     # the disk, to inspect with ordinary tools
Unifico --templeos-selftest <out.ppm>          # boot, start the game, save the screen
```

## Updating itself

The order is chosen so that you are never left without a launcher:

1. Check that there is three times the download free on the launcher's own disk.
2. Download the update and verify its SHA-256.
3. Unpack it beside the running copy.
4. **The old copy clears macOS's quarantine attribute** on the new one
   (`removexattr`, no subprocess). Elsewhere it sets the executable bit.
5. The old copy starts the new one with `--finish-update` and exits.
6. The new copy waits for the old one to exit and migrates settings. It then
   deletes the old copy, renames itself to the old path, and restarts.

Data lives in the launcher's home folder, which every version shares, so no
files move. A `UnificoData` folder beside the app makes it portable.

## Building

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
cmake --build build --target UnificoTest && ./build/UnificoTest .
./build/Unifico.app/Contents/MacOS/Unifico --screenshots shots/   # every page as a PNG
```

What each platform needs:

- **Linux:** libcurl and X11/Wayland dev headers. raylib and open-dragoman are
  fetched at configure time.
- **macOS and the BSDs:** the system libcurl (on the BSDs, the `curl`
  package). On NetBSD, add `-DCMAKE_PREFIX_PATH=/usr/X11R7` so CMake finds
  the base system's OpenGL headers. On OpenIndiana (illumos), libcurl is
  `web/curl` and X11/Mesa come from IPS (`x11/library/mesa` and friends);
  build with gcc (`CC=gcc CXX=g++`).
- **Other Linux architectures:** cross-compile with a toolchain file from
  `tools/cmake/` (`linux-i686`, `linux-armv7`, `linux-riscv64`);
  `tools/ci_cross_deps.sh` installs what each needs on Ubuntu.
- **Windows:** nothing extra; HTTPS goes through WinHTTP.

## Translations

Unifico speaks every language Open Doctrines does, with the same table format:
English is the key.

```bash
python3 tools/extract_strings.py --od ../OpenDoctrines   # en.json + achievement names from the game
python3 tools/put_strings.py de < batch.json
```

## Privacy

On first start Unifico asks once whether it may send usage statistics, and the
default is no. If you say yes:

- It sends a fixed list of events (pages opened, version started, rough session
  length), with no text you typed.
- Events go through the account service to Google Analytics, so Google never
  sees your address.

See the "Launcher statistics" section of the
[privacy policy](https://opendoctrines-net.opendoctrines.workers.dev/privacy).

## Licence

Unifico is released under the same licence as Open Doctrines (`LICENSE`).

Bundled fonts, under the SIL OFL 1.1 (`assets/fonts/OFL.txt`):

- Source Sans 3
- Spectral
