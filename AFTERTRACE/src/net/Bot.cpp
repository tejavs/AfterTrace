#include "net/Bot.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

namespace at::net {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180.0f;
constexpr size_t kThreat = 16;

float wrapAngle(float a) { return std::remainder(a, 2.0f * kPi); }
Vec3 toVec(const DirectX::XMFLOAT3& f) { return {f.x, f.y, f.z}; }
float approach(float from, float to, float maxStep) {
    const float d = wrapAngle(to - from);
    return from + std::clamp(d, -maxStep, maxStep);
}
} // namespace

const char* botSkillName(BotSkill s) {
    switch (s) {
    case BotSkill::Easy: return "Easy";
    case BotSkill::Hard: return "Hard";
    default: return "Normal";
    }
}

BotParams BotParams::fromConfig(const Config& c, BotSkill skill) {
    BotParams p;
    switch (skill) {  // built-in defaults, overridden by tuning.cfg
    case BotSkill::Easy: p = {1.0f, 10.0f, 150.0f, 0.0f, 9.0f, 3.0f, false}; break;
    case BotSkill::Hard: p = {0.3f, 3.0f, 400.0f, 0.6f, 4.0f, 5.0f, true}; break;
    default: p = {0.6f, 6.0f, 240.0f, 0.3f, 6.0f, 4.0f, true}; break;
    }
    const std::string k = std::string("bot.") + (skill == BotSkill::Easy ? "easy" : skill == BotSkill::Hard ? "hard" : "normal") + ".";
    p.reaction = std::max(0.0f, c.getFloat((k + "reaction").c_str(), p.reaction));
    p.aimErrorDeg = std::max(0.0f, c.getFloat((k + "aim_error_deg").c_str(), p.aimErrorDeg));
    p.turnRateDeg = std::max(10.0f, c.getFloat((k + "turn_rate_deg").c_str(), p.turnRateDeg));
    p.lead = std::clamp(c.getFloat((k + "lead").c_str(), p.lead), 0.0f, 1.5f);
    p.fireConeDeg = std::clamp(c.getFloat((k + "fire_cone_deg").c_str(), p.fireConeDeg), 0.5f, 45.0f);
    p.memory = std::max(0.5f, c.getFloat((k + "memory").c_str(), p.memory));
    p.useScan = c.getInt((k + "use_scan").c_str(), p.useScan ? 1 : 0) != 0;
    return p;
}

float BotBrain::rand01() {
    rng_ = rng_ * 1664525u + 1013904223u;
    return static_cast<float>(rng_ >> 8) / 16777216.0f;
}

void BotBrain::reset(uint8_t id, uint32_t seed, const BotParams& params) {
    *this = BotBrain{};
    id_ = id;
    rng_ = seed * 2654435761u + 97u * id + 1u;
    p_ = params;
}

void BotBrain::onSpawn(Vec3 pos, float yaw, uint32_t tick) {
    yaw_ = yaw;
    pitch_ = 0;
    hasGoal_ = false;
    stuck_ = 0;
    detourUntil_ = 0;
    lastCheckPos_ = pos;
    lastCheckTick_ = tick;
    clues_[kThreat].valid = false;
}

void BotBrain::seeEcho(const Echo& e, uint32_t tick) {
    if (e.owner == id_ || e.owner >= 16) return;
    Clue& c = clues_[e.owner];
    if (e.type == EchoType::Damage && e.detail == 1) {  // that player went down: forget them
        c.valid = false;
        return;
    }
    c.valid = true;
    c.pos = e.pos;
    c.seen = tick;
    c.dir = {};
    if ((e.type == EchoType::Move || e.type == EchoType::Jump) && !e.path.empty()) {
        const Vec3 d = e.pos - e.path.front();
        if (lengthXZ(d) > 0.5f) c.dir = normalize(Vec3{d.x, 0, d.z});
    }
}

void BotBrain::onDamaged(Vec3 roughSource, uint32_t tick) {
    Clue& c = clues_[kThreat];
    c.valid = true;
    c.pos = roughSource;
    c.dir = {};
    c.seen = tick;
}

const BotBrain::Clue* BotBrain::pickTarget(const BotView& v) const {
    const uint32_t memory = static_cast<uint32_t>(p_.memory * kTickRate);
    const uint32_t reaction = static_cast<uint32_t>(p_.reaction * kTickRate);
    const Clue* best = nullptr;
    float bestScore = 1e9f;
    for (const Clue& c : clues_) {
        if (!c.valid || v.tick < c.seen + reaction || v.tick > c.seen + memory) continue;
        // fresher and closer is better
        const float score = static_cast<float>(v.tick - c.seen) / kTickRate * 6.0f + length(c.pos - v.self->pos);
        if (score < bestScore) {
            bestScore = score;
            best = &c;
        }
    }
    return best;
}

Vec3 BotBrain::guess(const Clue& c, const BotView& v) const {
    if (lengthXZ(c.dir) < 0.1f || p_.lead <= 0) return c.pos;
    const float age = v.echoDelay + static_cast<float>(v.tick - c.seen) / kTickRate;
    const float dist = std::min(v.move->walkSpeed * 0.6f * age * p_.lead, 12.0f);
    const Vec3 ahead = c.pos + c.dir * dist;
    const Vec3 up{0, 1.0f, 0};
    return v.world->segmentBlocked(c.pos + up, ahead + up) ? c.pos : ahead;
}

bool BotBrain::groundAhead(const BotView& v, Vec3 dir, bool jumping) const {
    // Solid ground (at most a 4 m drop) a little ahead and a stride further, where momentum would carry it;
    // for a jump, all the way to where it would land.
    static const float kWalk[] = {0.7f, 1.6f}, kJump[] = {0.7f, 1.6f, 2.6f, 3.6f, 4.6f, 5.6f};
    const float* begin = jumping ? std::begin(kJump) : std::begin(kWalk);
    const float* end = jumping ? std::end(kJump) : std::end(kWalk);
    for (const float* it = begin; it != end; ++it) {
        const float d = *it;
        const Vec3 probe = v.self->pos + dir * d + Vec3{0, 0.4f, 0};
        if (!v.world->segmentBlocked(probe, probe - Vec3{0, 4.4f, 0})) return false;
    }
    return true;
}

void BotBrain::pickRoamGoal(const BotView& v) {
    std::vector<Vec3> points;
    for (const SpawnPoint& s : v.map->spawns) points.push_back(toVec(s.pos));
    for (const auto& p : v.map->pickups) points.push_back(toVec(p));
    hasGoal_ = false;
    if (points.empty()) return;
    // Prefer a point it can see from here (walking straight there is likely to work).
    const Vec3 chest{0, 1.0f, 0};
    std::vector<Vec3> visible;
    for (const Vec3& p : points)
        if (length(p - v.self->pos) > 4.0f && !v.world->segmentBlocked(v.self->pos + chest, p + chest)) visible.push_back(p);
    const std::vector<Vec3>& from = visible.empty() ? points : visible;
    goal_ = from[std::min(from.size() - 1, static_cast<size_t>(rand01() * static_cast<float>(from.size())))];
    hasGoal_ = true;
    goalUntil_ = v.tick + static_cast<uint32_t>(randRange(8.0f, 14.0f) * kTickRate);
}

InputCmd BotBrain::patrolStep(const BotView& v, InputCmd cmd) {
    Vec3 d = patrol_[patrolLeg_] - v.self->pos;
    if (lengthXZ(d) < 0.5f) {
        patrolLeg_ ^= 1;
        d = patrol_[patrolLeg_] - v.self->pos;
    }
    yaw_ = std::atan2(d.x, d.z);
    cmd.yaw = yaw_;
    // Keys are on or off, so a slow walk is made of short steps.
    cmd.forward = static_cast<float>(v.tick % 10) < BotParams::kTrainingPace * 10.0f ? 1 : 0;
    return cmd;
}

InputCmd BotBrain::think(const BotView& v) {
    InputCmd cmd;
    cmd.seq = ++seq_;
    const PlayerState& self = *v.self;
    const float dt = 1.0f / kTickRate;
    if (!self.alive) {
        cmd.yaw = yaw_;
        cmd.pitch = pitch_;
        return cmd;
    }

    if (p_.training) return patrolStep(v, cmd);

    const Clue* target = pickTarget(v);
    const Vec3 eye = self.pos + Vec3{0, v.move->eyeHeight, 0};
    Vec3 aimPoint;
    float dist = 0;
    if (target) {
        aimPoint = guess(*target, v) + Vec3{0, 1.2f, 0};
        dist = length(aimPoint - eye);
    }

    // ---- aim
    float wantYaw = yaw_, wantPitch = 0;
    if (target) {
        if (v.tick >= wobbleUntil_) {
            wobbleYaw_ = randRange(-1.0f, 1.0f) * p_.aimErrorDeg * kDeg;
            wobblePitch_ = randRange(-0.6f, 0.6f) * p_.aimErrorDeg * kDeg;
            wobbleUntil_ = v.tick + static_cast<uint32_t>(randRange(0.3f, 0.7f) * kTickRate);
        }
        const Vec3 d = aimPoint - eye;
        wantYaw = std::atan2(d.x, d.z) + wobbleYaw_;
        wantPitch = std::atan2(d.y, std::max(0.01f, lengthXZ(d))) + wobblePitch_;
    } else if (hasGoal_) {
        const Vec3 d = goal_ - self.pos;
        if (lengthXZ(d) > 0.5f) wantYaw = std::atan2(d.x, d.z);
    }
    if (v.tick < detourUntil_) wantYaw = target ? wantYaw : detourYaw_;
    const float step = p_.turnRateDeg * kDeg * dt;
    yaw_ = wrapAngle(approach(yaw_, wantYaw, step));
    pitch_ = std::clamp(approach(pitch_, wantPitch, step), -1.4f, 1.4f);
    cmd.yaw = yaw_;
    cmd.pitch = pitch_;

    // ---- weapon: the one that suits the distance
    const auto& w = self.weapons;
    int slot = w.slot;
    if (target) {
        auto suit = [&](int weapon) {
            const WeaponDef& def = v.combat->weapons[static_cast<size_t>(weapon)];
            if (dist > def.range * 0.9f) return -100.0f;
            return -std::fabs(dist - std::min(def.falloffStart, def.range * 0.5f));
        };
        const bool emptyNow = w.ammo[w.slot] == 0 || w.reload[w.slot] > 0;
        const int other = w.slot ^ 1;
        const bool otherReady = w.ammo[other] > 0 && w.reload[other] <= 0;
        if ((emptyNow && otherReady) || (otherReady && suit(w.loadout[other]) > suit(w.loadout[w.slot]) + 6.0f)) slot = other;
    }
    if (slot == 1) cmd.buttons |= kButtonSlot2;

    // ---- fire
    if (target) {
        const float yawErr = std::fabs(wrapAngle(wantYaw - wobbleYaw_ - yaw_));
        const float pitchErr = std::fabs(wantPitch - wobblePitch_ - pitch_);
        const float range = v.combat->weapons[static_cast<size_t>(w.weapon())].range;
        const bool clear = !v.world->segmentBlocked(eye, aimPoint);
        const float cone = (p_.fireConeDeg + p_.aimErrorDeg) * kDeg;
        if (clear && dist < range * 0.9f && yawErr < cone && pitchErr < cone && slot == w.slot) {
            cmd.buttons |= kButtonFire;
            if (w.cooldown <= 0 && w.swap <= 0 && w.reload[w.slot] <= 0 && w.ammo[w.slot] > 0) ++shots_;
        }
    } else if (p_.useScan && self.abilities.scan <= 0 && rand01() < 0.01f) {
        cmd.buttons |= kButtonScan;  // nothing to go on: look for someone
    }

    // ---- move
    Vec3 moveDir{};
    if (target) {
        const Vec3 to = aimPoint - eye;
        const float flat = lengthXZ(to);
        const Vec3 toward = flat > 0.1f ? Vec3{to.x / flat, 0, to.z / flat} : Vec3{};
        const Vec3 side = Vec3{toward.z, 0, -toward.x} * static_cast<float>(strafe_);
        if (v.tick >= strafeUntil_) {
            strafe_ = rand01() < 0.5f ? -1 : 1;
            strafeUntil_ = v.tick + static_cast<uint32_t>(randRange(0.6f, 1.6f) * kTickRate);
        }
        const float range = v.combat->weapons[static_cast<size_t>(w.weapon())].range;
        const float want = std::min(14.0f, range * 0.5f);
        if (flat > want + 3.0f) moveDir = toward + side * 0.4f;
        else if (flat < want * 0.4f) moveDir = side - toward * 0.5f;
        else moveDir = side;
        hasGoal_ = false;
    } else {
        if (!hasGoal_ || v.tick > goalUntil_ || lengthXZ(goal_ - self.pos) < 1.5f) pickRoamGoal(v);
        if (hasGoal_) {
            const Vec3 d = goal_ - self.pos;
            moveDir = lengthXZ(d) > 0.1f ? Vec3{d.x, 0, d.z} : Vec3{};
        }
        if (v.tick < detourUntil_) moveDir = forwardXZ(detourYaw_);
    }
    if (lengthXZ(moveDir) > 0.01f) {
        moveDir = normalize(moveDir);
        const float f = dot(moveDir, forwardXZ(yaw_));
        const float r = dot(moveDir, rightXZ(yaw_));
        cmd.forward = static_cast<int8_t>(f > 0.38f ? 1 : f < -0.38f ? -1 : 0);
        cmd.right = static_cast<int8_t>(r > 0.38f ? 1 : r < -0.38f ? -1 : 0);
    }
    // Never walk (or drift) off a long drop: check where the keys and the current momentum lead.
    {
        const Vec3 keys = forwardXZ(yaw_) * static_cast<float>(cmd.forward) + rightXZ(yaw_) * static_cast<float>(cmd.right);
        const Vec3 vel{self.vel.x, 0, self.vel.z};
        bool danger = false;
        if (lengthXZ(keys) > 0.01f && !groundAhead(v, normalize(keys))) danger = true;
        if (self.grounded && lengthXZ(vel) > 1.0f && !groundAhead(v, normalize(vel))) danger = true;
        if (danger) {
            // back away from the edge, against the momentum, and look for somewhere else to go
            const Vec3 away = lengthXZ(vel) > 0.5f ? normalize(vel) * -1.0f : normalize(keys) * -1.0f;
            const float f = dot(away, forwardXZ(yaw_)), r = dot(away, rightXZ(yaw_));
            cmd.forward = static_cast<int8_t>(f > 0.38f ? 1 : f < -0.38f ? -1 : 0);
            cmd.right = static_cast<int8_t>(r > 0.38f ? 1 : r < -0.38f ? -1 : 0);
            hasGoal_ = false;
            strafe_ = -strafe_;
            edgeUntil_ = v.tick + kTickRate / 3;
        }
    }

    // ---- stuck: jump, then try a detour
    if (v.tick >= lastCheckTick_ + kTickRate / 2) {
        const bool wantsToMove = cmd.forward != 0 || cmd.right != 0;
        if (wantsToMove && lengthXZ(self.pos - lastCheckPos_) < 0.6f) ++stuck_;
        else if (stuck_ > 0) --stuck_;
        lastCheckPos_ = self.pos;
        lastCheckTick_ = v.tick;
        const Vec3 keys = forwardXZ(yaw_) * static_cast<float>(cmd.forward) + rightXZ(yaw_) * static_cast<float>(cmd.right);
        if (stuck_ >= 1 && self.grounded && v.tick >= edgeUntil_ && lengthXZ(keys) > 0.01f &&
            groundAhead(v, normalize(keys), true))
            cmd.buttons |= kButtonJump;
        if (stuck_ >= 3) {
            detourYaw_ = wrapAngle(yaw_ + (rand01() < 0.5f ? 1.0f : -1.0f) * randRange(1.2f, 2.4f));
            detourUntil_ = v.tick + static_cast<uint32_t>(randRange(0.8f, 1.6f) * kTickRate);
            hasGoal_ = false;
            stuck_ = 0;
        }
    }
    return cmd;
}

} // namespace at::net
