// A phone is owned by the player who operates it. The copy only reproduces its
// visible state; it must never open the observer's phone or replace a ped task.
#pragma once
#include <cstdint>
namespace handheld {
constexpr int away = -1;
inline int known(int s) {
    switch (s) { case 0: case 4: case 5: case 9: case 13: case 14: return s; default: return away; }
}
inline int fromFlag(uint8_t flags) { return known(static_cast<int>(flags) - 1); }
inline bool closing(int s) { return s == 5 || s == 14; }
// State 9 controls the owner's shoulder camera. GTA reports 0 on a copy,
// even when it was created directly in 9 (entering scope with the screen up).
// Ask the game to put the phone away instead of starting a closing pose.
inline int replicaPose(uint8_t flags) {
    const int state = fromFlag(flags);
    if (closing(state)) return away;
    return state == 9 ? 0 : state;
}
enum class Action { None, Make, Change, Drop };
struct Copy {
    bool ours = false, confirmed = false, contested = false;
    int desired = away, put = away, prior = away;
    unsigned attempts = 0;
    uint64_t next = 0, attachUntil = 0;
    void desire(int want) {
        if (desired == want) return;
        desired = want;
        attempts = 0;
        next = 0;
        if (want == away) contested = false;
    }
    bool due(uint64_t now) const { return (ours || (desired != away && !contested)) && now >= next; }
    Action decide(uint64_t now, int actual, bool sameModel) {
        next = now + 1000;
        if (ours && actual != away) {
            // The caller verifies the held object and its model before allowing writes.
            if (!sameModel || (actual != put && actual != prior)) {
                ours = false; contested = desired != away;
                return Action::None;
            }
            if (actual == put) { confirmed = true; prior = away; }
        }
        if (desired == away) {
            // A just-submitted make can still read away; cancel it only if its model matches.
            if (ours && sameModel && (actual != away || !confirmed)) return Action::Drop;
            ours = false;
            return Action::None;
        }
        if (contested) return Action::None;
        // Destroy can outlast the sender's close/reopen sequence.
        if (!ours && closing(actual)) { next = now + 100; return Action::None; }
        if ((!ours && actual != away) || (ours && confirmed && actual == away)) {
            // A resource already owns a phone, or the engine removed our known one early.
            // Do not recreate until the sender reports away and starts another occurrence.
            ours = false; contested = true;
            return Action::None;
        }
        if (actual == desired) { attempts = 0; return Action::None; }
        if (actual == away && closing(desired)) return Action::None;
        if (attempts >= 4) return Action::None;
        next = now + (1000u << attempts++);
        return actual == away ? Action::Make : Action::Change;
    }
    void submitted(Action a, int actual) {
        if (a == Action::Make) { ours = true; confirmed = false; put = desired; prior = away; }
        if (a == Action::Change) { confirmed = false; put = desired; prior = actual; }
        if (a == Action::Drop) { ours = false; confirmed = false; put = prior = away; attempts = 0; }
    }
};
} // namespace handheld
