// Kerosene - Cameras and driving (0.14.3): cinematic camera, drone replay, stunt score, launch control, session stats.
//
// The cameras are script cameras of their own (the freecam freezes you, these don't): the same camera types as the freecam,
// so they're experimental for the same reason. UI fiber only.
#include "kerosene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace cinema {
namespace {
struct Shot {
    Vector3 pos;
    Vector3 look;  // the direction, as a unit vector
};

int g_cam = -1;
bool g_cinematic = false, g_playing = false;
bool g_stunts = false, g_slowJumps = false, g_launch = false;
double g_now = 0, g_cut = 0;
int g_angle = 0;
std::vector<Shot> g_path;
float g_at = 0, g_seconds = 3.f;  // replay: the place in the path, and the seconds from one point to the next

Vector3 add(Vector3 a, Vector3 b) { return game::vec(a.x + b.x, a.y + b.y, a.z + b.z); }
Vector3 lerp(Vector3 a, Vector3 b, float t) { return game::vec(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t); }

Vector3 camDir() {
    const Vector3 r = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    const float k = game::rotIsDegrees() ? 0.01745329f : 1.f;
    const float x = r.x * k, z = r.z * k;
    return game::vec(-std::sin(z) * std::cos(x), std::cos(z) * std::cos(x), std::sin(x));
}

// ---- the script camera ------------------------------------------------------------------------------------------------
void closeCam() {
    if (g_cam < 0) return;
    CAM::SET_CAM_ACTIVE(g_cam, FALSE);
    CAM::DESTROY_CAM(g_cam, FALSE);
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    STREAMING::CLEAR_FOCUS();
    g_cam = -1;
}

bool openCam() {
    if (g_cam >= 0) return true;
    util::Ini ini;
    ini.load(util::dataDir() + L"settings.ini");
    uint32_t hash = uint32_t(std::strtoul(ini.get("freecam_cam_hash", "0").c_str(), nullptr, 0));
    if (!hash) hash = util::joaat("DEFAULT_SCRIPTED_CAMERA");
    g_cam = CAM::CREATE_CAMERA(hash, FALSE);
    if (g_cam < 0) {
        util::notify("The game didn't give a camera: use the freecam once, then try again");
        return false;
    }
    CAM::SET_CAM_ACTIVE(g_cam, TRUE);
    CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
    return true;
}

void place(Vector3 pos, Vector3 dir) {
    const float k = game::rotIsDegrees() ? 57.2957795f : 1.f;
    const float yaw = std::atan2(-dir.x, dir.y), pitch = std::atan2(dir.z, std::hypot(dir.x, dir.y));
    CAM::SET_CAM_COORD(g_cam, pos, FALSE);
    CAM::SET_CAM_ROT(g_cam, game::vec(pitch * k, 0.f, yaw * k), 2, FALSE);
    CAM::SET_CAM_FOV(g_cam, 55.f);
    STREAMING::SET_FOCUS_POS_AND_VEL(pos, game::vec(0, 0, 0));
}

void cinematicChanged() {
    if (!g_cinematic) return closeCam();
    g_playing = false;
    if (freecam::active()) {
        g_cinematic = false;
        return util::notify("Turn the freecam off first");
    }
    if (!openCam()) g_cinematic = false;
    g_cut = 0;
}

void tickCinematic() {
    const Entity e = game::mover();
    if (g_now >= g_cut) {
        g_cut = g_now + 4.0;
        g_angle = (g_angle + 1 + std::rand() % 3) % 5;
    }
    static const float kAt[5][3] = {{0.f, -6.f, 1.2f}, {4.5f, 0.5f, 0.6f}, {-2.f, 6.f, 1.0f}, {0.f, -11.f, 5.f}, {-5.f, -3.f, 2.f}};
    const Vector3 pos = game::offset(e, kAt[g_angle][0], kAt[g_angle][1], kAt[g_angle][2]);
    const Vector3 to = add(game::coords(e), game::vec(0, 0, 0.5f));
    place(pos, game::vec(to.x - pos.x, to.y - pos.y, to.z - pos.z));
}

// ---- drone replay -------------------------------------------------------------------------------------------------------
void addPoint() {
    g_path.push_back({CAM::GET_FINAL_RENDERED_CAM_COORD(), camDir()});
    util::notify("Camera point %d added", int(g_path.size()));
}

void stopReplay() {
    g_playing = false;
    if (!g_cinematic) closeCam();
}

void play() {
    if (g_path.size() < 2) return util::notify("Add at least two camera points first");
    g_cinematic = false;
    if (freecam::ghostOn()) freecam::ghost(false);
    freecam::setActive(false);
    g_playing = true;
    g_at = 0;
}

void tickReplay(float dt) {
    if (freecam::active()) return;  // it closes this frame
    if (!openCam()) {
        g_playing = false;
        return;
    }
    g_at += dt / std::max(0.5f, g_seconds);
    const size_t i = size_t(g_at);
    if (i + 1 >= g_path.size()) return stopReplay();
    float t = g_at - float(i);
    t = t * t * (3.f - 2.f * t);  // ease in and out
    place(lerp(g_path[i].pos, g_path[i + 1].pos, t), lerp(g_path[i].look, g_path[i + 1].look, t));
}

// ---- stunts and stats -------------------------------------------------------------------------------------------------
bool g_air = false, g_slowed = false;
double g_airFrom = 0;
Vector3 g_takeOff{}, g_last{};
bool g_haveLast = false;
double g_distance = 0, g_played = 0;
float g_top = 0, g_longest = 0;
int g_bestStunt = 0;

void endSlow() {
    if (g_slowed) MISC::SET_TIME_SCALE(1.0f);
    g_slowed = false;
}

void tickStats(float dt) {
    g_played += dt;
    const Entity e = game::mover();
    const Vector3 p = game::coords(e);
    if (g_haveLast) {
        const float d = game::dist(p, g_last);
        if (d < 40.f) g_distance += d;  // further in one frame: a teleport
    }
    g_last = p;
    g_haveLast = true;
    g_top = std::max(g_top, ENTITY::GET_ENTITY_SPEED(e) * 3.6f);
}

void tickStunts() {
    const Vehicle v = game::vehicle();
    if (!game::driverSeat() || !game::exists(v)) {
        g_air = false;
        return endSlow();
    }
    const bool air = ENTITY::IS_ENTITY_IN_AIR(v) != FALSE;
    if (air && !g_air) {
        g_airFrom = g_now;
        g_takeOff = game::coords(v);
    }
    const double time = g_now - g_airFrom;
    if (air && g_slowJumps && !g_slowed && time > 0.6) {
        MISC::SET_TIME_SCALE(0.4f);
        g_slowed = true;
    }
    if (!air && g_air) {
        endSlow();
        const Vector3 p = game::coords(v);
        const float d = std::hypot(p.x - g_takeOff.x, p.y - g_takeOff.y);
        if (time > 0.6 && d > 5.f && d < 2000.f) {
            g_longest = std::max(g_longest, d);
            const int score = int(d * 10.f + float(time) * 100.f);
            g_bestStunt = std::max(g_bestStunt, score);
            if (g_stunts) util::notify("Jump: %.0f m, %.1f s, %d points", d, float(time), score);
        }
    }
    g_air = air;
}

// ---- launch control: brake and throttle held still, then let the brake go --------------------------------------------
float g_charge = 0;

// ---- stopwatch and countdown -------------------------------------------------------------------------------------------
bool g_watch = false;
double g_watchFrom = 0, g_countEnd = 0;
int g_minutes = 3;

void tickClocks() {
    if (g_watch) {
        const double t = g_now - g_watchFrom;
        ui::text(util::fmt("%d:%04.1f", int(t) / 60, std::fmod(t, 60.0)), 0.5f, 0.16f, 0.030f, 0xFFFFFFFF, 1);
    }
    if (g_countEnd <= 0) return;
    const double left = g_countEnd - g_now;
    if (left <= 0) {
        g_countEnd = 0;
        return util::notify("Time's up!");
    }
    ui::text(util::fmt("%d:%02d", int(left) / 60, int(left) % 60), 0.5f, 0.20f, 0.030f, 0xFFD23CFF, 1);
}

void tickLaunch(float dt) {
    const Vehicle v = game::vehicle();
    if (!game::driverSeat() || !game::exists(v)) {
        g_charge = 0;
        return;
    }
    util::Pad pad;
    const bool have = util::padState(&pad);
    const bool gas = ui::keyDown('W') || ui::keyDown('Z') || (have && pad.rightTrigger > 128);
    const bool brake = ui::keyDown('S') || (have && pad.leftTrigger > 128);
    if (gas && brake && ENTITY::GET_ENTITY_SPEED(v) < 3.f) {
        g_charge = std::min(1.f, g_charge + dt / 1.5f);
        ui::text(util::fmt("LAUNCH %d%%", int(g_charge * 100.f)), 0.5f, 0.85f, 0.028f, 0xFFD23CFF, 1);
        return;
    }
    if (g_charge > 0.3f && gas && !brake) VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, 35.f * g_charge, FALSE);
    g_charge = 0;
}
}  // namespace

// ============================================================================================
//  public
// ============================================================================================
int buildMenu() {
    const int id = ui::create("Cameras and Driving");
    ui::get(id)
        .toggle("Cinematic Camera", &g_cinematic, "The camera follows you or your vehicle and changes angle every few seconds. "
                "Experimental, like the freecam's script camera.", cinematicChanged)
        .noSave()
        .action("Add Camera Point", "Fly the freecam where you want, then select: the replay goes through the points.", addPoint)
        .real("Seconds per Point", &g_seconds, 1.f, 10.f, 0.5f, "%.1f s", "How long the replay takes from one point to the next.")
        .action("Play Camera Path", "Turns the freecam off and flies the camera along your points.", play)
        .action("Stop Replay", "Back to the normal camera.", stopReplay)
        .action("Clear Camera Path", "Removes every point.", [] {
            stopReplay();
            g_path.clear();
        })
        .toggle("Stunt Score", &g_stunts, "Every vehicle jump tells its length, time and points.")
        .toggle("Slow Motion Jumps", &g_slowJumps, "Long jumps play in slow motion.", [] { if (!g_slowJumps) endSlow(); })
        .noSave()
        .toggle("Launch Control", &g_launch, "Stopped, hold throttle and brake, then let the brake go: the longer you held, "
                "the harder it leaves.")
        .toggle("Stopwatch", &g_watch, "A timer on screen, from zero each time you switch it on.", [] { g_watchFrom = util::now(); })
        .noSave()
        .integer("Countdown Minutes", &g_minutes, 1, 60, 1, "%d", "Length of the countdown.")
        .action("Start Countdown", "Counts down on screen and tells you when it ends.", [] { g_countEnd = util::now() + g_minutes * 60.0; })
        .action("Stop Countdown", "Removes it.", [] { g_countEnd = 0; })
        .info("Distance", "Since the game started.", [] { return util::fmt("%.1f km", g_distance / 1000.0); })
        .info("Top Speed", "Since the game started.", [] { return util::fmt("%.0f km/h", g_top); })
        .info("Longest Jump", "In a vehicle, since the game started.", [] { return util::fmt("%.0f m", g_longest); })
        .info("Best Stunt", "Points of your best jump.", [] { return util::fmt("%d", g_bestStunt); })
        .info("Session Time", "Since the game started.", [] { return util::fmt("%d min", int(g_played / 60.0)); });
    return id;
}

void tick(double now, float dt) {
    g_now = now;
    if (!game::exists(game::me())) return;
    tickStats(dt);
    tickStunts();
    tickClocks();
    if (g_launch) tickLaunch(dt);
    if (g_playing) tickReplay(dt);
    else if (g_cinematic) {
        if (freecam::active()) {
            g_cinematic = false;
            closeCam();
        } else {
            tickCinematic();
        }
    }
}

void off() {
    g_cinematic = g_playing = g_stunts = g_slowJumps = g_launch = g_watch = false;
    g_countEnd = 0;
    closeCam();
    endSlow();
}
bool slowing() { return g_slowed; }
}  // namespace cinema
