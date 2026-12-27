#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include "gamehost/natives.h"
#include "gamehost/script_cells.h"

// Scripted coordinate routes, build 1794606036. Layout reference:
// https://github.com/letilav0/VISE/blob/main/docs/gps-route.md
// Only the typed point is built here. No server-provided pointers, flags or type descriptors.
namespace gps_point {
constexpr uint64_t initId = 0x899A7A8AEDA43CE7ull;
constexpr uint64_t startId = 0x4099BB3CF947ADCEull;
constexpr uint64_t stopId = 0xFD65655FBAC675BEull;
constexpr uint64_t hasId = 0xA62271C0366ECBA9ull;
constexpr uint64_t pendingId = 0x985F76BAEAD4B959ull;
inline bool supported(uint32_t build) {
    if (build != 1794606036u) return false;
    for (auto id : {initId, startId, stopId, hasId, pendingId})
        if (!vimp::gamehost::has_native({id})) return false;
    return true;
}
inline bool invoke(uint64_t id, uint64_t arg, bool* state = nullptr) {
    vimp::gamehost::detail::ScriptCells call(id);
    call.push(arg);
    auto* out = call.finish();
    if (!out || call.faulted()) return false;
    if (state) *state = (out[0] & 0xFF) != 0;
    return true;
}
inline bool busy(unsigned slot) {
    bool active = false;
    return !invoke(hasId, slot, &active) || active || !invoke(pendingId, slot, &active) || active;
}
inline const char* start(unsigned slot, float x, float y, float z, uint32_t color) {
    // The aligned vector begins eight bytes after the target's type pointer.
    struct alignas(16) Point {
        uint64_t pad;
        const uint64_t* type;
        float position[4];
        uint64_t entity[2];
    };
    static_assert(offsetof(Point, position) == 16 && offsetof(Point, entity) == 32);
    const uint64_t descriptor[] = {0, 0, 0x97EAD593B2EF6F44ull};
    Point point{0, descriptor, {x, y, z, 0}, {}};
    alignas(16) unsigned char params[64]{};
    auto* cell = params;
    const auto ref = reinterpret_cast<uintptr_t>(&cell);
    if (!invoke(initId, ref) || cell != params) return "init_failed";
    uint32_t initial = 0;
    std::memcpy(&initial, params + 0x1C, sizeof initial);
    if (initial != 0x333FC632u) return "unsupported_layout";
    auto* target = &point.type;
    std::memcpy(params + 8, &slot, sizeof slot);
    std::memcpy(params + 0x1C, &color, sizeof color);
    std::memcpy(params + 0x30, &target, sizeof target);
    // The game copies the target synchronously. Route calculation is asynchronous.
    return invoke(startId, ref) ? nullptr : "start_failed";
}
} // namespace gps_point
