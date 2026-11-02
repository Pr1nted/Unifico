// The launcher's logic without a window: versions, checksums, grants, worlds,
// archives. Run with the repository root as the first argument, and optionally
// the platform tag this build is released under ("linux-armv7") as the second.
#include "core/Fs.h"
#include "core/Json.h"
#include "core/Sha256.h"
#include "core/Zip.h"
#include "od/GrantVerify.h"
#include "od/Releases.h"
#include "od/Worlds.h"
#include "od/Support.h"
#include "core/Paths.h"
#include "update/SelfUpdate.h"
#include "tools/OtherGames.h"
#include "tools/TempleOS.h"

#include "miniz.h"
#include "miniz_zip.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;
static int g_n = 0, g_fail = 0;
static void ok(bool c, const char* what) { ++g_n; if (!c) { ++g_fail; std::fprintf(stderr, "FAIL: %s\n", what); } }
static void spit(const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; }

int main(int argc, char** argv) {
    // Before anything asks where the launcher's home is: tests create and delete
    // game folders, and must never touch a real install's.
    {
        const std::string h = (fs::temp_directory_path() / "unifico-test-home").string();
        std::error_code hec;
        fs::remove_all(h, hec);
#if defined(_WIN32)
        _putenv_s("UNIFICO_HOME", h.c_str());
#else
        setenv("UNIFICO_HOME", h.c_str(), 1);
#endif
    }
    const fs::path root = argc > 1 ? argv[1] : ".";
    // versions
    ok(ureleases::compareVersions("1.2.2a", "1.2.10a") < 0, "1.2.2a < 1.2.10a");
    ok(ureleases::compareVersions("1.3.0a", "1.3.0b") < 0, "alpha < beta");
    ok(ureleases::compareVersions("1.3.0b", "1.3.0") < 0, "beta < release");
    ok(ureleases::compareVersions("0.1.0", "0.1.0") == 0, "equal");
    // GitHub's release JSON
    auto rels = ureleases::parse(R"([{"tag_name":"v1.2.2a","name":"v1.2.2a","prerelease":true,"assets":[{"name":"OpenDoctrines-macos-arm64.zip","size":10,"browser_download_url":"u","digest":"sha256:ab"}]},
        {"tag_name":"templeos-v1.2.2a","assets":[]},{"tag_name":"views-x","assets":[]},{"tag_name":"v1.10.0a","draft":true,"assets":[]}])", "v");
    ok(rels.size() == 1 && rels[0].version == "1.2.2a", "only game tags, no drafts");
    ok(rels[0].assets[0].sha256 == "ab", "digest read");
    // The game zip each platform installs: the names the game's own release
    // workflows publish (release-game.yml and bsd-game.yml in Open Doctrines).
    ok(ureleases::gameAssetName("linux-riscv64") == "OpenDoctrines-linux-riscv64.zip", "linux asset name");
    ok(ureleases::gameAssetName("windows-x86") == "OpenDoctrines-windows-x86.zip", "windows asset name");
    ok(ureleases::gameAssetName("freebsd-x64") == "OpenDoctrines-freebsd-amd64.zip", "freebsd x64 is amd64");
    ok(ureleases::gameAssetName("openbsd-x64") == "OpenDoctrines-openbsd-amd64.zip", "openbsd x64 is amd64");
    ok(ureleases::gameAssetName("netbsd-x64") == "OpenDoctrines-netbsd-amd64.zip", "netbsd x64 is amd64");
    ok(ureleases::gameAssetName("netbsd-arm64") == "OpenDoctrines-netbsd-arm64.zip", "bsd arm64 keeps its name");
    ok(ureleases::gameAssetName("illumos-x64") == "OpenDoctrines-illumos-amd64.zip", "illumos x64 is amd64");
    ok(ureleases::gameAssetName("raspios-arm64") == "OpenDoctrines-raspios-arm64.zip", "raspios arm64 is the GLES build");
    ok(ureleases::gameAssetName("raspios-armhf") == "OpenDoctrines-raspios-armhf.zip", "raspios armhf is the GLES build");
    ok(ureleases::gameAssetName("haiku-x64") == "OpenDoctrines-haiku-x64.zip", "haiku asset name");
    ok(ureleases::gameAssetName("serenity-x64") == "OpenDoctrines-serenity-x64.zip", "serenity asset name");
    // Every asset name the game's release carries (download.html there, with
    // the server's), sorted into what a launcher installs and what a person
    // downloads by hand. A new name must never be taken for this machine's.
    {
        using K = ureleases::AssetKind;
        for (const char* n : {"OpenDoctrines-linux-x64.zip", "OpenDoctrines-raspios-arm64.zip", "OpenDoctrines-raspios-armhf.zip",
                              "OpenDoctrines-haiku-x64.zip", "OpenDoctrines-illumos-amd64.zip", "OpenDoctrines-serenity-x64.zip",
                              "OpenDoctrines-netbsd-arm64.zip", "OpenDoctrines-windows-x86.zip"})
            ok(ureleases::assetKind(n) == K::Launchable, n);
        for (const char* n : {"OpenDoctrines-chromeos-x64.deb", "OpenDoctrines-raspios-armhf.deb", "OpenDoctrines-dos-x86.zip",
                              "OpenDoctrines-wii-ppc.zip", "OpenDoctrines-vita.vpk", "OpenDoctrines.apk", "OpenDoctrines-freertos.zip",
                              "open-doctrines-templeos-1.2.zip", "OpenDoctrines-linux-x64.deb"})
            ok(ureleases::assetKind(n) == K::Manual, n);
        for (const char* n : {"OpenDoctrinesServer-linux-x64.zip", "SHA256SUMS", "OpenDoctrines-web.zip"})
            ok(ureleases::assetKind(n) != K::Launchable, n);
        // This machine's own key is always one the launcher installs.
        ok(ureleases::assetKind(ureleases::gameAssetName()) == K::Launchable, "this machine's game build is launchable");
        Release r;
        for (const char* n : {"OpenDoctrines-dos-x86.zip", "OpenDoctrines-wii-ppc.zip", "OpenDoctrines-linux-x64.zip", "OpenDoctrines-chromeos-x64.deb",
                              "OpenDoctrines-chromeos-arm64.deb"})
            r.assets.push_back({n, "", 0, ""});
        auto m = ureleases::manualBuilds(r);
        ok(m.size() == 3 && m[0] == "DOS" && m[1] == "Wii" && m[2] == "ChromeOS", "manual builds named once each");
    }
    // Every machine CI builds on is one the launcher can name. "unknown" here
    // would mean this build installs nothing and can never update itself.
    ok(upaths::platformTag().find("unknown") == std::string::npos, "this machine has a platform tag");
    // CI passes the tag it releases this build under. If the launcher calls its
    // own platform anything else, its self-updater asks for a zip that is never
    // published, and that copy can never update.
    if (argc > 2) {
        ok(upaths::platformTag() == argv[2], "platform tag matches the released name");
        if (upaths::platformTag() != argv[2]) std::fprintf(stderr, "  this build says %s\n", upaths::platformTag().c_str());
    }
    // sha256 (FIPS 180-2 vector)
    ok(usha::hexOf("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
    // grants, against the Node-made vectors the game's test uses too
    json v = ujson::load((root / "tests/data/achievement_grants.json").string());
    auto keys = odach::parseGrantKeys(ujson::str(v, "key"));
    odach::GrantFields f;
    ok(odach::verifyGrantToken(ujson::str(v, "good"), ujson::str(v, "issuer"), keys, f), "good grant");
    ok(!odach::verifyGrantToken(ujson::str(v, "tampered"), ujson::str(v, "issuer"), keys, f), "tampered refused");
    ok(!odach::verifyGrantToken(ujson::str(v, "otherKey_signed"), ujson::str(v, "issuer"), keys, f), "stranger refused");

    const fs::path tmp = fs::temp_directory_path() / "unifico_test";
    fs::remove_all(tmp);
    // zip-slip refused
    {
        mz_zip_archive z{};
        const std::string zp = (tmp / "evil.zip").string();
        fs::create_directories(tmp);
        mz_zip_writer_init_file(&z, zp.c_str(), 0);
        mz_zip_writer_add_mem(&z, "root/ok.txt", "x", 1, 0);
        mz_zip_writer_add_mem(&z, "root/../../escape.txt", "x", 1, 0);
        mz_zip_writer_finalize_archive(&z);
        mz_zip_writer_end(&z);
        std::string err;
        uzip::extract(zp, (tmp / "out").string(), true, nullptr, &err);
        ok(fs::exists(tmp / "out/ok.txt"), "single root stripped");
        ok(!fs::exists(tmp / "escape.txt") && !fs::exists(tmp.parent_path() / "escape.txt"), "zip-slip refused");
    }
    // .odstate import keeps the game's achievement rule
    {
        const fs::path src = tmp / "src", dst = tmp / "dst";
        spit(src / "achievements/grants.json", "{\"grants\":[\"forged\"]}");
        spit(src / "achievements/progress.json", "{\"counters\":{\"turns_ended\":999}}");
        spit(src / "achievements/evil", "x");
        spit(src / "saves/w.odsv", "notreally");
        spit(src / "fonts/shipped.ttf", "x");
        int n = 0;
        std::string err;
        ok(uworlds::exportState(src.string(), (tmp / "s.odstate").string(), &n, &err), "export");
        std::string a;
        ok(!uzip::readMember((tmp / "s.odstate").string(), "fonts/shipped.ttf", a), "shipped content not exported");
        spit(dst / "achievements/progress.json", "{\"counters\":{\"turns_ended\":3}}");
        uworlds::importState(dst.string(), (tmp / "s.odstate").string(), &n, &err);
        ok(!fs::exists(dst / "achievements/grants.json"), "grants never written in place");
        ok(fs::exists(dst / "achievements/grants.import.json"), "grants offered for verification");
        std::string prog;
        ufs::readFile((dst / "achievements/progress.json").string(), prog);
        ok(prog.find("999") == std::string::npos, "own progress kept");
        ok(!fs::exists(dst / "achievements/evil"), "unknown achievement file refused");
        ok(fs::exists(dst / "saves/w.odsv"), "worlds restored");
    }
    // support detection, by header
    {
        fs::create_directories(tmp);
        auto bin = [&](const char* name, std::vector<unsigned char> head) {
            head.resize(256, 0);
            std::ofstream o(tmp / name, std::ios::binary);
            o.write((const char*)head.data(), (std::streamsize)head.size());
            return (tmp / name).string();
        };
        const std::string machoArm = bin("m-arm", {0xCF, 0xFA, 0xED, 0xFE, 0x0C, 0x00, 0x00, 0x01});
        const std::string machoX64 = bin("m-x64", {0xCF, 0xFA, 0xED, 0xFE, 0x07, 0x00, 0x00, 0x01});
        std::vector<unsigned char> elf = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0};
        elf.resize(18, 0); elf.push_back(0x3E); elf.push_back(0);
        const std::string elfX64 = bin("e-x64", elf);
        std::vector<unsigned char> pe(0x40, 0); pe[0] = 'M'; pe[1] = 'Z'; pe[0x3C] = 0x40;
        pe.insert(pe.end(), {'P', 'E', 0, 0, 0x64, 0x86});
        const std::string peX64 = bin("p-x64", pe);
        ok(usupport::describe(machoArm) == "macOS arm64", "Mach-O arm64 read");
        ok(usupport::describe(elfX64) == "Linux/BSD x64", "ELF x64 read");
        ok(usupport::describe(peX64) == "Windows x64", "PE x64 read");
        const std::string host = upaths::platformTag();
        if (host == "macos-arm64") {
            ok(usupport::binary(machoArm).ok, "native build runs");
            ok(!usupport::binary(peX64).ok && !usupport::binary(elfX64).ok, "other systems' builds refused");
        } else if (host == "linux-x64") {
            ok(usupport::binary(elfX64).ok, "native build runs");
            ok(!usupport::binary(machoX64).ok && !usupport::binary(peX64).ok, "other systems' builds refused");
        } else if (host == "linux-arm64") {
            ok(!usupport::binary(elfX64).ok, "x64 ELF refused on arm64 Linux");
        } else if (host == "windows-x64" || host == "windows-arm64") {
            ok(usupport::binary(peX64).ok, "x64 runs on Windows (natively or emulated)");
            ok(!usupport::binary(elfX64).ok, "ELF refused on Windows");
        }
        ok(!usupport::binary((tmp / "missing").string()).ok, "missing program refused");
    }
    {
        // The TempleOS game disk: read it back the way a FAT32 driver would.
        const fs::path src = tmp / "tos";
        fs::create_directories(src);
        std::string big(5000, 'x');
        for (size_t i = 0; i < big.size(); ++i) big[i] = (char)('a' + i % 26);
        ufs::writeFileAtomic((src / "ODGame.HC").string(), big);
        ufs::writeFileAtomic((src / "RulesTest.HC").string(), "rt");
        ufs::writeFileAtomic((src / "font.odf").string(), "f");
        const std::string img = (tmp / "tos.img").string();
        std::string err;
        ok(utemple::writeFat32(src.string(), img, "ODGAME", &err), "FAT32 image written");
        std::string d;
        ufs::readFile(img, d);
        auto u16 = [&](size_t at) { return (uint32_t)(uint8_t)d[at] | ((uint32_t)(uint8_t)d[at + 1] << 8); };
        auto u32 = [&](size_t at) { return u16(at) | (u16(at + 2) << 16); };
        ok(d.size() > 1024 && (uint8_t)d[510] == 0x55 && (uint8_t)d[0x1BE + 4] == 0x0B, "MBR with a FAT32 partition");
        const size_t pb = (size_t)u32(0x1BE + 8) * 512;
        const uint32_t spc = (uint8_t)d[pb + 13], rsvd = u16(pb + 14), nf = (uint8_t)d[pb + 16], fsz = u32(pb + 36);
        const uint32_t tot = u32(pb + 32);
        ok(d.compare(pb + 82, 5, "FAT32") == 0 && spc == 1 && nf == 2, "FAT32 boot sector");
        ok((tot - rsvd - nf * fsz) / spc >= 65525, "enough clusters to be FAT32 at all");
        const size_t fat = pb + rsvd * 512, data = pb + (rsvd + nf * fsz) * 512;
        auto readChain = [&](uint32_t c, uint32_t size) {
            std::string o;
            while (c >= 2 && c < 0x0FFFFFF8 && o.size() < size) { o.append(d, data + (c - 2) * 512, 512); c = u32(fat + c * 4) & 0x0FFFFFFF; }
            o.resize(size);
            return o;
        };
        const std::string root = readChain(2, 4096);
        bool found = false, lfn = false, mangled = false;
        for (size_t e = 0; e + 32 <= root.size() && root[e]; e += 32) {
            if ((uint8_t)root[e + 11] == 0x0F) { lfn = true; continue; }
            const std::string n = root.substr(e, 11);
            const uint32_t c = (u16(0) * 0) + ((uint32_t)(uint8_t)root[e + 26] | ((uint32_t)(uint8_t)root[e + 27] << 8) |
                               ((uint32_t)(uint8_t)root[e + 20] << 16) | ((uint32_t)(uint8_t)root[e + 21] << 24));
            const uint32_t sz = (uint32_t)(uint8_t)root[e + 28] | ((uint32_t)(uint8_t)root[e + 29] << 8) |
                                ((uint32_t)(uint8_t)root[e + 30] << 16) | ((uint32_t)(uint8_t)root[e + 31] << 24);
            if (n == "ODGAME  HC ") found = readChain(c, sz) == big;
            if (n == "RULEST~1HC ") mangled = readChain(c, sz) == "rt";
        }
        ok(found, "a multi-cluster file reads back intact");
        ok(mangled && lfn, "long names get a ~1 short name and long-name entries");
    }
    {
        // Other games: who can run what. A machine that runs Open Doctrines may not run these.
        using namespace uother;
        ok(supportFor(Game::Unciv, "macos-arm64").ok && supportFor(Game::Unciv, "windows-x64").ok && supportFor(Game::Unciv, "linux-x64").ok, "Unciv where it ships");
        for (const char* t : {"freebsd-x64", "openbsd-x64", "linux-armv7", "linux-riscv64", "linux-x86", "windows-x86"})
            ok(!supportFor(Game::Unciv, t).ok, "Unciv refused where it has no build");
        ok(supportFor(Game::Gd5, "macos-x64").ok && supportFor(Game::Gd5, "windows-arm64").ok, "GD5 where it ships");
        ok(supportFor(Game::Gd5, "linux-x64").ok, "GD5 source allowed on Linux x64");
        for (const char* t : {"freebsd-x64", "openbsd-x64", "linux-armv7", "linux-riscv64", "linux-x86", "windows-x86"})
            ok(!supportFor(Game::Gd5, t).ok, "GD5 refused where it has no build");
        for (const char* t : {"freebsd-x64", "linux-riscv64", "windows-x86"}) ok(supportFor(Game::Gd4, t).ok, "GD4 is a web page");

        // GD5's release cycle, from the real devlog and the real page.
        std::string rss, html;
        ufs::readFile((root / "tests/data/gd5-devlog.rss").string(), rss);
        ufs::readFile((root / "tests/data/gd5-uploads.html").string(), html);
        auto list = parseDevlog(rss);
        ok(list.size() >= 40 && list[0].tag == "v46" && list[0].date == "2026-10-23", "devlog gives versions and dates");
        ok(list[0].notes.find("range of units") != std::string::npos && list[0].notes.find("<") == std::string::npos, "notes as plain text");
        ok(list[0].origin.empty(), "a version nothing can fetch stays unfetchable");
        auto ups = parseUploads(html);
        ok(ups.size() == 2 && ups[0].platform == "windows" && ups[1].platform == "macos" && ups[1].version == "v46", "itch uploads read");
        ok(ups.size() == 2 && ups[1].size == 128000000 && ups[1].name == "GD5 MACOS v46.zip", "itch sizes and names read");
        applyGd5Sources(list, R"([{"sha":"aaa","commit":{"message":"v46"}},{"sha":"bbb","commit":{"message":"v45\n\nmore"}},{"sha":"ccc","commit":{"message":"typo"}}])");
        ok(list[0].origin == "source" && list[1].origin == "source" && list[1].url.find("/zip/bbb") != std::string::npos, "older versions come from their commit");
        ok(list[2].origin.empty(), "no commit, no download");
        auto mac = list; applyGd5Builds(mac, ups, "macos-arm64");
        ok(mac[0].origin == "itch" && mac[0].upload == ups[1].id && mac[1].origin == "source", "newest is the itch build on macOS");
        auto lin = list; applyGd5Builds(lin, ups, "linux-x64");
        ok(lin[0].origin == "source", "Linux has no itch build, so it stays source");

        auto un = parseUncivReleases(R"([{"tag_name":"4.22.16","published_at":"2026-10-31T18:52:27Z","body":"notes","assets":[{"name":"Unciv.jar","size":5,"browser_download_url":"u","digest":"sha256:ab"}]},
            {"tag_name":"4.22.14-patch1","assets":[{"name":"Other.zip"}]}])", "Unciv.jar");
        ok(un.size() == 2 && un[0].origin == "github" && un[0].sha256 == "ab" && un[0].date == "2026-10-31", "Unciv release read");
        ok(un[1].channel == "patch" && un[1].origin.empty(), "a release without this computer's asset cannot be installed");

        // A Mac's zip leaves no droppings behind: a game listing a folder of
        // images would try to load "._flag.png", which is how GD5 v46 died.
        {
            mz_zip_archive z{};
            const std::string zp = (tmp / "mac.zip").string();
            mz_zip_writer_init_file(&z, zp.c_str(), 0);
            for (const char* n : {"main.app/flag.png", "main.app/._flag.png", "__MACOSX/main.app/._x", "main.app/.DS_Store", "README.txt", "._README.txt"})
                mz_zip_writer_add_mem(&z, n, "x", 1, MZ_DEFAULT_COMPRESSION);
            mz_zip_writer_finalize_archive(&z);
            mz_zip_writer_end(&z);
            const std::string zd = (tmp / "mac").string();
            std::string ze;
            ok(uzip::extract(zp, zd, true, nullptr, &ze), "mac zip extracts");
            ok(ufs::exists(zd + "/main.app/flag.png") && ufs::exists(zd + "/README.txt"), "real files kept");
            ok(!ufs::exists(zd + "/main.app/._flag.png") && !ufs::exists(zd + "/._README.txt") && !ufs::exists(zd + "/main.app/.DS_Store") && !ufs::exists(zd + "/__MACOSX"), "resource forks dropped");
        }

        // GD4's archive: the author's two documents, as they really are.
        std::string d4, n4;
        ufs::readFile((root / "tests/data/gd4-html.html").string(), d4);
        ufs::readFile((root / "tests/data/gd4-sb3.html").string(), n4);
        auto g4 = parseGd4Archive(d4, n4);
        ok(g4.size() >= 100 && g4[0].tag == "4.16.6" && g4.back().tag == "4.0.0", "GD4: every archived version, newest first");
        ok(g4[0].origin == "drive" && g4[0].url.find("1OLB5fu6VakJHrsqiAazVHv4JVI21DaMN") != std::string::npos, "GD4: the HTML build, not the SB3");
        ok(g4[0].notes.find("April 2026 Tournament") != std::string::npos && g4[0].notes.find("drive.google") == std::string::npos, "GD4: notes from the other document");
        ok(g4[0].notes.find("4.16.5") == std::string::npos, "GD4: notes stop at the next version");
        ok(g4.back().channel == "release" && g4[0].channel == "patch", "GD4: x.y.0 is a release");
        ok(fileUrl("/a b/c.html") == "file:///a%20b/c.html" && fileUrl("C:\\x y\\c.html") == "file:///C:/x%20y/c.html", "file URLs survive spaces");

        // Saves move between versions and never get lost, even over a crash.
        const fs::path home = tmp / "carry";
        const std::string gd = dir(Game::Gd5);
        ok(gd.find("unifico-test-home") != std::string::npos, "this test runs in its own home");
        if (gd.find("unifico-test-home") == std::string::npos) return 1;
        fs::remove_all(gd);
        const std::string v1 = gd + "/versions/v1", v2 = gd + "/versions/v2";
        fs::create_directories(v1 + "/data/json"); fs::create_directories(v2 + "/saves");
        ufs::writeFileAtomic(v1 + "/main.py", ""); ufs::writeFileAtomic(v2 + "/main.py", "");
        ufs::writeFileAtomic(v2 + "/saves/shipped-default", "x");
        fs::create_directories(dataDir(Game::Gd5) + "/saves");
        ufs::writeFileAtomic(dataDir(Game::Gd5) + "/saves/world", "mine");
        carryIn(Game::Gd5, "v1", 0);
        ok(ufs::exists(v1 + "/saves/world") && !ufs::exists(dataDir(Game::Gd5) + "/saves/world"), "saves move into the version that runs");
        ufs::writeFileAtomic(v1 + "/saves/world2", "new");
        ufs::writeFileAtomic(v1 + "/data/json/settings_config.json", "{}");
        // No clean exit: the next start goes straight into another version.
        carryIn(Game::Gd5, "v2", 0);
        ok(ufs::exists(v2 + "/saves/world") && ufs::exists(v2 + "/saves/world2") && ufs::exists(v2 + "/data/json/settings_config.json"), "a crash loses nothing: the next version gets it all");
        ok(!ufs::exists(v1 + "/saves/world") && !ufs::exists(v2 + "/saves/shipped-default"), "only one copy, and a build's empty default gives way");
        std::string err;
        ok(uninstall(Game::Gd5, "v2", &err), "a version can be removed");
        ok(ufs::exists(dataDir(Game::Gd5) + "/saves/world2") && !ufs::exists(v2), "removing the version that held the saves keeps them");
        fs::remove_all(gd);
    }
    ok(ufs::safeName("CON") == "_CON" && ufs::safeName("a/b:c") == "a_b_c", "safe names");
    ok(uupdate::stagingFor("/Applications/Unifico.app") == "/Applications/Unifico.app.new", "staging beside");
    fs::remove_all(tmp);
    std::printf("unifico: %d checks, %d failed\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
