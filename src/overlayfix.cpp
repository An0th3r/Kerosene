// Kerosene - Overlay Fix (0.14.6). ViceHook creates its overlay window from its own thread with the game window as
// owner. Under some Wine / Proton setups that ties the two threads' input together and the game goes black while the menu
// is up (upstream issues #22 and #47; cause found by DeVerino-DVR). The switch takes the owner off and keeps the overlay
// on top. Off by default: most systems don't need it.
#include "kerosene.h"

namespace overlayfix {
namespace {
bool g_on = false;
double g_next = 0;

BOOL CALLBACK visit(HWND h, LPARAM) {
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_LAYERED)) return TRUE;
    const HWND owner = GetWindow(h, GW_OWNER);
    if (!owner) return TRUE;
    DWORD ownerPid = 0;
    const DWORD ownerTid = GetWindowThreadProcessId(owner, &ownerPid);
    if (ownerPid != pid || ownerTid == tid) return TRUE;
    SetWindowLongPtrW(h, GWLP_HWNDPARENT, 0);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    util::log("overlay fix: took the owner off the overlay window");
    return TRUE;
}
}  // namespace

bool& enabled() { return g_on; }

void tick(double now) {
    if (!g_on || now < g_next) return;
    g_next = now + 1.0;
    EnumWindows(visit, 0);
}
}  // namespace overlayfix
