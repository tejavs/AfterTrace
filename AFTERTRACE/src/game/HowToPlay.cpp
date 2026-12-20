#include "game/HowToPlay.h"

#include <algorithm>
#include <cmath>

namespace at {

namespace {

constexpr float kPi = 3.14159265f;
const ImVec4 kAccent(0.20f, 0.85f, 1.00f, 1.0f);
const ImVec4 kMuted(0.62f, 0.66f, 0.78f, 1.0f);
const ImVec4 kWarm(1.00f, 0.78f, 0.35f, 1.0f);

ImU32 col(float r, float g, float b, float a = 1.0f) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); }

const ImU32 kEcho = col(1.0f, 0.72f, 0.25f);      // an opponent's colour
const ImU32 kEchoDim = col(1.0f, 0.72f, 0.25f, 0.35f);

// A small stick figure (h = height in pixels), feet at `base`.
void figure(ImDrawList* dl, ImVec2 base, float h, ImU32 c, float lean = 0.0f, bool dashed = false, bool aim = false) {
    const float t = std::max(1.5f, h * 0.06f);
    const ImVec2 hip(base.x + lean * h * 0.1f, base.y - h * 0.48f);
    const ImVec2 neck(hip.x + lean * h * 0.12f, base.y - h * 0.80f);
    const ImVec2 head(neck.x + lean * h * 0.03f, base.y - h * 0.91f);
    if (dashed) {
        dl->AddCircle(head, h * 0.09f, c, 12, t * 0.6f);
        for (int i = 0; i < 4; ++i) {
            const float a = i / 4.0f, b = (i + 0.5f) / 4.0f;
            dl->AddLine(ImVec2(hip.x + (neck.x - hip.x) * a, hip.y + (neck.y - hip.y) * a),
                        ImVec2(hip.x + (neck.x - hip.x) * b, hip.y + (neck.y - hip.y) * b), c, t * 0.6f);
        }
        dl->AddLine(hip, ImVec2(hip.x - h * 0.12f, base.y), c, t * 0.6f);
        dl->AddLine(hip, ImVec2(hip.x + h * 0.12f, base.y), c, t * 0.6f);
        return;
    }
    dl->AddCircleFilled(head, h * 0.09f, c, 12);
    dl->AddLine(hip, neck, c, t);
    // Legs: running stride when leaning.
    dl->AddLine(hip, ImVec2(hip.x - h * (0.12f + 0.12f * std::fabs(lean)), base.y), c, t);
    dl->AddLine(hip, ImVec2(hip.x + h * (0.12f + 0.12f * std::fabs(lean)), base.y - h * 0.05f * std::fabs(lean)), c, t);
    const ImVec2 sh(neck.x, neck.y + h * 0.05f);
    if (aim) {
        dl->AddLine(sh, ImVec2(sh.x + h * 0.38f, sh.y), c, t);
    } else {
        dl->AddLine(sh, ImVec2(sh.x - h * 0.16f, sh.y + h * 0.22f), c, t);
        dl->AddLine(sh, ImVec2(sh.x + h * 0.16f, sh.y + h * 0.20f), c, t);
    }
}

void dashedLine(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 c, float thick, float dash) {
    const float len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
    const int n = std::max(1, static_cast<int>(len / dash));
    for (int i = 0; i < n; i += 2) {
        const float u = static_cast<float>(i) / n, v = std::min(1.0f, static_cast<float>(i + 1) / n);
        dl->AddLine(ImVec2(a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u), ImVec2(a.x + (b.x - a.x) * v, a.y + (b.y - a.y) * v),
                    c, thick);
    }
}

void groundRing(ImDrawList* dl, ImVec2 c, float r, ImU32 colr, float thick) {
    dl->AddEllipse(c, ImVec2(r, r * 0.35f), colr, 0.0f, 32, thick);
}

// One legend row: a drawn icon on the left, a title and a line of text on the right.
template <typename Icon>
void legendRow(float s, const char* title, const char* text, Icon icon) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float box = 64 * s;
    dl->AddRectFilled(p, ImVec2(p.x + box, p.y + box), col(0.02f, 0.05f, 0.12f, 0.9f), 6 * s);
    icon(dl, ImVec2(p.x + box * 0.5f, p.y + box * 0.85f), box);
    ImGui::Dummy(ImVec2(box, box));
    ImGui::SameLine(0, 14 * s);
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(1, 4 * s));
    ImGui::TextColored(kAccent, "%s", title);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, 4 * s));
}

void para(const char* text) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
}

void keyCap(const char* key, float s) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 ts = ImGui::CalcTextSize(key);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = std::max(ts.x + 16 * s, 30 * s), h = ts.y + 8 * s;
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), col(0.12f, 0.16f, 0.26f), 5 * s);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), col(0.4f, 0.8f, 1.0f, 0.8f), 5 * s, 1.5f * s);
    dl->AddText(ImVec2(p.x + (w - ts.x) * 0.5f, p.y + 4 * s), col(1, 1, 1), key);
    ImGui::Dummy(ImVec2(w, h));
}

// ---------------------------------------------------------------------------- pages

void pageIdea(float s) {
    para("Every player is INVISIBLE. You never see where an opponent is right now.");
    ImGui::Spacing();
    para("What you see instead are ECHOES: glowing afterimages of where a player WAS about 2 seconds ago. "
         "Read them, predict where that player went, and shoot there.");
    ImGui::Spacing();

    // Diagram: an echo, the path since, and the invisible live player ahead of it.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x, h = 190 * s;
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), col(0.02f, 0.05f, 0.12f, 0.9f), 8 * s);
    const float ground = p.y + h - 40 * s;
    dl->AddLine(ImVec2(p.x + 20 * s, ground), ImVec2(p.x + w - 20 * s, ground), col(0.3f, 0.35f, 0.5f), 1.5f * s);
    const ImVec2 echoAt(p.x + w * 0.22f, ground), liveAt(p.x + w * 0.74f, ground);
    // Trail on the floor behind the echo.
    dl->AddLine(ImVec2(p.x + 30 * s, ground - 2 * s), ImVec2(echoAt.x, ground - 2 * s), kEcho, 4 * s);
    figure(dl, echoAt, 95 * s, kEcho, 0.6f);
    groundRing(dl, echoAt, 22 * s, kEchoDim, 2 * s);
    dashedLine(dl, ImVec2(echoAt.x + 20 * s, ground - 2 * s), ImVec2(liveAt.x - 20 * s, ground - 2 * s), col(1, 1, 1, 0.35f),
               2 * s, 8 * s);
    figure(dl, liveAt, 95 * s, col(1, 1, 1, 0.45f), 0.0f, true);
    dl->AddText(ImVec2(echoAt.x - 60 * s, p.y + 10 * s), kEcho, "ECHO: where they were");
    dl->AddText(ImVec2(echoAt.x - 60 * s, p.y + 10 * s + ImGui::GetFontSize()), col(0.8f, 0.8f, 0.9f), "(shown 2 s late)");
    dl->AddText(ImVec2(liveAt.x - 70 * s, p.y + 10 * s), col(1, 1, 1, 0.8f), "LIVE: invisible to you");
    dl->AddText(ImVec2(liveAt.x - 70 * s, p.y + 10 * s + ImGui::GetFontSize()), col(0.8f, 0.8f, 0.9f), "aim here");
    const char* mid = "2 seconds of running";
    const ImVec2 ms = ImGui::CalcTextSize(mid);
    dl->AddText(ImVec2((echoAt.x + liveAt.x) * 0.5f - ms.x * 0.5f, ground + 10 * s), col(0.7f, 0.75f, 0.85f), mid);
    ImGui::Dummy(ImVec2(w, h));
    ImGui::Spacing();
    para("You only see an echo if you have line of sight to that spot. Echoes fade after about 1.5 seconds, "
         "and at most 3 per player are shown at once. Each player has their own colour.");
    ImGui::Spacing();
    ImGui::TextColored(kWarm, "Everything YOU do leaves echoes too. Others read you the same way.");
}

void pageEchoes(float s) {
    para("Each kind of echo tells you something different:");
    ImGui::Spacing();
    legendRow(s, "Running figure + floor trail", "They moved through here. The trail shows the direction they were going.",
              [&](ImDrawList* dl, ImVec2 b, float box) {
                  dl->AddLine(ImVec2(b.x - box * 0.45f, b.y), ImVec2(b.x, b.y), kEcho, 3 * s);
                  figure(dl, b, box * 0.7f, kEcho, 0.6f);
              });
    legendRow(s, "Figure in the air + dashed arc", "They jumped here.", [&](ImDrawList* dl, ImVec2 b, float box) {
        for (int i = 0; i < 8; i += 2) {
            const float a0 = kPi * i / 8, a1 = kPi * (i + 1) / 8;
            dl->AddLine(ImVec2(b.x - std::cos(a0) * box * 0.35f, b.y - std::sin(a0) * box * 0.3f),
                        ImVec2(b.x - std::cos(a1) * box * 0.35f, b.y - std::sin(a1) * box * 0.3f), kEchoDim, 2 * s);
        }
        figure(dl, ImVec2(b.x, b.y - box * 0.2f), box * 0.55f, kEcho);
    });
    legendRow(s, "Faint ring pulse", "Someone has been standing still here (a pulse every 5 seconds).",
              [&](ImDrawList* dl, ImVec2 b, float box) {
                  groundRing(dl, b, box * 0.2f, kEcho, 2 * s);
                  groundRing(dl, b, box * 0.38f, kEchoDim, 2 * s);
              });
    legendRow(s, "Aiming figure + dashed line", "They FIRED from here. The line shows where the shot went.",
              [&](ImDrawList* dl, ImVec2 b, float box) {
                  figure(dl, ImVec2(b.x - box * 0.2f, b.y), box * 0.65f, kEcho, 0.0f, false, true);
                  dashedLine(dl, ImVec2(b.x + box * 0.05f, b.y - box * 0.48f), ImVec2(b.x + box * 0.48f, b.y - box * 0.48f),
                             kEcho, 2 * s, 4 * s);
              });
    legendRow(s, "Recoiling figure + burst", "They were HIT here (falling = eliminated).",
              [&](ImDrawList* dl, ImVec2 b, float box) {
                  figure(dl, b, box * 0.65f, kEcho, -0.5f);
                  dl->AddCircle(ImVec2(b.x, b.y - box * 0.35f), box * 0.3f, col(1, 0.3f, 0.25f, 0.8f), 16, 2 * s);
              });
    legendRow(s, "Three quick rings", "Someone used Pulse Scan here.", [&](ImDrawList* dl, ImVec2 b, float box) {
        for (int k = 1; k <= 3; ++k) groundRing(dl, b, box * 0.14f * k, k == 1 ? kEcho : kEchoDim, 2 * s);
    });
    legendRow(s, "Scanlines drifting UP", "A Phantom Clone, not a real player. Real echoes' scanlines drift down.",
              [&](ImDrawList* dl, ImVec2 b, float box) {
                  figure(dl, b, box * 0.7f, kEchoDim, 0.4f);
                  for (int k = 0; k < 2; ++k) {
                      const float x = b.x + box * (k ? 0.3f : -0.3f), y = b.y - box * 0.35f;
                      dl->AddTriangleFilled(ImVec2(x, y - 8 * s), ImVec2(x - 5 * s, y), ImVec2(x + 5 * s, y), kEcho);
                  }
              });
}

void pageCombat(float s) {
    para("The lobby shows the chosen map behind your character; View map circles above all of it.");
    para("You have 100 health and two weapons, picked in the lobby. Switch with 1 / 2 / Q / mouse wheel. "
         "Magazines reload by themselves when empty.");
    ImGui::Spacing();
    ImGui::TextColored(kAccent, "Pulse Pistol");
    ImGui::SameLine();
    ImGui::TextUnformatted("all-rounder, best at medium range.");
    ImGui::TextColored(kAccent, "Scatter Blaster");
    ImGui::SameLine();
    ImGui::TextUnformatted("9 pellets: deadly up close, nothing past 25 m.");
    ImGui::TextColored(kAccent, "Rail Shooter");
    ImGui::SameLine();
    ImGui::TextUnformatted("85 damage, slow. Missing hurts.");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    para("Since nobody is visible, the HUD tells you what your shots did:");
    ImGui::Spacing();
    auto xMark = [&](ImDrawList* dl, ImVec2 c, float r0, float r1, ImU32 cl) {
        for (int k = 0; k < 4; ++k) {
            const float a = kPi * 0.25f + k * kPi * 0.5f;
            dl->AddLine(ImVec2(c.x + std::cos(a) * r0, c.y + std::sin(a) * r0),
                        ImVec2(c.x + std::cos(a) * r1, c.y + std::sin(a) * r1), cl, 2.5f * s);
        }
    };
    legendRow(s, "White X", "You hit someone.", [&](ImDrawList* dl, ImVec2 b, float box) {
        xMark(dl, ImVec2(b.x, b.y - box * 0.35f), 6 * s, 14 * s, col(1, 1, 1));
    });
    legendRow(s, "Yellow X / big red X", "Headshot / you eliminated them.", [&](ImDrawList* dl, ImVec2 b, float box) {
        xMark(dl, ImVec2(b.x - box * 0.2f, b.y - box * 0.35f), 4 * s, 10 * s, col(1, 0.85f, 0.3f));
        xMark(dl, ImVec2(b.x + box * 0.2f, b.y - box * 0.35f), 5 * s, 14 * s, col(1, 0.25f, 0.2f));
    });
    legendRow(s, "Blue ring: SPAWN-PROTECTED",
              "You hit them, but they just respawned: no damage. Protection lasts until they fire, or 6 seconds.",
              [&](ImDrawList* dl, ImVec2 b, float box) {
                  dl->AddCircle(ImVec2(b.x, b.y - box * 0.35f), 13 * s, col(0.4f, 0.8f, 1.0f), 24, 2.5f * s);
              });
    legendRow(s, "Red arc at the screen edge", "You were hit, roughly from that direction (deliberately not exact).",
              [&](ImDrawList* dl, ImVec2 b, float box) {
                  dl->PathArcTo(ImVec2(b.x, b.y - box * 0.35f), box * 0.32f, -kPi * 0.8f, -kPi * 0.2f, 16);
                  dl->PathStroke(col(1, 0.22f, 0.18f), 5 * s);
              });
    ImGui::Spacing();
    ImGui::TextColored(kWarm, "Shooting gives you away: every shot leaves an echo of you aiming, 2 seconds later.");
    para("Scoring: elimination +3. Everyone plays for themselves. "
         "An eliminated player's real body lies where they fell for 3 seconds, for everyone to see, then dissolves. "
         "You respawn after 3 seconds. Hold Tab for the scoreboard; the top right shows your place and the leader.");
    para("Rounds: the host can pick Best of 3 or Best of 5. Most points takes a round, most rounds takes the match. "
         "Points start from zero every round.");
}

void pageAbilities(float s) {
    para("Two abilities with a cooldown, and grenades you find on the map (bottom of the screen):");
    ImGui::Spacing();
    keyCap("E", s);
    ImGui::SameLine(0, 12 * s);
    ImGui::BeginGroup();
    ImGui::TextColored(kAccent, "PULSE SCAN  (every 15 s)");
    para("For a moment, see THROUGH WALLS what players within 15 m did between 0.75 and 4 seconds ago, and their "
         "normal echoes nearby ignore walls too. It never shows where anyone is right now. "
         "Use it before you push round a corner. Others will later see three rings where you scanned.");
    ImGui::EndGroup();
    ImGui::Spacing();
    keyCap("F", s);
    ImGui::SameLine(0, 12 * s);
    ImGui::BeginGroup();
    ImGui::TextColored(kAccent, "PHANTOM CLONE  (every 12 s)");
    para("A fake you re-runs your last 3 seconds of movement, starting where you stand now. It can't be shot; "
         "others only see its echoes. Run one way, stop, press F, and slip away while they chase the decoy. "
         "Its tell: scanlines drift UP.");
    ImGui::EndGroup();
    ImGui::Spacing();
    keyCap("G", s);
    ImGui::SameLine(0, 12 * s);
    ImGui::BeginGroup();
    ImGui::TextColored(kAccent, "SNARE GRENADE  (pick-ups on the map, carry up to 2)");
    para("Walk over a glowing canister to pick one up (it comes back 25 s later). Press G to throw: it bursts "
         "where it lands into an amber dome for 8 seconds. Anyone inside - you too - moves at half speed and is "
         "shown LIVE to everyone, as a solid figure with a marker over their head. The inner ring shrinks as the "
         "dome runs out. You lose carried grenades when you are eliminated.");
    ImGui::EndGroup();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextColored(kAccent, "KILLER REPLAY");
    para("When you are eliminated, the killer's echoes you were shown in the last 6 seconds replay in order, "
         "through walls. Those were the clues you could have read.");
    ImGui::Spacing();
    ImGui::TextColored(kAccent, "Practice vs bots");
    para("On your own? Press Practice vs bots on the main menu and pick how many bots and how good they are. Bots "
         "play by your rules: they are invisible and only know what echoes, hits and their own scans tell them, so "
         "your shots give you away to them too. A host can also add bots to a LAN lobby.");
}

void pageControls(float s) {
    struct Row {
        const char* key;
        const char* what;
    } rows[] = {{"Click", "capture the mouse (play)"},   {"Esc", "menu / release the mouse"},
                {"W A S D", "move"},                      {"Space", "jump"},
                {"Left mouse", "fire"},                   {"1 / 2 / Q / wheel", "switch weapon"},
                {"E", "Pulse Scan"},                      {"F", "Phantom Clone"},
                {"G", "throw a Snare Grenade"},           {"Tab (hold)", "scoreboard"},
                {"F12", "screenshot"}};
    if (ImGui::BeginTable("##keys", 4, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("k1", ImGuiTableColumnFlags_WidthFixed, 170 * s);
        ImGui::TableSetupColumn("w1", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("k2", ImGuiTableColumnFlags_WidthFixed, 170 * s);
        ImGui::TableSetupColumn("w2", ImGuiTableColumnFlags_WidthStretch);
        for (const Row& r : rows) {
            ImGui::TableNextColumn();
            keyCap(r.key, s);
            ImGui::TableNextColumn();
            ImGui::Dummy(ImVec2(1, 3 * s));
            ImGui::TextUnformatted(r.what);
        }
        ImGui::EndTable();
    }
    ImGui::TextColored(kMuted, "These are the default keys: change them, the mouse and the display in Settings.");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextColored(kAccent, "Tips");
    para("- Shoot ahead of an echo, along its trail: it is 2 seconds old.\n"
         "- Listen: an echo you can see makes a muffled sound from where it stands, even behind you.\n"
         "- Move in short bursts and stop behind cover: fewer echoes, and they point the wrong way.\n"
         "- Standing still is quiet, but leaks a ring every 5 seconds.\n"
         "- Firing reveals you. Make shots count, then move.\n"
         "- Hit a protected (blue ring) player? Wait for them to shoot, or relocate.\n"
         "- You never see your own echoes, but the others do: every step you take is a clue.");
}

const char* kTitles[] = {"The idea", "Reading echoes", "Fighting", "Abilities", "Controls and tips"};

} // namespace

int HowToPlay::pageCount() { return static_cast<int>(sizeof(kTitles) / sizeof(kTitles[0])); }

bool HowToPlay::draw(float s, ImFont* titleFont) {
    if (!open_) return false;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    const float w = std::min(860 * s, vp->WorkSize.x - 40), h = std::min(760 * s, vp->WorkSize.y - 40);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowBgAlpha(1.0f);
    // Dim whatever is behind the guide.
    ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
                                                  col(0, 0, 0, 0.55f));
    bool closed = false;
    if (ImGui::Begin("##howto", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PushFont(titleFont, 34.0f);
        ImGui::TextColored(kAccent, "How to play");
        ImGui::PopFont();
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - 140 * s);
        ImGui::TextColored(kMuted, "Page %d of %d", page_ + 1, pageCount());

        // Page tabs.
        for (int i = 0; i < pageCount(); ++i) {
            if (i) ImGui::SameLine();
            const bool cur = i == page_;
            if (cur) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.10f, 0.45f, 0.60f, 1.0f));
            if (ImGui::Button(kTitles[i])) page_ = i;
            if (cur) ImGui::PopStyleColor();
        }
        ImGui::Separator();

        const float footer = ImGui::GetFrameHeight() * 1.5f + 18 * s;
        ImGui::BeginChild("##page", ImVec2(0, -footer), ImGuiChildFlags_None);
        switch (page_) {
        case 0: pageIdea(s); break;
        case 1: pageEchoes(s); break;
        case 2: pageCombat(s); break;
        case 3: pageAbilities(s); break;
        default: pageControls(s); break;
        }
        ImGui::EndChild();

        ImGui::Separator();
        const float bw = 150 * s, bh = ImGui::GetFrameHeight() * 1.5f;
        ImGui::BeginDisabled(page_ == 0);
        if (ImGui::Button("< Back", ImVec2(bw, bh)) || (page_ > 0 && ImGui::IsKeyPressed(ImGuiKey_LeftArrow))) page_--;
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - bw * 2 - ImGui::GetStyle().WindowPadding.x - 8 * s);
        if (ImGui::Button("Close", ImVec2(bw, bh)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) closed = true;
        ImGui::SameLine();
        const bool last = page_ == pageCount() - 1;
        if (ImGui::Button(last ? "Done" : "Next >", ImVec2(bw, bh)) ||
            (!last && ImGui::IsKeyPressed(ImGuiKey_RightArrow))) {
            if (last) closed = true;
            else page_++;
        }
    }
    ImGui::End();
    if (closed) open_ = false;
    return closed;
}

const char* matchTip(float t) {
    static const char* tips[] = {
        "Everyone is invisible. Glowing figures are ECHOES: where a player was 2 seconds ago.",
        "Aim ahead of an echo, along its floor trail: they have moved on since.",
        "Firing gives you away: your shot leaves an echo 2 s later. Spawn protection ends when you fire.",
        "E  Pulse Scan: recent echoes through walls (15 m).    F  Phantom Clone: a decoy re-runs your last 3 s.",
        "Blue ring when you hit = target just respawned, no damage.  Esc > How to play for the full guide.",
        "Glowing canisters are Snare Grenades. G throws one: anyone in its dome is slowed and shown live.",
    };
    if (t < 1.0f) return nullptr;
    const int i = static_cast<int>((t - 1.0f) / 9.0f);
    return i < static_cast<int>(sizeof(tips) / sizeof(tips[0])) ? tips[i] : nullptr;
}

} // namespace at
