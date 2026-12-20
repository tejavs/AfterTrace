#include "game/EchoView.h"

#include <algorithm>
#include <cmath>

using DirectX::XMFLOAT3;
using DirectX::XMFLOAT4;

namespace at {

XMFLOAT3 playerColor(uint8_t id) {
    static const XMFLOAT3 kColors[8] = {
        {0.20f, 0.90f, 1.00f},  // cyan
        {1.00f, 0.25f, 0.85f},  // magenta
        {1.00f, 0.55f, 0.10f},  // orange
        {0.45f, 1.00f, 0.20f},  // lime
        {1.00f, 0.90f, 0.20f},  // yellow
        {0.60f, 0.40f, 1.00f},  // violet
        {1.00f, 0.20f, 0.25f},  // red
        {0.85f, 0.90f, 1.00f},  // white
    };
    return kColors[id % 8];
}

namespace fx {

namespace {
XMFLOAT3 f3(Vec3 v) { return {v.x, v.y, v.z}; }
FxVertex vtx(Vec3 p, Vec3 n, XMFLOAT4 c, float pattern, float across = 0, float along = 0) {
    return {f3(p), f3(n), c, {pattern, across, along, 0}};
}
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
}

void addBox(std::vector<FxVertex>& out, Vec3 center, Vec3 size, float yaw, XMFLOAT4 color, float pattern) {
    const Vec3 right = rightXZ(yaw) * (size.x * 0.5f);
    const Vec3 up{0, size.y * 0.5f, 0};
    const Vec3 fwd = forwardXZ(yaw) * (size.z * 0.5f);
    const Vec3 axes[3] = {right, up, fwd};
    for (int a = 0; a < 3; ++a) {
        for (int sign = -1; sign <= 1; sign += 2) {
            const Vec3 n = normalize(axes[a] * static_cast<float>(sign));
            const Vec3 fc = center + axes[a] * static_cast<float>(sign);
            const Vec3 u = axes[(a + 1) % 3], v = axes[(a + 2) % 3];
            const Vec3 c0 = fc - u - v, c1 = fc + u - v, c2 = fc + u + v, c3 = fc - u + v;
            for (Vec3 p : {c0, c1, c2, c0, c2, c3}) out.push_back(vtx(p, n, color, pattern));
        }
    }
}

void addBody(std::vector<FxVertex>& out, Vec3 feet, float yaw, XMFLOAT4 color, float pattern) {
    // Chunky silhouette: legs, torso, head and a visor that shows which way the player faced.
    auto part = [&](float right, float up, float fwd, Vec3 size, float alphaScale) {
        Vec3 c = feet + rightXZ(yaw) * right + Vec3{0, up, 0} + forwardXZ(yaw) * fwd;
        XMFLOAT4 col = color;
        col.w *= alphaScale;
        addBox(out, c, size, yaw, col, pattern);
    };
    part(0, 0.45f, 0, {0.50f, 0.90f, 0.30f}, 0.8f);
    part(0, 1.15f, 0, {0.66f, 0.60f, 0.38f}, 1.0f);
    part(0, 1.60f, 0.02f, {0.34f, 0.32f, 0.34f}, 1.0f);
    part(0, 1.62f, 0.21f, {0.26f, 0.09f, 0.08f}, 1.8f);
}

void addGroundRibbon(std::vector<FxVertex>& out, const std::vector<Vec3>& path, float width, XMFLOAT3 rgb,
                     float alphaOld, float alphaNew, float pattern) {
    if (path.size() < 2) return;
    const Vec3 up{0, 1, 0};
    float along = 0;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        Vec3 a = path[i] + Vec3{0, 0.04f, 0}, b = path[i + 1] + Vec3{0, 0.04f, 0};
        Vec3 d = b - a;
        float len = lengthXZ(d);
        if (len < 1e-3f) continue;
        Vec3 side = Vec3{d.z, 0, -d.x} * (width * 0.5f / len);
        float ta = static_cast<float>(i) / static_cast<float>(path.size() - 1);
        float tb = static_cast<float>(i + 1) / static_cast<float>(path.size() - 1);
        XMFLOAT4 ca{rgb.x, rgb.y, rgb.z, alphaOld + (alphaNew - alphaOld) * ta};
        XMFLOAT4 cb{rgb.x, rgb.y, rgb.z, alphaOld + (alphaNew - alphaOld) * tb};
        FxVertex v0 = vtx(a - side, up, ca, pattern, 0, along), v1 = vtx(a + side, up, ca, pattern, 1, along);
        FxVertex v2 = vtx(b + side, up, cb, pattern, 1, along + len), v3 = vtx(b - side, up, cb, pattern, 0, along + len);
        out.insert(out.end(), {v0, v1, v2, v0, v2, v3});
        along += len;
    }
}

void addFacingRibbon(std::vector<FxVertex>& out, const std::vector<Vec3>& path, float width, Vec3 eye, XMFLOAT3 rgb,
                     float alpha, float pattern) {
    if (path.size() < 2) return;
    float along = 0;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        Vec3 a = path[i], b = path[i + 1];
        Vec3 d = b - a;
        float len = length(d);
        if (len < 1e-3f) continue;
        Vec3 toEye = normalize(eye - (a + b) * 0.5f);
        Vec3 side = normalize(cross(d, toEye)) * (width * 0.5f);
        XMFLOAT4 c{rgb.x, rgb.y, rgb.z, alpha};
        FxVertex v0 = vtx(a - side, toEye, c, pattern, 0, along), v1 = vtx(a + side, toEye, c, pattern, 1, along);
        FxVertex v2 = vtx(b + side, toEye, c, pattern, 1, along + len), v3 = vtx(b - side, toEye, c, pattern, 0, along + len);
        out.insert(out.end(), {v0, v1, v2, v0, v2, v3});
        along += len;
    }
}

void addRing(std::vector<FxVertex>& out, Vec3 center, float radius, float width, XMFLOAT4 color) {
    const int segments = 32;
    const Vec3 up{0, 1, 0};
    const Vec3 c = center + Vec3{0, 0.05f, 0};
    for (int i = 0; i < segments; ++i) {
        float a0 = 6.2831853f * i / segments, a1 = 6.2831853f * (i + 1) / segments;
        Vec3 d0{std::cos(a0), 0, std::sin(a0)}, d1{std::cos(a1), 0, std::sin(a1)};
        float ri = radius - width * 0.5f, ro = radius + width * 0.5f;
        FxVertex v0 = vtx(c + d0 * ri, up, color, 5, 0), v1 = vtx(c + d0 * ro, up, color, 5, 1);
        FxVertex v2 = vtx(c + d1 * ro, up, color, 5, 1), v3 = vtx(c + d1 * ri, up, color, 5, 0);
        out.insert(out.end(), {v0, v1, v2, v0, v2, v3});
    }
}

void addDome(std::vector<FxVertex>& out, Vec3 center, float radius, XMFLOAT4 color) {
    const int lon = 40, lat = 20;
    auto point = [&](int i, int j, Vec3& n) {
        const float a = 6.2831853f * i / lon, b = 3.14159265f * j / lat - 1.5707963f;
        n = {std::cos(b) * std::cos(a), std::sin(b), std::cos(b) * std::sin(a)};
        return center + n * radius;
    };
    for (int j = 0; j < lat; ++j)
        for (int i = 0; i < lon; ++i) {
            Vec3 n00, n10, n11, n01;
            const Vec3 p00 = point(i, j, n00), p10 = point(i + 1, j, n10), p11 = point(i + 1, j + 1, n11),
                       p01 = point(i, j + 1, n01);
            const float u0 = static_cast<float>(i) / lon, u1 = static_cast<float>(i + 1) / lon;
            const float v0 = radius * 3.14159265f * j / lat, v1 = radius * 3.14159265f * (j + 1) / lat;
            const FxVertex a = vtx(p00, n00, color, 7, u0, v0), b = vtx(p10, n10, color, 7, u1, v0),
                           c = vtx(p11, n11, color, 7, u1, v1), d = vtx(p01, n01, color, 7, u0, v1);
            out.insert(out.end(), {a, b, c, a, c, d});
        }
}

} // namespace fx

void EchoView::add(Echo e) {
    for (const Echo& existing : echoes_)
        if (existing.id == e.id) return;
    archive_.push_back(e);
    // Keep about 15 s of history for the killer replay.
    const uint32_t newest = e.dueTick;
    archive_.erase(std::remove_if(archive_.begin(), archive_.end(),
                                  [&](const Echo& a) { return a.dueTick + 15u * kTickRate < newest; }),
                   archive_.end());
    echoes_.push_back(std::move(e));
}

void EchoView::addScan(Vec3 origin, float nowTick, float radius, float duration, std::vector<Echo> echoes) {
    scanOrigin_ = origin;
    scanTick_ = nowTick;
    scanRadius_ = radius;
    scanDuration_ = duration;
    scanned_ = std::move(echoes);
}

std::vector<Echo> EchoView::shownBetween(uint8_t owner, float fromTick, float toTick) const {
    std::vector<Echo> out;
    for (const Echo& e : archive_)
        if (e.owner == owner && static_cast<float>(e.dueTick) >= fromTick && static_cast<float>(e.dueTick) <= toTick)
            out.push_back(e);
    std::sort(out.begin(), out.end(), [](const Echo& a, const Echo& b) { return a.dueTick < b.dueTick; });
    return out;
}

void EchoView::build(std::vector<FxVertex>& out, std::vector<EchoFigure>* figures, const Camera& cam,
                     const CollisionWorld& world, uint8_t localId, float nowTick, std::vector<FxVertex>* xray) {
    visible_ = hidden_ = 0;
    const bool scanning = scanActive(nowTick);
    const float scanAge = (nowTick - scanTick_) / std::max(1.0f, scanDuration_ * kTickRate);  // 0..1 while scanning
    const float lifeTicks = std::max(1.0f, settings_.lifetime * kTickRate);

    echoes_.erase(std::remove_if(echoes_.begin(), echoes_.end(),
                                 [&](const Echo& e) { return nowTick > static_cast<float>(e.dueTick) + lifeTicks; }),
                  echoes_.end());

    // Newest first, so the per-player cap keeps the most recent clues.
    std::vector<const Echo*> order;
    for (const Echo& e : echoes_)
        if (nowTick >= static_cast<float>(e.dueTick)) order.push_back(&e);
    std::sort(order.begin(), order.end(), [](const Echo* a, const Echo* b) { return a->dueTick > b->dueTick; });

    int shownPerOwner[256] = {};
    const Vec3 eye{cam.pos.x, cam.pos.y, cam.pos.z};
    for (const Echo* e : order) {
        // Your own echoes are hidden (opacity 0 by default): seeing yourself replayed was confusing.
        if (e->owner == localId && settings_.ownOpacity <= 0.0f) continue;
        if (shownPerOwner[e->owner] >= settings_.maxActive) continue;

        // Line of sight to any key point of the echo.
        Vec3 probes[4] = {e->pos + Vec3{0, 0.9f, 0}, e->pos + Vec3{0, 1.6f, 0}, e->pos + Vec3{0, 0.3f, 0},
                          e->path.empty() ? e->pos + Vec3{0, 0.3f, 0} : e->path[e->path.size() / 2] + Vec3{0, 0.3f, 0}};
        if (e->type == EchoType::Shot && e->path.size() >= 2) probes[3] = (e->path[0] + e->path[1]) * 0.5f;  // the tracer
        bool seen = false;
        for (const Vec3& p : probes) seen = seen || !world.segmentBlocked(eye, p);
        // Your Pulse Scan also lifts the wall rule for echoes inside its radius while it lasts.
        if (!seen && scanning && length(e->pos - scanOrigin_) <= scanRadius_) seen = true;
        ++shownPerOwner[e->owner];
        if (!seen) {
            ++hidden_;
            continue;
        }
        ++visible_;
        if (e->owner != localId && std::find(seenIds_.begin(), seenIds_.end(), e->id) == seenIds_.end()) {
            seenIds_.push_back(e->id);
            if (seenIds_.size() > 256) seenIds_.erase(seenIds_.begin(), seenIds_.begin() + 128);
            appeared_.push_back(*e);
        }

        const float age = (nowTick - static_cast<float>(e->dueTick)) / lifeTicks;  // 0..1
        const float fadeIn = std::clamp((nowTick - static_cast<float>(e->dueTick)) / 6.0f, 0.0f, 1.0f);
        const bool own = e->owner == localId;
        const float base = (own ? settings_.ownOpacity : 0.9f) * fadeIn * (1.0f - age);
        // Phantom Clone echoes (detail 1 on movement echoes) carry the tell: pattern 6, scanlines drifting
        // up instead of down, with a faint shimmer.
        const bool fake = e->detail == 1 && (e->type == EchoType::Move || e->type == EchoType::Jump ||
                                             e->type == EchoType::Idle);
        const float bodyPattern = fake ? 6.0f : own ? 4.0f : 1.0f;
        const XMFLOAT3 rgb = playerColor(e->owner);
        const XMFLOAT4 col{rgb.x, rgb.y, rgb.z, base};

        // The body: a hologram character in a pose matching the action, slowly replaying it.
        // Standing inside an echo (usually your own, e.g. where you were just hit): skip the body.
        const bool inside = lengthXZ(e->pos - eye) < 0.9f && eye.y > e->pos.y - 0.2f && eye.y < e->pos.y + 2.2f;
        auto body = [&](CharAnim anim, float yaw, float phase, int weapon = -1) {
            if (inside) return;
            if (figures) {
                EchoFigure f;
                f.pos = e->pos;
                f.yaw = yaw;
                f.anim = anim;
                f.animTime = phase + age * settings_.lifetime * 0.45f;
                f.color = col;
                f.pattern = bodyPattern;
                f.player = e->owner;
                f.weapon = weapon;
                figures->push_back(f);
            } else {
                fx::addBody(out, e->pos, yaw, col, bodyPattern);
            }
        };
        // Variety: each echo starts its loop at a different point.
        const float phase = static_cast<float>(e->id % 7) * 0.13f;

        switch (e->type) {
        case EchoType::Move: {
            std::vector<Vec3> route = e->path;
            route.push_back(e->pos);
            fx::addGroundRibbon(out, route, 0.32f, rgb, base * 0.1f, base * 0.9f, 2.0f);
            // Face the way they were running (the view direction may differ when strafing).
            float yaw = e->yaw;
            for (size_t k = route.size(); k-- > 0;) {
                Vec3 d = route.back() - route[k];
                if (lengthXZ(d) > 0.4f) {
                    yaw = std::atan2(d.x, d.z);
                    break;
                }
            }
            body(CharAnim::Jog, yaw, phase);
            break;
        }
        case EchoType::Jump:
            fx::addFacingRibbon(out, e->path, 0.2f, eye, rgb, base * 0.9f, 3.0f);
            body(CharAnim::JumpLoop, e->yaw, phase);
            break;
        case EchoType::Idle: {
            float r = 0.35f + 1.1f * age;
            fx::addRing(out, e->pos, r, 0.10f, col);
            fx::addRing(out, e->pos, r * 0.55f, 0.06f, XMFLOAT4{rgb.x, rgb.y, rgb.z, base * 0.6f});
            break;
        }
        case EchoType::Shot: {
            // Who fired, from where, and which way: an aiming figure and fading tracer lines from the
            // muzzle to where each shot stopped. No live information: this is 2 s old.
            if (e->path.size() >= 2) {
                const float width = e->detail == 2 ? 0.09f : e->detail == 1 ? 0.035f : 0.05f;
                for (size_t k = 1; k < e->path.size(); ++k) {
                    std::vector<Vec3> line{e->path[0], e->path[k]};
                    fx::addFacingRibbon(out, line, width, eye, rgb, base * (1.0f - 0.6f * age), 3.0f);
                    fx::addBox(out, e->path[k], {0.08f, 0.08f, 0.08f}, 0, col, 5.0f);
                }
            }
            body(CharAnim::PistolShoot, e->yaw, age * 0.3f, e->detail < kWeaponCount ? e->detail : -1);
            break;
        }
        case EchoType::Damage: {
            // Where someone got hit: a recoiling (or falling) figure and a sharp double burst ring.
            const float r = 0.3f + (e->detail ? 1.8f : 1.0f) * std::sqrt(age);
            fx::addRing(out, e->pos + Vec3{0, 1.0f, 0}, r, 0.07f, col);
            fx::addRing(out, e->pos + Vec3{0, 0.4f, 0}, r * 0.8f, 0.05f, XMFLOAT4{rgb.x, rgb.y, rgb.z, base * 0.7f});
            body(e->detail ? CharAnim::Death : CharAnim::HitChest, e->yaw, age * 0.6f);
            break;
        }
        case EchoType::Ability: {
            // Someone used Pulse Scan here: three quick concentric rings, no body.
            for (int k = 0; k < 3; ++k) {
                const float r = 0.6f + 2.4f * std::fmod(age + k * 0.33f, 1.0f);
                fx::addRing(out, e->pos, r, 0.08f, XMFLOAT4{rgb.x, rgb.y, rgb.z, base * (1.0f - std::fmod(age + k * 0.33f, 1.0f))});
            }
            break;
        }
        default:
            body(CharAnim::Idle, e->yaw, phase);
            break;
        }
    }

    // Pulse Scan: the expanding wave and what it found, through walls.
    if (!scanning) return;
    std::vector<FxVertex>& xo = xray ? *xray : out;
    const XMFLOAT3 scanRgb{0.45f, 0.9f, 1.0f};
    if (scanAge < 0.45f) {
        const float t = scanAge / 0.45f;
        fx::addRing(xo, scanOrigin_, scanRadius_ * t, 0.35f, XMFLOAT4{scanRgb.x, scanRgb.y, scanRgb.z, 0.8f * (1.0f - t)});
    }
    const float fade = std::clamp((1.0f - scanAge) * 2.5f, 0.0f, 1.0f) * std::clamp(scanAge * 8.0f, 0.0f, 1.0f);
    for (const Echo& e : scanned_) {
        if (e.owner == localId && settings_.ownOpacity <= 0.0f) continue;
        const XMFLOAT3 rgb = playerColor(e.owner);
        const float a = 0.75f * fade;
        std::vector<Vec3> route = e.path;
        route.push_back(e.pos);
        if (e.type == EchoType::Move) fx::addGroundRibbon(xo, route, 0.25f, rgb, a * 0.15f, a * 0.8f, 2.0f);
        // A thin beam marks each spot so it reads as "someone was here", not a live outline.
        fx::addBox(xo, e.pos + Vec3{0, 1.6f, 0}, {0.05f, 3.2f, 0.05f}, 0, XMFLOAT4{rgb.x, rgb.y, rgb.z, a * 0.5f}, 5.0f);
        const bool fake = e.detail == 1 && e.type == EchoType::Move;
        const CharAnim anim = e.type == EchoType::Shot ? CharAnim::PistolShoot
                              : e.type == EchoType::Damage ? CharAnim::HitChest
                              : e.type == EchoType::Jump ? CharAnim::JumpLoop : CharAnim::Jog;
        if (figures) {
            EchoFigure f;
            f.pos = e.pos;
            f.yaw = e.yaw;
            f.anim = anim;
            f.animTime = 0.2f;
            f.color = {rgb.x, rgb.y, rgb.z, a * 0.7f};
            f.pattern = fake ? 6.0f : 1.0f;
            f.player = e.owner;
            f.weapon = e.type == EchoType::Shot && e.detail < kWeaponCount ? e.detail : -1;
            f.throughWalls = true;
            figures->push_back(f);
        } else {
            fx::addBody(xo, e.pos, e.yaw, XMFLOAT4{rgb.x, rgb.y, rgb.z, a * 0.7f}, fake ? 6.0f : 1.0f);
        }
    }
}

} // namespace at
