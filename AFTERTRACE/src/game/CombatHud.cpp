#include "game/CombatHud.h"

#include "core/Build.h"

#include "game/EchoView.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace at {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kIndicatorSeconds = 1.6f;
constexpr float kFeedSeconds = 6.0f;
constexpr float kTracerSeconds = 0.09f;
constexpr float kPopupSeconds = 0.9f;
constexpr float kKillBannerSeconds = 1.4f;

ImU32 rgba(float r, float g, float b, float a) {
    auto c = [](float v) { return static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return IM_COL32(c(r), c(g), c(b), c(a));
}

void shadowText(ImDrawList* dl, float size, ImVec2 p, ImU32 col, const char* text) {
    ImFont* f = ImGui::GetFont();
    dl->AddText(f, size, ImVec2(p.x + 1.5f, p.y + 1.5f), IM_COL32(0, 0, 0, 170), text);
    dl->AddText(f, size, p, col, text);
}
ImVec2 textSize(float size, const char* text) {
    return ImGui::GetFont()->CalcTextSizeA(size, 10000.0f, 0.0f, text);
}

} // namespace

void CombatHud::reset(const CombatParams& combat, uint8_t localId) {
    combat_ = combat;
    localId_ = localId;
    health_ = static_cast<int>(combat.health);
    spawnProtected_ = true;
    alive_ = true;
    respawnIn_ = 0;
    lastKiller_ = -1;
    hitMarker_ = damageFlash_ = kick_ = flash_ = killBanner_ = 0;
    hitAge_ = 10;
    hitFlags_ = 0;
    popups_.clear();
    bobPhase_ = bobAmount_ = 0;
    indicators_.clear();
    tracers_.clear();
    feed_.clear();
    scores_.clear();
}

void CombatHud::setStatus(uint8_t health, bool spawnProtected, uint16_t respawnTicks, bool alive) {
    if (alive && !alive_) indicators_.clear();  // fresh life, old hits no longer matter
    health_ = health;
    spawnProtected_ = spawnProtected;
    alive_ = alive;
    respawnIn_ = static_cast<float>(respawnTicks) / kTickRate;
}

void CombatHud::onDamage(const net::DamageInfo& d) {
    indicators_.push_back({d.fromYaw, 0.0f, std::clamp(d.amount / 40.0f, 0.35f, 1.0f)});
    if (indicators_.size() > 8) indicators_.erase(indicators_.begin());
    damageFlash_ = std::min(1.0f, damageFlash_ + d.amount / 60.0f);
    health_ = d.health;
    if (d.fatal) {
        alive_ = false;
        lastKiller_ = d.attacker;
    }
}

void CombatHud::onHitConfirm(const net::HitConfirm& h) {
    const uint8_t flags = h.flags;
    hitMarker_ = (flags & 2) ? 0.55f : (flags & 8) && !(flags & 1) ? 0.8f : 0.3f;
    hitFlags_ = flags;
    hitAge_ = 0;
    if (flags & 2) killBanner_ = kKillBannerSeconds;
    if (h.damage > 0) {
        // Quick follow-up hits add to the number still on screen, so a burst reads as one total.
        DamagePopup* last = popups_.empty() ? nullptr : &popups_.back();
        if (last && last->age < 0.45f && !(last->flags & 2)) {
            last->amount += h.damage;
            last->flags |= flags;
            last->age = 0;
        } else {
            const float side = last ? -last->side : 1.0f;
            popups_.push_back({h.damage, flags, 0.0f, side});
            if (popups_.size() > 4) popups_.erase(popups_.begin());
        }
    }
}

void CombatHud::onKill(const net::KillInfo& k) {
    feed_.push_back({k, 0.0f});
    if (feed_.size() > 5) feed_.erase(feed_.begin());
    if (k.victim == localId_) {
        alive_ = false;
        lastKiller_ = k.killer;
    }
}

void CombatHud::onLocalShot(int weapon, Vec3 muzzle, Vec3 eye, const std::vector<Vec3>& dirs,
                            const CollisionWorld& world) {
    kick_ = 1.0f;
    flash_ = 1.0f;
    const WeaponDef& def = combat_.weapons[static_cast<size_t>(std::clamp(weapon, 0, kWeaponCount - 1))];
    const float width = weapon == 2 ? 0.035f : weapon == 1 ? 0.012f : 0.018f;
    for (const Vec3& d : dirs) {
        const Vec3 end = eye + d * def.range;
        const float t = raycastFraction(world, eye, end);
        tracers_.push_back({muzzle, eye + d * (def.range * t), 0.0f, width});
    }
    if (tracers_.size() > 48) tracers_.erase(tracers_.begin(), tracers_.end() - 48);
}

void CombatHud::update(float dt, float speed, bool grounded) {
    kick_ = std::max(0.0f, kick_ - dt * 7.0f);
    flash_ = std::max(0.0f, flash_ - dt * 18.0f);
    hitMarker_ = std::max(0.0f, hitMarker_ - dt);
    hitAge_ += dt;
    killBanner_ = std::max(0.0f, killBanner_ - dt);
    for (DamagePopup& p : popups_) p.age += dt;
    popups_.erase(std::remove_if(popups_.begin(), popups_.end(), [](const DamagePopup& p) { return p.age > kPopupSeconds; }),
                  popups_.end());
    damageFlash_ = std::max(0.0f, damageFlash_ - dt * 2.5f);
    for (Indicator& i : indicators_) i.age += dt;
    indicators_.erase(std::remove_if(indicators_.begin(), indicators_.end(),
                                     [](const Indicator& i) { return i.age > kIndicatorSeconds; }),
                      indicators_.end());
    for (Tracer& t : tracers_) t.age += dt;
    tracers_.erase(std::remove_if(tracers_.begin(), tracers_.end(), [](const Tracer& t) { return t.age > kTracerSeconds; }),
                   tracers_.end());
    for (FeedLine& f : feed_) f.age += dt;
    feed_.erase(std::remove_if(feed_.begin(), feed_.end(), [](const FeedLine& f) { return f.age > kFeedSeconds; }),
                feed_.end());
    if (!alive_) respawnIn_ = std::max(0.0f, respawnIn_ - dt);

    // Weapon bob follows running speed on the ground.
    const float target = grounded ? std::clamp(speed / 7.0f, 0.0f, 1.0f) : 0.0f;
    bobAmount_ += (target - bobAmount_) * std::min(1.0f, dt * 8.0f);
    bobPhase_ += dt * (4.0f + 6.0f * bobAmount_);
}

ViewGunPose CombatHud::gunPose(const WeaponState& w) const {
    ViewGunPose p;
    p.weapon = w.weapon();
    p.kick = kick_ * kick_;
    const size_t s = w.slot & 1;
    const float reloadTime = combat_.weapons[static_cast<size_t>(std::min<int>(p.weapon, kWeaponCount - 1))].reload;
    if (w.reload[s] > 0 && reloadTime > 0) p.reload = 1.0f - w.reload[s] / reloadTime;
    p.lower = combat_.swapTime > 0 ? w.swap / combat_.swapTime : 0.0f;
    p.bobX = std::sin(bobPhase_) * 0.010f * bobAmount_;
    p.bobY = -std::fabs(std::cos(bobPhase_)) * 0.012f * bobAmount_;
    p.flash = reduceFlashes_ ? 0.0f : flash_;
    if (!alive_) p.lower = 1.0f;
    return p;
}

void CombatHud::buildFx(std::vector<FxVertex>& out, Vec3 eye) const {
    for (const Tracer& t : tracers_) {
        const float a = 1.0f - t.age / kTracerSeconds;
        std::vector<Vec3> line{t.a, t.b};
        fx::addFacingRibbon(out, line, t.width, eye, personal_, 0.9f * a, 2.0f);
        fx::addBox(out, t.b, {0.06f, 0.06f, 0.06f}, 0, {1.0f, 0.7f, 0.35f, 0.8f * a}, 5.0f);
    }
}

void CombatHud::draw(ImDrawList* dl, float x, float y, float w, float h, const PlayerState& self, float viewYaw,
                     const NameFn& name, bool showScores, const HudOptions& o) const {
    const float s = o.uiScale;
    const ImVec2 c(x + w * 0.5f, y + h * 0.5f);
    const float font = ImGui::GetFontSize();

    // Being hit: a red edge flash (optional) and arcs pointing roughly towards the shooter.
    if (!o.reduceFlashes && damageFlash_ > 0.01f) {
        const ImU32 edge = rgba(0.75f, 0.05f, 0.05f, 0.45f * damageFlash_);
        const ImU32 none = IM_COL32(0, 0, 0, 0);
        const float band = h * 0.18f;
        dl->AddRectFilledMultiColor(ImVec2(x, y), ImVec2(x + w, y + band), edge, edge, none, none);
        dl->AddRectFilledMultiColor(ImVec2(x, y + h - band), ImVec2(x + w, y + h), none, none, edge, edge);
        dl->AddRectFilledMultiColor(ImVec2(x, y), ImVec2(x + band, y + h), edge, none, none, edge);
        dl->AddRectFilledMultiColor(ImVec2(x + w - band, y), ImVec2(x + w, y + h), none, edge, edge, none);
    }
    for (const Indicator& i : indicators_) {
        const float rel = std::remainder(i.yaw - viewYaw, 2.0f * kPi);
        const float theta = rel - kPi * 0.5f;  // screen angle: 0 = right, clockwise (y down)
        const float fade = 1.0f - i.age / kIndicatorSeconds;
        const float r = 120.0f * s;
        dl->PathArcTo(c, r, theta - 0.38f, theta + 0.38f, 24);
        dl->PathStroke(rgba(1.0f, 0.22f, 0.18f, 0.85f * fade * i.strength + 0.15f * fade), (6.0f + 6.0f * i.strength) * s);
    }

    // Hit marker: an X around the crosshair (bigger and red for an elimination). A spawn-protected
    // target shows a blue ring instead: the shot connected but did nothing.
    if (hitMarker_ > 0 && !(hitFlags_ & 3) && (hitFlags_ & 8)) {
        const float a = std::clamp(hitMarker_ / 0.15f, 0.0f, 1.0f);
        dl->AddCircle(c, 14.0f * s, rgba(0.4f, 0.8f, 1.0f, a), 24, 2.5f * s);
        // Say it in words too: hits on a freshly spawned player do nothing until they fire.
        const char* msg = "HIT - TARGET SPAWN-PROTECTED (no damage)";
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(font, FLT_MAX, 0, msg);
        dl->AddRectFilled(ImVec2(c.x - ts.x * 0.5f - 8 * s, c.y + 22 * s), ImVec2(c.x + ts.x * 0.5f + 8 * s, c.y + 30 * s + ts.y),
                          rgba(0.01f, 0.03f, 0.08f, a * 0.75f), 4 * s);
        dl->AddText(ImGui::GetFont(), font, ImVec2(c.x - ts.x * 0.5f, c.y + 26 * s), rgba(0.5f, 0.85f, 1.0f, a), msg);
    } else if (hitMarker_ > 0) {
        // An X that pops out and settles, drawn over a dark outline so it reads on any background.
        const bool kill = (hitFlags_ & 2) != 0, head = (hitFlags_ & 4) != 0;
        const float a = std::clamp(hitMarker_ / 0.15f, 0.0f, 1.0f);
        const float pop = 1.0f + 0.55f * std::max(0.0f, 1.0f - hitAge_ / 0.09f);
        float cr = 1, cg = 1, cb = 1;
        if (kill) cr = 1.0f, cg = 0.22f, cb = 0.18f;
        else if (head) cr = 1.0f, cg = 0.82f, cb = 0.25f;
        const float r0 = (kill ? 9.0f : 7.0f) * s * pop, r1 = (kill ? 22.0f : 16.0f) * s * pop;
        const float thick = (kill ? 3.5f : 2.8f) * s;
        for (int k = 0; k < 4; ++k) {
            const float ang = kPi * 0.25f + k * kPi * 0.5f;
            const ImVec2 d(std::cos(ang), std::sin(ang));
            const ImVec2 p0(c.x + d.x * r0, c.y + d.y * r0), p1(c.x + d.x * r1, c.y + d.y * r1);
            dl->AddLine(p0, p1, rgba(0, 0, 0, 0.55f * a), thick + 2.5f * s);
            dl->AddLine(p0, p1, rgba(cr, cg, cb, a), thick);
        }
        // Sparks thrown out from the crosshair for a moment (more of them for a headshot or kill).
        const float sparkT = hitAge_ / 0.2f;
        if (sparkT < 1.0f) {
            const int n = kill ? 12 : head ? 9 : 6;
            const float reach = (kill ? 46.0f : 32.0f) * s;
            for (int k = 0; k < n; ++k) {
                const float ang = (k + 0.5f) * 2.0f * kPi / n + 0.3f;
                const ImVec2 d(std::cos(ang), std::sin(ang));
                const float ease = 1.0f - (1.0f - sparkT) * (1.0f - sparkT);
                const float ra = (12.0f * s) + reach * ease, rb = ra + (9.0f * s) * (1.0f - sparkT);
                dl->AddLine(ImVec2(c.x + d.x * ra, c.y + d.y * ra), ImVec2(c.x + d.x * rb, c.y + d.y * rb),
                            rgba(cr, std::min(1.0f, cg + 0.1f), cb * 0.8f, 1.0f - sparkT), 2.0f * s);
            }
        }
        // An elimination also sends a red ring outward.
        if (kill && !o.reduceFlashes && hitAge_ < 0.35f) {
            const float t = hitAge_ / 0.35f;
            dl->AddCircle(c, (14.0f + 50.0f * t) * s, rgba(1.0f, 0.25f, 0.2f, 0.8f * (1.0f - t)), 40, (4.0f - 2.5f * t) * s);
        }
    }

    // Damage numbers: rise beside the crosshair and fade; quick follow-up hits add to the number.
    for (const DamagePopup& p : popups_) {
        const float t = p.age / kPopupSeconds;
        const float a = 1.0f - std::clamp((t - 0.55f) / 0.45f, 0.0f, 1.0f);
        const float pop = 1.0f + 0.45f * std::max(0.0f, 1.0f - p.age / 0.1f);
        const float size = font * ((p.flags & 2) ? 2.0f : (p.flags & 4) ? 1.8f : 1.55f) * pop;
        char num[16];
        std::snprintf(num, sizeof(num), "%d", p.amount);
        const ImVec2 ts = textSize(size, num);
        const float px = c.x + p.side * (34.0f * s) - (p.side < 0 ? ts.x : 0.0f);
        const float py = c.y - 30.0f * s - ts.y - 36.0f * s * t;
        const ImU32 col = (p.flags & 2) ? rgba(1.0f, 0.3f, 0.25f, a)
                          : (p.flags & 4) ? rgba(1.0f, 0.85f, 0.3f, a) : rgba(1.0f, 1.0f, 1.0f, a);
        shadowText(dl, size, ImVec2(px, py), col, num);
        if (p.flags & 4) {
            const float hs = std::max(font * 0.8f, 11.0f);
            const ImVec2 hts = textSize(hs, "HEADSHOT");
            shadowText(dl, hs, ImVec2(p.side < 0 ? px + ts.x - hts.x : px, py + ts.y - 2.0f * s), rgba(1.0f, 0.85f, 0.3f, a),
                       "HEADSHOT");
        }
    }

    // Elimination callout under the crosshair.
    if (killBanner_ > 0) {
        const float age = kKillBannerSeconds - killBanner_;
        const float a = std::min(1.0f, killBanner_ / 0.4f);
        const float size = font * 1.6f * (1.0f + 0.35f * std::max(0.0f, 1.0f - age / 0.12f));
        const char* msg = "ELIMINATED";
        const ImVec2 ts = textSize(size, msg);
        shadowText(dl, size, ImVec2(c.x - ts.x * 0.5f, c.y + 70.0f * s), rgba(1.0f, 0.3f, 0.25f, a), msg);
    }

    char buf[160];
    const float big = font * 2.1f;
    const float pad = 24.0f * s;

    // Health, bottom left.
    {
        const float frac = combat_.health > 0 ? std::clamp(health_ / combat_.health, 0.0f, 1.0f) : 0.0f;
        const ImVec2 p(x + pad, y + h - pad - big - 14.0f * s);
        std::snprintf(buf, sizeof(buf), "%d", alive_ ? health_ : 0);
        const ImU32 col = frac > 0.35f ? IM_COL32(235, 250, 255, 240) : IM_COL32(255, 110, 90, 255);
        shadowText(dl, big, p, col, buf);
        const float tx = p.x + textSize(big, buf).x + 10.0f * s;
        shadowText(dl, font, ImVec2(tx, p.y + big - font * 1.15f), IM_COL32(170, 200, 220, 220), "HEALTH");
        const ImVec2 b0(p.x, p.y + big + 4.0f * s), b1(p.x + 220.0f * s, p.y + big + 12.0f * s);
        dl->AddRectFilled(b0, b1, IM_COL32(0, 0, 0, 140), 3.0f * s);
        dl->AddRectFilled(b0, ImVec2(b0.x + (b1.x - b0.x) * frac, b1.y), col, 3.0f * s);
        if (spawnProtected_ && alive_)
            shadowText(dl, font, ImVec2(p.x, p.y - font * 1.3f), IM_COL32(120, 220, 255, 230),
                       "SPAWN PROTECTED  (ends when you shoot)");
    }

    // Weapons, bottom right: active gun with ammo, the other slot underneath.
    {
        const WeaponState& ws = self.weapons;
        const size_t active = ws.slot & 1;
        const int weapon = ws.loadout[active];
        const WeaponDef& def = combat_.weapons[static_cast<size_t>(std::min<int>(weapon, kWeaponCount - 1))];
        const float right = x + w - pad;
        float yy = y + h - pad - big - 14.0f * s;
        if (ws.reload[active] > 0) std::snprintf(buf, sizeof(buf), "RELOAD");
        else std::snprintf(buf, sizeof(buf), "%d / %d", ws.ammo[active], def.magazine);
        const ImU32 ammoCol = ws.reload[active] > 0 ? IM_COL32(255, 200, 90, 255) : IM_COL32(235, 250, 255, 240);
        shadowText(dl, big, ImVec2(right - textSize(big, buf).x, yy), ammoCol, buf);
        if (ws.reload[active] > 0 && def.reload > 0) {
            const float frac = 1.0f - ws.reload[active] / def.reload;
            const ImVec2 b0(right - 220.0f * s, yy + big + 4.0f * s), b1(right, yy + big + 12.0f * s);
            dl->AddRectFilled(b0, b1, IM_COL32(0, 0, 0, 140), 3.0f * s);
            dl->AddRectFilled(b0, ImVec2(b0.x + (b1.x - b0.x) * frac, b1.y), IM_COL32(255, 200, 90, 230), 3.0f * s);
        }
        std::snprintf(buf, sizeof(buf), "[%d] %s", static_cast<int>(active) + 1, weaponName(weapon));
        shadowText(dl, font, ImVec2(right - textSize(font, buf).x, yy - font * 1.3f), IM_COL32(120, 220, 255, 240), buf);
        const size_t other = active ^ 1;
        const int ow = ws.loadout[other];
        std::snprintf(buf, sizeof(buf), "[%d] %s  %s", static_cast<int>(other) + 1, weaponName(ow),
                      ws.reload[other] > 0 ? "reloading" : "");
        shadowText(dl, std::max(font * 0.85f, 11.0f), ImVec2(right - textSize(std::max(font * 0.85f, 11.0f), buf).x, yy - font * 2.4f),
                   IM_COL32(170, 190, 205, 170), buf);
    }

    // Abilities, bottom centre: key, name, cooldown.
    {
        struct Slot {
            const char* key;
            const char* label;
            float left, total;
            int count;  // -1: an ability with a cooldown; else items carried
        } slots[3] = {{"E", "PULSE SCAN", self.abilities.scan, combat_.scanCooldown, -1},
                      {"F", "PHANTOM CLONE", self.abilities.clone, combat_.cloneCooldown, -1},
                      {"G", "SNARE GRENADE", 0, 0, self.grenades}};
        const float bw = 170.0f * s, bh = font * 2.4f, gap = 12.0f * s;
        float bx = c.x - bw * 1.5f - gap;
        const float by = y + h - pad - bh;

        // Picked up a grenade: a short note above the slots. Standing in a Snare zone: a warning.
        if (self.grenades > lastGrenades_ && alive_) pickupNote_ = 2.5f;
        lastGrenades_ = self.grenades;
        pickupNote_ = std::max(0.0f, pickupNote_ - ImGui::GetIO().DeltaTime);
        const char* note = nullptr;
        ImU32 noteCol = 0;
        if (self.slowed && alive_) {
            note = "SNARED - you are slowed and visible to everyone. Get out!";
            noteCol = IM_COL32(255, 170, 60, 255);
        } else if (pickupNote_ > 0) {
            note = "+1 SNARE GRENADE  -  press G to throw";
            noteCol = IM_COL32(255, 200, 120, static_cast<int>(255 * std::min(1.0f, pickupNote_)));
        }
        if (note) {
            const float nf = font * 1.15f;
            const ImVec2 ts = textSize(nf, note);
            const ImVec2 np(c.x - ts.x * 0.5f, by - nf * 2.0f);
            dl->AddRectFilled(ImVec2(np.x - 10 * s, np.y - 4 * s), ImVec2(np.x + ts.x + 10 * s, np.y + nf + 4 * s),
                              IM_COL32(20, 8, 0, 170), 6.0f * s);
            shadowText(dl, nf, np, noteCol, note);
        }

        for (const Slot& sl : slots) {
            const bool ready = (sl.count < 0 ? sl.left <= 0.0f : sl.count > 0) && alive_;
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), IM_COL32(4, 10, 24, 170), 6.0f * s);
            if (!ready && sl.total > 0) {  // the bar empties as the ability recharges
                const float frac = std::clamp(sl.left / sl.total, 0.0f, 1.0f);
                dl->AddRectFilled(ImVec2(bx, by + bh - 4 * s), ImVec2(bx + bw * (1.0f - frac), by + bh),
                                  IM_COL32(120, 200, 255, 160), 2.0f * s);
            }
            dl->AddRect(ImVec2(bx, by), ImVec2(bx + bw, by + bh),
                        ready ? IM_COL32(120, 220, 255, 230) : IM_COL32(90, 110, 130, 150), 6.0f * s, 1.5f * s);
            const ImU32 col = ready ? IM_COL32(235, 250, 255, 250) : IM_COL32(140, 155, 170, 200);
            dl->AddText(ImVec2(bx + 10 * s, by + font * 0.2f), ready ? IM_COL32(120, 220, 255, 255) : col, sl.key);
            dl->AddText(ImVec2(bx + 30 * s, by + font * 0.2f), col, sl.label);
            if (sl.count >= 0) std::snprintf(buf, sizeof(buf), !alive_ ? "" : sl.count > 0 ? "x%d" : "find one on the map", sl.count);
            else if (!ready && alive_) std::snprintf(buf, sizeof(buf), "%.0f s", std::ceil(sl.left));
            else std::snprintf(buf, sizeof(buf), alive_ ? "ready" : "");
            dl->AddText(ImVec2(bx + 30 * s, by + font * 1.2f), col, buf);
            bx += bw + gap;
        }
    }

    // Kill feed, top right.
    {
        float yy = y + 14.0f * s + (scores_.empty() ? 0.0f : font * 2.6f + 26.0f * s);  // below the standing box
        for (const FeedLine& f : feed_) {
            const float a = std::clamp((kFeedSeconds - f.age) / 0.6f, 0.0f, 1.0f);
            const net::KillInfo& k = f.kill;
            if (k.killer == k.victim)
                std::snprintf(buf, sizeof(buf), "%s fell", name(k.victim).c_str());
            else
                std::snprintf(buf, sizeof(buf), "%s  [%s]  %s", name(k.killer).c_str(), weaponName(k.weapon),
                              name(k.victim).c_str());
            const bool mine = k.killer == localId_ || k.victim == localId_;
            const ImU32 col = mine ? rgba(1.0f, 0.85f, 0.4f, a) : rgba(0.9f, 0.95f, 1.0f, a);
            const ImVec2 ts = textSize(font, buf);
            dl->AddRectFilled(ImVec2(x + w - pad - ts.x - 10 * s, yy - 3 * s), ImVec2(x + w - pad + 6 * s, yy + ts.y + 3 * s),
                              rgba(0, 0, 0, 0.45f * a), 4.0f * s);
            dl->AddText(ImVec2(x + w - pad - ts.x - 2 * s, yy), col, buf);
            yy += ts.y + 10.0f * s;
        }
    }

    // Death screen.
    if (!alive_) {
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32(20, 0, 8, 70));
        // Text panels so the replay drawn behind never makes them unreadable.
        dl->AddRectFilled(ImVec2(c.x - 300 * s, c.y - 150 * s), ImVec2(c.x + 300 * s, c.y - 60 * s), IM_COL32(6, 4, 14, 150), 8 * s);
        dl->AddRectFilled(ImVec2(c.x - 330 * s, c.y + 82 * s), ImVec2(c.x + 330 * s, c.y + 150 * s), IM_COL32(6, 4, 14, 150), 8 * s);
        const char* title = "ELIMINATED";
        const float tsz = font * 2.6f;
        shadowText(dl, tsz, ImVec2(c.x - textSize(tsz, title).x * 0.5f, c.y - 140 * s), IM_COL32(255, 90, 80, 255), title);
        const bool byPlayer = lastKiller_ >= 0 && lastKiller_ != localId_ && lastKiller_ < 255;
        if (byPlayer)
            std::snprintf(buf, sizeof(buf), "by %s", name(static_cast<uint8_t>(lastKiller_)).c_str());
        else
            std::snprintf(buf, sizeof(buf), "out of bounds");
        shadowText(dl, font * 1.2f, ImVec2(c.x - textSize(font * 1.2f, buf).x * 0.5f, c.y - 140 * s + tsz + 4 * s),
                   IM_COL32(235, 235, 245, 240), buf);
        // Killer replay caption: what the clues were, never where they are now.
        if (byPlayer) {
            if (replayEchoes_ > 0)
                std::snprintf(buf, sizeof(buf), "Replay: the %d echo%s of theirs you could have read in the last 6 s",
                              replayEchoes_, replayEchoes_ == 1 ? "" : "es");
            else
                std::snprintf(buf, sizeof(buf), "They left no echoes in the 6 s before - listen for shots, scan more");
            shadowText(dl, font, ImVec2(c.x - textSize(font, buf).x * 0.5f, c.y + 120 * s), IM_COL32(150, 220, 255, 235), buf);
        }
        std::snprintf(buf, sizeof(buf), "Respawning in %.1f", respawnIn_);
        shadowText(dl, font, ImVec2(c.x - textSize(font, buf).x * 0.5f, c.y + 90 * s), IM_COL32(200, 210, 225, 230), buf);
    }

    // Live standing (top right): your place and points, and who leads.
    if (!scores_.empty()) {
        std::vector<net::ScoreLine> order = scores_;
        std::stable_sort(order.begin(), order.end(), [](const net::ScoreLine& a, const net::ScoreLine& b) {
            return a.score != b.score ? a.score > b.score : a.kills > b.kills;
        });
        int place = 0, mine = 0;
        for (size_t i = 0; i < order.size(); ++i)
            if (order[i].id == localId_) {
                place = static_cast<int>(i) + 1;
                mine = order[i].score;
            }
        const net::ScoreLine& top = order.front();
        char line1[64], line2[96];
        std::snprintf(line1, sizeof(line1), "#%d of %zu   %d pts", place, order.size(), mine);
        if (top.id == localId_) {
            const int lead = order.size() > 1 ? top.score - order[1].score : 0;
            if (lead > 0) std::snprintf(line2, sizeof(line2), "You lead by %d", lead);
            else std::snprintf(line2, sizeof(line2), "Tied for the lead");
        } else {
            std::snprintf(line2, sizeof(line2), "Leader: %s  %d", name(top.id).c_str(), top.score);
        }
        const float pd = 14.0f * s;
        const float w1 = std::max(textSize(font * 1.15f, line1).x, textSize(font, line2).x);
        const ImVec2 p0(x + w - w1 - pd * 3, y + pd);
        dl->AddRectFilled(p0, ImVec2(x + w - pd, p0.y + font * 2.6f + pd), IM_COL32(4, 10, 24, 170), 6 * s);
        dl->AddText(ImGui::GetFont(), font * 1.15f, ImVec2(p0.x + pd, p0.y + pd * 0.5f),
                    place == 1 ? IM_COL32(255, 230, 140, 255) : IM_COL32(235, 245, 255, 240), line1);
        dl->AddText(ImVec2(p0.x + pd, p0.y + pd * 0.5f + font * 1.35f), IM_COL32(150, 200, 230, 230), line2);
    }

    // Scoreboard (hold Tab).
    if (showScores && !scores_.empty()) {
        const bool multi = rounds_ > 1;
        std::vector<net::ScoreLine> lines = scores_;
        std::stable_sort(lines.begin(), lines.end(), [multi](const net::ScoreLine& a, const net::ScoreLine& b) {
            if (multi && a.roundWins != b.roundWins) return a.roundWins > b.roundWins;
            return a.score != b.score ? a.score > b.score : a.kills > b.kills;
        });
        const float rowH = font * 1.5f;
        const float bw = 600.0f * s, bh = rowH * (static_cast<float>(lines.size()) + 3.0f);
        const ImVec2 p0(c.x - bw * 0.5f, c.y - bh * 0.5f);
        dl->AddRectFilled(p0, ImVec2(p0.x + bw, p0.y + bh), IM_COL32(6, 10, 22, 225), 8.0f * s);
        dl->AddRect(p0, ImVec2(p0.x + bw, p0.y + bh), IM_COL32(60, 200, 255, 120), 8.0f * s, 1.5f * s);
        char title[64];
        if (multi) std::snprintf(title, sizeof(title), "SCOREBOARD   -   ROUND %u OF %u", round_, rounds_);
        else std::snprintf(title, sizeof(title), "SCOREBOARD");
        dl->AddText(ImVec2(p0.x + 20 * s, p0.y + rowH * 0.4f), IM_COL32(235, 245, 255, 255), title);
        // assists are tracked but not shown in free-for-all
        const float cols[6] = {20, 60, 330, 430, 490, 540};
        const char* heads[6] = {"#", "PLAYER", multi ? "ROUND PTS" : "SCORE", "K", "D", multi ? "ROUNDS" : ""};
        const float headY = p0.y + rowH * 1.4f;
        for (int i = 0; i < 6; ++i)
            dl->AddText(ImVec2(p0.x + cols[i] * s, headY), IM_COL32(120, 220, 255, 230), heads[i]);
        float yy = headY + rowH;
        int rank = 0;
        for (const net::ScoreLine& l : lines) {
            ++rank;
            const DirectX::XMFLOAT3 pc = playerColor(l.id);
            const bool me = l.id == localId_;
            if (me)
                dl->AddRectFilled(ImVec2(p0.x + 8 * s, yy - 2 * s), ImVec2(p0.x + bw - 8 * s, yy + rowH - 6 * s),
                                  IM_COL32(60, 120, 160, 70), 4 * s);
            const ImU32 col = me ? (kWebVersion ? rgba(personal_.x, personal_.y, personal_.z, 1.0f) : IM_COL32(255, 230, 140, 255)) : rgba(pc.x, pc.y, pc.z, 1.0f);
            std::snprintf(buf, sizeof(buf), "%d", rank);
            dl->AddText(ImVec2(p0.x + cols[0] * s, yy), IM_COL32(170, 190, 210, 230), buf);
            dl->AddText(ImVec2(p0.x + cols[1] * s, yy), col, name(l.id).c_str());
            const int vals[4] = {l.score, l.kills, l.deaths, l.roundWins};
            for (int i = 0; i < (multi ? 4 : 3); ++i) {
                std::snprintf(buf, sizeof(buf), "%d", vals[i]);
                dl->AddText(ImVec2(p0.x + cols[i + 2] * s, yy), IM_COL32(235, 245, 255, 240), buf);
            }
            yy += rowH;
        }
    }
}

} // namespace at
