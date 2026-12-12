// Kerosene - Activities (0.14.3): survival, manhunt, contracts, taxi and deliveries, gang war and purge. Difficulty,
// named destinations and the Records page are 0.14.4.
//
// One activity runs at a time. tick() is on the UI fiber; making peds and vehicles and paying you are jobs on the worker
// fiber. Everything an activity made goes with it (stop()).
#include "kerosene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace activities {
namespace {
enum class Kind { None, Survival, Manhunt, Hit, Escort, Taxi, Delivery, GangWar, Purge };

struct Actor {
    Ped ped;
    int blip = 0;
    int side = 0;  // 0: after you or the client, 1: gang A, 2: gang B, 3: the client
};

Kind g_kind = Kind::None;
std::vector<Actor> g_actors;
std::vector<Vehicle> g_cars;
int g_gen = 0;  // stop() raises it: a spawn job of an older activity throws away what it makes
int g_pending = 0;
double g_now = 0, g_started = 0, g_next = 0, g_deadline = 0;
int g_wave = 0, g_score = 0, g_stage = 0, g_pay = 0;
Vector3 g_goal{};
Ped g_boss;  // the hit's target
int g_goalBlip = 0;
int g_gangSize = 5;
int g_difficulty = 1;  // 0 easy, 1 normal, 2 hard
float g_purgeRadius = 40.f;

const char* const kGangA[] = {"g_m_m_kingfishers_00", "g_m_m_kingfishers_grd_00", "g_m_m_m7mara_00", "g_m_m_m7mara_grd_00"};
const char* const kGangB[] = {"g_m_m_polillanegra_00", "g_m_m_polillanegra_grd_00", "g_m_m_san4san_00", "g_m_m_coa_cartel_00"};
const char* const kBoss[] = {"g_m_m_kingfishers_ldr_00", "g_m_m_guardia_ldr_00", "g_m_m_san4san_ldr_00"};
const char* const kClient = "a_m_m_aa_corporate_formal_mixed_high_00";

float rnd(float a, float b) { return a + (b - a) * float(std::rand()) / float(RAND_MAX); }
float flat(Vector3 a, Vector3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

Vector3 around(Vector3 c, float from, float to) {
    const float a = rnd(0.f, 6.2831853f), d = rnd(from, to);
    Vector3 p = game::vec(c.x + std::cos(a) * d, c.y + std::sin(a) * d, c.z);
    float z = 0;
    if (game::groundZ(game::vec(p.x, p.y, p.z + 30.f), &z)) p.z = z;
    return p;
}

// A named place of the Teleport list between `from` and `to` metres away: on land and reachable, unlike a random point.
Vector3 destination(float from, float to) {
    const Vector3 me = game::coords(game::me());
    std::vector<locations::Place> fit;
    for (const locations::Place& p : locations::find("", me, 2000)) {
        const float d = flat(me, p.pos);
        if (d >= from && d <= to) fit.push_back(p);
    }
    return fit.empty() ? around(me, from, to) : fit[size_t(std::rand()) % fit.size()].pos;
}

// ---- records ----------------------------------------------------------------------------------------------------------
int record(const char* key) {
    util::Ini ini;
    ini.load(util::dataDir() + L"records.txt");
    return ini.geti(key, 0);
}
bool newRecord(const char* key, int value) {
    util::Ini ini;
    ini.load(util::dataDir() + L"records.txt");
    if (value <= ini.geti(key, 0)) return false;
    ini.seti(key, value);
    ini.save(util::dataDir() + L"records.txt", "# Kerosene records\n");
    return true;
}

void pay(int amount) {
    jobs::post("Paying you", [amount] {
        const wallet::Result r = wallet::credit(game::me(), amount);
        if (r == wallet::Result::Ok) util::notify("You were paid $%d", amount);
        else util::notify("The money couldn't be paid: %s", wallet::text(r));
    });
}

void goalAt(Vector3 p) {
    engine::blips::remove(g_goalBlip);
    g_goal = p;
    g_goalBlip = engine::blips::addAt(toVec3(p), util::joaat("blip_style_objective"));
}

// A ped of an activity: made on the worker fiber, armed, with its blip, then `after` with it.
void spawn(const char* model, Vector3 at, int side, int weapons, std::function<void(const Ped&)> after = {}) {
    const uint64_t key = util::modelKey(model);
    const int gen = g_gen;
    ++g_pending;
    const bool queued = jobs::post("Activity", [key, at, side, weapons, gen, after] {
        Ped p;
        const bool ok = gen == g_gen && game::loadModel(key, 4000) && game::createPed(key, at, rnd(0.f, 6.28f), &p);
        game::releaseModel(key);
        --g_pending;
        if (!ok || !game::exists(p)) return;
        if (gen != g_gen) {
            game::deleteEntity(p);
            return;
        }
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
        PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(p, TRUE);
        if (weapons >= 0) game::giveWeaponSet(p, weapons);
        Actor a{p, 0, side};
        a.blip = engine::blips::addAt(toVec3(at), util::joaat(side == 3 || side == 1 ? "blip_style_friendly" : "blip_style_enemy"));
        engine::blips::attach(a.blip, toHandle(p));
        g_actors.push_back(a);
        if (after) after(p);
    });
    if (!queued) --g_pending;
}

bool down(const Actor& a) { return !game::exists(a.ped) || engine::ped::isKilled(toHandle(a.ped)); }

int alive(int side) {
    int n = 0;
    for (const Actor& a : g_actors)
        if (a.side == side && !down(a)) ++n;
    return n;
}

const Actor* client() {
    for (const Actor& a : g_actors)
        if (a.side == 3) return &a;
    return nullptr;
}

void attack(int side, const Ped& target) {
    for (const Actor& a : g_actors)
        if (a.side == side && !down(a) && !PED::IS_PED_IN_COMBAT(a.ped, target)) engine::ped::fight(toHandle(a.ped), toHandle(target));
}

void clear() {
    ++g_gen;
    for (Actor& a : g_actors) {
        engine::blips::remove(a.blip);
        if (game::exists(a.ped)) game::deleteEntity(a.ped);
    }
    g_actors.clear();
    for (Vehicle& v : g_cars)
        if (game::exists(v) && v != game::vehicle()) game::deleteEntity(v);
    g_cars.clear();
    engine::blips::remove(g_goalBlip);
    g_kind = Kind::None;
    g_boss = Ped{};
    g_wave = g_score = g_stage = g_pay = 0;
}

void begin(Kind k) {
    clear();
    g_kind = k;
    g_started = g_next = util::now();
}

// ---- starts -------------------------------------------------------------------------------------------------------------
void startSurvival() {
    begin(Kind::Survival);
    g_next = util::now() + 3.0;
    util::notify("Survival: the first wave is coming");
}

void startManhunt() {
    if (player::state().neverWanted) return util::notify("Switch Never Wanted off first");
    begin(Kind::Manhunt);
    PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(game::me(), 5);
    util::notify("Manhunt: stay alive and stay wanted");
}

void startHit() {
    begin(Kind::Hit);
    const Vector3 at = around(game::coords(game::me()), 60.f, 110.f);
    spawn(kBoss[std::rand() % 3], at, 0, 0, [](const Ped& p) {
        g_boss = p;
        g_stage = 1;
    });
    for (int i = 0; i < 1 + g_difficulty * 2; ++i) spawn(kGangB[i % 4], around(at, 2.f, 7.f), 0, g_difficulty == 2 ? 1 : 0);
    g_goal = at;
    util::notify("Contract: kill the boss marked on your map");
}

void startEscort() {
    begin(Kind::Escort);
    const Vector3 me = game::coords(game::me());
    goalAt(HUD::IS_WAYPOINT_ACTIVE() ? MAP::_GET_WAYPOINT_COORDS() : destination(180.f, 450.f));
    spawn(kClient, game::offset(game::me(), 1.5f, 1.5f, 0.f), 3, -1, [](const Ped& p) {
        TASK::TASK_FOLLOW_TO_OFFSET_OF_ENTITY(p, game::me(), game::vec(1.f, -1.5f, 0.f), 2.5f, -1, 1.5f, TRUE, FALSE, FALSE,
                                              FALSE, FALSE);
        g_stage = 1;
    });
    util::notify("Escort: take the client to the marker alive");
}

void nextFare() {
    const Vector3 me = game::coords(game::me());
    if (g_kind == Kind::Taxi && g_stage == 0) {
        goalAt(destination(150.f, 500.f));
        util::notify("Fare waiting: pick them up at the marker");
        return;
    }
    goalAt(destination(300.f, 900.f));
    const float d = flat(me, g_goal);
    g_pay = 100 + int(d);
    if (g_kind == Kind::Delivery) {
        const double slack = g_difficulty == 0 ? 1.5 : g_difficulty == 2 ? 0.75 : 1.0;
        g_deadline = util::now() + (25.0 + double(d) / 10.0) * slack;
        util::notify("Delivery: get to the marker in time");
    } else {
        util::notify("Passenger aboard: drive to the marker");
    }
}

void startFare(Kind k) {
    begin(k);
    nextFare();
}

void startGangWar() {
    begin(Kind::GangWar);
    const Entity me = game::mover();
    for (int i = 0; i < g_gangSize; ++i) {
        spawn(kGangA[i % 4], game::offset(me, -14.f, 14.f + float(i) * 1.5f, 0.f), 1, i % 3 == 0 ? 2 : 0);
        spawn(kGangB[i % 4], game::offset(me, 14.f, 14.f + float(i) * 1.5f, 0.f), 2, i % 3 == 0 ? 2 : 0);
    }
    const int gen = g_gen;
    const Vector3 left = game::offset(me, -20.f, 18.f, 0.f), right = game::offset(me, 20.f, 18.f, 0.f);
    jobs::post("Activity", [gen, left, right] {
        const uint64_t key = util::modelKey("dubsta");
        if (game::loadModel(key, 4000)) {
            for (const Vector3& at : {left, right}) {
                Vehicle v;
                if (gen == g_gen && game::createVehicle(key, at, 0.f, &v)) g_cars.push_back(v);
            }
        }
        game::releaseModel(key);
    });
    util::notify("Gang war!");
}

void startPurge() {
    begin(Kind::Purge);
    util::notify("Purge: everyone near you turns on you");
}

// ---- per frame ----------------------------------------------------------------------------------------------------------
void finish(const char* message) {
    util::notify(message);
    clear();
}

void tickSurvival() {
    if (g_pending > 0 || g_now < g_next) return;
    g_next = g_now + 1.0;
    if (alive(0) > 0) return attack(0, game::me());
    if (g_stage == 1) {  // the wave just died
        g_stage = 0;
        g_score += 100 * g_wave;
        newRecord("survival", g_score);
        util::notify("Wave %d cleared, score %d", g_wave, g_score);
        g_next = g_now + 5.0;
        return;
    }
    for (Actor& a : g_actors) {
        engine::blips::remove(a.blip);
        if (game::exists(a.ped)) game::deleteEntity(a.ped);
    }
    g_actors.clear();
    ++g_wave;
    const Vector3 me = game::coords(game::me());
    const int n = std::max(1, std::min(14, g_difficulty * 2 + g_wave));
    for (int i = 0; i < n; ++i)
        spawn(i % 2 ? kGangA[std::rand() % 4] : kGangB[std::rand() % 4], around(me, 25.f, 45.f), 0, g_wave + g_difficulty >= 6 ? 2 : g_wave + g_difficulty >= 4 ? 1 : 0,
              [](const Ped& p) {
                  engine::ped::fight(toHandle(p), toHandle(game::me()));
                  g_stage = 1;
              });
    util::notify("Wave %d: %d enemies", g_wave, n);
}

void tickManhunt() {
    const int seconds = int(g_now - g_started);
    ui::text(util::fmt("%d:%02d", seconds / 60, seconds % 60), 0.5f, 0.12f, 0.032f, 0xFFD23CFF, 1);
    if (g_now < g_next) return;
    g_next = g_now + 1.0;
    if (seconds > 8 && PLAYER::GET_PLAYER_WANTED_LEVEL(game::me()) == 0) {
        if (newRecord("manhunt", seconds)) util::notify("New manhunt record: %d s", seconds);
        finish("You lost the police: manhunt over");
    }
}

void tickHit() {
    if (g_stage == 0 || g_now < g_next) return;
    g_next = g_now + 0.5;
    if (!game::exists(g_boss) || engine::ped::isKilled(toHandle(g_boss))) {
        pay(2000);
        return finish("Contract done");
    }
    if (flat(game::coords(game::me()), game::coords(g_boss)) < 35.f) attack(0, game::me());
}

void tickEscort() {
    const Actor* c = client();
    if (!c || g_now < g_next) return;
    g_next = g_now + 1.0;
    if (down(*c)) return finish("The client is dead: contract failed");
    const Vector3 at = game::coords(c->ped);
    if (flat(at, g_goal) < 15.f) {
        pay(3000);
        return finish("The client arrived safely");
    }
    if (g_stage == 1 && flat(at, g_goal) < 160.f) {  // the ambush, once
        g_stage = 2;
        for (int i = 0; i < 2 + g_difficulty * 2; ++i)
            spawn(kGangB[i % 4], around(at, 25.f, 40.f), 0, g_difficulty == 2 ? 1 : 0, [](const Ped& p) {
                const Actor* who = client();
                if (who) engine::ped::fight(toHandle(p), toHandle(who->ped));
            });
        util::notify("Ambush!");
    }
    attack(0, c->ped);
}

void tickFare() {
    const float d = flat(game::coords(game::me()), g_goal);
    float sx = 0, sy = 0;
    if (game::worldToScreen(game::vec(g_goal.x, g_goal.y, g_goal.z + 2.f), &sx, &sy))
        ui::text(util::fmt("[ %.0f m ]", d), sx, sy, 0.022f, 0xFFD23CFF, 1);
    if (g_kind == Kind::Delivery) {
        const double left = g_deadline - g_now;
        ui::text(util::fmt("%.0f s", left), 0.5f, 0.12f, 0.032f, 0xFFFFFFFF, 1);
        if (left <= 0) return finish("Too late: the delivery failed");
    }
    if (d > 12.f) return;
    if (!game::exists(game::vehicle())) return;
    if (ENTITY::GET_ENTITY_SPEED(game::vehicle()) > 3.f) return;
    if (g_kind == Kind::Taxi && g_stage == 0) {
        g_stage = 1;
        return nextFare();
    }
    pay(g_pay);
    g_score += 1;
    newRecord(g_kind == Kind::Taxi ? "fares" : "deliveries", g_score);
    g_stage = 0;
    nextFare();
}

void tickGangWar() {
    if (g_pending > 0 || g_now < g_next) return;
    g_next = g_now + 2.0;
    const int a = alive(1), b = alive(2);
    if (a == 0 || b == 0) {
        g_kind = Kind::None;  // the winners stay until Stop
        util::notify(a ? "Gang war over: the first gang wins" : "Gang war over: the second gang wins");
        return;
    }
    for (const Actor& x : g_actors) {
        if (down(x)) continue;
        const Actor* best = nullptr;
        float closest = 1e9f;
        for (const Actor& y : g_actors) {
            if (y.side == x.side || down(y)) continue;
            const float d = game::dist(game::coords(x.ped), game::coords(y.ped));
            if (d < closest) closest = d, best = &y;
        }
        if (best && !PED::IS_PED_IN_COMBAT(x.ped, best->ped)) engine::ped::fight(toHandle(x.ped), toHandle(best->ped));
    }
}

void tickPurge() {
    if (g_now < g_next) return;
    g_next = g_now + 2.0;
    const Ped me = game::me();
    for (const Ped& p : game::nearbyPeds(g_purgeRadius, 24)) {
        if (!game::exists(p) || p == me || bodyguards::isBodyguard(p) || ENTITY::IS_ENTITY_DEAD(p)) continue;
        if (PED::IS_PED_IN_COMBAT(p, me)) continue;
        if (std::rand() % 3 == 0) game::giveWeaponSet(p, 0);
        engine::ped::fight(toHandle(p), toHandle(me));
    }
}
}  // namespace

// ============================================================================================
//  public
// ============================================================================================
int buildMenu() {
    const int id = ui::create("Activities");
    ui::get(id)
        .list("Difficulty", &g_difficulty, {"Easy", "Normal", "Hard"},
              "How many enemies and how well armed, and how much time a delivery gives. Applies to the next start or wave.")
        .action("Random Challenge", "Starts one of the activities for you.", [] {
            switch (std::rand() % 5) {
                case 0: startSurvival(); break;
                case 1: startHit(); break;
                case 2: startEscort(); break;
                case 3: startFare(Kind::Taxi); break;
                default: startFare(Kind::Delivery); break;
            }
        })
        .action("Survival", "Waves of armed enemies, stronger each time. It ends when you die. Your best score is kept.", startSurvival)
        .val([] { return util::fmt("%d", record("survival")); })
        .action("Manhunt", "Five stars at once: last as long as you can without losing them or dying.", startManhunt)
        .val([] { return util::fmt("%d s", record("manhunt")); })
        .action("Contract: Hit", "Kill the marked boss and get $2,000.", startHit)
        .action("Contract: Escort", "Take a client alive to your waypoint (or a random marker) and get $3,000.", startEscort)
        .action("Taxi Job", "Pick fares up and drop them at the marker. Stop the vehicle to finish each trip.", [] { startFare(Kind::Taxi); })
        .action("Delivery Job", "Drive to each marker before the time runs out.", [] { startFare(Kind::Delivery); })
        .integer("Gang Size", &g_gangSize, 3, 10, 1, "%d", "Fighters on each side of a gang war.")
        .action("Gang War", "Two gangs with their cars fight in front of you.", startGangWar)
        .real("Purge Radius", &g_purgeRadius, 15.f, 80.f, 5.f, "%.0f m", "How far the purge reaches.")
        .action("Purge", "Everyone inside the radius turns on you, until you stop it.", startPurge)
        .action("Skip Destination", "Taxi or delivery: another marker, if this one can't be reached.", [] {
            if (g_kind == Kind::Taxi || g_kind == Kind::Delivery) nextFare();
        })
        .action("Stop Activity", "Ends it and removes everyone it made.", stop);
    const int records = ui::create("Records");
    ui::get(records)
        .info("Survival", "Best score.", [] { return util::fmt("%d", record("survival")); })
        .info("Manhunt", "Longest time.", [] { return util::fmt("%d s", record("manhunt")); })
        .info("Taxi Job", "Most fares in one run.", [] { return util::fmt("%d", record("fares")); })
        .info("Delivery Job", "Most deliveries in one run.", [] { return util::fmt("%d", record("deliveries")); });
    for (int i = 1; i <= 5; ++i)
        ui::get(records).info(util::fmt("Course %d", i), "Best time on this race course.", [i] {
            const int ms = record(util::fmt("race%d", i).c_str());
            return ms ? util::fmt("%.2f s", ms / 1000.0) : std::string("-");
        });
    ui::get(records).action("Reset Records", "Forgets every record.", [] {
        util::writeFile(util::dataDir() + L"records.txt", "");
        util::notify("Records cleared");
    });
    ui::get(id).link("Records", records, "Your best scores and times.");
    return id;
}

void tick(double now) {
    g_now = now;
    const Ped me = game::me();
    if (g_kind == Kind::None || !game::exists(me)) return;
    if (ENTITY::IS_ENTITY_DEAD(me)) {
        const int seconds = int(now - g_started);
        if (g_kind == Kind::Manhunt && newRecord("manhunt", seconds)) util::notify("New manhunt record: %d s", seconds);
        if (g_kind == Kind::Survival) util::notify("Survival over: score %d", g_score);
        return clear();
    }
    switch (g_kind) {
        case Kind::Survival: tickSurvival(); break;
        case Kind::Manhunt: tickManhunt(); break;
        case Kind::Hit: tickHit(); break;
        case Kind::Escort: tickEscort(); break;
        case Kind::Taxi:
        case Kind::Delivery: tickFare(); break;
        case Kind::GangWar: tickGangWar(); break;
        case Kind::Purge: tickPurge(); break;
        default: break;
    }
}

void stop() { clear(); }
}  // namespace activities
