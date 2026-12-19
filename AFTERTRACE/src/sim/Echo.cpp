#include "sim/Echo.h"

#include <algorithm>

namespace at {

EchoSettings EchoSettings::fromConfig(const Config& c) {
    EchoSettings s;
    s.delay = c.getFloat("echo.delay", s.delay);
    s.lifetime = c.getFloat("echo.lifetime", s.lifetime);
    s.trailDuration = c.getFloat("echo.trail_duration", s.trailDuration);
    s.maxActive = c.getInt("echo.max_active_per_player", s.maxActive);
    s.historyWindow = c.getFloat("echo.history_window", s.historyWindow);
    s.ownOpacity = c.getFloat("echo.own_echo_opacity", s.ownOpacity);
    s.moveDistance = c.getFloat("echo.move_distance", s.moveDistance);
    s.minInterval = c.getFloat("echo.min_interval", s.minInterval);
    s.idleInterval = c.getFloat("echo.idle_interval", s.idleInterval);
    return s;
}

void EchoRecorder::reset(uint8_t owner, uint32_t tick, Vec3 pos) {
    owner_ = owner;
    history_.clear();
    history_.push_back({tick, pos, true});
    lastEchoPos_ = pos;
    lastEchoTick_ = tick;
    lastMoveEchoTick_ = tick;
    inJump_ = false;
}

std::vector<Vec3> EchoRecorder::pathSince(uint32_t fromTick) const {
    std::vector<Vec3> pts;
    for (const Sample& s : history_)
        if (s.tick >= fromTick) pts.push_back(s.pos);
    if (pts.size() <= kMaxEchoPath) return pts;
    // Evenly thin the route, always keeping the first and last point.
    std::vector<Vec3> out;
    for (size_t i = 0; i < kMaxEchoPath; ++i) out.push_back(pts[i * (pts.size() - 1) / (kMaxEchoPath - 1)]);
    return out;
}

void EchoRecorder::record(uint32_t tick, const PlayerState& before, const PlayerState& after, float yaw, bool jumped,
                          const EchoSettings& s, std::vector<Echo>& out) {
    history_.push_back({tick, after.pos, after.grounded});
    const uint32_t keep = static_cast<uint32_t>(std::max(s.historyWindow, s.trailDuration) * kTickRate);
    while (!history_.empty() && tick - history_.front().tick > keep) history_.pop_front();

    auto emit = [&](EchoType type, uint32_t atTick, Vec3 pos, float echoYaw, std::vector<Vec3> path) {
        Echo e;
        e.owner = owner_;
        e.type = type;
        e.tick = atTick;
        e.pos = pos;
        e.yaw = echoYaw;
        e.path = std::move(path);
        out.push_back(std::move(e));
        lastEchoTick_ = tick;
    };

    // Jump: one echo for the whole arc, stamped with the take-off time, emitted on landing.
    if (jumped) {
        inJump_ = true;
        jumpTick_ = tick;
        apex_ = after.pos;
        jumpYaw_ = yaw;
    }
    if (inJump_) {
        if (after.pos.y > apex_.y) apex_ = after.pos;
        const bool landed = after.grounded && tick != jumpTick_;
        if (landed || tick - jumpTick_ > 2u * kTickRate) {
            emit(EchoType::Jump, jumpTick_, apex_, jumpYaw_, pathSince(jumpTick_ > 0 ? jumpTick_ - 1 : 0));
            inJump_ = false;
        }
        return;
    }

    // Movement: an afterimage every few metres, carrying the route since the previous one.
    const uint32_t minGap = static_cast<uint32_t>(s.minInterval * kTickRate);
    if (lengthXZ(after.pos - lastEchoPos_) >= s.moveDistance && tick - lastEchoTick_ >= minGap) {
        const uint32_t trailTicks = static_cast<uint32_t>(s.trailDuration * kTickRate);
        const uint32_t from = std::max(lastMoveEchoTick_, tick > trailTicks ? tick - trailTicks : 0u);
        emit(EchoType::Move, tick, after.pos, yaw, pathSince(from));
        lastEchoPos_ = after.pos;
        lastMoveEchoTick_ = tick;
        return;
    }

    // Standing still (or creeping) still leaks a faint pulse now and then.
    if (s.idleInterval > 0 && tick - lastEchoTick_ >= static_cast<uint32_t>(s.idleInterval * kTickRate)) {
        emit(EchoType::Idle, tick, after.pos, yaw, {});
        lastEchoPos_ = after.pos;
    }
    (void)before;
}

} // namespace at
