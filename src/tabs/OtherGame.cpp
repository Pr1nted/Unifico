// The page for each game on the shelf other than Open Doctrines itself.
#include "App.h"
#include "core/Fs.h"
#include "core/Process.h"
#include "od/Achievements.h"
#include "od/Analytics.h"
#include "od/Playtime.h"
#include "tools/OtherGames.h"
#include "tools/TempleOS.h"
#include "ui/Art.h"
#include "ui/Strings.h"
#include "ui/Ui.h"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <functional>
#include <memory>

namespace {
JobPtr g_job;          // downloading and building the disk
JobPtr g_auto;         // typing the way into the game
bool g_bootWhenReady = false, g_showSteps = false;
bool g_templeClaimed = false;

void bootTemple(App& a) {
    std::string err;
    a.other = utemple::boot(&err);
    a.otherName = "TempleOS";
    a.otherStartedAt = GetTime();
    if (!a.other) { a.toast(err, true); return; }
    uanalytics::event("templeos_launch", {{"mode", "auto"}});
    if (!g_templeClaimed) { g_templeClaimed = true; uach::claim("templeos"); }
    g_auto = utemple::autoStart();
}

void templePage(App& a, Rectangle r) {
    const float x = r.x + 40, w = r.width - 80;
    float y = r.y + 28;
    Rectangle shot{x, y, 420, 315};
    art::gameCard(shot, art::Game::TempleOS, true, a.time);
    const float tx = x + 450, tw = w - 450;
    utext::draw(T("Open Doctrines on TempleOS"), tx, y, 26, theme::ink, utext::Serif);
    if (const double pt = uplay::seconds("templeos"); pt >= 60)
        utext::draw(std::string(T("played")) + " " + uplay::human(pt), tx + tw - 160, y + 8, 14, theme::faint);
    utext::drawWrapped(T("The game written again in HolyC, running on TempleOS inside QEMU. Press Play: the launcher downloads the TempleOS live CD from templeos.org and the game's TempleOS release, puts the game on a small disk, boots the emulator and types its way into the game for you."),
                       {tx, y + 42, tw, 120}, 15, theme::muted);
    float yy = y + 150;

    // ---- QEMU, found and working, before anything else ----
    const utemple::QemuStatus qs = utemple::qemuStatus();
    if (!qs.ok) {
        ui::card({tx, yy, tw, 132});
        utext::draw(T("QEMU is needed first."), tx + 20, yy + 16, 17, theme::gold, utext::Semi);
        utext::drawWrapped(qs.problem, {tx + 20, yy + 44, tw - 40, 40}, 14, theme::muted);
        if (ui::button({tx + 20, yy + 84, 160, 34}, T("Get QEMU"), ui::Style::Primary)) uproc::openUrl("https://www.qemu.org/download/");
#if defined(__APPLE__)
        if (ui::button({tx + 190, yy + 84, 200, 34}, T("Copy the command"), ui::Style::Secondary)) {
            SetClipboardText("brew install qemu");
            a.toast(T("Copied. Paste it into Terminal."));
        }
#endif
        if (ui::button({tx + tw - 160, yy + 84, 140, 34}, T("Check again"), ui::Style::Ghost)) utemple::qemuStatus();
        return;
    }

    if (g_job && g_job->done) {
        const bool ok = g_job->ok;
        if (!ok) a.toast(g_job->status(), true);
        g_job.reset();
        if (ok && g_bootWhenReady) bootTemple(a);
        g_bootWhenReady = false;
    }
    if (g_job) {
        utext::draw(g_job->status(), tx, yy, 15, theme::ink);
        ui::progress({tx, yy + 28, tw, 6}, g_job->progress.load());
        return;
    }

    const bool on = a.other && a.otherName == "TempleOS";
    if (!on && g_auto) { g_auto->cancel = true; g_auto.reset(); }
    if (!on) {
        if (ui::button({tx, yy, 200, 48}, T("Play"), ui::Style::Primary)) {
            if (utemple::ready()) bootTemple(a);
            else { g_bootWhenReady = true; g_job = utemple::prepare(); }
        }
        utext::draw(utemple::ready() ? T("About a minute to boot. The emulator opens in its own window.")
                                     : T("The first start downloads about 20 MB."),
                    tx + 216, yy + 15, 14, theme::faint);
        return;
    }

    if (ui::button({tx, yy, 140, 38}, T("Stop"), ui::Style::Danger)) { a.other->stop(); if (g_auto) g_auto->cancel = true; }
    if (g_auto) {
        const bool done = g_auto->done.load();
        utext::draw(T(g_auto->status().c_str()), tx + 160, yy + 4, 15, done && !g_auto->ok ? theme::danger : theme::ink);
        if (!done) ui::progress({tx + 160, yy + 28, tw - 160, 6}, g_auto->progress.load());
    }
    yy += 60;

    // ---- the fallback: every step as a button ----
    ui::toggle({tx, yy, tw, 32}, T("Do it by hand"), &g_showSteps,
               T("If the automatic start gets stuck, type each step yourself."));
    yy += 44;
    if (!g_showSteps) return;
    if (g_auto && !g_auto->done) {
        if (ui::button({tx, yy, 220, 34}, T("Stop typing for me"), ui::Style::Ghost)) g_auto->cancel = true;
        yy += 44;
    }
    int n = 1;
    for (auto& st : utemple::steps()) {
        utext::draw(TextFormat("%d.", n++), tx, yy + 8, 15, theme::gold, utext::Semi);
        utext::drawWrapped(T(st.what), {tx + 28, yy + 8, tw - 190, 30}, 14, theme::ink);
        if (ui::button({tx + tw - 150, yy, 150, 32}, T("Type it for me"), ui::Style::Secondary, g_auto && !g_auto->done)) {
            bool ok = st.text.empty() ? utemple::sendKeys(st.keys) : utemple::typeText(st.text);
            if (!ok) a.toast(T("Could not reach the emulator's monitor."), true);
        }
        yy += 40;
    }
}
}  // namespace

namespace {
// ---- the pages for Unciv and the Greater Diplomacies ----
struct Page {
    JobPtr refresh, install, usage;
    std::shared_ptr<std::pair<uint64_t, uint64_t>> usageOut;
    uint64_t diskProgram = 0, diskSaves = 0;
    std::vector<uother::Version> versions;
    uother::Facts facts;
    std::vector<uother::Installed> have;
    std::vector<Texture2D> shots;
    bool loaded = false, shotsLoaded = false;
    int section = 0;        // 0 overview, 1 versions
    int channel = 0;        // 0 all, 1 releases, 2 patches or source, 3 installed
    std::string query, expanded, installing;
    std::string sel;        // uother::selected reads the disk: kept, not asked per frame
    ui::Scroll scroll;
};
Page g_pages[3];

void reload(Page& p, uother::Game g) {
    p.versions = uother::versions(g);
    p.facts = uother::facts(g);
    p.have = uother::installedVersions(g);
    p.sel = uother::selected(g);
    p.loaded = true;
    p.shotsLoaded = false;
}

void measure(Page& p, uother::Game g) {
    auto out = std::make_shared<std::pair<uint64_t, uint64_t>>();
    p.usageOut = out;
    p.usage = ujobs::run("disk usage", [g, out](Job&) {
        out->first = ufs::dirSize(uother::dir(g)) ;
        out->second = ufs::dirSize(uother::dataDir(g));
        return true;
    });
}

struct Text {
    const char* author; const char* genre;
    const char* blurb;
    std::vector<const char*> points;
    std::vector<std::pair<const char*, const char*>> links;
};
Text textFor(uother::Game g) {
    switch (g) {
        case uother::Game::Unciv:
            return {"yairm210 and contributors", N_("Turn-based 4X"),
                    N_("An open-source remake of Civilization V: build a civilization, research technologies, expand your cities and defeat your foes. Fast, small, no ads, and free forever."),
                    {N_("Mods and multiplayer, both downloaded from inside the game."),
                     N_("Open Doctrines maps translated in Tools land straight in its maps list."),
                     N_("Every version here shares one folder of saves, mods and settings."),
                     N_("Windows and Linux x64 builds carry their own Java. Everywhere else it runs on a Java you install.")},
                    {{N_("Project page"), "https://github.com/yairm210/Unciv"}, {"Discord", "https://discord.gg/bjrB4Xw"},
                     {N_("How to play"), "https://yairm210.github.io/Unciv/"}, {N_("Report a bug"), "https://github.com/yairm210/Unciv/issues"}}};
        case uother::Game::Gd5:
            return {"via415", N_("Grand strategy"),
                    N_("An open-source grand strategy game with a timeline from 1800 to 2150. What sets it apart is diplomacy: AI countries can use a language model of your choosing, so talking to them feels like talking to someone."),
                    {N_("Single player, real-time multiplayer between desktops, and tournaments."),
                     N_("Historical scenarios, a map editor and mods."),
                     N_("Open Doctrines maps translated in Tools appear among its maps."),
                     N_("The newest version is its author's ready-made build from itch.io, on Windows and macOS. Older versions run from source and need Python."),
                     N_("Saves, mods and settings follow you from version to version.")},
                    {{N_("itch.io page"), "https://via415.itch.io/greater-diplomacy-5"}, {N_("Source code"), "https://github.com/GitGetGot415/Greater-Diplomacy-5"},
                     {N_("All release notes"), "https://via415.itch.io/greater-diplomacy-5/devlog"}, {"Discord", "https://discord.gg/f5Jugz9SKa"}}};
        default:
            return {"via415", N_("Grand strategy"),
                    N_("The game that came before Greater Diplomacy 5, covering the world wars in 2D. Made with TurboWarp, finished, and kept here so it does not depend on any website."),
                    {N_("Every version its author archived, back to 4.0.0, each one a single file."),
                     N_("Plays offline once installed, in a window of its own if you have Chrome, Edge, Brave or Chromium, and otherwise in your browser."),
                     N_("Single player works with no connection. Anything online still needs one."),
                     N_("Your saves stay in that window's own browser profile, shared by every version.")},
                    {{N_("itch.io page"), "https://via415.itch.io/greater-diplomacy-4"}, {"Discord", "https://discord.gg/f5Jugz9SKa"}}};
    }
}

const char* originLabel(const std::string& o) {
    if (o == "itch") return T("ready-made build, itch.io");
    if (o == "github") return T("official build, GitHub");
    if (o == "drive") return T("its author's archive");
    if (o == "source") return T("from source, needs Python");
    return T("not available here");
}

void startSelected(App& a, uother::Game g) {
    std::string err;
    auto c = uother::launch(g, &err);
    if (c) {
        a.other = std::move(c);
        a.otherName = uother::name(g);
        a.otherTag = uother::selected(g);
        a.otherStartedAt = GetTime();
    } else if (!err.empty()) a.toast(T(err.c_str()), true);
    uanalytics::event("other_game_launch", {{"game", uother::key(g)}});
}

void chip(const char* label, bool on, float& cx, float y, const std::function<void()>& fn) {
    const float cw = utext::measure(label, 15).x + 26;
    Rectangle c{cx, y, cw, 30};
    DrawRectangleRounded(c, 0.5f, 8, on ? theme::gold : (ui::hovered(c) ? theme::ruleFirm : theme::raise));
    utext::draw(label, cx + 13, y + 6, 15, on ? theme::ground : theme::ink);
    if (ui::clicked(c)) fn();
    cx += cw + 8;
}

void overview(App& a, Page& p, uother::Game g, const Text& tx, float x, float& y, float w) {
    // What it is.
    y += utext::drawWrapped(T(tx.blurb), {x, y, w, 0}, 16, theme::ink) + 14;
    for (auto& pt : tx.points) {
        utext::draw("•", x + 2, y, 15, theme::gold);
        y += utext::drawWrapped(T(pt), {x + 18, y, w - 18, 0}, 15, theme::muted) + 6;
    }
    y += 12;
    float lx = x;
    for (auto& [label, url] : tx.links) {
        const float lw = utext::measure(T(label), 15).x + 30;
        if (ui::button({lx, y, lw, 34}, T(label), ui::Style::Secondary)) uproc::openUrl(url);
        lx += lw + 8;
    }
    y += 54;
    // What it looks like.
    if (!p.shotsLoaded) {
        for (auto& t : p.shots) UnloadTexture(t);
        p.shots.clear();
        for (auto& f : p.facts.screenshots) {
            Texture2D t = LoadTexture(f.c_str());
            if (t.id) { SetTextureFilter(t, TEXTURE_FILTER_BILINEAR); p.shots.push_back(t); }
        }
        p.shotsLoaded = true;
    }
    if (!p.shots.empty()) {
        ui::heading(T("Screenshots"), x, y, 20);
        y += 36;
        const int n = (int)p.shots.size();
        const float gap = 10, cw = (w - gap * (n - 1)) / n;
        float tallest = 0, sx = x;
        for (auto& t : p.shots) {
            const float ch = std::min(cw * t.height / std::max(1, t.width), 300.0f);
            const float dw = ch * t.width / std::max(1, t.height);
            DrawTexturePro(t, {0, 0, (float)t.width, (float)t.height}, {sx + (cw - dw) / 2, y, dw, ch}, {0, 0}, 0, WHITE);
            tallest = std::max(tallest, ch);
            sx += cw + gap;
        }
        y += tallest + 22;
    }
    // Translating maps, for the games that take them.
    if (g != uother::Game::Gd4) {
        if (ui::button({x, y, 240, 36}, T("Translate a map for it"), ui::Style::Secondary)) { a.shelf = Shelf::OpenDoctrines; a.tab = Tab::Tools; }
        if (ui::button({x + 250, y, 200, 36}, T("Open its saves folder"), ui::Style::Ghost)) {
            std::error_code ec;
            std::filesystem::create_directories(uother::dataDir(g), ec);
            uproc::openUrl(uother::fileUrl(uother::dataDir(g)));
        }
        y += 54;
    }
}

void versionsSection(App& a, Page& p, uother::Game g, float x, float& y, float w) {
    {
        float cx = x;
        const char* second = g == uother::Game::Gd5 ? T("From source") : T("Patches");
        chip(T("All"), p.channel == 0, cx, y + 4, [&] { p.channel = 0; });
        chip(T("Releases"), p.channel == 1, cx, y + 4, [&] { p.channel = 1; });
        chip(second, p.channel == 2, cx, y + 4, [&] { p.channel = 2; });
        chip(T("Installed"), p.channel == 3, cx, y + 4, [&] { p.channel = 3; });
        ui::searchField({x + w - 260, y, 260, 38}, p.query, 6100 + (int)g);
    }
    y += 54;
    if (p.versions.empty() && p.have.empty()) {
        utext::draw(p.refresh ? T("Fetching the list...") : T("Could not reach the list of versions."), x, y, 15, theme::faint);
        if (!p.refresh && ui::button({x, y + 30, 140, 34}, T("Try again"), ui::Style::Ghost)) p.refresh = uother::refresh(g, true);
        y += 80;
        return;
    }
    // Installed versions the list no longer offers ("earlier", or one that has
    // aged off) stay manageable: they get a row of their own.
    std::vector<uother::Version> rows = p.versions;
    for (auto& i : p.have) {
        bool known = false;
        for (auto& v : rows) known = known || v.tag == i.tag;
        if (!known) { uother::Version v; v.tag = i.tag; v.date = i.date; v.channel = "release"; v.origin = i.origin; rows.push_back(v); }
    }
    const std::string& sel = p.sel;
    const bool running = a.other && a.otherName == uother::name(g);
    const bool busy = p.install && !p.install->done;
    int shown = 0;
    for (auto& v : rows) {
        auto ins = std::find_if(p.have.begin(), p.have.end(), [&](const uother::Installed& i) { return i.tag == v.tag; });
        const bool have = ins != p.have.end();
        if (p.channel == 1 && v.channel != "release") continue;
        if (p.channel == 2 && v.channel == "release" && v.origin != "source") continue;
        if (p.channel == 3 && !have) continue;
        if (!ui::matches(v.tag + " " + v.date + " " + v.notes, p.query)) continue;
        ++shown;
        const bool open = p.expanded == v.tag;
        // Most of a long list is off screen, and scrolled-away rows cost nothing.
        if (!open && (y + 66 < a.pageTop || y > a.pageBottom)) { y += 66 + 8; continue; }
        // Measured first so the card fits its notes.
        const std::string needs = have ? std::string() : uother::needs(g, v);
        const std::string origin = have && !v.origin.empty() ? v.origin : (have ? ins->origin : v.origin);
        const float base = 66;
        float notesH = 0;
        if (open) {
            const std::string body = v.notes.empty() ? std::string(T("No notes for this version.")) : v.notes;
            
            notesH = utext::drawWrapped(body, {x + 18, y + base, w - 36, 0}, 14, theme::muted) + 14;
            
        }
        Rectangle card{x, y, w, base + notesH};
        DrawRectangleLinesEx(card, 1, have ? theme::goldDim : theme::rule);
        utext::draw(v.tag == "main" ? T("Latest source") : v.tag == "earlier" ? T("Installed earlier") : v.tag, x + 18, y + 10, 17, theme::ink, utext::Semi);
        std::string sub = v.date;
        if (!sub.empty()) sub += "  ·  ";
        sub += originLabel(origin);
        if (v.size) sub += "  ·  " + ufs::humanBytes(v.size);
        const double pt = uplay::seconds(std::string(uother::key(g)) + ":" + v.tag);
        if (pt >= 60) sub += std::string("  ·  ") + T("played") + " " + uplay::human(pt);
        const float right = 300;
        utext::draw(utext::ellipsize(sub, w - right - 30, 13), x + 18, y + 38, 13, theme::faint);
        // Buttons from the right.
        float bx = x + w - 14;
        auto btn = [&](const char* label, ui::Style st, bool off) { const float bw = utext::measure(label, 15).x + 28; bx -= bw; const bool r = ui::button({bx, y + 15, bw, 36}, label, st, off); bx -= 8; return r; };
        if (have) {
            const std::string tag = v.tag;
            if (btn(T("Remove"), ui::Style::Ghost, running)) {
                a.confirm(TextFormat(T("Remove %s?"), tag.c_str()), T("Only this version is removed. Your saves stay in the shared folder for the others."), T("Remove"),
                          [&p, g, tag, &a] { std::string e; if (!uother::uninstall(g, tag, &e)) a.toast(T(e.c_str()), true); p.have = uother::installedVersions(g); p.sel = uother::selected(g); measure(p, g); }, true);
            }
            if (sel == v.tag) { const char* l = T("Selected"); bx -= utext::measure(l, 14).x; utext::draw(l, bx, y + 24, 14, theme::gold); bx -= 10; }
            else if (btn(T("Use this one"), ui::Style::Secondary, running)) { uother::select(g, v.tag); p.sel = v.tag; }
        } else {
            const std::string why = uother::unavailableReason(g, v);
            if (!why.empty()) {
                const char* l = T(why.c_str());
                const float lw = utext::measure(l, 13).x;
                bx -= lw; utext::draw(l, bx, y + 26, 13, theme::faint);
            } else if (!needs.empty()) {
                std::string l = std::string(T("Needs:")) + " " + T(needs.c_str());
                const float lw = std::min(utext::measure(l, 13).x, right - 10);
                bx -= lw; utext::draw(utext::ellipsize(l, lw, 13), bx, y + 26, 13, theme::gold);
            } else if (btn(T("Install"), ui::Style::Secondary, busy)) {
                p.installing = v.tag;
                p.install = uother::install(g, v);
                uanalytics::event("other_game_install", {{"game", uother::key(g)}});
            }
        }
        // The rest of the row opens its notes.
        Rectangle hit{x, y, std::max(0.0f, bx - x), base};
        if (ui::clicked(hit)) p.expanded = open ? std::string() : v.tag;
        y += base + notesH + 8;
    }
    if (!shown) { utext::draw(T("Nothing matches."), x, y, 15, theme::faint); y += 30; }
}
}  // namespace

void otherGamePage(Shelf s, int section) {
    if (s == Shelf::Unciv) g_pages[0].section = section;
    if (s == Shelf::Gd5) g_pages[1].section = section;
    if (s == Shelf::Gd4) g_pages[2].section = section;
}

void drawOtherGame(App& a, Rectangle r) {
    if (a.shelf == Shelf::TempleOS) { templePage(a, r); return; }
    const uother::Game g = a.shelf == Shelf::Unciv ? uother::Game::Unciv : a.shelf == Shelf::Gd5 ? uother::Game::Gd5 : uother::Game::Gd4;
    const art::Game ag = g == uother::Game::Unciv ? art::Game::Unciv : g == uother::Game::Gd5 ? art::Game::GreaterDiplomacy5 : art::Game::GreaterDiplomacy4;
    Page& p = g_pages[(int)g];
    const Text tx = textFor(g);

    if (!p.loaded) { reload(p, g); p.refresh = uother::refresh(g); measure(p, g); }
    if (p.refresh && p.refresh->done) { p.refresh.reset(); reload(p, g); }
    if (p.usage && p.usage->done) { p.diskProgram = p.usageOut->first; p.diskSaves = p.usageOut->second; p.usage.reset(); }
    if (p.install && p.install->done) {
        if (p.install->ok) a.toast(TextFormat(T("%s %s installed."), uother::name(g), p.installing.c_str()));
        else a.toast(T(p.install->status().c_str()), true);
        p.install.reset();
        p.have = uother::installedVersions(g);
        p.sel = uother::selected(g);
        measure(p, g);
    }

    a.pageTop = r.y;
    a.pageBottom = r.y + r.height;
    ui::beginScroll(r, p.scroll);
    const float x = r.x + 40, w = std::min(1000.0f, r.width - 80);
    float y = r.y + 28 - p.scroll.y;

    // ---- the head: what it is, and the one button ----
    art::gameCard({x, y, 250, 190}, ag, true, a.time);
    const float hx = x + 276, hw = w - 276;
    utext::draw(uother::name(g), hx, y, 28, theme::ink, utext::Serif);
    {
        std::string meta = std::string(T("by")) + " " + tx.author + "  ·  " + T(tx.genre) + "  ·  " + TextFormat(T("Licence: %s"), uother::licence(g));
        utext::draw(utext::ellipsize(meta, hw, 14), hx, y + 40, 14, theme::muted);
        std::string live;
        if (p.facts.rating > 0) live += TextFormat(T("rated %.1f of 5 (%d)"), p.facts.rating, p.facts.ratings);
        if (p.facts.stars > 0) live += (live.empty() ? "" : "  ·  ") + std::string(TextFormat(T("%d stars on GitHub"), p.facts.stars));
        if (!p.facts.status.empty()) live += (live.empty() ? "" : "  ·  ") + std::string(T(p.facts.status.c_str()));
        if (!p.facts.updated.empty()) live += (live.empty() ? "" : "  ·  ") + std::string(T("updated")) + " " + p.facts.updated;
        if (!live.empty()) utext::draw(utext::ellipsize(live, hw, 14), hx, y + 62, 14, theme::faint);
    }
    float yy = y + 92;
    const Verdict sv = uother::support(g);
    const bool on = a.other && a.otherName == uother::name(g);
    const std::string& sel = p.sel;
    if (!sv.ok) {
        // Shown, explained, and not startable: there is no build of it here.
        ui::icon(Icon::Lock, hx + 10, yy + 12, 18, theme::danger);
        utext::drawWrapped(std::string(T("Not available on this computer.")) + " " + verdictText(sv), {hx + 30, yy, hw - 30, 60}, 15, theme::muted);
    } else if (on) {
        if (ui::button({hx, yy, 160, 46}, T("Stop"), ui::Style::Danger)) a.other->stop();
        utext::draw(TextFormat(T("Running %s"), a.otherTag.c_str()), hx + 176, yy + 14, 15, theme::muted);
    } else if (p.install && !p.install->done) {
        utext::draw(T(p.install->status().c_str()), hx, yy, 15, theme::ink);
        ui::progress({hx, yy + 28, hw, 6}, p.install->progress.load());
    } else if (!sel.empty()) {
        if (ui::button({hx, yy, 160, 46}, T("Play"), ui::Style::Primary)) startSelected(a, g);
        std::vector<std::string> labels;
        int idx = 0;
        for (size_t i = 0; i < p.have.size(); ++i) {
            labels.push_back(p.have[i].tag == "earlier" ? T("Installed earlier") : p.have[i].tag == "main" ? T("Latest source") : p.have[i].tag);
            if (p.have[i].tag == sel) idx = (int)i;
        }
        const int n = ui::dropdown({hx + 172, yy + 4, 200, 38}, labels, idx, 6200 + (int)g);
        if (n != idx && n >= 0 && n < (int)p.have.size()) { uother::select(g, p.have[n].tag); p.sel = p.have[n].tag; }
    } else {
        // Nothing installed: the one button offers the newest it can get.
        const uother::Version* best = nullptr;
        for (auto& v : p.versions) if (v.tag != "main" && !v.origin.empty()) { best = &v; break; }
        if (best) {
            const std::string need = uother::needs(g, *best);
            if (!need.empty()) utext::draw(std::string(T("Needs:")) + " " + T(need.c_str()), hx, yy + 54, 14, theme::gold);
            if (ui::button({hx, yy, 240, 46}, TextFormat(T("Install %s"), best->tag.c_str()), ui::Style::Primary, !need.empty())) {
                p.installing = best->tag;
                p.install = uother::install(g, *best);
            }
            if (best->size) utext::draw(ufs::humanBytes(best->size), hx + 256, yy + 15, 14, theme::faint);
            if (g == uother::Game::Gd4 && ui::button({hx + 252, yy + 6, 180, 34}, T("Play on itch.io"), ui::Style::Ghost)) uproc::openUrl(uother::source(g));
        } else {
            utext::draw(p.refresh ? T("Fetching the list...") : T("Could not reach the list of versions."), hx, yy + 12, 15, theme::faint);
        }
    }
    // A newer version than anything kept here.
    if (sv.ok && !on && !sel.empty() && !(p.install && !p.install->done)) {
        for (auto& v : p.versions) {
            if (v.tag == "main" || v.origin.empty()) continue;
            const bool got = std::any_of(p.have.begin(), p.have.end(), [&](const uother::Installed& i) { return i.tag == v.tag; });
            if (!got && uother::needs(g, v).empty()) {
                utext::draw(TextFormat(T("%s is out."), v.tag.c_str()), hx, yy + 58, 14, theme::gold);
                const float mw = utext::measure(TextFormat(T("%s is out."), v.tag.c_str()), 14).x;
                if (ui::button({hx + mw + 12, yy + 52, 120, 30}, T("Install"), ui::Style::Ghost)) {
                    p.installing = v.tag;
                    p.install = uother::install(g, v);
                }
            }
            break;
        }
    }
    y += 206;

    // A game that runs here against its author's wishes says so, up front.
    if (const std::string cv = uother::caveat(g); !cv.empty()) {
        ui::icon(Icon::Lock, x + 10, y + 11, 16, theme::gold);
        y += utext::drawWrapped(T(cv.c_str()), {x + 30, y, w - 30, 0}, 14, theme::gold) + 14;
    }

    // ---- your copy, at a glance ----
    {
        const double pt = uplay::seconds(uother::key(g));
        const long long last = uplay::lastPlayed(uother::key(g));
        char when[32] = "-";
        if (last) { std::time_t t = (std::time_t)last; std::strftime(when, sizeof when, "%Y-%m-%d", std::localtime(&t)); }
        struct S { const char* k; std::string v; };
        std::vector<S> st = {{T("Played"), pt >= 60 ? uplay::human(pt) : std::string(T("not yet"))}, {T("Last played"), when}};
        {
            st.push_back({T("Versions kept"), std::to_string(p.have.size())});
            st.push_back({T("On disk"), p.diskProgram ? ufs::humanBytes(p.diskProgram) : std::string("-")});
            st.push_back({T("Your saves"), p.diskSaves ? ufs::humanBytes(p.diskSaves) : std::string("-")});
        }
        const float cw = (w - 10 * (st.size() - 1)) / st.size();
        float cx = x;
        for (auto& s : st) {
            ui::card({cx, y, cw, 66}, false);
            utext::draw(utext::ellipsize(s.v, cw - 28, 17), cx + 14, y + 10, 17, theme::ink, utext::Semi);
            utext::draw(utext::ellipsize(s.k, cw - 28, 13), cx + 14, y + 38, 13, theme::faint);
            cx += cw + 10;
        }
        y += 82;
    }

    // ---- two views: what it is, and what you have ----
    {
        float cx = x;
        chip(T("About"), p.section == 0, cx, y, [&] { p.section = 0; p.scroll.target = 0; });
        chip(TextFormat(T("Versions (%d)"), (int)p.versions.size()), p.section == 1, cx, y, [&] { p.section = 1; });
        if (ui::button({x + w - 110, y, 110, 30}, T("Refresh"), ui::Style::Ghost, p.refresh != nullptr)) { uother::recheckTools(); p.refresh = uother::refresh(g, true); }
        y += 46;
    }
    if (p.section == 0) overview(a, p, g, tx, x, y, w);
    else versionsSection(a, p, g, x, y, w);
    ui::endScroll(r, p.scroll, y + p.scroll.y - r.y + 20);
}
