#include "tools/OtherGames.h"
#include "core/Fs.h"
#include "core/Http.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "core/Sha256.h"
#include "core/Zip.h"
#include "od/Installs.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>

namespace fs = std::filesystem;

#ifndef N_
#define N_(s) s   // marked for the translator; drawn through T() on the page
#endif

namespace uother {
namespace {
const char* kItchGd5 = "https://via415.itch.io/greater-diplomacy-5";
const char* kItchGd4 = "https://via415.itch.io/greater-diplomacy-4";
const char* kGd5Repo = "GitGetGot415/Greater-Diplomacy-5";
// The author's own indexes, linked from GD4's itch page: one lists the HTML
// builds, the other the same versions as .sb3 with what changed in each.
const char* kGd4HtmlDoc = "https://docs.google.com/document/d/1gG_7R-TOoL79HmBB6dMlJJnlu9mkW-JWaed7-QNROIc/export?format=html";
const char* kGd4NotesDoc = "https://docs.google.com/document/d/1MNMN2EcIxGR0cV8EAvPd1M6M7SeDfmkuA9f_KHUrx8A/export?format=html";
std::mutex g_mutex;

std::string versionsDir(Game g) { return dir(g) + "/versions"; }
std::string versionPath(Game g, const std::string& tag) { return versionsDir(g) + "/" + ufs::safeName(tag); }
std::string cachePath(Game g) { return upaths::cacheDir() + "/other-" + key(g) + ".json"; }
std::string markerPath(Game g) { return dir(g) + "/data-in-use.json"; }
std::string selectedPath(Game g) { return dir(g) + "/selected.txt"; }

// Whether Java or a usable Python exists is asked by a page drawing every row,
// every frame, and on a Mac the asking starts a process: that took a page to 2
// fps. So it is asked once, and again only when somebody presses Refresh.
std::atomic<int> g_toolsEpoch{0};
std::string javaUncached() {
    if (const char* jh = std::getenv("JAVA_HOME")) {
        fs::path p = fs::path(jh) / "bin" / "java";
        std::error_code ec;
        if (fs::exists(p, ec)) return p.string();
    }
#if defined(__APPLE__)
    // /usr/bin/java on a Mac with no JDK is a stub that opens an install
    // prompt, so ask java_home whether a real one exists first.
    if (uproc::runQuiet("/usr/libexec/java_home", {}) != 0) return {};
#endif
    return uproc::which("java");
}
std::string java() {
    static std::mutex m;
    static int epoch = -1;
    static std::string value;
    std::lock_guard<std::mutex> l(m);
    if (epoch != g_toolsEpoch.load()) { value = javaUncached(); epoch = g_toolsEpoch.load(); }
    return value;
}

/**
 * A Python GD5's pinned packages can install on: numpy 2.4 needs 3.11, and the
 * pins have wheels only for releases that were current when they were set, so
 * the newest Python on a machine is often the one that fails. The game's own
 * builds are made with 3.13, so that is asked for first.
 */
struct Py { std::string exe; std::vector<std::string> pre; };
Py pythonUncached() {
#if defined(_WIN32)
    const std::string py = uproc::which("py");
    if (!py.empty())
        for (const char* v : {"-3.13", "-3.12", "-3.11", "-3.14"})
            if (uproc::runQuiet(py, {v, "--version"}) == 0) return {py, {v}};
    const std::string p = uproc::which("python");
    if (!p.empty() && uproc::runQuiet(p, {"-c", "import sys;sys.exit(0 if sys.version_info>=(3,11) else 1)"}) == 0) return {p, {}};
    return {};
#else
    for (const char* v : {"python3.13", "python3.12", "python3.11", "python3.14"}) {
        const std::string p = uproc::which(v);
        if (!p.empty()) return {p, {}};
    }
    const std::string p = uproc::which("python3");
    if (!p.empty() && uproc::runQuiet(p, {"-c", "import sys;sys.exit(0 if sys.version_info>=(3,11) else 1)"}) == 0) return {p, {}};
    return {};
#endif
}

Py python() {
    static std::mutex m;
    static int epoch = -1;
    static Py value;
    std::lock_guard<std::mutex> l(m);
    if (epoch != g_toolsEpoch.load()) { value = pythonUncached(); epoch = g_toolsEpoch.load(); }
    return value;
}

std::string envPython(const std::string& envDir) {
#if defined(_WIN32)
    return envDir + "\\Scripts\\python.exe";
#else
    return envDir + "/bin/python";
#endif
}

std::string stripTags(const std::string& in) {
    std::string out;
    bool tag = false;
    for (size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '<') {
            tag = true;
            // A paragraph or line break stays a line break.
            if (in.compare(i, 3, "<p>") == 0 || in.compare(i, 3, "<br") == 0 || in.compare(i, 3, "<li") == 0) { if (!out.empty() && out.back() != '\n') out += '\n'; }
            continue;
        }
        if (c == '>' && tag) { tag = false; continue; }
        if (!tag) out += c;
    }
    return out;
}

std::string unescape(std::string s) {
    static const std::pair<const char*, const char*> kE[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&#x27;", "'"}, {"&nbsp;", " "}, {"&amp;", "&"}};
    for (auto& [a, b] : kE) {
        size_t p = 0;
        while ((p = s.find(a, p)) != std::string::npos) { s.replace(p, std::strlen(a), b); p += std::strlen(b); }
    }
    return s;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    return s.substr(i);
}

std::string between(const std::string& t, const std::string& a, const std::string& b, size_t from = 0) {
    const size_t i = t.find(a, from);
    if (i == std::string::npos) return {};
    const size_t s = i + a.size();
    const size_t e = t.find(b, s);
    return e == std::string::npos ? std::string() : t.substr(s, e - s);
}

std::string rssDate(const std::string& d) {
    // "Fri, 23 Oct 2026 05:24:57 GMT"
    static const char* kM[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char mon[8] = {0}, wk[8] = {0};
    int day = 0, year = 0;
    if (std::sscanf(d.c_str(), "%7[^,], %d %7s %d", wk, &day, mon, &year) != 4) return {};
    for (int i = 0; i < 12; ++i)
        if (std::strcmp(mon, kM[i]) == 0) { char b[16]; std::snprintf(b, sizeof b, "%04d-%02d-%02d", year, i + 1, day); return b; }
    return {};
}

/** "v46" out of a title, or empty. */
std::string versionIn(const std::string& s) {
    for (size_t i = 0; i + 1 < s.size(); ++i) {
        if ((s[i] != 'v' && s[i] != 'V') || !std::isdigit((unsigned char)s[i + 1])) continue;
        if (i && std::isalnum((unsigned char)s[i - 1])) continue;
        size_t e = i + 1;
        while (e < s.size() && std::isdigit((unsigned char)s[e])) ++e;
        return "v" + s.substr(i + 1, e - i - 1);
    }
    return {};
}

/** A Chromium-family browser, which can give a page a window of its own. */
std::string chromium() {
#if defined(__APPLE__)
    for (const char* c : {"/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge",
                          "/Applications/Chromium.app/Contents/MacOS/Chromium", "/Applications/Brave Browser.app/Contents/MacOS/Brave Browser"})
        if (ufs::exists(c)) return c;
    return {};
#elif defined(_WIN32)
    for (const char* c : {"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe", "C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe",
                          "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", "C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe"})
        if (ufs::exists(c)) return c;
    return {};
#else
    for (const char* c : {"google-chrome", "google-chrome-stable", "chromium", "chromium-browser", "microsoft-edge", "brave-browser"}) {
        const std::string p = uproc::which(c);
        if (!p.empty()) return p;
    }
    return {};
#endif
}

std::string uncivAsset() {
    const std::string t = upaths::platformTag();
    if (t.rfind("windows-", 0) == 0) return "Unciv-Windows64.zip";
    if (t == "linux-x64") return "Unciv-Linux64.zip";
    return "Unciv.jar";
}

std::string uncivExe(const std::string& path) {
#if defined(_WIN32)
    if (ufs::exists(path + "\\Unciv.exe")) return path + "\\Unciv.exe";
#else
    if (ufs::exists(path + "/Unciv")) return path + "/Unciv";
#endif
    return {};
}

/** What starts a GD5 folder: a build's program, or empty when it is source. */
std::string gd5Program(const std::string& path) {
    if (ufs::exists(path + "/main.py")) return {};
    if (ufs::exists(path + "/main.app/Contents/MacOS/main")) return path + "/main.app/Contents/MacOS/main";
    std::error_code ec;
    for (auto& e : fs::directory_iterator(path, ec)) {
        if (e.is_regular_file(ec) && e.path().extension() == ".exe") return e.path().string();
        if (e.is_directory(ec))
            for (auto& s : fs::directory_iterator(e.path(), ec))
                if (s.is_regular_file(ec) && s.path().extension() == ".exe") return s.path().string();
    }
    return {};
}

void saveVersionRecord(const std::string& path, const Version& v, const std::string& env) {
    char date[16];
    std::time_t t = std::time(nullptr);
    std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&t));
    ujson::save(path + "/.unifico.json", json{{"tag", v.tag}, {"origin", v.origin}, {"env", env}, {"installed", date}});
}

/**
 * One run of migration: the single-version layout (games/unciv/Unciv.jar,
 * games/gd5/main.py) becomes a version called "earlier", with its saves moved to
 * the shared folder. Renames only, so it cannot fail halfway through a copy.
 */
void migrate(Game g) {
    static std::set<int> done;
    {
        std::lock_guard<std::mutex> l(g_mutex);
        if (!done.insert((int)g).second) return;
    }
    if (g == Game::Gd4) return;
    const std::string d = dir(g);
    const bool legacy = g == Game::Unciv ? (ufs::exists(d + "/Unciv.jar") || !uncivExe(d).empty()) : ufs::exists(d + "/main.py");
    if (!legacy) return;
    const std::string dest = versionPath(g, "earlier");
    std::error_code ec;
    fs::create_directories(dest, ec);
    fs::create_directories(dataDir(g), ec);
    static const std::set<std::string> kKeep = {"versions", "data", "envs", "selected.txt", "data-in-use.json"};
    const auto& carried = carriedItems(g);
    for (auto& n : ufs::listDir(d)) {
        if (kKeep.count(n)) continue;
        // Unciv's saves sit at the top of its folder; everything else is the program.
        const bool isData = g == Game::Unciv && std::find(carried.begin(), carried.end(), n) != carried.end();
        fs::rename(d + "/" + n, (isData ? dataDir(g) : dest) + "/" + n, ec);
        if (ec) ulog::error("could not move " + n + ": " + ec.message());
    }
    Version v;
    v.tag = "earlier";
    v.origin = g == Game::Unciv ? "github" : "source";
    saveVersionRecord(dest, v, "");
    if (g == Game::Gd5) {
        // Its saves are inside the program folder, which is what carryOut empties.
        ujson::save(markerPath(g), json{{"tag", "earlier"}, {"pid", 0}});
        carryOut(g);
    }
}

Version versionFrom(const json& j) {
    Version v;
    v.tag = ujson::str(j, "tag"); v.date = ujson::str(j, "date"); v.notes = ujson::str(j, "notes");
    v.channel = ujson::str(j, "channel"); v.origin = ujson::str(j, "origin"); v.url = ujson::str(j, "url");
    v.upload = ujson::str(j, "upload"); v.sha256 = ujson::str(j, "sha256"); v.size = (uint64_t)ujson::num(j, "size");
    return v;
}
json versionTo(const Version& v) {
    return json{{"tag", v.tag}, {"date", v.date}, {"notes", v.notes}, {"channel", v.channel}, {"origin", v.origin},
                {"url", v.url}, {"upload", v.upload}, {"sha256", v.sha256}, {"size", v.size}};
}

/** Download a few pictures of the game; existing files are not fetched again. */
std::vector<std::string> fetchShots(Game g, const std::vector<std::string>& urls) {
    std::vector<std::string> out;
    int n = 0;
    for (auto& u : urls) {
        std::string ext = fs::path(u.substr(0, u.find('?'))).extension().string();
        for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext != ".png" && ext != ".jpg" && ext != ".jpeg") continue;
        const std::string path = upaths::cacheDir() + "/shot-" + key(g) + "-" + usha::hexOf(u).substr(0, 12) + ext;
        std::string err;
        if (ufs::exists(path) || uhttp::download(u, path, nullptr, nullptr, &err)) out.push_back(path);
        if (++n >= 4) break;
    }
    return out;
}

void itchFacts(const std::string& html, json& f) {
    // Plain searches: std::regex recurses per character on some standard
    // libraries, and this is a whole web page.
    const std::string rated = between(html, "Rated ", " out of 5 stars");
    if (!rated.empty() && rated.size() < 8) f["rating"] = std::atof(rated.c_str());
    const std::string count = between(html, "itemprop=\"ratingCount\">(", "<");
    if (!count.empty()) f["ratings"] = std::atoi(count.c_str());
    const std::string st = between(html, "<td>Status</td>", "</td></tr>");
    if (!st.empty()) f["status"] = trim(unescape(stripTags(st)));
    const std::string up = between(html, "<td>Updated</td>", "</td>");
    const std::string when = between(up + "\"", "title=\"", "\"");
    if (!when.empty()) f["updated"] = trim(when.substr(0, when.find('@')));
}
std::vector<std::string> itchShots(const std::string& page) {
    std::vector<std::string> urls;
    uhttp::Response r = uhttp::get(page + "/data.json");
    json j = ujson::parse(r.body);
    if (r.ok() && j.is_object() && j.contains("screenshots") && j["screenshots"].is_array())
        for (auto& s : j["screenshots"]) if (s.is_string()) urls.push_back(s.get<std::string>());
    return urls;
}
}  // namespace

const char* name(Game g) {
    switch (g) { case Game::Unciv: return "Unciv"; case Game::Gd5: return "Greater Diplomacy 5"; default: return "Greater Diplomacy 4"; }
}
const char* key(Game g) {
    switch (g) { case Game::Unciv: return "unciv"; case Game::Gd5: return "gd5"; default: return "gd4"; }
}
const char* licence(Game g) {
    switch (g) { case Game::Unciv: return "MPL-2.0"; case Game::Gd5: return "GPL-3.0"; default: return "free on itch.io"; }
}
const char* source(Game g) {
    switch (g) {
        case Game::Unciv: return "https://github.com/yairm210/Unciv";
        case Game::Gd5: return kItchGd5;
        default: return kItchGd4;
    }
}
std::string dir(Game g) { return upaths::gamesDir() + "/" + key(g); }
std::string dataDir(Game g) { return dir(g) + "/data"; }

Verdict supportFor(Game g, const std::string& t) {
    Verdict v;
    if (g == Game::Gd4) return v;   // a web page: anything with a browser
    const std::string host = t;
    if (g == Game::Unciv) {
        // Unciv's desktop jar carries LWJGL natives for Windows, macOS and
        // Linux on x64/arm64 only, and nobody tests it on 32-bit or RISC-V;
        // the Windows and Linux x64 zips bundle Java. Open Doctrines builds
        // for all of those: this game does not.
        // By the platform tag it is asked about, not the machine it runs on,
        // so the answer for another platform's page is that platform's.
        if (t.rfind("freebsd", 0) == 0 || t.rfind("openbsd", 0) == 0 || t.rfind("netbsd", 0) == 0 ||
            t.rfind("illumos", 0) == 0 || t == "linux-armv7" || t == "linux-riscv64" ||
            t == "linux-x86" || t == "windows-x86") {
            v.ok = false;
            v.why = N_("Unciv has no desktop build for %s.");
            v.a1 = host;
        }
        return v;
    }
    // GD5's author ships Windows and macOS builds. Its source runs on Linux x64
    // and arm64 because its Python packages have wheels there; nothing else does,
    // since pip would have to build V8 from source.
    const bool shipped = t == "windows-x64" || t == "windows-arm64" || t == "macos-arm64" || t == "macos-x64";
    if (!shipped && t != "linux-x64" && t != "linux-arm64") {
        v.ok = false;
        v.why = N_("Greater Diplomacy 5 has no build for %s, and its Python packages are not published there.");
        v.a1 = host;
    }
    return v;
}
Verdict support(Game g) {
    Verdict v = supportFor(g, upaths::platformTag());
    if (!v.ok) v.a1 = usupport::host();
    return v;
}
std::string caveat(Game g) {
    if (g != Game::Gd5) return {};
    const std::string t = upaths::platformTag();
    if (t.rfind("linux-", 0) == 0)
        return N_("Greater Diplomacy 5 has no Linux build and its author does not support Linux. The launcher can run it from source, but it may not work.");
    return {};
}

std::string needs(Game g, const Version& v) {
    if (g == Game::Unciv && v.url.find("Unciv.jar") != std::string::npos && java().empty()) return N_("Java (for example from adoptium.net)");
    if (g == Game::Gd5 && v.origin == "source" && python().exe.empty()) return N_("Python 3.11 to 3.14 (python.org)");
    return {};
}
std::string unavailableReason(Game g, const Version& v) {
    if (!v.origin.empty()) return {};
    return g == Game::Unciv ? N_("no build for this computer") : N_("no longer available");
}

std::vector<Version> parseDevlog(const std::string& rss) {
    std::vector<Version> out;
    size_t p = 0;
    std::set<std::string> seen;
    while ((p = rss.find("<item>", p)) != std::string::npos) {
        const size_t e = rss.find("</item>", p);
        if (e == std::string::npos) break;
        const std::string item = rss.substr(p, e - p);
        p = e;
        const std::string tag = versionIn(unescape(between(item, "<title>", "</title>")));
        if (tag.empty() || !seen.insert(tag).second) continue;
        Version v;
        v.tag = tag;
        v.channel = "release";
        v.date = rssDate(between(item, "<pubDate>", "</pubDate>"));
        std::string d = between(item, "<description>", "</description>");
        if (d.rfind("<![CDATA[", 0) == 0) d = d.substr(9, d.size() >= 12 ? d.size() - 12 : 0);
        v.notes = trim(unescape(stripTags(unescape(d)))).substr(0, 1500);
        out.push_back(v);
    }
    return out;
}

std::vector<ItchUpload> parseUploads(const std::string& html) {
    std::vector<ItchUpload> out;
    const std::string kId = "data-upload_id=\"";
    size_t p = 0;
    while ((p = html.find(kId, p)) != std::string::npos) {
        p += kId.size();
        ItchUpload u;
        u.id = html.substr(p, html.find('"', p) - p);
        // The name and size follow the button, up to the next upload.
        size_t end = html.find(kId, p);
        const std::string text = unescape(stripTags("<" + html.substr(p, (end == std::string::npos ? std::min(html.size(), p + 1500) : end) - p)));
        const size_t z = text.find(".zip");
        if (z == std::string::npos) continue;
        size_t from = text.rfind('\n', z);
        from = from == std::string::npos ? 0 : from + 1;
        u.name = trim(text.substr(from, z + 4 - from));
        const size_t dl = u.name.rfind("Download");   // the button's own word, right up against the name
        if (dl != std::string::npos) u.name = trim(u.name.substr(dl + 8));
        const double n = std::atof(text.c_str() + z + 4);
        const size_t ut = text.find_first_of("KMG", z + 4);
        if (ut != std::string::npos) u.size = (uint64_t)(n * (text[ut] == 'G' ? 1e9 : text[ut] == 'M' ? 1e6 : 1e3));
        std::string up;
        for (char c : u.name) up += (char)std::toupper((unsigned char)c);
        u.platform = up.find("WINDOWS") != std::string::npos ? "windows" : up.find("MAC") != std::string::npos ? "macos"
                   : up.find("LINUX") != std::string::npos ? "linux" : "";
        u.version = versionIn(u.name);
        if (!u.id.empty() && !u.platform.empty()) out.push_back(u);
    }
    return out;
}

void applyGd5Sources(std::vector<Version>& list, const std::string& commitsJson) {
    json j = ujson::parse(commitsJson);
    if (!j.is_array()) return;
    std::map<std::string, std::string> shas;
    for (auto& c : j) {
        if (!c.is_object() || !c.contains("commit")) continue;
        const std::string tag = versionIn(ujson::str(c["commit"], "message"));
        const std::string sha = ujson::str(c, "sha");
        // Newest first, so a version bumped twice keeps its final commit.
        if (!tag.empty() && !sha.empty() && !shas.count(tag)) shas[tag] = sha;
    }
    for (auto& v : list) {
        auto it = shas.find(v.tag);
        if (it == shas.end()) continue;
        v.origin = "source";
        v.url = std::string("https://codeload.github.com/") + kGd5Repo + "/zip/" + it->second;
    }
}

void applyGd5Builds(std::vector<Version>& list, const std::vector<ItchUpload>& ups, const std::string& t) {
    const std::string os = t.substr(0, t.find('-'));
    for (auto& u : ups) {
        if (u.platform != os) continue;
        for (auto& v : list)
            if (v.tag == u.version) { v.origin = "itch"; v.upload = u.id; v.size = u.size; v.url.clear(); }
    }
}

namespace {
struct DriveLink { std::string version, id; size_t start, end; };
/** Every "4.16.6 <drive link>" in a document's text, in order. */
std::vector<DriveLink> driveLinks(const std::string& text) {
    std::vector<DriveLink> out;
    const std::string kLink = "drive.google.com/file/d/";
    size_t p = 0;
    while ((p = text.find(kLink, p)) != std::string::npos) {
        const size_t idAt = p + kLink.size();
        size_t idEnd = idAt;
        while (idEnd < text.size() && (std::isalnum((unsigned char)text[idEnd]) || text[idEnd] == '_' || text[idEnd] == '-')) ++idEnd;
        // Back over the link's own scheme and any spaces to the version before it.
        size_t e = text.rfind("https://", p);
        e = (e == std::string::npos || p - e > 10) ? p : e;
        while (e > 0 && std::isspace((unsigned char)text[e - 1])) --e;
        size_t b = e;
        while (b > 0 && (std::isdigit((unsigned char)text[b - 1]) || text[b - 1] == '.')) --b;
        size_t tail = idEnd;
        while (tail < text.size() && !std::isspace((unsigned char)text[tail])) ++tail;
        if (e > b) out.push_back({text.substr(b, e - b), text.substr(idAt, idEnd - idAt), b, tail});
        p = idEnd;
    }
    return out;
}
}  // namespace

std::vector<Version> parseGd4Archive(const std::string& htmlDoc, const std::string& notesDoc) {
    std::vector<Version> out;
    std::map<std::string, std::string> notes;
    const std::string nt = unescape(stripTags(notesDoc));
    const auto nl = driveLinks(nt);
    for (size_t i = 0; i < nl.size(); ++i) {
        const size_t end = i + 1 < nl.size() ? nl[i + 1].start : std::min(nt.size(), nl[i].end + 1500);
        if (nl[i].version.rfind("4.", 0) == 0 && !notes.count(nl[i].version)) notes[nl[i].version] = trim(nt.substr(nl[i].end, end - nl[i].end)).substr(0, 1500);
    }
    std::set<std::string> seen;
    for (auto& l : driveLinks(unescape(stripTags(htmlDoc)))) {
        // GD4's own; the documents' older games are other games.
        if (l.version.rfind("4.", 0) != 0 || !seen.insert(l.version).second) continue;
        Version v;
        v.tag = l.version;
        v.channel = l.version.size() > 2 && l.version.compare(l.version.size() - 2, 2, ".0") == 0 ? "release" : "patch";
        v.origin = "drive";
        v.url = "https://drive.usercontent.google.com/download?id=" + l.id + "&export=download&confirm=t";
        auto n = notes.find(v.tag);
        if (n != notes.end()) v.notes = n->second;
        out.push_back(v);
    }
    return out;
}

std::vector<Version> parseUncivReleases(const std::string& text, const std::string& want) {
    std::vector<Version> out;
    json j = ujson::parse(text);
    if (!j.is_array()) return out;
    for (auto& r : j) {
        if (!r.is_object() || ujson::flag(r, "draft")) continue;
        Version v;
        v.tag = ujson::str(r, "tag_name");
        v.date = ujson::str(r, "published_at").substr(0, 10);
        v.notes = trim(ujson::str(r, "body")).substr(0, 1500);
        v.channel = v.tag.find("-patch") != std::string::npos ? "patch" : "release";
        if (r.contains("assets") && r["assets"].is_array())
            for (auto& a : r["assets"]) {
                if (ujson::str(a, "name") != want) continue;
                v.origin = "github";
                v.url = ujson::str(a, "browser_download_url");
                v.size = (uint64_t)ujson::num(a, "size");
                const std::string d = ujson::str(a, "digest");
                if (d.rfind("sha256:", 0) == 0) v.sha256 = d.substr(7);
            }
        if (!v.tag.empty()) out.push_back(v);
    }
    return out;
}

std::vector<Version> versions(Game g) {
    std::lock_guard<std::mutex> l(g_mutex);
    std::vector<Version> out;
    json j = ujson::load(cachePath(g));
    if (j.contains("versions") && j["versions"].is_array())
        for (auto& v : j["versions"]) out.push_back(versionFrom(v));
    return out;
}

Facts facts(Game g) {
    std::lock_guard<std::mutex> l(g_mutex);
    Facts f;
    json j = ujson::load(cachePath(g));
    if (!j.contains("facts") || !j["facts"].is_object()) return f;
    const json& a = j["facts"];
    f.rating = ujson::num(a, "rating"); f.ratings = (int)ujson::num(a, "ratings"); f.stars = (int)ujson::num(a, "stars");
    f.updated = ujson::str(a, "updated"); f.status = ujson::str(a, "status");
    if (a.contains("screenshots") && a["screenshots"].is_array())
        for (auto& s : a["screenshots"]) if (s.is_string() && ufs::exists(s.get<std::string>())) f.screenshots.push_back(s.get<std::string>());
    return f;
}

JobPtr refresh(Game g, bool force) {
    return ujobs::run("game versions", [g, force](Job&) {
        std::error_code ec;
        fs::create_directories(upaths::cacheDir(), ec);
        json old = ujson::load(cachePath(g));
        const double now = (double)std::time(nullptr);
        if (!force && old.is_object() && now - ujson::num(old, "fetched") < 3600) return true;
        std::vector<Version> list;
        json f = json::object();
        std::vector<std::string> shotUrls;
        if (g == Game::Unciv) {
            uhttp::Response r = uhttp::get("https://api.github.com/repos/yairm210/Unciv/releases?per_page=40");
            if (!r.ok()) return false;
            list = parseUncivReleases(r.body, uncivAsset());
            uhttp::Response s = uhttp::get("https://api.github.com/repos/yairm210/Unciv");
            f["stars"] = ujson::num(ujson::parse(s.body), "stargazers_count");
            const std::string base = "https://raw.githubusercontent.com/yairm210/Unciv/master/fastlane/metadata/android/en-US/images/phoneScreenshots/";
            shotUrls = {base + "01-WorldScreen.jpg", base + "02-CityScreen.jpg", base + "03-NationPicker.jpg", base + "05-TechTree.jpg"};
        } else {
            const std::string page = g == Game::Gd5 ? kItchGd5 : kItchGd4;
            uhttp::Response html = uhttp::get(page);
            if (g == Game::Gd4) {
                uhttp::Response builds = uhttp::get(kGd4HtmlDoc), notes = uhttp::get(kGd4NotesDoc);
                if (!builds.ok()) return false;
                list = parseGd4Archive(builds.body, notes.ok() ? notes.body : std::string());
            } else {
                uhttp::Response rss = uhttp::get(page + "/devlog.rss");
                if (!rss.ok() && !html.ok()) return false;
                list = parseDevlog(rss.body);
            }
            itchFacts(html.body, f);
            shotUrls = itchShots(page);
            if (g == Game::Gd5) {
                uhttp::Response c = uhttp::get(std::string("https://api.github.com/repos/") + kGd5Repo + "/commits?path=version.txt&per_page=100");
                if (c.ok()) applyGd5Sources(list, c.body);
                applyGd5Builds(list, parseUploads(html.body), upaths::platformTag());
                // The moving tip, for anybody who wants what the README calls raw source.
                Version tip;
                tip.tag = "main";
                tip.channel = "source";
                tip.origin = "source";
                tip.url = std::string("https://codeload.github.com/") + kGd5Repo + "/zip/refs/heads/main";
                list.insert(list.begin(), tip);
            }
        }
        if (list.empty()) return false;
        json vs = json::array();
        for (auto& v : list) vs.push_back(versionTo(v));
        f["screenshots"] = fetchShots(g, shotUrls);
        std::lock_guard<std::mutex> l(g_mutex);
        ujson::save(cachePath(g), json{{"fetched", now}, {"versions", vs}, {"facts", f}});
        return true;
    });
}

std::vector<Installed> installedVersions(Game g) {
    std::vector<Installed> out;
    migrate(g);
    for (auto& n : ufs::listDir(versionsDir(g))) {
        const std::string p = versionsDir(g) + "/" + n;
        if (!ufs::isDir(p) || n.size() > 4 && n.compare(n.size() - 4, 4, ".tmp") == 0) continue;
        json r = ujson::load(p + "/.unifico.json");
        Installed i;
        i.tag = ujson::str(r, "tag", n);
        i.path = p;
        i.origin = ujson::str(r, "origin");
        i.date = ujson::str(r, "installed");
        out.push_back(i);
    }
    // Newest first: by install date, then by name, which sorts vNN and x.y.z well enough.
    std::sort(out.begin(), out.end(), [](const Installed& a, const Installed& b) { return a.date != b.date ? a.date > b.date : a.tag > b.tag; });
    return out;
}

bool installed(Game g) { return !installedVersions(g).empty(); }

std::string selected(Game g) {
    const auto all = installedVersions(g);
    std::string t;
    ufs::readFile(selectedPath(g), t);
    t = trim(t);
    for (auto& i : all) if (i.tag == t) return t;
    return all.empty() ? std::string() : all.front().tag;
}

void select(Game g, const std::string& tag) {
    std::error_code ec;
    fs::create_directories(dir(g), ec);
    ufs::writeFileAtomic(selectedPath(g), tag);
}

const std::vector<std::string>& carriedItems(Game g) {
    // What the game itself writes, in its own folder, and that a player would
    // miss. Everything else in a version belongs to that version.
    static const std::vector<std::string> kUnciv = {"SaveFiles", "MultiplayerGames", "mods", "maps", "scenarios", "music", "sounds", "GameSettings.json", "GameSettingsOld.json"};
    static const std::vector<std::string> kGd5 = {
        "saves", "tournament_saves", "mods", "scenarios/map_editor", "assets/characters/custom",
        "data/json/settings_config.json", "data/json/scenario_settings.json", "data/json/active_albums.json",
        "data/json/shuffle_disabled_tracks.json", "data/json/starting_song.json", "data/json/hildehrand_choice.json"};
    static const std::vector<std::string> kNone;
    return g == Game::Unciv ? kUnciv : g == Game::Gd5 ? kGd5 : kNone;
}

std::string versionBase(Game g, const std::string& tag) {
    const std::string p = versionPath(g, tag);
    if (g != Game::Gd5) return p;
    const std::string prog = gd5Program(p);
    if (prog.empty()) return p;                                                      // source
    if (prog.find("main.app") != std::string::npos) return p + "/main.app/Contents/Resources";   // what the game calls BASE_DIR
    return fs::path(prog).parent_path().string();                                     // PyInstaller: beside the exe
}

void carryOut(Game g) {
    json m = ujson::load(markerPath(g));
    if (!m.is_object() || ujson::str(m, "tag").empty()) return;
    // Still running, from a launcher that went away: leave its saves under it.
    const long long pid = (long long)ujson::num(m, "pid");
    if (pid > 0 && uproc::pidAlive(pid)) return;
    const std::string base = versionBase(g, ujson::str(m, "tag"));
    std::error_code ec;
    bool lost = false;
    for (auto& item : carriedItems(g)) {
        const fs::path from = fs::path(base) / item, to = fs::path(dataDir(g)) / item;
        if (!fs::exists(from, ec)) continue;
        fs::create_directories(to.parent_path(), ec);
        // What the version holds is what the game last wrote. The shared copy is
        // set aside first, not deleted, so a failed rename cannot lose either.
        const fs::path old = to.string() + ".previous";
        fs::remove_all(old, ec);
        if (fs::exists(to, ec)) fs::rename(to, old, ec);
        fs::rename(from, to, ec);
        if (ec) { ulog::error("could not carry " + item + " out: " + ec.message()); if (fs::exists(old)) fs::rename(old, to, ec); lost = true; continue; }
        fs::remove_all(old, ec);
    }
    if (!lost) fs::remove(markerPath(g), ec);
}

void carryIn(Game g, const std::string& tag, long long pid) {
    carryOut(g);
    std::error_code ec;
    fs::create_directories(dataDir(g), ec);
    const std::string base = versionBase(g, tag);
    // Written first: from here a crash leaves a marker, and the next start
    // brings everything back whatever happened.
    ujson::save(markerPath(g), json{{"tag", tag}, {"pid", pid}});
    for (auto& item : carriedItems(g)) {
        const fs::path from = fs::path(dataDir(g)) / item, to = fs::path(base) / item;
        if (!fs::exists(from, ec)) continue;
        fs::create_directories(to.parent_path(), ec);
        fs::remove_all(to, ec);    // a build's empty default; player data never stays in a version
        fs::rename(from, to, ec);
        if (ec) ulog::error("could not carry " + item + " in: " + ec.message());
    }
}

JobPtr install(Game g, const Version& v) {
    return ujobs::run(std::string("Installing ") + name(g), [g, v](Job& job) {
        if (Verdict sv = support(g); !sv.ok) { job.fail(sv.why); return false; }
        if (!needs(g, v).empty()) { job.fail(needs(g, v)); return false; }
        if (v.origin.empty()) { job.fail(unavailableReason(g, v)); return false; }
        const uint64_t want = std::max<uint64_t>(v.size * 3, 700ull * 1000 * 1000);
        if (ufs::freeSpace(upaths::gamesDir()) < want) { job.fail(N_("Not enough disk space.")); return false; }
        std::error_code ec;
        fs::create_directories(versionsDir(g), ec);
        fs::create_directories(upaths::cacheDir(), ec);
        std::string url = v.url, err;
        if (v.origin == "itch") {
            // The link itch makes for a Download button: signed and short-lived,
            // so asked for now rather than kept with the list.
            uhttp::Request rq;
            rq.method = "POST";
            rq.url = std::string(kItchGd5) + "/file/" + v.upload + "?source=view_game&as_props=1";
            uhttp::Response r = uhttp::request(rq);
            url = ujson::str(ujson::parse(r.body), "url");
            if (url.empty()) { job.fail(N_("itch.io did not give a download link. Try again in a moment.")); return false; }
        }
        const bool jar = url.find("Unciv.jar") != std::string::npos, page = v.origin == "drive";
        const std::string file = upaths::cacheDir() + "/" + key(g) + "-" + ufs::safeName(v.tag) + (jar ? ".jar" : page ? ".html" : ".zip");
        job.setStatus(N_("Downloading..."));
        if (!uhttp::download(url, file, [&](uint64_t a, uint64_t t) { if (!t) t = v.size; job.progress = t ? 0.6f * a / t : -1.0f; }, &job.cancel, &err)) {
            job.fail(err); return false;
        }
        if (!v.sha256.empty() && usha::hexOfFile(file) != v.sha256) {
            ufs::removeAll(file);
            job.fail(N_("The download did not match the release's checksum. Nothing was installed."));
            return false;
        }
        const std::string dest = versionPath(g, v.tag), tmp = dest + ".tmp";
        ufs::removeAll(tmp);
        fs::create_directories(tmp, ec);
        job.setStatus(N_("Unpacking..."));
        if (page) {
            // Drive answers a file it will not hand over with a page of its own,
            // and that would otherwise install and "run" perfectly well.
            std::ifstream in(file, std::ios::binary);
            char head[256] = {0};
            in.read(head, sizeof head - 1);
            in.close();
            std::error_code se;
            if (std::strstr(head, "turbowarp") == nullptr || fs::file_size(file, se) < 1000000) {
                ufs::removeAll(file); ufs::removeAll(tmp);
                job.fail(N_("Google Drive did not hand over this version. It may be over its download limit; try again later."));
                return false;
            }
            fs::rename(file, tmp + "/GD4.html", ec);
            if (ec) { job.fail(ec.message()); ufs::removeAll(tmp); return false; }
        } else if (jar) {
            fs::copy_file(file, tmp + "/Unciv.jar", ec);
            if (ec) { job.fail(ec.message()); ufs::removeAll(tmp); return false; }
        } else if (!uzip::extract(file, tmp, true, [&](int i, int n) { job.progress = 0.6f + 0.15f * i / std::max(1, n); }, &err)) {
            ufs::removeAll(tmp);
            job.fail(err);
            return false;
        }
        ufs::removeAll(file);
        std::string env;
        if (g == Game::Gd5 && v.origin == "source") {
            // Environments are kept by what they install, so ten versions with
            // the same requirements do not cost ten copies of numpy.
            std::string req;
            ufs::readFile(tmp + "/requirements.txt", req);
            env = dir(g) + "/envs/" + usha::hexOf(req).substr(0, 16);
            if (!ufs::exists(envPython(env))) {
                const Py py = python();
                job.setStatus(N_("Making its Python environment..."));
                job.progress = -1;
                std::vector<std::string> a = py.pre;
                a.insert(a.end(), {"-m", "venv", env});
                if (py.exe.empty() || uproc::runQuiet(py.exe, a) != 0) {
                    ufs::removeAll(tmp); ufs::removeAll(env);
                    job.fail(N_("Python could not make a virtual environment."));
                    return false;
                }
                job.setStatus(N_("Installing its Python packages (a few minutes)..."));
                if (uproc::runQuiet(envPython(env), {"-m", "pip", "install", "--disable-pip-version-check", "--only-binary=:all:", "-r", tmp + "/requirements.txt"}) != 0) {
                    ufs::removeAll(tmp); ufs::removeAll(env);
                    job.fail(N_("pip could not install this version's packages on this computer."));
                    return false;
                }
            }
        }
        uinstalls::clearQuarantine(tmp);
        // A version already there (the moving "main", say) keeps nothing of its
        // own: saves are out in the shared folder unless it is running.
        json m = ujson::load(markerPath(g));
        if (ujson::str(m, "tag") == v.tag) carryOut(g);
        ufs::removeAll(dest);
        fs::rename(tmp, dest, ec);
        if (ec) { job.fail(ec.message()); ufs::removeAll(tmp); return false; }
        saveVersionRecord(dest, v, env);
        select(g, v.tag);
        job.progress = 1;
        return true;
    });
}

bool uninstall(Game g, const std::string& tag, std::string* error) {
    carryOut(g);   // never delete a folder that is still holding the player's saves
    json m = ujson::load(markerPath(g));
    if (ujson::str(m, "tag") == tag) {
        if (error) *error = N_("That version's saves could not be moved out, so it was left alone.");
        return false;
    }
    json r = ujson::load(versionPath(g, tag) + "/.unifico.json");
    const std::string env = ujson::str(r, "env");
    if (!ufs::removeAll(versionPath(g, tag), error)) return false;
    // The Python environment goes with the last version that used it.
    if (!env.empty()) {
        bool used = false;
        for (auto& i : installedVersions(g)) if (ujson::str(ujson::load(i.path + "/.unifico.json"), "env") == env) used = true;
        if (!used) ufs::removeAll(env);
    }
    return true;
}

std::unique_ptr<uproc::Child> launch(Game g, std::string* error) {
    const std::string tag = selected(g);
    if (tag.empty()) { if (error) *error = N_("Install a version first."); return nullptr; }
    const std::string path = versionPath(g, tag);
    if (g == Game::Gd4) {
        const std::string page = fileUrl(path + "/GD4.html");
        const std::string br = chromium();
        if (br.empty()) { uproc::openUrl(page); return nullptr; }
        // A profile of its own: its own window, no tabs, its saves kept together
        // whichever version is open, and a process that ends when the window closes.
        uproc::Spec w;
        w.exe = br;
        w.args = {"--app=" + page, "--user-data-dir=" + dataDir(g) + "/browser", "--no-first-run",
                  "--no-default-browser-check", "--window-size=1280,760"};
        w.logPath = upaths::logsDir() + "/gd4.log";
        auto c = std::make_unique<uproc::Child>();
        if (!c->start(w, error)) return nullptr;
        return c;
    }
    uproc::Spec spec;
    spec.logPath = upaths::logsDir() + "/" + key(g) + ".log";
    std::error_code ec;
    fs::create_directories(dataDir(g), ec);
    if (g == Game::Unciv) {
        // One folder of saves for every version, whichever way this one runs.
        spec.cwd = dataDir(g);
        const std::string dataArg = "--data-dir=" + dataDir(g);
        const std::string exe = uncivExe(path);
        if (!exe.empty()) {
            spec.exe = exe;
            spec.args = {dataArg};
        } else {
            spec.exe = java();
            if (spec.exe.empty()) { if (error) *error = N_("Java (for example from adoptium.net)"); return nullptr; }
            // No -XstartOnFirstThread on a Mac, though every other libGDX game wants
            // it: Unciv selects glfw_async itself, and the flag crashes it at start.
            spec.args.insert(spec.args.end(), {"-jar", path + "/Unciv.jar", dataArg});
        }
    } else {
        spec.cwd = versionBase(g, tag);
        const std::string prog = gd5Program(path);
        if (!prog.empty()) {
            spec.exe = prog;
        } else {
            json r = ujson::load(path + "/.unifico.json");
            const std::string env = ujson::str(r, "env");
            spec.exe = envPython(env.empty() ? path + "/.venv" : env);
            spec.args = {path + "/main.py"};
            if (!ufs::exists(spec.exe)) { if (error) *error = N_("This version's Python environment is missing. Install it again."); return nullptr; }
        }
    }
    if (!spec.exe.empty() && spec.exe.find("python") == std::string::npos && spec.exe.find("java") == std::string::npos) {
        // Decided by the program's own header, as for Open Doctrines.
        if (Verdict v = usupport::binary(spec.exe); !v.ok) { if (error) *error = v.why; return nullptr; }
    }
    if (g == Game::Gd5) carryIn(g, tag, 0);
    auto c = std::make_unique<uproc::Child>();
    if (!c->start(spec, error)) { if (g == Game::Gd5) carryOut(g); return nullptr; }
    if (g == Game::Gd5) ujson::save(markerPath(g), json{{"tag", tag}, {"pid", c->pid()}});
    return c;
}

void recheckTools() { ++g_toolsEpoch; }

void finished(Game g) { if (g == Game::Gd5) carryOut(g); }

bool hasAppWindow() { return !chromium().empty(); }

std::string fileUrl(const std::string& path) {
    std::string p = path;
    std::replace(p.begin(), p.end(), '\\', '/');
    std::string out = "file://";
    if (!p.empty() && p[0] != '/') out += '/';    // C:/...
    static const char* hex = "0123456789ABCDEF";
    for (unsigned char c : p) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':') out += (char)c;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}

bool fromKey(const std::string& k, Game& out) {
    for (Game g : {Game::Unciv, Game::Gd5, Game::Gd4}) if (k == key(g)) { out = g; return true; }
    return false;
}

std::string mapsDir(Game g) {
    std::error_code ec;
    if (g == Game::Unciv) { const std::string d = dataDir(g) + "/maps"; fs::create_directories(d, ec); return d; }
    if (g == Game::Gd5) { const std::string t = selected(g); return t.empty() ? std::string() : versionBase(g, t) + "/base_maps"; }
    return {};
}
}  // namespace uother
