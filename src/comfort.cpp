// Kerosene - Menu comfort (0.14.3): search every row, the rows you used last, undo the last spawn, turn it all off, and
// menu layouts.
#include "kerosene.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace comfort {
namespace {
struct Row {
    int menu;
    std::string label;
};

int g_searchM = -1, g_recentM = -1;
std::string g_query;
std::vector<Row> g_recent;  // newest first
constexpr size_t kMaxRecent = 12;
constexpr size_t kMaxResults = 40;

int indexOf(int menu, const std::string& label) {
    const std::vector<ui::Item>& items = ui::get(menu).items;
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].label == label) return int(i);
    return -1;
}

std::string titleOf(int menu) { return i18n::tr(ui::get(menu).title); }

void used(int menu, int row) {
    if (menu == g_searchM || menu == g_recentM) return;
    const std::vector<ui::Item>& items = ui::get(menu).items;
    if (row < 0 || row >= int(items.size())) return;
    const ui::Item& it = items[size_t(row)];
    if (it.type == ui::Type::Link || it.type == ui::Type::Info) return;
    const Row r{menu, it.label};
    g_recent.erase(std::remove_if(g_recent.begin(), g_recent.end(), [&](const Row& o) { return o.menu == r.menu && o.label == r.label; }),
                   g_recent.end());
    g_recent.insert(g_recent.begin(), r);
    if (g_recent.size() > kMaxRecent) g_recent.pop_back();
}

// A recent row again: actions and switches run here; lists and numbers open their page on the row.
void again(const Row& r) {
    int i = indexOf(r.menu, r.label);
    if (i < 0) {
        ui::rebuildMenu(r.menu);
        i = indexOf(r.menu, r.label);
    }
    if (i < 0) return ui::goTo(r.menu, r.label);
    const ui::Type t = ui::get(r.menu).items[size_t(i)].type;
    if (t == ui::Type::Action || t == ui::Type::Toggle) ui::runRow(r.menu, i);
    else ui::goTo(r.menu, r.label);
}

void buildResults(ui::Menu& m) {
    m.action("Type a Search", "Part of an option's name, in English or in your language.", [] {
        ui::textInput(i18n::tr("Search"), g_query, [](const std::string& text) {
            g_query = text;
            ui::refresh();
        });
    });
    const std::string q = util::lower(util::trim(g_query));
    if (q.size() < 2) return;
    std::vector<Row> found;
    for (int id = 0; id < ui::menuCount() && found.size() < kMaxResults; ++id) {
        if (id == g_searchM || id == g_recentM) continue;
        for (const ui::Item& it : ui::get(id).items) {
            if (util::lower(it.label).find(q) == std::string::npos && util::lower(i18n::tr(it.label)).find(q) == std::string::npos)
                continue;
            found.push_back({id, it.label});
            if (found.size() >= kMaxResults) break;
        }
    }
    if (found.empty()) {
        m.info("Nothing found", "Pages that fill in when you open them are searched once you've opened them.");
        return;
    }
    for (const Row& r : found)
        m.action(r.label, util::fmt("On the page %s.", titleOf(r.menu).c_str()), [r] { ui::goTo(r.menu, r.label); })
            .val([r] { return titleOf(r.menu); });
}

void buildRecent(ui::Menu& m) {
    if (g_recent.empty()) {
        m.info("Nothing yet", "The options you use show up here.");
        return;
    }
    for (const Row& r : g_recent) {
        const Row copy = r;
        m.action(copy.label, util::fmt("On the page %s.", titleOf(copy.menu).c_str()), [copy] { again(copy); })
            .val([copy] { return titleOf(copy.menu); });
    }
}

void layout(float x, float y, float width) {
    ui::settings.x = x;
    ui::settings.y = y;
    ui::settings.width = width;
    settingsm::save();
}
}  // namespace

int buildMenu() {
    const int id = ui::create("Search and Comfort");
    g_searchM = ui::create("Search");
    g_recentM = ui::create("Recent");
    ui::get(g_searchM).rebuild = buildResults;
    ui::get(g_recentM).rebuild = buildRecent;
    ui::get(g_searchM).remember = false;
    ui::get(g_recentM).remember = false;
    ui::rowUsed = used;
    ui::get(id)
        .link("Search", g_searchM, "Find any option by its name.")
        .link("Recent", g_recentM, "The last options you used.")
        .action("Surprise Me", "Teleports you to a place picked at random. Undo Last Teleport brings you back.", [] {
            const std::vector<locations::Place> all = locations::find("", game::coords(game::me()), 2000);
            if (all.empty()) return util::notify("No places loaded");
            const locations::Place& p = all[size_t(std::rand()) % all.size()];
            if (locations::teleportTo(p.name)) util::notify("Off to %s", p.name.c_str());
        })
        .action("Undo Last Spawn", "Removes the last vehicle, person or object Kerosene made.", [] {
            if (!game::undoLastSpawn()) util::notify("Nothing to undo");
            else util::notify("Removed");
        })
        .action("Panic: All Off", "Stops every effect and activity at once. A key for it: Settings > Hotkeys.", settingsm::allOff)
        .action("Menu on the Left", "Moves the menu to the left side.", [] { layout(0.030f, 0.070f, 0.250f); })
        .action("Menu on the Right", "Moves the menu to the right side.", [] { layout(0.720f, 0.070f, 0.250f); })
        .action("Compact Menu", "A narrower menu.", [] { layout(ui::settings.x, ui::settings.y, 0.200f); });
    return id;
}

int searchPage() { return g_searchM; }
}  // namespace comfort
