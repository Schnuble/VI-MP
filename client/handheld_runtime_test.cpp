// Always runs its checks (including Release) and never opens the game or a socket.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>
#include "gamehost/runtime.h"
#include "activity_choice.h"
#include "handheld.h"

#ifdef _MSC_VER
#include <windows.h>
#else
using BOOL = int;
constexpr BOOL TRUE = 1, FALSE = 0;
#define __try try
#define __except(x) catch (...)
inline unsigned long long GetTickCount64() { static unsigned long long t = 1000; return t += 16; }
#endif

namespace {
void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "%s\n", why); std::exit(1); }
}
struct Ped {
    int h = 0;
    bool valid() const { return h != 0; }
    bool operator==(Ped p) const { return h == p.h; }
    bool operator!=(Ped p) const { return h != p.h; }
};
using Entity = Ped;
constexpr int ENTITY_PLAYER = 1, kMirrorId = 65535;
constexpr uint32_t kBuild = 1794606036u;
constexpr uint64_t kExpectedModel = 0x27FF07A669B198F4ull;
int g_myId = 1;
struct Remote {
    int kind = ENTITY_PLAYER, owner = 2, vehNet = 0;
    bool left = false;
    Ped ped{2};
    handheld::Copy phoneCopy{};
    Ped phoneObject{};
};

struct Game {
    uint32_t build = kBuild;
    bool seated = false, canOrder = true, handsUp = false;
    int localState = 0, remoteState = -1;
    Ped phoneObject{};
    unsigned phoneReads = 0, creates = 0, changes = 0, drops = 0, pushes = 0;
    uint64_t remoteModel = 0;
    std::vector<uint8_t> lastNode;
} game;

} // namespace

namespace vimp::gamehost {
const RuntimeInfo& runtime_info() noexcept {
    static const RuntimeInfo mock{+[]() -> std::uint32_t { return game.build; }};
    return mock;
}
} // namespace vimp::gamehost

namespace {
bool pedOrdersOk(Ped) { return game.canOrder; }
bool guardedHasModel(uint64_t, bool& loaded) { loaded = true; return true; }
bool guardedRequestModel(uint64_t) { return false; }
uint64_t modelKeyOf(Ped object) {
    check(object.valid() && object == game.phoneObject, "read the model of something other than the replica's phone");
    return game.remoteModel;
}

namespace ENTITY { bool IS_ENTITY_DEAD(Ped) { return false; } }
namespace PLAYER { Ped PLAYER_PED_ID() { return {1}; } }
namespace PED { bool IS_PED_IN_ANY_VEHICLE(Ped p, BOOL, BOOL, BOOL) { return p.h == 2 && game.seated; } }
namespace TASK {
bool GET_IS_TASK_ACTIVE(Ped p, int task) { return task == 0 && p.h == 1 && game.handsUp; }
void TASK_HANDS_UP(Ped p, int, Ped, int, int) { check(p.h == 2, "hands up did not target the replica"); }
void UPDATE_TASK_HANDS_UP_DURATION(Ped p, int ms) { check(p.h == 2 && ms == 0, "hands up kept on the wrong ped"); }
}
namespace scripts {
struct ScenarioAsk { uint32_t seq = 0, hash = 0; Ped ped; };
ScenarioAsk lastScenarioAsk() { return {}; }
}
void logf(const char*, ...) {}
void pushNode(uint16_t id, uint8_t node, const std::vector<uint8_t>& data) {
    check(id == 1 && node == 14, "activity sent on unexpected lane");
    ++game.pushes;
    game.lastNode = data;
}

namespace gta {
// Match the native signatures at the call site. Unrelated scenario natives return zero.
template <typename R, typename... Args> R invoke(uint64_t, Args...) { return R(); }

template <> int invoke<int>(uint64_t hash, Ped ped) {
    if (hash != 0xA0567FFC02A30D36ull) return 0;
    ++game.phoneReads;
    return ped.h == 1 ? game.localState : game.remoteState;
}

template <> Ped invoke<Ped>(uint64_t hash, Ped ped, unsigned slot) {
    check(hash == 0x58EB2497FA5FEFF1ull && ped.h == 2 && slot == 0,
          "interaction lookup did not target the replica's handheld item");
    ++game.phoneReads;
    return game.phoneObject;
}

template <> void invoke<void>(uint64_t hash, Ped ped, int a, int state, float b, int c, uint64_t model, int d) {
    check(hash == 0x2EFDEBB5CEDC5AA1ull && ped.h == 2 && !a && b == 0.0f && !c && model == kExpectedModel && !d,
          "create used the wrong replica, model or argument slots");
    ++game.creates;
    game.phoneObject = Ped{100 + static_cast<int>(game.creates)};
    game.remoteState = state;
    game.remoteModel = model;
}

template <> void invoke<void>(uint64_t hash, Ped ped, int state) {
    check(hash == 0xC0E4642E65478112ull && ped.h == 2, "change did not target the replica");
    ++game.changes;
    game.remoteState = state;
}

template <> void invoke<void>(uint64_t hash, Ped ped, int a, int b) {
    check(hash == 0x90BBF18029130F9Dull && ped.h == 2 && !a && !b,
          "destroy did not target the replica or used the wrong flags");
    ++game.drops;
    game.phoneObject = {};
    game.remoteState = -1;
    game.remoteModel = 0;
}
}

#include "pedactivity.h"
}

int main() {
    using namespace pedactivity;
    Remote r;
    const auto phone = encode(Rec{ACT_PHONE, 0, 0, 1});
    game.build = 0;
    onNode(2, phone);
    step({1}, 1000);
    phoneRemote(2, r, 1000);
    check(!game.phoneReads && !game.creates && !game.changes && !game.drops && !game.pushes,
          "unverified game build accessed a phone or sent activity");
    game.build = kBuild;
    uint64_t now = 1000;
    // Send through the real activity encoder and receiver, including the zero-valued hand state.
    const auto send = [&](int state) {
        game.localState = state;
        const auto before = game.pushes;
        now += 500;
        step({1}, now);
        const auto expected = state == -1 ? Rec{} : Rec{ACT_PHONE, 0, 0, static_cast<uint8_t>(state + 1)};
        check(game.pushes == before + 1 && game.lastNode == encode(expected), "wrong local phone activity");
        onNode(2, game.lastNode);
        phoneRemote(2, r, now);
    };
    const auto pose = [&](int state) {
        send(state);
        const int expected = state == 9 ? 0 : (state == 5 || state == 14) ? -1 : state;
        check(game.remoteState == expected, "replica did not follow phone activity");
    };
    pose(0);
    check(game.creates == 1, "hand pose did not create one phone");
    step({1}, now += 500);
    check(game.pushes == 1, "unchanged pose sent again");
    auto malformed = phone;
    malformed[5] = 99;  // target is reserved, not chosen by the sender
    onNode(2, malformed);
    onNode(2, encode(Rec{ACT_PHONE, 1, 0, 10}));
    onNode(2, encode(Rec{ACT_PHONE}));  // legacy zero flag
    onNode(2, encode(Rec{ACT_PHONE, 0, 0, 255}));
    malformed = phone;
    malformed[7] = 10;
    malformed.push_back(0);
    onNode(2, malformed);
    malformed.resize(7);
    onNode(2, malformed);
    check(encode(g.want.at(2)) == phone, "malformed phone replaced valid state");

    pose(9);
    pose(13);
    pose(9);
    check(game.creates == 1 && game.changes == 2 && !game.drops, "camera switch replaced the phone");
    pose(14);
    pose(-1);
    pose(4);
    const auto previous = game.phoneObject;
    pose(-1);
    // The game can keep showing the previous item while the call switches to speaker.
    game.phoneObject = previous;
    game.remoteModel = kExpectedModel;
    game.remoteState = 5;
    send(0);
    check(!r.phoneCopy.ours && game.remoteState == 5 && game.creates == 2 && game.drops == 2,
          "reopened while the previous item was still closing");
    game.phoneObject = {};
    game.remoteModel = 0;
    game.remoteState = -1;
    phoneRemote(2, r, now += 1000);
    check(game.remoteState == 0 && game.phoneObject != previous, "speaker did not open after closing finished");
    check(game.creates == 3 && game.drops == 2, "call or speaker switch leaked a phone");

    step({1}, now);
    game.handsUp = true;
    step({1}, now + 50);
    check(game.lastNode == phone, "looked again too soon");
    step({1}, now += 100);
    check(game.lastNode == encode(Rec{ACT_HANDS_UP}), "hands up did not supersede phone immediately");
    onNode(2, game.lastNode);
    phoneRemote(2, r, now);
    check(game.remoteState == -1 && handsUpFor(2) && !scenarioFor(2) &&
          orderHandsUp({2}, true) && orderHandsUp({2}, false), "hands up did not replace phone activity");
    game.handsUp = false;
    game.localState = 99;
    step({1}, now += 100);
    check(game.lastNode == encode(Rec{}), "unknown local state became a phone after hands down");

    pose(9);
    game.seated = true;  // game seats the copy before its network vehicle node arrives
    phoneRemote(2, r, now += 10);
    check(game.remoteState == -1 && !r.phoneCopy.ours, "physical seat did not clear the phone");
    game.seated = false;
    phoneRemote(2, r, now += 1000);
    check(game.remoteState == -1, "old phone replayed after leaving the seat");

    onNode(2, phone);
    phoneRemote(2, r, now += 10);
    game.canOrder = false;
    suspendPhone(2, r, now += 10);  // drive() calls this on held/dead copies
    check(game.remoteState == 0 && r.phoneCopy.ours, "unsafe cleanup did not defer");
    game.canOrder = true;
    suspendPhone(2, r, now += 10);
    check(game.remoteState == -1 && !r.phoneCopy.ours, "deferred cleanup did not run");
    phoneRemote(2, r, now += 1000);
    check(game.remoteState == -1, "old phone replayed after the retained copy could be driven");

    onNode(2, phone);
    phoneRemote(2, r, now += 10);
    const auto drops = game.drops;
    game.remoteState = 4;  // replacement from a resource: same model, different state
    releasePhone(r, now += 10);
    check(game.drops == drops && game.remoteState == 4, "deleted a different resource's phone");
    game.remoteState = -1;
    game.remoteModel = 0;
    game.phoneObject = {};
    phoneRemote(2, r, now += 1000);
    check(game.remoteState == 0 && r.phoneCopy.ours, "new phone did not appear after release");
    game.remoteModel = 123;  // same state, different handheld item
    releasePhone(r, now += 10);
    check(game.drops == drops && game.remoteState == 0 && !r.phoneCopy.ours, "deleted a foreign model");

    game.remoteState = -1;
    game.remoteModel = 0;
    game.phoneObject = {};
    phoneRemote(2, r, now += 10);
    phoneRemote(2, r, now += 1000);  // let the replica confirm the object handle
    check(r.phoneObject.valid() && r.phoneObject == game.phoneObject, "replica never identified its own object");
    game.phoneObject = Ped{900};  // same model and same pose, different object
    releasePhone(r, now += 10);
    check(game.drops == drops && game.phoneObject.h == 900 && !r.phoneCopy.ours, "deleted a replaced phone object");

    // A new observer gets 9 as the very first pose. The replica has no
    // shoulder camera, and GTA attaches its object after the state changes.
    reset();
    game.remoteState = -1;
    game.phoneObject = {};
    pose(9);
    auto attached = game.phoneObject;
    game.phoneObject = {};
    send(13);
    check(game.remoteState == 0 && r.phoneCopy.ours, "lost ownership before attachment");
    game.phoneObject = attached;
    phoneRemote(2, r, now += 100);
    check(game.remoteState == 13 && r.phoneCopy.ours, "camera change skipped after attachment");
    pose(9);
    pose(5);
    check(game.drops == drops + 1, "late observer did not put away the phone");
    pose(-1);
    pose(0);
    attached = game.phoneObject;
    game.phoneObject = {};
    send(-1);
    check(r.phoneCopy.ours && game.drops == drops + 1, "unverified object dropped");
    game.phoneObject = attached;
    phoneRemote(2, r, now += 100);
    check(!r.phoneCopy.ours && game.drops == drops + 2, "quick close left the phone behind");
}
