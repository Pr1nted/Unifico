#pragma once
// The other open strategy games the launcher can fetch, keep and start.
//
// They stay out of the way: nothing shows until the person hovers the empty end
// of the games list and turns one on. Once on, each is managed the way Open
// Doctrines is: every version listed, several kept side by side, one chosen to
// play, each removable, and the player's saves shared between them.
//
//   Unciv                 yairm210/Unciv's release builds (MPL-2.0). Windows and
//                         Linux x64 zips bundle Java; elsewhere the .jar needs one.
//                         Saves live in one folder through --data-dir.
//   Greater Diplomacy 5   its release cycle is its itch.io devlog. itch keeps only
//                         the newest build, for Windows and macOS; older versions,
//                         and Linux, come from the commit that set version.txt,
//                         run from source in a Python environment. Unsupported on
//                         Linux by its author, and labelled so.
//   Greater Diplomacy 4   finished, and made with TurboWarp: every version is one
//                         HTML file its author keeps on Google Drive, indexed by
//                         two public documents. Plays offline, in a window of its
//                         own where a Chromium browser exists.
#include "core/Jobs.h"
#include "core/Process.h"
#include "od/Support.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace uother {
enum class Game { Unciv, Gd5, Gd4 };
const char* name(Game g);
const char* key(Game g);          // "unciv", "gd5", "gd4": files, playtime, settings
const char* licence(Game g);
const char* source(Game g);
std::string dir(Game g);

/** One released version, wherever it comes from. */
struct Version {
    std::string tag;       // "4.22.16", "v46", "main"
    std::string date;      // YYYY-MM-DD
    std::string notes;     // plain text
    std::string channel;   // "release", "patch", "source"
    std::string origin;    // "github", "itch" or "drive" (a build), "source", or "" = cannot be fetched
    std::string url;       // the asset, or the source archive
    std::string upload;    // itch upload id; its link is asked for at download time
    std::string sha256;
    uint64_t size = 0;
};

/** What the project's page says about it. Absent values stay empty or zero. */
struct Facts {
    double rating = 0;
    int ratings = 0;
    int stars = 0;
    std::string updated, status;
    std::vector<std::string> screenshots;   // local files, already downloaded
};

struct Installed {
    std::string tag, path, origin, date;
};

/** Cached list, newest first. */
std::vector<Version> versions(Game g);
Facts facts(Game g);
/** Fetch the lists, at most hourly unless forced. Off the frame. */
JobPtr refresh(Game g, bool force = false);

std::vector<Installed> installedVersions(Game g);
bool installed(Game g);
/** The version Play starts: the one chosen, else the newest installed. */
std::string selected(Game g);
void select(Game g, const std::string& tag);

/**
 * Whether this game exists for this kind of machine at all. Not "something is
 * missing" (needs() says that) but "there is no build of it, or of what it depends
 * on, for this OS and CPU". A computer that runs Open Doctrines may well not run
 * these. The launcher will not install or start it, and says why.
 */
Verdict support(Game g);
Verdict supportFor(Game g, const std::string& platformTag);
/** Runs here, but its author does not support it: said on the page. Template; empty if none. */
std::string caveat(Game g);
/** What this computer lacks for this version ("Java", "Python 3.11 or newer"), or empty. */
std::string needs(Game g, const Version& v);
/** Look for Java and Python again (they are looked for once otherwise). */
void recheckTools();
/** Why this version cannot be installed here even though the game can; a template, or empty. */
std::string unavailableReason(Game g, const Version& v);

JobPtr install(Game g, const Version& v);
bool uninstall(Game g, const std::string& tag, std::string* error);
/**
 * Start the selected version. GD4 with no Chromium browser about opens in the
 * default browser, which the launcher cannot watch: nullptr with no error.
 */
std::unique_ptr<uproc::Child> launch(Game g, std::string* error);
/** A started game has exited: its saves go back to the shared folder. */
void finished(Game g);
/** The folder a player's saves live in between runs. */
std::string dataDir(Game g);
/** Where a translated map for this game should be written. */
std::string mapsDir(Game g);
/** Whether GD4 will get its own window here (a Chromium browser exists). */
bool hasAppWindow();
/** A file:// URL for a local path, spaces and all. */
std::string fileUrl(const std::string& path);
/** One game by its key, or false. */
bool fromKey(const std::string& key, Game& out);

// Exposed for the tests.
std::vector<Version> parseDevlog(const std::string& rss);
struct ItchUpload { std::string id, name, platform, version; uint64_t size = 0; };
std::vector<ItchUpload> parseUploads(const std::string& html);
void applyGd5Sources(std::vector<Version>& list, const std::string& commitsJson);
void applyGd5Builds(std::vector<Version>& list, const std::vector<ItchUpload>& ups, const std::string& platformTag);
std::vector<Version> parseGd4Archive(const std::string& htmlDoc, const std::string& notesDoc);
std::vector<Version> parseUncivReleases(const std::string& json, const std::string& wantAsset);
/** Move the shared saves into a version / back out. Exposed so a test can prove nothing is lost. */
void carryIn(Game g, const std::string& tag, long long pid);
void carryOut(Game g);
const std::vector<std::string>& carriedItems(Game g);
std::string versionBase(Game g, const std::string& tag);
}
