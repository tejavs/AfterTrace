#include "net/Prediction.h"

#include <cmath>

namespace at::net {

namespace {
bool closeEnough(const PlayerState& a, const PlayerState& b) {
    Vec3 d = a.pos - b.pos;
    const WeaponState& x = a.weapons;
    const WeaponState& y = b.weapons;
    auto near = [](float p, float q) { return std::fabs(p - q) < 1e-3f; };
    return dot(d, d) < 1e-6f && a.grounded == b.grounded && a.alive == b.alive && x.slot == y.slot &&
           x.ammo == y.ammo && x.loadout == y.loadout && x.shots == y.shots && near(x.reload[0], y.reload[0]) &&
           near(x.reload[1], y.reload[1]) && near(x.cooldown, y.cooldown) && near(x.swap, y.swap) &&
           near(a.abilities.scan, b.abilities.scan) && near(a.abilities.clone, b.abilities.clone) &&
           a.grenades == b.grenades;
}
}

void Predictor::reset(const PlayerState& state, uint32_t firstSeq) {
    state_ = state;
    firstSeq_ = firstSeq;
    latestSeq_ = firstSeq - 1;
    for (Entry& e : history_) e.valid = false;
}

PlayerTick Predictor::predict(const InputCmd& cmd, float dt) {
    PlayerTick t;
    if (world_) {
        markSlowed();
        t = simulatePlayer(state_, cmd.toMove(), *world_, params_, combat_, dt);
    }
    Entry& e = history_[cmd.seq % kHistory];
    e.cmd = cmd;
    e.after = state_;
    e.valid = true;
    latestSeq_ = cmd.seq;
    return t;
}

bool Predictor::reconcile(uint32_t ackSeq, const PlayerState& server, float dt) {
    if (!world_ || ackSeq < firstSeq_ || ackSeq > latestSeq_) return false;  // nothing of ours applied yet

    const Entry& acked = history_[ackSeq % kHistory];
    const bool known = acked.valid && acked.cmd.seq == ackSeq && latestSeq_ - ackSeq < kHistory;
    if (known && closeEnough(acked.after, server)) return false;

    // Mispredicted (or history too old): take the host's state and replay newer commands.
    state_ = server;
    if (known) {
        for (uint32_t seq = ackSeq + 1; seq <= latestSeq_; ++seq) {
            Entry& e = history_[seq % kHistory];
            if (!e.valid || e.cmd.seq != seq) break;
            markSlowed();
            simulatePlayer(state_, e.cmd.toMove(), *world_, params_, combat_, dt);
            e.after = state_;
        }
    }
    ++corrections_;
    return true;
}

} // namespace at::net
