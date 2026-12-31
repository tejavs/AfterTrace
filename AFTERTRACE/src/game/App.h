#pragma once
#include "audio/Audio.h"
#include "core/Config.h"
#include "game/CombatHud.h"
#include "game/HowToPlay.h"
#include "game/EchoView.h"
#include "game/LocalPlayer.h"
#include "game/MapScene.h"
#include "game/Settings.h"
#include "game/WeaponModels.h"
#include "net/Discovery.h"
#include "net/GameClient.h"
#include "sim/Progress.h"
#include "sim/Training.h"
#include "net/HostServer.h"
#include "net/NetSystem.h"
#include "platform/Input.h"
#include "platform/Window.h"
#include "render/Renderer.h"
#include "sim/Collision.h"
#include "sim/Map.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

struct ImFont;

namespace at {

// Command-line switches used for automated/local testing.
struct LaunchOptions {
    bool host = false;
    std::string join;        // address to join
    std::string name;
    int autoStartPlayers = 0;  // host: start the match once this many players are in the lobby
    bool autoReady = false;    // client: mark ready on joining
    bool autoWalk = false;     // hold W during the match
    bool debugPlayers = false;
    float lookYawDeg = -1000;  // testing: face this way at match start (-1000 = use the spawn's direction)
    float lookPitchDeg = 0;    // testing: look up (+) or down (-) at match start
    int testGrenades = 0;      // testing (host): everyone spawns carrying this many Snare Grenades
    int outfit = -1;           // character outfit (-1 = the saved one)
    int previewAnim = 0;       // lobby preview animation (CharAnim), testing
    std::string map;           // host: map file to select (empty = map.default)
    bool autoFire = false;     // testing: hold the trigger during the match
    float autoScanAt = -1;     // testing: use Pulse Scan this many seconds into the match
    float autoCloneAt = -1;    // testing: use Phantom Clone this many seconds into the match
    float autoGrenadeAt = -1;  // testing: throw a Snare Grenade this many seconds into the match
    float testHitsAt = -1;     // testing: fake hit confirmations (hit, hit, headshot, kill) from this second on
    int loadoutA = -1, loadoutB = -1;  // testing: weapons (-1 = the saved ones)
    int howToPage = -1;        // testing: open the How to play guide at this page
    float matchSeconds = -1;   // testing: match length in seconds (-1 = the lobby choice)
    bool practice = false;     // start a practice session (single player against bots)
    int rounds = 0;            // host: rounds per match (0 = the lobby choice)
    bool credits = false;      // testing: open the Credits page
    bool promo = false;        // store screenshots: no status line, hints or tips
    bool mute = false;         // no sound (several copies on one PC)
    bool mapView = false;      // testing: open the lobby in "View map"
    int settingsTab = -1;      // testing: open Settings at this tab (0 mouse, 1 display, 2 audio, 3 keys)
    int bots = -1;             // host: number of bots (-1 = the saved choice)
    int botSkill = -1;         // host: 0 Easy, 1 Normal, 2 Hard (-1 = the saved choice)
};

// Application state machine: menus, lobby, match. Owns the host or client connection.
class App {
public:
    bool init(Config* config, Renderer* renderer, Window* window, Input* input, const std::wstring& baseDir,
              const std::wstring& userDir,
              const LaunchOptions& options);
    void shutdown();

    void frame();           // per rendered frame: input edges, networking, screen changes
    void tick(float dt);    // fixed rate: local player + host simulation
    void render(float alpha, float timeSeconds);  // world + UI (call between renderer begin/end)

    bool quitRequested() const { return quit_; }
    void filesArrived();    // browser version: more maps or characters finished downloading
    bool inMatch() const { return screen_ == Screen::Match; }
    float matchSeconds() const { return inMatch() ? matchTicks_ / 60.0f : 0.0f; }

private:
    enum class Screen { MainMenu, Join, Connecting, Lobby, Match };

    // Session control
    void hostGame(bool practice = false);
    void applyBots();
    void joinGame(const std::string& address);
    void leaveSession(const std::string& error = {});
    void beginMatch(const net::MatchStart& start);
    void hostStartMatch();
    void hostReturnToLobby();
    void setCaptured(bool captured);

    // UI
    void setupImGui();
    void drawUI();
    void drawMainMenu();
    void drawJoin();
    void drawConnecting();
    void drawLobby();
    void drawHud();
    void drawPauseMenu();
    void drawErrorPopup();
    void drawEchoPanel();
    float serverNowTick(float alpha) const;  // current host time in ticks (estimated on clients)

    void loadUserSettings();
    void saveUserSettings();
    std::wstring mapPath(const std::string& file) const;

    Config* config_ = nullptr;
    Renderer* renderer_ = nullptr;
    Window* window_ = nullptr;
    Input* input_ = nullptr;
    std::wstring baseDir_;  // the exe and assets
    std::wstring userDir_;  // settings, logs, screenshots
    LaunchOptions options_;

    net::NetSystem net_;
    std::unique_ptr<net::HostServer> host_;
    std::unique_ptr<net::GameClient> client_;
    net::DiscoveryBrowser browser_;

    Screen screen_ = Screen::MainMenu;
    bool quit_ = false;
    bool pauseOpen_ = false;
    std::string errorText_;
    std::string connectingTo_;
    bool clientReady_ = false;
    bool debugShowPlayers_ = false;
    std::vector<net::LocalAddress> localAddresses_;

    // Menu backdrop and current match
    MapData menuMap_;
    MapData matchMap_;
    MapScene scenes_;
    int menuScene_ = -1, matchScene_ = -1;  // baked map pieces
    CollisionWorld matchWorld_;
    LocalPlayer local_;
    bool matchDebugPlayers_ = false;

    struct OtherView {
        uint8_t id = 0;
        Vec3 prev, current;
        double received = 0;
        float speed = 0, yaw = 0;  // estimated, for animating the debug character
    };
    // Carries speed/facing over from the previous view of the same player.
    static void trackMotion(OtherView& v, const std::vector<OtherView>& old, float dt);
    std::vector<OtherView> others_;
    uint32_t matchTicks_ = 0;

    // Snare Grenades (state from snapshots)
    struct GrenadeView {
        uint16_t id = 0;
        uint8_t owner = 0;
        Vec3 prev, current;
        double received = 0;
    };
    std::vector<GrenadeView> grenadeViews_;
    std::vector<SnareZone> snares_;
    std::vector<OtherView> revealed_;  // players standing in a zone, shown live
    // Bodies of eliminated players: shown solid where they fell, playing the death animation, then dissolving.
    struct CorpseView {
        uint8_t id = 0;
        Vec3 pos;
        float yaw = 0;
        double born = 0;
    };
    std::vector<CorpseView> corpses_;
    float corpseSeconds_ = 3.0f;
    void addCorpse(const net::KillInfo& k);
    void renderCorpses(std::vector<FxVertex>& fx);
    uint32_t pickupMask_ = 0;
    int grenadeModel_ = -1;
    void applyGrenadeState(const net::Snapshot& snap, double now, float dt);
    void renderGrenades(float nowTick, float timeSeconds, std::vector<FxVertex>& fx);

    // Echoes
    EchoView echoView_;
    EchoSettings hostEcho_;        // host's editable echo tuning
    double clockOffsetTicks_ = 0;  // client: host tick = now * 60 + offset
    bool haveClock_ = false;
    bool echoPanelOpen_ = false;
    std::string echoPanelStatus_;
    std::vector<FxVertex> fxScratch_;
    std::vector<EchoFigure> figures_;

    // Character model (echo holograms, menu backdrop, debug views)
    CharacterKit chars_;
    void drawFigures(const std::vector<EchoFigure>& figures, bool depthTest = true);
    void renderMenuBackdrop(float timeSeconds, const Camera& cam);
    void renderLobbyBackdrop(float timeSeconds, Camera& cam);
    int outfitOf(uint8_t playerId) const;  // from the lobby list, -1 if unknown
    void setOutfit(int outfit);
    int outfit_ = 0;
    void setLoadout(int slot, int weapon);
    std::string playerName(uint8_t id) const;
    std::array<std::string, 16> knownNames_;  // names stay known after a player leaves mid-match

    // Combat
    WeaponModels guns_;
    CombatHud hud_;
    std::array<uint8_t, 2> loadout_{0, 1};
    CombatParams matchCombat_;
    bool reduceFlashes_ = false;
    HowToPlay howTo_;
    // Match flow
    net::MatchRules matchRules_;
    net::MatchPhase matchPhase_ = net::MatchPhase::Playing;
    uint32_t phaseEndTick_ = 0;
    net::MatchResult result_;
    bool showResults_ = false;
    int matchMinutes_ = 6;  // host's lobby choice (0 = no limit); user.cfg match.minutes
    // Settings menu
    GameSettings settings_;
    bool settingsOpen_ = false;
    bool creditsOpen_ = false;
    void drawCredits();
    int settingsTab_ = -1;   // tab to select once (-1 = leave as is)
    int rebinding_ = -1;      // action waiting for a key (-1 = none)
    bool styleDirty_ = false; // UI scale changed: rebuild the style before the next frame
    float dpiScale_ = 1.0f;
    void drawSettings();
    void applyDisplay();
    void applyStyle();
    int matchRounds_ = 1;   // host's lobby choice: 1, 3 or 5 rounds; user.cfg match.rounds
    uint8_t round_ = 1, roundWinner_ = 255;  // from snapshots
    void applyRoundState(const net::Snapshot& snap);
    int lanBots_ = 0, practiceBots_ = 3;  // bots added in a LAN lobby / a practice session (user.cfg)
    int botSkill_ = 1;                    // 0 Easy, 1 Normal, 2 Hard (user.cfg bots.skill)
    void drawResults();
    void drawMatchClock(ImDrawList* dl, ImVec2 centre, float top, float s);
    bool inputFrozen() const;
    bool tutorialSeen_ = false;  // user.cfg ui.tutorial_seen: the guide opens by itself on first launch
    bool matchTips_ = true;      // user.cfg ui.match_tips: tips during the first 45 s of a match
    std::vector<Vec3> shotDirs_;
    void pollCombatEvents();

    // Killer replay (GDD 4.4): after death, the killer's echoes that had been shown before the kill,
    // replayed in order through walls. Only history that was already public; never a live position.
    struct KillerReplay {
        bool active = false;
        int killer = -1;
        float deathTick = 0;
        Vec3 deathPos;
        std::vector<Echo> echoes;
        float camYaw = 0, camPitch = 0;
        double lastTime = 0;
    } replay_;
    void updateKillerReplay();
    void buildKillerReplay(float nowTick, std::vector<FxVertex>& xray, std::vector<EchoFigure>& figures);
    std::vector<FxVertex> xrayScratch_;
    // Host: maps that can be picked in the lobby (file, display name).
    std::vector<std::pair<std::string, std::string>> mapChoices_;
    int mapChoice_ = 0;
    void listMapChoices();
    // Lobby backdrop: the map the host picked, seen from a spot where your character has room to stand.
    void updateLobbyMap();
    void chooseLobbyView();
    float lobbyFloor(float x, float z, float nearY) const;  // floor height there, or nearY if there is none
    Camera lobbyCamera(float timeSeconds) const;
    void drawMapView();
    bool lobbyLoading_ = false;   // the picked map is still being built in the background
    MapData lobbyNext_;           // the map being waited for
    std::string lobbyNextName_;
    // A free spot with floor under it, as close to `want` as possible; false if there is none nearby.
    bool lobbySpot(Vec3 want, const std::vector<Vec3>& taken, Vec3& out) const;

    // Sound
    Audio audio_;
    struct SoundState {  // last tick's values: sounds play when something changes
        bool valid = false, alive = true, grounded = true, results = false;
        float fallSpeed = 0, stride = 0, scan = 0, clone = 0;
        std::array<float, 2> reload{0, 0};
        uint8_t slot = 0, grenades = 0, round = 1;
        net::MatchPhase phase = net::MatchPhase::Countdown;
        int countdown = -1;
    } heard_;
    void updateSounds(float dt);
    void playEcho(const Echo& e);
    void playHit(const net::HitConfirm& h);
    void playKill(const net::KillInfo& k);
    // Browser version: one-click start, training, levels (sim/Progress.h, sim/Training.h)
    void drawWebMenu();
    void quickPlay();
    void startTraining();
    void endTraining();
    void updateTraining(float dt);
    void drawTraining(ImDrawList* dl);
    void drawLevel(float width);
    void drawNews();
    void addNews(const std::vector<Reward>& got);
    void setPersonalColor(int color);
    Training training_;
    bool trained_ = false;
    bool trainingHit_ = false, trainingKill_ = false;
    float trainingYaw_ = 0;
    Vec3 trainingPos_, trainingTarget_;
    float trainingTargetYaw_ = 0;
    Progress progress_;
    int personalColor_ = 0;
    int matchXp_ = 0;                      // earned in this match, for the results
    std::vector<std::string> news_;        // "Unlocked: Farmer"
    double newsAt_ = -100;
    std::string lastMap_;                  // the map picked last time
    bool charactersDue_ = false;
    MapData lobbyMap_;
    CollisionWorld lobbyWorld_;
    int lobbyScene_ = -1;
    std::string lobbyMapName_;    // what lobbyMap_ was loaded for ("" = nothing yet)
    bool lobbyMapKnown_ = false;  // false: the host's map is not on this PC
    Vec3 lobbyCamFeet_;
    float lobbyCamYaw_ = 0;
    Vec3 overviewCentre_;
    float overviewRadius_ = 20;
    bool mapView_ = false;        // the panel is hidden and the camera circles the map

    char nameBuf_[32] = {};
    char addressBuf_[64] = {};
    ImFont* titleFont_ = nullptr;
    float uiScale_ = 1.0f;
};

} // namespace at
