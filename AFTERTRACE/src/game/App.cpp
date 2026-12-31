#include "game/App.h"
#include "asset/Obj.h"
#include "core/Build.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "platform/Ui.h"

#include <imgui.h>
#include <DirectXMath.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>

namespace at {

using DirectX::XMFLOAT3;
using DirectX::XMFLOAT4;

namespace {

constexpr float kPi = 3.14159265f;

// Neon-on-navy palette shared by all screens.
const ImVec4 kAccent(0.20f, 0.85f, 1.00f, 1.0f);
const ImVec4 kAccentDim(0.10f, 0.45f, 0.60f, 1.0f);
const ImVec4 kMagenta(1.00f, 0.30f, 0.85f, 1.0f);
const ImVec4 kMuted(0.62f, 0.66f, 0.78f, 1.0f);
const ImVec4 kGood(0.35f, 1.00f, 0.55f, 1.0f);
const ImVec4 kWarn(1.00f, 0.70f, 0.25f, 1.0f);

bool beginPanel(const char* id, float width, float height) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    return ImGui::Begin(id, nullptr,
                        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
}

// The lobby panel sits at the left so the map and your character stay visible beside it.
constexpr float kLobbyPanelWidth = 800.0f, kLobbyPanelMargin = 24.0f;

bool beginLobbyPanel(float s) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + kLobbyPanelMargin * s, vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.0f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(kLobbyPanelWidth * s, 760 * s), ImGuiCond_Always);
    return ImGui::Begin("##lobby", nullptr,
                        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
}

bool bigButton(const char* label, float width) {
    return ImGui::Button(label, ImVec2(width, ImGui::GetFrameHeight() * 1.5f));
}

void heading(ImFont* font, const char* text) {
    ImGui::PushFont(font, 40.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

} // namespace

// ============================================================================ setup

bool App::init(Config* config, Renderer* renderer, Window* window, Input* input, const std::wstring& baseDir,
               const std::wstring& userDir, const LaunchOptions& options) {
    config_ = config;
    renderer_ = renderer;
    window_ = window;
    input_ = input;
    baseDir_ = baseDir;
    userDir_ = userDir;
    options_ = options;
    debugShowPlayers_ = options.debugPlayers;

    if (!net_.init()) return false;
    loadUserSettings();
    if (!options_.name.empty()) snprintf(nameBuf_, sizeof(nameBuf_), "%s", options_.name.c_str());
    if (options_.outfit >= 0) outfit_ = options_.outfit % kOutfitCount;

    hostEcho_ = EchoSettings::fromConfig(*config_);
    std::string menuMapFile = config_->getString("map.default", "ruins_courtyard.map");
    if (!loadMap(mapPath(menuMapFile), menuMap_)) return false;
    menuScene_ = scenes_.use(*renderer_, menuMap_);
    // Without the character model the game still runs: echoes fall back to glowing box figures.
    chars_.load(*renderer_, baseDir_ + L"assets\\models\\characters\\");
    guns_.load(*renderer_, baseDir_ + L"assets\\models\\guns\\");
    {
        ModelData grenade;
        std::string err;
        if (loadObj(baseDir_ + L"assets\\models\\pickups\\Pickup_Tank.obj", grenade, err))
            grenadeModel_ = renderer_->createModel(grenade);
        else
            logf("Grenade model: %s", err.c_str());
    }
    if (options_.loadoutA >= 0 && options_.loadoutB >= 0 && options_.loadoutA != options_.loadoutB &&
        options_.loadoutA < kWeaponCount && options_.loadoutB < kWeaponCount)
        loadout_ = {static_cast<uint8_t>(options_.loadoutA), static_cast<uint8_t>(options_.loadoutB)};

    setupImGui();
    applyDisplay();
    audio_.init(baseDir_ + L"assets\\audio\\", options_.mute);
    audio_.setVolumes(settings_.masterVolume, settings_.effectsVolume);
    // Build every map's scene in the background now, so picking one in the lobby does not freeze the game.
    for (const std::string& file : listMaps(baseDir_ + L"assets\\maps\\")) {
        MapData m;
        if (loadMap(mapPath(file), m)) scenes_.prepare(*renderer_, m);
    }

    // First launch: open the guide (not for scripted test runs).
    creditsOpen_ = options_.credits;
    if (options_.settingsTab >= 0) {
        settingsOpen_ = true;
        settingsTab_ = options_.settingsTab;
    }
    if (options_.howToPage >= 0) howTo_.open(options_.howToPage);
    else if (!kWebVersion && !tutorialSeen_ && !options_.host && !options_.practice && options_.join.empty() && options_.settingsTab < 0 && !options_.credits)
        howTo_.open();
    if (options_.host || options_.practice) hostGame(options_.practice);
    else if (!options_.join.empty()) joinGame(options_.join);
    return true;
}

void App::shutdown() {
    leaveSession();
    scenes_.waitAll();
    audio_.shutdown();
    browser_.stop();
    uiShutdown(*window_);
    ImGui::DestroyContext();
}

void App::setupImGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // no imgui.ini next to the exe
    titleFont_ = uiInit(*window_, *renderer_).title;
    dpiScale_ = uiDpiScale(*window_);
    applyStyle();
}

void App::applyStyle() {
    uiScale_ = dpiScale_ * settings_.uiScale;
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    ImGui::StyleColorsDark();
    style.WindowRounding = 10;
    style.FrameRounding = 6;
    style.GrabRounding = 6;
    style.WindowPadding = ImVec2(22, 20);
    style.FramePadding = ImVec2(12, 7);
    style.ItemSpacing = ImVec2(10, 10);
    style.WindowBorderSize = 1;
    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.03f, 0.04f, 0.10f, 0.92f);
    c[ImGuiCol_PopupBg] = ImVec4(0.04f, 0.05f, 0.12f, 0.97f);
    c[ImGuiCol_Border] = kAccentDim;
    c[ImGuiCol_FrameBg] = ImVec4(0.08f, 0.10f, 0.20f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.12f, 0.16f, 0.30f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.14f, 0.20f, 0.36f, 1.0f);
    c[ImGuiCol_Button] = ImVec4(0.07f, 0.30f, 0.42f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.10f, 0.48f, 0.64f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.14f, 0.62f, 0.80f, 1.0f);
    c[ImGuiCol_Header] = ImVec4(0.10f, 0.30f, 0.42f, 1.0f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.12f, 0.40f, 0.55f, 1.0f);
    c[ImGuiCol_CheckMark] = kAccent;
    c[ImGuiCol_TableHeaderBg] = ImVec4(0.06f, 0.09f, 0.18f, 1.0f);
    c[ImGuiCol_Separator] = kAccentDim;
    style.ScaleAllSizes(uiScale_);
    style.FontScaleDpi = uiScale_;
}

std::wstring App::mapPath(const std::string& file) const {
    return baseDir_ + L"assets\\maps\\" + std::wstring(file.begin(), file.end());
}

void App::loadUserSettings() {
    Config user;
    user.load(userDir_ + L"user.cfg");
    std::string fallback = "Player" + std::to_string(100 + GetTickCount() % 900);
    snprintf(nameBuf_, sizeof(nameBuf_), "%s", user.getString("player.name", fallback).c_str());
    snprintf(addressBuf_, sizeof(addressBuf_), "%s", user.getString("join.last_address", "").c_str());
    outfit_ = user.getInt("player.outfit", static_cast<int>(GetTickCount() / 7 % kOutfitCount));
    outfit_ = ((outfit_ % kOutfitCount) + kOutfitCount) % kOutfitCount;
    const int a = user.getInt("player.weapon1", 0), b = user.getInt("player.weapon2", 1);
    if (a != b && a >= 0 && b >= 0 && a < kWeaponCount && b < kWeaponCount)
        loadout_ = {static_cast<uint8_t>(a), static_cast<uint8_t>(b)};
    settings_.load(user, *config_);
    reduceFlashes_ = user.getInt("fx.reduce_flashes", 0) != 0;
    tutorialSeen_ = user.getInt("ui.tutorial_seen", 0) != 0;
    matchTips_ = user.getInt("ui.match_tips", 1) != 0;
    matchMinutes_ = std::clamp(user.getInt("match.minutes", config_->getInt("match.duration_seconds", 360) / 60), 0, 30);
    matchRounds_ = user.getInt("match.rounds", 1);
    if (matchRounds_ != 3 && matchRounds_ != 5) matchRounds_ = 1;
    lanBots_ = std::clamp(user.getInt("bots.lan", 0), 0, net::kMaxPlayers - 1);
    practiceBots_ = std::clamp(user.getInt("bots.practice", 3), 1, net::kMaxPlayers - 1);
    botSkill_ = std::clamp(user.getInt("bots.skill", kWebVersion ? 0 : 1), 0, 2);
    if (kWebVersion) {
        matchMinutes_ = std::clamp(user.getInt("match.minutes", 5), 1, 30);
        trained_ = user.getInt("web.trained", 0) != 0;
        progress_.set(user.getInt("web.xp", 0), user.getInt("web.last_day", 0));
        personalColor_ = std::clamp(user.getInt("web.color", 0), 0, 7);
        lastMap_ = user.getString("web.map", "");
        if (user.getString("player.outfit", "").empty()) outfit_ = 3;
        if (!progress_.outfitUnlocked(outfit_)) outfit_ = 3;
        if (!progress_.colorUnlocked(personalColor_)) personalColor_ = 0;
    }
}

void App::saveUserSettings() {
    std::ofstream out(filePath(userDir_ + L"user.cfg"));
    out << "# AFTERTRACE player settings (written by the game)\n";
    out << "player.name = " << net::sanitizeName(nameBuf_, "Player") << "\n";
    out << "join.last_address = " << addressBuf_ << "\n";
    out << "player.outfit = " << outfit_ << "\n";
    out << "player.weapon1 = " << static_cast<int>(loadout_[0]) << "\n";
    out << "player.weapon2 = " << static_cast<int>(loadout_[1]) << "\n";
    out << "fx.reduce_flashes = " << (reduceFlashes_ ? 1 : 0) << "\n";
    out << "ui.tutorial_seen = " << (tutorialSeen_ ? 1 : 0) << "\n";
    out << "ui.match_tips = " << (matchTips_ ? 1 : 0) << "\n";
    out << "match.minutes = " << matchMinutes_ << "\n";
    out << "match.rounds = " << matchRounds_ << "\n";
    settings_.save(out);
    out << "bots.lan = " << lanBots_ << "\n";
    out << "bots.practice = " << practiceBots_ << "\n";
    out << "bots.skill = " << botSkill_ << "\n";
    if (kWebVersion) {
        out << "web.trained = " << (trained_ ? 1 : 0) << "\n";
        out << "web.xp = " << progress_.xp() << "\n";
        out << "web.last_day = " << progress_.lastDay() << "\n";
        out << "web.color = " << personalColor_ << "\n";
        if (!lastMap_.empty()) out << "web.map = " << lastMap_ << "\n";
    }
    out.close();
    keepUserFiles();
}

// ============================================================================ sessions

void App::applyBots() {
    if (!host_) return;
    const int count = host_->practice() ? practiceBots_ : lanBots_;
    const auto skill = static_cast<net::BotSkill>(std::clamp(botSkill_, 0, 2));
    std::vector<uint8_t> here;  // browser version: some characters may still be downloading
    for (int i = 0; i < kOutfitCount; ++i)
        if (chars_.outfitLoaded(i)) here.push_back(static_cast<uint8_t>(i));
    host_->setBotOutfits(kWebVersion ? here : std::vector<uint8_t>{});
    host_->setBots(count, skill, net::BotParams::fromConfig(*config_, skill), kOutfitCount);
}

// Every assets\maps\*.map that loads: what a host can pick, and how a client finds the host's map by name.
void App::listMapChoices() {
    mapChoices_.clear();
    mapChoice_ = 0;
    lobbyMapName_.clear();
    mapView_ = options_.mapView;
    const std::string wanted = !options_.map.empty() ? options_.map : !lastMap_.empty() ? lastMap_ : config_->getString("map.default", "ruins_courtyard.map");
    for (const std::string& file : listMaps(baseDir_ + L"assets\\maps\\")) {
        MapData m;
        if (!loadMap(mapPath(file), m)) continue;
        if (file == wanted) mapChoice_ = static_cast<int>(mapChoices_.size());
        mapChoices_.push_back({file, m.name.empty() ? file : m.name});
    }
}

void App::hostGame(bool practice) {
    saveUserSettings();
    leaveSession();
    net::HostSettings hs;
    hs.practice = practice;
    hs.port = static_cast<uint16_t>(config_->getInt("net.game_port", net::kDefaultGamePort));
    hs.discoveryPort = static_cast<uint16_t>(config_->getInt("net.discovery_port", net::kDefaultDiscoveryPort));
    hs.maxPlayers = config_->getInt("net.max_players", net::kMaxPlayers);
    hs.hostName = net::sanitizeName(nameBuf_, "Host");
    hs.hostOutfit = static_cast<uint8_t>(outfit_);
    hs.hostLoadout = loadout_;
    host_ = std::make_unique<net::HostServer>();
    std::string error;
    if (!host_->start(hs, error)) {
        host_.reset();
        errorText_ = error;
        screen_ = Screen::MainMenu;
        return;
    }
    localAddresses_ = net::localIPv4Addresses();
    listMapChoices();
    if (!mapChoices_.empty()) host_->setLobbyMapName(mapChoices_[static_cast<size_t>(mapChoice_)].second);
    if (options_.bots >= 0) (practice ? practiceBots_ : lanBots_) = std::clamp(options_.bots, practice ? 1 : 0, net::kMaxPlayers - 1);
    if (options_.botSkill >= 0) botSkill_ = std::clamp(options_.botSkill, 0, 2);
    applyBots();
    screen_ = Screen::Lobby;
}

void App::joinGame(const std::string& addressIn) {
    saveUserSettings();
    leaveSession();
    std::string address = addressIn;
    uint16_t port = static_cast<uint16_t>(config_->getInt("net.game_port", net::kDefaultGamePort));
    size_t colon = address.find(':');
    if (colon != std::string::npos) {
        port = static_cast<uint16_t>(std::atoi(address.c_str() + colon + 1));
        address.resize(colon);
    }
    client_ = std::make_unique<net::GameClient>();
    std::string error;
    if (!client_->connect(address, port, net::sanitizeName(nameBuf_, "Player"), error)) {
        client_.reset();
        errorText_ = error;
        screen_ = Screen::MainMenu;
        return;
    }
    client_->setOutfit(static_cast<uint8_t>(outfit_));
    client_->setLoadout(loadout_);
    listMapChoices();
    browser_.stop();
    connectingTo_ = address + ":" + std::to_string(port);
    clientReady_ = false;
    screen_ = Screen::Connecting;
}

void App::leaveSession(const std::string& error) {
    setCaptured(false);
    pauseOpen_ = false;
    others_.clear();
    if (host_) host_->stop();
    host_.reset();
    if (client_) client_->disconnect();
    client_.reset();
    screen_ = Screen::MainMenu;
    training_.stop();
    if (!error.empty()) errorText_ = error;
}

void App::beginMatch(const net::MatchStart& start) {
    std::wstring path = mapPath(start.mapFile);
    std::string bytes;
    if (!readMapBytes(path, bytes) || net::fnv1a(bytes.data(), bytes.size()) != start.mapHash || !loadMap(path, matchMap_)) {
        logf("Match: map %s missing or different from the host's", start.mapFile.c_str());
        if (client_) client_->fail(net::DisconnectReason::MapMismatch);
        return;
    }
    mapView_ = false;
    matchWorld_.build(matchMap_.collisionBoxes());
    matchScene_ = scenes_.use(*renderer_, matchMap_);
    net::MatchStart localStart = start;
    if (options_.lookYawDeg > -999) localStart.spawnYaw = options_.lookYawDeg * 3.14159265f / 180.0f;
    local_.reset(localStart, &matchWorld_);
    local_.setKeys({settings_.key(Action::Forward), settings_.key(Action::Back), settings_.key(Action::Left),
                    settings_.key(Action::Right), settings_.key(Action::Fire)});
    if (options_.lookPitchDeg != 0) local_.setPitch(options_.lookPitchDeg * 3.14159265f / 180.0f);
    matchDebugPlayers_ = start.debugShowPlayers;
    others_.clear();
    grenadeViews_.clear();
    snares_.clear();
    revealed_.clear();
    corpses_.clear();
    corpseSeconds_ = std::clamp(config_->getFloat("combat.corpse_seconds", 3.0f), 0.0f, 10.0f);
    pickupMask_ = 0;
    echoView_.clear();
    echoView_.setSettings(start.echo);
    matchCombat_ = start.combat;
    matchRules_ = start.rules;
    matchPhase_ = start.rules.countdown > 0 ? net::MatchPhase::Countdown : net::MatchPhase::Playing;
    phaseEndTick_ = 0;
    round_ = 1;
    roundWinner_ = 255;
    hud_.setRounds(start.rules.rounds, 1);
    showResults_ = false;
    replay_ = {};
    hud_.reset(start.combat, host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 0));
    hud_.setReduceFlashes(reduceFlashes_);
    if (kWebVersion) hud_.setPersonalColor(playerColor(static_cast<uint8_t>(personalColor_)));
    matchXp_ = 0;
    haveClock_ = false;
    pauseOpen_ = false;
    matchTicks_ = 0;
    heard_ = {};
    screen_ = Screen::Match;
    if (window_->focused()) setCaptured(true);
    logf("Match %u: %s", start.matchId, matchMap_.name.c_str());
}

void App::hostStartMatch() {
    if (!host_) return;
    std::string file = mapChoices_.empty() ? config_->getString("map.default", "ruins_courtyard.map")
                                           : mapChoices_[static_cast<size_t>(mapChoice_)].first;
    net::MatchRules rules;
    rules.countdown = config_->getFloat("match.countdown_seconds", 3.0f);
    rules.duration = options_.matchSeconds >= 0 ? options_.matchSeconds : matchMinutes_ * 60.0f;
    rules.suddenDeath = config_->getFloat("match.sudden_death_seconds", 60.0f);
    rules.rounds = static_cast<uint8_t>(rules.duration > 0 ? matchRounds_ : 1);
    if (options_.rounds > 0) rules.rounds = static_cast<uint8_t>(std::clamp(options_.rounds, 1, 9));
    rules.roundBreak = config_->getFloat("match.round_break_seconds", 5.0f);
    if (training_.on()) {
        rules = {};  // no clock, no countdown
        file = config_->getString("map.default", "ruins_courtyard.map");
    }
    host_->setMatchRules(rules);
    std::string error;
    host_->setTestGrenades(options_.testGrenades);
    if (!host_->startMatch(file, mapPath(file), MoveParams::fromConfig(*config_), hostEcho_,
                           CombatParams::fromConfig(*config_), debugShowPlayers_, error)) {
        errorText_ = error;
        return;
    }
    beginMatch(host_->matchStartFor(net::HostServer::kLocalId));
}

void App::hostReturnToLobby() {
    if (!host_) return;
    host_->returnToLobby();
    setCaptured(false);
    pauseOpen_ = false;
    screen_ = Screen::Lobby;
}

void App::applyDisplay() {
    window_->setDisplayMode(settings_.fullscreen, settings_.windowW, settings_.windowH);
    renderer_->setVsync(settings_.vsync);
}

void App::setCaptured(bool captured) {
    input_->setCaptured(window_->hwnd(), captured);
    ImGuiIO& io = ImGui::GetIO();
    if (captured) io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
    else io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
}

// ============================================================================ per frame

void App::frame() {
    const double now = net::nowSeconds();

    // Browser version: characters that arrived later load one at a time, outside matches.
    if (charactersDue_ && screen_ != Screen::Match) charactersDue_ = chars_.loadArrived(*renderer_, baseDir_ + L"assets\\models\\characters\\");

    // Networking
    if (host_) {
        host_->service();
        if (options_.autoStartPlayers > 0 && screen_ == Screen::Lobby &&
            host_->lobby().players.size() >= static_cast<size_t>(options_.autoStartPlayers) &&
            host_->allClientsReady())
            hostStartMatch();
    }
    if (client_) {
        client_->service();
        using CS = net::GameClient::State;
        if (client_->state() == CS::Disconnected) {
            leaveSession(net::describe(client_ ? client_->reason() : net::DisconnectReason::None));
        } else {
            if (screen_ == Screen::Connecting && client_->state() == CS::Lobby) {
                screen_ = Screen::Lobby;
                if (options_.autoReady) {
                    clientReady_ = true;
                    client_->setReady(true);
                }
            }
            net::MatchStart start;
            if (client_->takeMatchStart(start)) beginMatch(start);
            if (client_ && client_->takeReturnToLobby()) {
                setCaptured(false);
                pauseOpen_ = false;
                clientReady_ = false;
                screen_ = Screen::Lobby;
            }
        }
    }
    if (screen_ == Screen::Join) browser_.service(now);

    if (input_->pressed(VK_F3) && (screen_ == Screen::Lobby || screen_ == Screen::Match)) {
        echoPanelOpen_ = !echoPanelOpen_;
        if (echoPanelOpen_ && screen_ == Screen::Match) setCaptured(false);  // free the mouse for the sliders
    }

    if (mapView_ && screen_ == Screen::Lobby && !settingsOpen_ && !howTo_.isOpen() && input_->pressed(VK_ESCAPE))
        mapView_ = false;

    // Settings: a key press while rebinding, Esc closes.
    if (settingsOpen_) {
        if (rebinding_ >= 0) {
            const int vk = input_->firstPressed();
            if (vk == VK_ESCAPE) {
                rebinding_ = -1;
            } else if (vk != 0 && bindableKey(vk)) {
                settings_.bind(static_cast<Action>(rebinding_), vk);
                local_.setKeys({settings_.key(Action::Forward), settings_.key(Action::Back), settings_.key(Action::Left),
                                settings_.key(Action::Right), settings_.key(Action::Fire)});
                rebinding_ = -1;
                saveUserSettings();
            }
        } else if (input_->pressed(VK_ESCAPE)) {
            settingsOpen_ = false;
        }
    }

    // Match input: mouse capture, pause menu, look, jump
    if (screen_ == Screen::Match) {
        if (howTo_.isOpen() || settingsOpen_) {
            // The guide and the settings handle Esc themselves (close, back to the pause menu).
        } else if (showResults_) {
            if (input_->captured()) setCaptured(false);  // the results screen needs the mouse
        } else if (input_->pressed(VK_ESCAPE) || (kWebVersion && input_->pressed('P'))) {
            if (pauseOpen_) {
                pauseOpen_ = false;
                setCaptured(true);
            } else {
                pauseOpen_ = true;
                setCaptured(false);
            }
        } else if (!input_->captured() && !pauseOpen_ && window_->focused() && input_->pressed(VK_LBUTTON) &&
                   !ImGui::GetIO().WantCaptureMouse) {
            setCaptured(true);
            local_.blockFireUntilRelease();  // the click that grabs the mouse is not a shot
        }
        if (input_->captured()) {
            const float sens = config_->getFloat("input.mouse_sensitivity", 0.0022f) * settings_.sensitivity;
            local_.look(*input_, sens, settings_.invertY ? -sens : sens);
            auto key = [this](Action act) { return input_->pressed(settings_.key(act)); };
            if (key(Action::Jump)) local_.queueJump();
            if (key(Action::Weapon1)) local_.selectSlot(0);
            if (key(Action::Weapon2)) local_.selectSlot(1);
            if (key(Action::SwapWeapon) || input_->wheel() != 0) local_.toggleSlot();
            if (key(Action::Scan)) local_.queueAbility(net::kButtonScan);
            if (key(Action::Clone)) local_.queueAbility(net::kButtonClone);
            if (key(Action::Grenade)) local_.queueAbility(net::kButtonGrenade);
        }
    } else if (input_->captured()) {
        setCaptured(false);
    }
}

void App::tick(float dt) {
    if (screen_ != Screen::Match) {
        if (host_) host_->tick(dt);
        return;
    }
    const bool active = ((input_->captured() && !pauseOpen_) || options_.autoWalk) && !inputFrozen();
    Input scripted;
    if (options_.autoWalk) scripted.onKey(static_cast<UINT>(settings_.key(Action::Forward)), true);
    if (options_.autoFire) scripted.onKey(static_cast<UINT>(settings_.key(Action::Fire)), true);
    if (options_.autoScanAt >= 0 && matchTicks_ == static_cast<uint32_t>(options_.autoScanAt * kTickRate))
        local_.queueAbility(net::kButtonScan);
    if (options_.autoCloneAt >= 0 && matchTicks_ == static_cast<uint32_t>(options_.autoCloneAt * kTickRate))
        local_.queueAbility(net::kButtonClone);
    if (options_.autoGrenadeAt >= 0 && matchTicks_ == static_cast<uint32_t>(options_.autoGrenadeAt * kTickRate))
        local_.queueAbility(net::kButtonGrenade);
    if (options_.testHitsAt >= 0) {  // HUD check only: the host decided nothing here
        const uint32_t t0 = static_cast<uint32_t>(options_.testHitsAt * kTickRate);
        const struct { float at; uint8_t flags, damage; } fake[] = {
            {0.0f, 1, 18}, {0.15f, 1, 18}, {0.8f, 1 | 4, 54}, {1.6f, 1 | 2, 30}};
        for (const auto& f : fake)
            if (matchTicks_ == t0 + static_cast<uint32_t>(f.at * kTickRate)) {
                hud_.onHitConfirm({f.flags, f.damage});
                playHit({f.flags, f.damage});
                if (f.flags & 2) {  // and a fallen body 4 m ahead, facing you
                    net::KillInfo k;
                    k.victim = 1;
                    k.pos = local_.state().pos + aimDirection(local_.yaw(), 0) * 4.0f;
                    k.yaw = local_.yaw() + 3.14159265f;
                    addCorpse(k);
                }
            }
    }
    const bool useScript = options_.autoWalk || options_.autoFire;
    const bool scriptedAbility = options_.autoScanAt >= 0 || options_.autoCloneAt >= 0 || options_.autoGrenadeAt >= 0;
    net::InputCmd cmd =
        local_.step(useScript ? scripted : *input_, active || ((options_.autoFire || scriptedAbility) && !inputFrozen()), dt);
    if (local_.takeFired()) {
        // Our own shot shows at once (prediction); the host decides what it hit.
        const PlayerState& st = local_.state();
        const uint8_t me = host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 0);
        const int weapon = st.weapons.weapon();
        audio_.play(weapon == 2 ? "shot_rail" : weapon == 1 ? "shot_scatter" : "shot_pistol");
        shotDirections(matchCombat_.weapons[static_cast<size_t>(weapon)], cmd.yaw, cmd.pitch,
                       shotSeed(me, st.weapons.shots), shotDirs_);
        const Camera cam = local_.camera(1.0f, settings_.fov);
        const Vec3 eye{cam.pos.x, cam.pos.y, cam.pos.z};
        hud_.onLocalShot(weapon, guns_.firstPersonMuzzle(cam, hud_.gunPose(st.weapons)), eye, shotDirs_, matchWorld_);
    }
    hud_.update(dt, lengthXZ(local_.state().vel), local_.state().grounded);

    // Every 2 s, log positions so host and client logs can be compared after a test session.
    if (++matchTicks_ % 120 == 0) {
        const Vec3 p = local_.state().pos;
        logf("Pos: me (%.3f, %.3f, %.3f) corrections %u", p.x, p.y, p.z, local_.corrections());
        if (host_)
            for (const net::PlayerSnapshot& s : host_->livePositions())
                logf("Pos: host sees player %u at (%.3f, %.3f, %.3f)", s.id, s.pos.x, s.pos.y, s.pos.z);
    }

    if (host_) {
        host_->submitLocalInput(cmd);
        host_->tick(dt);
        const net::Snapshot snap = host_->snapshotFor(net::HostServer::kLocalId);
        local_.reconcile(snap, dt);
        matchPhase_ = snap.phase;
        phaseEndTick_ = snap.phaseEndTick;
        applyRoundState(snap);
        if (host_->takeLocalResult(result_)) {
            showResults_ = true;
            pauseOpen_ = false;
            if (kWebVersion) {
                int earned = 0;
                const int today = static_cast<int>(std::time(nullptr) / 86400);
                addNews(progress_.finishMatch(result_.winner == net::HostServer::kLocalId, today, earned));
                matchXp_ += earned;
                saveUserSettings();
            }
        }
        hud_.setStatus(snap.health, snap.spawnProtected, snap.respawnTicks, snap.self.alive);
        applyGrenadeState(snap, net::nowSeconds(), dt);
        pollCombatEvents();
        for (Echo& e : host_->takeLocalEchoes()) echoView_.add(std::move(e));
        if (matchDebugPlayers_) {
            std::vector<OtherView> next;
            for (const net::PlayerSnapshot& p : host_->livePositions())
                if (p.id != net::HostServer::kLocalId) {
                    OtherView v{p.id, p.pos, p.pos, 0};
                    trackMotion(v, others_, dt);
                    next.push_back(v);
                }
            others_ = next;
        }
    } else if (client_) {
        client_->sendInput(cmd);
        for (Echo& e : client_->takeEchoes()) echoView_.add(std::move(e));
        EchoSettings es;
        if (client_->takeEchoSettings(es)) echoView_.setSettings(es);
        net::Snapshot snap;
        pollCombatEvents();
        if (client_->takeMatchResult(result_)) {
            showResults_ = true;
            pauseOpen_ = false;
        }
        if (client_->takeSnapshot(snap)) {
            local_.reconcile(snap, dt);
            matchPhase_ = snap.phase;
            phaseEndTick_ = snap.phaseEndTick;
            applyRoundState(snap);
            hud_.setStatus(snap.health, snap.spawnProtected, snap.respawnTicks, snap.self.alive);
            const double now = net::nowSeconds();
            // Host clock estimate: follow the fastest-arriving snapshots, drift slowly otherwise.
            const double sample = static_cast<double>(snap.serverTick) - now * kTickRate;
            if (!haveClock_ || sample > clockOffsetTicks_) clockOffsetTicks_ = sample;
            else clockOffsetTicks_ += (sample - clockOffsetTicks_) * 0.02;
            haveClock_ = true;
            applyGrenadeState(snap, now, net::kSnapshotEveryTicks / 60.0f);
            std::vector<OtherView> next;
            for (const net::PlayerSnapshot& p : snap.others) {
                OtherView v{p.id, p.pos, p.pos, now};
                for (const OtherView& o : others_) {
                    if (o.id != p.id) continue;
                    float t = static_cast<float>(std::clamp((now - o.received) / (net::kSnapshotEveryTicks / 60.0), 0.0, 1.0));
                    v.prev = lerp(o.prev, o.current, t);
                }
                trackMotion(v, others_, net::kSnapshotEveryTicks / 60.0f);
                next.push_back(v);
            }
            others_ = next;
        }
    }
    updateSounds(dt);
    if (training_.on()) updateTraining(dt);
}

// ============================================================================ sound

void App::updateSounds(float dt) {
    const PlayerState& st = local_.state();
    SoundState& h = heard_;
    const float left = phaseEndTick_ > 0 ? (static_cast<float>(phaseEndTick_) - serverNowTick(0.0f)) / kTickRate : -1.0f;
    const int secs = left > 0 ? static_cast<int>(std::ceil(left)) : -1;
    const uint8_t me = host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 0);
    if (h.valid) {
        // Your own body, weapon and abilities.
        if (st.alive && !h.alive) audio_.play("respawn");
        if (st.alive && h.alive && round_ == h.round) {
            if (h.grounded && !st.grounded && st.vel.y > 3.0f) audio_.play("jump");
            if (!h.grounded && st.grounded && h.fallSpeed > 4.0f)
                audio_.play("land", std::clamp(h.fallSpeed / 12.0f, 0.4f, 1.0f));
            h.stride = st.grounded ? h.stride + lengthXZ(st.vel) * dt : 0.0f;
            if (h.stride > 2.4f) {
                h.stride = 0;
                audio_.play("step");
            }
            const size_t slot = st.weapons.slot & 1;
            if (st.weapons.slot != h.slot) audio_.play("swap");
            if (st.weapons.reload[slot] > 0 && h.reload[slot] <= 0) audio_.play("reload");
            if (st.weapons.reload[slot] <= 0 && h.reload[slot] > 0) audio_.play("reload_done");
            if (st.abilities.scan > h.scan + 1.0f) audio_.play("scan");
            if (st.abilities.clone > h.clone + 1.0f) audio_.play("clone");
            if (st.grenades < h.grenades) audio_.play("throw");
            if (st.grenades > h.grenades) audio_.play("pickup");
        }
        // Match flow.
        if (matchPhase_ == net::MatchPhase::Countdown && secs > 0 && secs != h.countdown) audio_.play("countdown");
        if (matchPhase_ == net::MatchPhase::Playing && matchRules_.duration > 0 && secs > 0 && secs <= 10 &&
            secs != h.countdown)
            audio_.play("last_seconds");
        if (matchPhase_ != h.phase) {
            if (matchPhase_ == net::MatchPhase::Playing) audio_.play("go");
            if (matchPhase_ == net::MatchPhase::SuddenDeath) audio_.play("sudden_death");
            if (matchPhase_ == net::MatchPhase::RoundOver)
                audio_.play(roundWinner_ == 255 ? "draw" : roundWinner_ == me ? "round_win" : "round_lose");
        }
        if (showResults_ && !h.results)
            audio_.play(result_.winner == 255 ? "draw" : result_.winner == me ? "victory" : "defeat");
    } else if (matchPhase_ == net::MatchPhase::Countdown) {
        audio_.play("countdown");
    }
    h.valid = true;
    h.alive = st.alive;
    h.grounded = st.grounded;
    h.fallSpeed = -st.vel.y;
    h.slot = st.weapons.slot;
    h.reload = st.weapons.reload;
    h.scan = st.abilities.scan;
    h.clone = st.abilities.clone;
    h.grenades = st.grenades;
    h.round = round_;
    h.phase = matchPhase_;
    h.countdown = secs;
    h.results = showResults_;
}

void App::playHit(const net::HitConfirm& h) {
    if (h.flags & 3) trainingHit_ = true;
    if (h.flags & 2) trainingKill_ = true;
    if (h.flags & 2) audio_.play("kill");
    else if (h.flags & 4) audio_.play("headshot");
    else if (h.flags & 1) audio_.play("hit");
    else if (h.flags & 8) audio_.play("blocked");
}

// A body falling: heard only by those who can see it (your own elimination has its own sound).
void App::playKill(const net::KillInfo& k) {
    const uint8_t me = host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 0);
    if (k.victim == me) {
        audio_.play("death");
        return;
    }
    if (kWebVersion && k.killer == me && !training_.on()) {
        addNews(progress_.add(Progress::kPerKill));
        matchXp_ += Progress::kPerKill;
        saveUserSettings();
    }
    const Vec3 eye = local_.state().pos + Vec3{0, 1.6f, 0};
    if (!matchWorld_.segmentBlocked(eye, k.pos + Vec3{0, 0.9f, 0})) audio_.playAt("body", k.pos);
}

// Echoes sound like what they show, but lower and muffled. A Phantom Clone's echoes sound exactly like real ones.
void App::playEcho(const Echo& e) {
    const Vec3 at = e.pos + Vec3{0, 1.0f, 0};
    switch (e.type) {
    case EchoType::Move: audio_.playAt("echo_steps", at, true); break;
    case EchoType::Jump: audio_.playAt("jump", at, true, 1.6f); break;
    case EchoType::Idle: audio_.playAt("echo_idle", at, true); break;
    case EchoType::Shot: audio_.playAt(e.detail == 2 ? "shot_rail" : e.detail == 1 ? "shot_scatter" : "shot_pistol", at, true); break;
    case EchoType::Damage: audio_.playAt(e.detail ? "body" : "hurt", at, true); break;
    case EchoType::Ability: audio_.playAt("scan", at, true); break;
    default: break;
    }
}

// ============================================================================ rendering

void App::applyGrenadeState(const net::Snapshot& snap, double now, float dt) {
    pickupMask_ = snap.pickups;
    for (const SnareZone& z : snap.snares) {
        const bool known = std::any_of(snares_.begin(), snares_.end(), [&](const SnareZone& o) { return o.id == z.id; });
        if (!known) audio_.playAt("snare_burst", z.center);  // everyone sees the dome, so everyone may hear it
    }
    snares_ = snap.snares;
    local_.setSnares(snares_);
    auto blend = [&](double received) {
        return host_ ? 1.0f
                     : static_cast<float>(std::clamp((now - received) / (net::kSnapshotEveryTicks / 60.0), 0.0, 1.0));
    };
    std::vector<GrenadeView> grenades;
    for (const GrenadeShot& g : snap.grenades) {
        GrenadeView v{g.id, g.owner, g.pos, g.pos, now};
        for (const GrenadeView& o : grenadeViews_)
            if (o.id == g.id) v.prev = lerp(o.prev, o.current, blend(o.received));
        grenades.push_back(v);
    }
    grenadeViews_ = grenades;
    std::vector<OtherView> revealed;
    for (const net::PlayerSnapshot& p : snap.revealed) {
        OtherView v{p.id, p.pos, p.pos, now};
        for (const OtherView& o : revealed_)
            if (o.id == p.id) v.prev = lerp(o.prev, o.current, blend(o.received));
        trackMotion(v, revealed_, dt);
        revealed.push_back(v);
    }
    revealed_ = revealed;
}

// Pick-ups on the map, grenades in flight, Snare zones (dome + shrinking timer ring) and the players
// standing in them (drawn live, solid, in their colour, with a marker over the head).
void App::renderGrenades(float nowTick, float timeSeconds, std::vector<FxVertex>& out) {
    const XMFLOAT4 amber{1.0f, 0.55f, 0.12f, 1.0f};
    const double now = net::nowSeconds();
    auto modelAt = [&](Vec3 p, float scale, float yaw) {
        if (grenadeModel_ < 0) return;
        DirectX::XMFLOAT4X4 w;
        DirectX::XMStoreFloat4x4(&w, DirectX::XMMatrixScaling(scale, scale, scale) * DirectX::XMMatrixRotationY(yaw) *
                                         DirectX::XMMatrixTranslation(p.x, p.y, p.z));
        ModelStyle style;
        style.emissive = 0.35f;
        renderer_->drawModelStatic(grenadeModel_, w, style);
    };
    for (size_t i = 0; i < matchMap_.pickups.size() && i < 32; ++i) {
        if (!(pickupMask_ & (1u << i))) continue;
        const Vec3 at{matchMap_.pickups[i].x, matchMap_.pickups[i].y, matchMap_.pickups[i].z};
        const float bob = 0.08f * std::sin(timeSeconds * 2.4f + static_cast<float>(i));
        modelAt(at + Vec3{0, 0.35f + bob, 0}, 1.9f, timeSeconds * 1.3f + static_cast<float>(i));
        fx::addRing(out, at, 0.55f + 0.05f * std::sin(timeSeconds * 3.0f), 0.08f, {amber.x, amber.y, amber.z, 0.8f});
        fx::addBox(out, at + Vec3{0, 1.4f, 0}, {0.05f, 2.8f, 0.05f}, 0, {amber.x, amber.y, amber.z, 0.35f}, 5.0f);
    }
    for (const GrenadeView& g : grenadeViews_) {
        const float t = host_ ? 1.0f
                              : static_cast<float>(std::clamp((now - g.received) / (net::kSnapshotEveryTicks / 60.0), 0.0, 1.0));
        const Vec3 p = lerp(g.prev, g.current, t);
        modelAt(p + Vec3{0, -0.2f, 0}, 1.4f, timeSeconds * 9.0f);
        fx::addBox(out, p, {0.18f, 0.18f, 0.18f}, timeSeconds * 5.0f, {amber.x, amber.y, amber.z, 0.9f}, 5.0f);
    }
    const float radius = matchCombat_.grenadeRadius;
    for (const SnareZone& z : snares_) {
        const float total = static_cast<float>(z.endTick - z.startTick);
        const float age = nowTick - static_cast<float>(z.startTick);
        const float left = std::clamp(1.0f - age / std::max(total, 1.0f), 0.0f, 1.0f);
        const float grow = std::clamp(age / 12.0f, 0.15f, 1.0f);              // expands over 0.2 s
        const float fade = std::clamp((static_cast<float>(z.endTick) - nowTick) / 45.0f, 0.0f, 1.0f);
        const float flash = std::clamp(1.0f - age / 20.0f, 0.0f, 1.0f);       // bright burst
        fx::addDome(out, z.center, radius * grow, {amber.x, amber.y, amber.z, (0.55f + flash) * fade});
        Vec3 ground = z.center;
        fx::addRing(out, ground, radius * grow, 0.18f, {amber.x, amber.y, amber.z, 0.9f * fade});
        // Timer: a second ring shrinks to the centre as the zone runs out.
        fx::addRing(out, ground, std::max(0.05f, radius * left), 0.1f, {1.0f, 0.9f, 0.6f, 0.9f * fade});
    }
    for (const OtherView& o : revealed_) {
        const float t = host_ ? 1.0f
                              : static_cast<float>(std::clamp((now - o.received) / (net::kSnapshotEveryTicks / 60.0), 0.0, 1.0));
        const Vec3 p = lerp(o.prev, o.current, t);
        const XMFLOAT3 c = playerColor(o.id);
        if (chars_.loaded()) {
            ModelStyle style;
            style.tint = {0.4f + c.x * 0.6f, 0.4f + c.y * 0.6f, 0.4f + c.z * 0.6f, 1};
            style.emissive = 0.45f;
            chars_.draw(*renderer_, outfitOf(o.id), p, o.yaw, o.speed > 0.6f ? CharAnim::Jog : CharAnim::Idle,
                        timeSeconds, style);
        } else {
            BoxInstance b;
            b.center = {p.x, p.y + 0.9f, p.z};
            b.size = {0.7f, 1.8f, 0.7f};
            b.color = {c.x, c.y, c.z, 1.0f};
            b.glow = 1.5f;
            renderer_->drawBoxes({b});
        }
        // Marker over the head: a spinning diamond in the player's colour.
        fx::addBox(out, p + Vec3{0, 2.45f + 0.08f * std::sin(timeSeconds * 4.0f), 0}, {0.4f, 0.4f, 0.4f},
                   timeSeconds * 2.0f + 0.785f, {c.x, c.y, c.z, 1.0f}, 5.0f);
        fx::addBox(out, p + Vec3{0, 1.0f, 0}, {0.9f, 2.0f, 0.9f}, o.yaw, {c.x, c.y, c.z, 0.35f}, 1.0f);  // glow shell
        fx::addRing(out, p, 0.6f, 0.07f, {c.x, c.y, c.z, 0.8f});
    }
}

void App::addCorpse(const net::KillInfo& k) {
    if (corpseSeconds_ <= 0) return;
    corpses_.erase(std::remove_if(corpses_.begin(), corpses_.end(), [&](const CorpseView& c) { return c.id == k.victim; }),
                   corpses_.end());
    corpses_.push_back({k.victim, k.pos, k.yaw, net::nowSeconds()});
}

// An eliminated player's real body: solid where they fell for combat.corpse_seconds, playing the death
// animation once, then it dissolves into a hologram in their colour and sinks away.
void App::renderCorpses(std::vector<FxVertex>& out) {
    constexpr float kDissolve = 0.8f;
    const double now = net::nowSeconds();
    corpses_.erase(std::remove_if(corpses_.begin(), corpses_.end(),
                                  [&](const CorpseView& c) { return now - c.born > corpseSeconds_ + kDissolve; }),
                   corpses_.end());
    for (const CorpseView& c : corpses_) {
        const float age = static_cast<float>(now - c.born);
        const XMFLOAT3 col = playerColor(c.id);
        const int outfit = outfitOf(c.id);
        if (!chars_.loaded()) {
            if (age > corpseSeconds_) continue;
            BoxInstance b;
            b.center = {c.pos.x, c.pos.y + 0.2f, c.pos.z};
            b.size = {0.7f, 0.4f, 1.8f};
            b.color = {col.x, col.y, col.z, 1.0f};
            renderer_->drawBoxes({b});
            continue;
        }
        const float len = chars_.clipLength(outfit, CharAnim::Death);
        const float animTime = len > 0.05f ? std::min(age, len - 0.02f) : 0.0f;  // play once, hold the last pose
        ModelStyle style;
        if (age <= corpseSeconds_) {
            // Solid. A short flash in the player's colour as they fall, so it reads as "just went down".
            const float flash = std::clamp(1.0f - age / 0.5f, 0.0f, 1.0f);
            style.tint = {1.0f + col.x * flash, 1.0f + col.y * flash, 1.0f + col.z * flash, 1.0f};
            style.emissive = 0.15f + 0.4f * flash;
            chars_.draw(*renderer_, outfit, c.pos, c.yaw, CharAnim::Death, animTime, style);
        } else {
            const float t = std::clamp((age - corpseSeconds_) / kDissolve, 0.0f, 1.0f);
            style.mode = ModelStyle::Hologram;
            style.tint = {col.x, col.y, col.z, 0.9f * (1.0f - t)};
            style.pattern = 1.0f;
            chars_.draw(*renderer_, outfit, c.pos - Vec3{0, 0.35f * t, 0}, c.yaw, CharAnim::Death, animTime, style);
            fx::addRing(out, c.pos + Vec3{0, 0.03f, 0}, 0.5f + 0.9f * t, 0.08f, {col.x, col.y, col.z, 0.7f * (1.0f - t)});
        }
    }
}

void App::trackMotion(OtherView& v, const std::vector<OtherView>& old, float dt) {
    for (const OtherView& o : old) {
        if (o.id != v.id) continue;
        Vec3 d = v.current - o.current;
        float sp = dt > 0 ? lengthXZ(d) / dt : 0.0f;
        v.speed = o.speed + (sp - o.speed) * 0.3f;
        v.yaw = o.yaw;
        if (lengthXZ(d) > 0.01f) {
            float target = std::atan2(d.x, d.z);
            float diff = std::remainder(target - o.yaw, 2.0f * kPi);
            v.yaw = o.yaw + diff * 0.35f;
        }
        return;
    }
}

void App::drawFigures(const std::vector<EchoFigure>& figures, bool depthTest) {
    for (const EchoFigure& f : figures) {
        ModelStyle style;
        style.mode = ModelStyle::Hologram;
        style.tint = f.color;
        style.pattern = f.pattern;
        style.depthTest = depthTest && !f.throughWalls;
        HeldGun gun;
        if (f.weapon >= 0 && guns_.loaded(f.weapon)) {
            gun.handle = guns_.handle(f.weapon);
            XMStoreFloat4x4(&gun.local, guns_.held(f.weapon));
        }
        chars_.draw(*renderer_, f.outfit, f.pos, f.yaw, f.anim, f.animTime, style, CharAnim::Count, 0, 0,
                    gun.handle >= 0 ? &gun : nullptr);
    }
}

// Menu: three runners circle the arena, each trailed by fading afterimages of where they were.
void App::renderMenuBackdrop(float timeSeconds, const Camera& cam) {
    if (!chars_.loaded()) return;
    (void)cam;
    std::vector<EchoFigure> figs;
    std::vector<FxVertex> glow;
    const int outfits[3] = {9, 7, 6};
    for (int i = 0; i < 3; ++i) {
        const float radius = 6.4f + 0.6f * static_cast<float>(i);  // around the raised centre
        const float speed = 0.42f / radius * 7.0f;  // angular speed for ~2.9 m/s... scaled to look calm
        const float base = timeSeconds * speed + static_cast<float>(i) * 2.1f;
        const XMFLOAT3 c = playerColor(static_cast<uint8_t>(i));
        for (int k = 0; k < 4; ++k) {  // k = 0 is the newest afterimage
            const float ang = base - static_cast<float>(k) * 0.32f - 0.25f;
            Vec3 p{std::sin(ang) * radius, 0, std::cos(ang) * radius};
            EchoFigure f;
            f.pos = p;
            f.yaw = ang + kPi * 0.5f;  // tangent to the circle, running anticlockwise seen from above
            f.anim = CharAnim::Jog;
            f.animTime = timeSeconds * 0.6f + static_cast<float>(i);
            f.color = {c.x, c.y, c.z, 0.85f * (1.0f - static_cast<float>(k) * 0.24f)};
            f.outfit = outfits[i];
            figs.push_back(f);
        }
        std::vector<Vec3> trail;
        for (int s = 0; s <= 24; ++s) {
            const float ang = base - 1.3f + static_cast<float>(s) * (1.3f / 24.0f) - 0.25f;
            trail.push_back({std::sin(ang) * radius, 0, std::cos(ang) * radius});
        }
        fx::addGroundRibbon(glow, trail, 0.3f, c, 0.0f, 0.7f, 2.0f);
    }
    renderer_->drawFx(glow);
    drawFigures(figs);
}

// Lobby: the outfit you picked stands to the right of the lobby panel, lit, idling; the other players'
// picks stand behind as holograms.
float App::lobbyFloor(float x, float z, float nearY) const {
    float best = -1e9f;
    for (const AABB& b : lobbyWorld_.solids())
        if (x >= b.min.x && x <= b.max.x && z >= b.min.z && z <= b.max.z && b.max.y <= nearY + 0.6f)
            best = std::max(best, b.max.y);
    return best < nearY - 1.5f ? nearY : best;
}

void App::updateLobbyMap() {
    const net::LobbyInfo& info = host_ ? host_->lobby() : client_->lobby();
    if (info.mapName == lobbyMapName_) {
        lobbyLoading_ = false;
        lobbyNextName_.clear();
        return;
    }
    std::string file;
    if (host_ && !mapChoices_.empty()) file = mapChoices_[static_cast<size_t>(mapChoice_)].first;
    else
        for (const auto& m : mapChoices_)
            if (m.second == info.mapName) file = m.first;
    if (lobbyNextName_ != info.mapName) {
        lobbyNextName_ = info.mapName;
        lobbyMapKnown_ = !file.empty() && loadMap(mapPath(file), lobbyNext_);
        if (!lobbyMapKnown_) {
            logf("Lobby: the host's map \"%s\" is not on this PC", info.mapName.c_str());
            lobbyNext_ = menuMap_;
        }
    }
    // Keep showing the last map until the new one is built (a moment, and only right after starting the game).
    lobbyLoading_ = !scenes_.ready(*renderer_, lobbyNext_);
    const bool first = lobbyMap_.spawns.empty();
    if (lobbyLoading_ && !first) return;
    const double t0 = net::nowSeconds();
    lobbyMap_ = lobbyLoading_ ? menuMap_ : lobbyNext_;
    if (!lobbyLoading_) lobbyMapName_ = info.mapName;
    lobbyWorld_.build(lobbyMap_.collisionBoxes());
    lobbyScene_ = scenes_.use(*renderer_, lobbyMap_);
    chooseLobbyView();
    logf("Lobby: showing %s (%.0f ms)", lobbyMap_.name.c_str(), (net::nowSeconds() - t0) * 1000.0);
}

bool App::lobbySpot(Vec3 want, const std::vector<Vec3>& taken, Vec3& out) const {
    const Vec3 eye = lobbyCamFeet_ + Vec3{0, 2.1f, 0};
    for (float r = 0; r < 4.5f; r += 0.4f)
        for (int k = 0; k < (r > 0 ? 16 : 1); ++k) {
            Vec3 p = want + forwardXZ(static_cast<float>(k) * kPi / 8.0f) * r;
            p.y = lobbyFloor(p.x, p.z, lobbyCamFeet_.y);
            bool ok = true;
            for (const Vec3& t : taken) ok = ok && lengthXZ(p - t) > 0.9f;
            // Floor under both feet, not just a corner; nothing in the way of the body or the view.
            for (float dx : {-0.25f, 0.25f})
                for (float dz : {-0.25f, 0.25f})
                    ok = ok && lobbyWorld_.segmentBlocked(p + Vec3{dx, 0.3f, dz}, p + Vec3{dx, -0.3f, dz});
            const AABB body{p + Vec3{-0.35f, 0.1f, -0.35f}, p + Vec3{0.35f, 1.9f, 0.35f}};
            if (!ok || lobbyWorld_.overlapsAny(body) || lobbyWorld_.segmentBlocked(eye, p + Vec3{0, 1.6f, 0})) continue;
            out = p;
            return true;
        }
    return false;
}

// Stands the camera on the spawn point with the widest view where your character has floor and room in front.
void App::chooseLobbyView() {
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    float bestScore = -1e9f;
    lobbyCamFeet_ = {0, 0, 0};
    lobbyCamYaw_ = 0;
    for (const SpawnPoint& sp : lobbyMap_.spawns) {
        const Vec3 feet{sp.pos.x, sp.pos.y, sp.pos.z};
        lo = {std::min(lo.x, feet.x), std::min(lo.y, feet.y), std::min(lo.z, feet.z)};
        hi = {std::max(hi.x, feet.x), std::max(hi.y, feet.y), std::max(hi.z, feet.z)};
        for (float turn : {0.0f, -0.35f, 0.35f}) {
            const float yaw = sp.yawDeg * kPi / 180.0f + turn;
            const Vec3 eye = feet + Vec3{0, 2.1f, 0};
            float score = 0;
            // Your character, then the first few others behind.
            const float spots[][2] = {{4.2f, 2.2f}, {7.2f, 4.9f}, {7.2f, 2.5f}, {8.0f, 6.2f}, {8.0f, 2.0f}};
            for (int i = 0; i < 5; ++i) {
                Vec3 p = feet + forwardXZ(yaw) * spots[i][0] + rightXZ(yaw) * spots[i][1];
                p.y = lobbyFloor(p.x, p.z, feet.y);
                const bool floor = lobbyWorld_.segmentBlocked(p + Vec3{0, 0.3f, 0}, p - Vec3{0, 0.3f, 0});
                const AABB body{p + Vec3{-0.4f, 0.1f, -0.4f}, p + Vec3{0.4f, 1.9f, 0.4f}};
                const bool ok = floor && !lobbyWorld_.overlapsAny(body) &&
                                !lobbyWorld_.segmentBlocked(eye, p + Vec3{0, 1.6f, 0}) &&
                                !lobbyWorld_.segmentBlocked(eye, p + Vec3{0, 0.4f, 0});
                if (!ok) score -= i == 0 ? 1000.0f : 40.0f;
            }
            // How far it sees over the part of the screen beside the panel.
            for (float a : {0.0f, 0.15f, 0.3f, 0.45f, 0.6f, 0.75f}) {
                float reach = 2.0f;
                while (reach < 34.0f && !lobbyWorld_.segmentBlocked(eye, eye + forwardXZ(yaw + a) * reach)) reach += 2.0f;
                score += reach;
            }
            if (score > bestScore) {
                bestScore = score;
                lobbyCamFeet_ = feet;
                lobbyCamYaw_ = yaw;
            }
        }
    }
    if (lobbyMap_.spawns.empty()) lo = hi = {0, 0, 0};
    overviewCentre_ = (lo + hi) * 0.5f;
    overviewRadius_ = std::max(12.0f, std::max(hi.x - lo.x, hi.z - lo.z) * 0.5f);
}

Camera App::lobbyCamera(float timeSeconds) const {
    Camera cam;
    cam.fovDeg = settings_.fov;
    if (mapView_) {  // circle above the map, looking down at its centre
        const float a = timeSeconds * 0.12f;
        const float r = overviewRadius_ * 1.35f, h = overviewRadius_ * 1.05f;
        const Vec3 at = overviewCentre_ + Vec3{std::sin(a) * r, h, std::cos(a) * r};
        cam.pos = {at.x, at.y, at.z};
        cam.yaw = a + kPi;
        cam.pitch = -std::atan2(h, r);
        return cam;
    }
    cam.pos = {lobbyCamFeet_.x, lobbyCamFeet_.y + 2.1f, lobbyCamFeet_.z};
    cam.yaw = lobbyCamYaw_;
    cam.pitch = -0.08f;
    return cam;
}

void App::renderLobbyBackdrop(float timeSeconds, Camera& cam) {
    if (!chars_.loaded() || mapView_) return;
    // Your character stands in the middle of the view beside the panel, whatever the window size and FOV.
    const float panelEdge = (kLobbyPanelWidth + kLobbyPanelMargin) * uiScale_ / static_cast<float>(std::max(1, window_->width()));
    const float across = std::tan(cam.fovDeg * kPi / 360.0f) * std::clamp(panelEdge, 0.0f, 0.8f);
    const Vec3 fwd = forwardXZ(cam.yaw), right = rightXZ(cam.yaw);
    auto standAt = [&](float ahead, float side) {
        Vec3 p = lobbyCamFeet_ + fwd * ahead + right * side;
        p.y = lobbyFloor(p.x, p.z, lobbyCamFeet_.y);
        return p;
    };
    std::vector<Vec3> taken;
    Vec3 spot = standAt(4.2f, 4.2f * across);
    lobbySpot(spot, taken, spot);
    taken.push_back(spot);
    ModelStyle lit;
    lit.emissive = 0.08f;
    const int anim = options_.previewAnim > 0 && options_.previewAnim < static_cast<int>(CharAnim::Count)
                         ? options_.previewAnim : static_cast<int>(CharAnim::PistolIdle);
    // Your character holds your first weapon.
    HeldGun gun;
    if (guns_.loaded(loadout_[0])) {
        gun.handle = guns_.handle(loadout_[0]);
        XMStoreFloat4x4(&gun.local, guns_.held(loadout_[0]));
    }
    // Testing: --look-yaw turns the preview character to check it from other sides.
    const float yaw = options_.lookYawDeg > -999 ? options_.lookYawDeg * kPi / 180.0f : cam.yaw + kPi + 0.45f;
    chars_.draw(*renderer_, outfit_, spot, yaw, static_cast<CharAnim>(anim), timeSeconds, lit, CharAnim::Count,
                0, 0, gun.handle >= 0 ? &gun : nullptr);

    const net::LobbyInfo* info = host_ ? &host_->lobby() : (client_ ? &client_->lobby() : nullptr);
    const uint8_t me = host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 255);
    if (!info) return;
    std::vector<EchoFigure> figs;
    int n = 0;
    for (const net::LobbyPlayer& p : info->players) {
        if (p.id == me) continue;
        EchoFigure f;
        const float side = (n % 2 == 0 ? 1.0f : -1.0f) * (1.2f + 0.9f * static_cast<float>(n / 2));
        const float ahead = 7.2f + 0.8f * static_cast<float>(n / 2);
        ++n;
        if (!lobbySpot(standAt(ahead, ahead * across + side), taken, f.pos)) continue;  // no floor anywhere near
        taken.push_back(f.pos);
        f.yaw = cam.yaw + kPi + 0.2f * side;
        f.anim = CharAnim::PistolIdle;
        f.animTime = timeSeconds + static_cast<float>(p.id) * 0.7f;
        f.weapon = p.loadout[0] < kWeaponCount ? p.loadout[0] : -1;
        const XMFLOAT3 c = playerColor(p.id);
        f.color = {c.x, c.y, c.z, 0.8f};
        f.outfit = p.outfit;
        figs.push_back(f);
    }
    drawFigures(figs);
}

int App::outfitOf(uint8_t playerId) const {
    const net::LobbyInfo* info = host_ ? &host_->lobby() : (client_ ? &client_->lobby() : nullptr);
    if (info)
        for (const net::LobbyPlayer& p : info->players)
            if (p.id == playerId) return p.outfit < kOutfitCount ? p.outfit : -1;
    return -1;
}

void App::setOutfit(int outfit) {
    const int step = outfit < outfit_ ? -1 : 1;
    outfit_ = ((outfit % kOutfitCount) + kOutfitCount) % kOutfitCount;
    while (kWebVersion && !progress_.outfitUnlocked(outfit_)) outfit_ = (outfit_ + step + kOutfitCount) % kOutfitCount;
    if (host_) host_->setLocalOutfit(static_cast<uint8_t>(outfit_));
    if (client_) client_->setOutfit(static_cast<uint8_t>(outfit_));
    saveUserSettings();
}

void App::setLoadout(int slot, int weapon) {
    if (slot < 0 || slot > 1 || weapon < 0 || weapon >= kWeaponCount || weapon == loadout_[static_cast<size_t>(slot ^ 1)])
        return;
    loadout_[static_cast<size_t>(slot)] = static_cast<uint8_t>(weapon);
    if (host_) host_->setLocalLoadout(loadout_);
    if (client_) client_->setLoadout(loadout_);
    saveUserSettings();
}

std::string App::playerName(uint8_t id) const {
    const net::LobbyInfo* info = host_ ? &host_->lobby() : (client_ ? &client_->lobby() : nullptr);
    if (info)
        for (const net::LobbyPlayer& p : info->players)
            if (p.id == id) return p.name;
    if (id < knownNames_.size() && !knownNames_[id].empty()) return knownNames_[id];
    return "Player " + std::to_string(id + 1);
}

void App::updateKillerReplay() {
    const double now = net::nowSeconds();
    const float dt = replay_.lastTime > 0 ? static_cast<float>(std::min(0.1, now - replay_.lastTime)) : 0.0f;
    replay_.lastTime = now;
    const bool dead = !local_.state().alive || !hud_.alive();
    if (!dead) {
        replay_.active = false;
        return;
    }
    if (!replay_.active) {
        // Just died: collect the killer's echoes shown in the 6 s before.
        replay_.active = true;
        replay_.killer = hud_.lastKiller();
        replay_.deathTick = serverNowTick(0.0f);
        replay_.deathPos = local_.state().pos;
        replay_.camYaw = local_.yaw();
        replay_.camPitch = local_.pitch();
        replay_.echoes.clear();
        const uint8_t me = host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 0);
        if (replay_.killer >= 0 && replay_.killer < 255 && replay_.killer != me)
            replay_.echoes = echoView_.shownBetween(static_cast<uint8_t>(replay_.killer),
                                                    replay_.deathTick - 6.0f * kTickRate, replay_.deathTick);
        hud_.setReplay(static_cast<int>(replay_.echoes.size()));
        // Replay at most the 6 most recent clues, so a burst of shots from one spot stays readable.
        if (replay_.echoes.size() > 6) replay_.echoes.erase(replay_.echoes.begin(), replay_.echoes.end() - 6);
    }
    // Turn the camera towards the echo being replayed.
    if (replay_.echoes.empty()) return;
    const float t = (serverNowTick(0.0f) - replay_.deathTick) / kTickRate;
    const size_t n = replay_.echoes.size();
    const size_t i = std::min(n - 1, static_cast<size_t>(std::max(0.0f, t - 0.3f) / 2.2f * static_cast<float>(n)));
    const Vec3 eye = replay_.deathPos + Vec3{0, 1.6f + 0.8f, 0};
    const Vec3 d = replay_.echoes[i].pos + Vec3{0, 1.0f, 0} - eye;
    const float wantYaw = std::atan2(d.x, d.z);
    const float wantPitch = std::atan2(d.y, std::max(0.1f, lengthXZ(d)));
    const float k = 1.0f - std::exp(-dt * 4.0f);
    replay_.camYaw += std::remainder(wantYaw - replay_.camYaw, 2.0f * kPi) * k;
    replay_.camPitch += (wantPitch - replay_.camPitch) * k;
}

void App::buildKillerReplay(float nowTick, std::vector<FxVertex>& xray, std::vector<EchoFigure>& figures) {
    const size_t n = replay_.echoes.size();
    if (n == 0) return;
    // Over ~2.2 s the echoes appear one after another, oldest first, joined by a dashed line.
    const float t = (nowTick - replay_.deathTick) / kTickRate - 0.3f;
    const XMFLOAT3 rgb = playerColor(static_cast<uint8_t>(replay_.killer));
    const Vec3 eye = replay_.deathPos + Vec3{0, 2.4f, 0};
    for (size_t i = 0; i < n; ++i) {
        const float appear = 2.2f * static_cast<float>(i) / static_cast<float>(n);
        if (t < appear) break;
        const Echo& e = replay_.echoes[i];
        const float a = std::clamp((t - appear) * 4.0f, 0.0f, 1.0f) * 0.85f;
        if (i > 0) {
            std::vector<Vec3> link{replay_.echoes[i - 1].pos + Vec3{0, 0.1f, 0}, e.pos + Vec3{0, 0.1f, 0}};
            fx::addFacingRibbon(xray, link, 0.08f, eye, rgb, a * 0.8f, 3.0f);
        }
        if (e.type == EchoType::Shot && e.path.size() >= 2 && i + 2 >= n)  // tracers of the last two shots only
            for (size_t k = 1; k < e.path.size(); ++k) {
                std::vector<Vec3> line{e.path[0], e.path[k]};
                fx::addFacingRibbon(xray, line, 0.04f, eye, rgb, a * 0.6f, 3.0f);
            }
        fx::addRing(xray, e.pos, 0.6f, 0.06f, XMFLOAT4{rgb.x, rgb.y, rgb.z, a * 0.7f});
        EchoFigure f;
        f.pos = e.pos;
        f.yaw = e.yaw;
        f.anim = e.type == EchoType::Shot ? CharAnim::PistolShoot
                 : e.type == EchoType::Jump ? CharAnim::JumpLoop
                 : e.type == EchoType::Damage ? CharAnim::HitChest
                 : e.type == EchoType::Move ? CharAnim::Jog : CharAnim::Idle;
        f.animTime = 0.3f + 0.2f * static_cast<float>(i);
        f.color = {rgb.x, rgb.y, rgb.z, a};
        f.pattern = e.detail == 1 && e.type != EchoType::Shot && e.type != EchoType::Damage ? 6.0f : 1.0f;
        f.player = e.owner;
        f.outfit = outfitOf(e.owner);
        f.weapon = e.type == EchoType::Shot && e.detail < kWeaponCount ? e.detail : -1;
        f.throughWalls = true;
        figures.push_back(f);
    }
}

void App::pollCombatEvents() {
    if (const net::LobbyInfo* info = host_ ? &host_->lobby() : (client_ ? &client_->lobby() : nullptr))
        for (const net::LobbyPlayer& p : info->players)
            if (p.id < knownNames_.size()) knownNames_[p.id] = p.name;
    if (host_) {
        for (const net::DamageInfo& d : host_->takeLocalDamage()) {
            hud_.onDamage(d);
            if (!d.fatal) audio_.play("hurt");
        }
        for (net::ScanResult& s : host_->takeLocalScans())
            echoView_.addScan(s.origin, static_cast<float>(host_->serverTick()), matchCombat_.scanRadius,
                              matchCombat_.scanDuration, std::move(s.echoes));
        for (const net::HitConfirm& h : host_->takeLocalHitConfirms()) {
            hud_.onHitConfirm(h);
            playHit(h);
        }
        for (const net::KillInfo& k : host_->takeKills()) {
            hud_.onKill(k);
            addCorpse(k);
            playKill(k);
        }
        hud_.setScores(host_->scores());
    } else if (client_) {
        for (const net::DamageInfo& d : client_->takeDamage()) {
            hud_.onDamage(d);
            if (!d.fatal) audio_.play("hurt");
        }
        for (net::ScanResult& s : client_->takeScans())
            echoView_.addScan(s.origin, serverNowTick(0.0f), matchCombat_.scanRadius, matchCombat_.scanDuration,
                              std::move(s.echoes));
        for (const net::HitConfirm& h : client_->takeHitConfirms()) {
            hud_.onHitConfirm(h);
            playHit(h);
        }
        for (const net::KillInfo& k : client_->takeKills()) {
            hud_.onKill(k);
            addCorpse(k);
            playKill(k);
        }
        hud_.setScores(client_->scores());
    }
}

float App::serverNowTick(float alpha) const {
    if (host_) return static_cast<float>(host_->serverTick()) + alpha;
    if (!haveClock_) return 0.0f;
    return static_cast<float>(net::nowSeconds() * kTickRate + clockOffsetTicks_);
}

void App::render(float alpha, float timeSeconds) {
    const float fov = settings_.fov;
    if (screen_ == Screen::Match) {
        updateKillerReplay();
        Camera cam = local_.camera(alpha, fov);
        if (replay_.active) {
            // Death camera: lifted a little above where you fell, turned towards the killer's old echoes.
            cam.pos.y += 0.8f;
            cam.yaw = replay_.camYaw;
            cam.pitch = replay_.camPitch;
        }
        renderer_->beginFrame(cam, timeSeconds);
        renderer_->drawBoxes(matchMap_.boxes);
        MapScene::draw(*renderer_, matchScene_);
        fxScratch_.clear();
        if (training_.on() && training_.showTarget() && host_)  // training only: where the target really is
            for (const net::PlayerSnapshot& p : host_->livePositions())
                if (p.id != net::HostServer::kLocalId) {
                    fx::addRing(fxScratch_, p.pos, 0.6f, 0.07f, {1.0f, 1.0f, 1.0f, 0.9f});
                }
        const uint8_t me = host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 0);
        figures_.clear();
        xrayScratch_.clear();
        echoView_.build(fxScratch_, chars_.loaded() ? &figures_ : nullptr, cam, matchWorld_, me, serverNowTick(alpha),
                        &xrayScratch_);
        if (training_.on() && training_.showTarget() && host_)
            for (const net::PlayerSnapshot& p : host_->livePositions())
                if (p.id != net::HostServer::kLocalId) {
                    const Vec3 d = p.pos - trainingTarget_;
                    if (lengthXZ(d) > 0.02f) trainingTargetYaw_ = std::atan2(d.x, d.z);
                    trainingTarget_ = p.pos;
                    EchoFigure f;
                    f.pos = p.pos;
                    f.yaw = trainingTargetYaw_;
                    f.anim = CharAnim::Walk;
                    f.animTime = timeSeconds;
                    f.color = {1.0f, 1.0f, 1.0f, 1.0f};
                    f.pattern = 4;
                    f.player = p.id;
                    figures_.push_back(f);
                }
        audio_.setListener({cam.pos.x, cam.pos.y, cam.pos.z}, cam.yaw);
        for (const Echo& e : echoView_.takeAppeared()) playEcho(e);
        if (replay_.active) buildKillerReplay(serverNowTick(alpha), xrayScratch_, figures_);
        for (EchoFigure& f : figures_) f.outfit = outfitOf(f.player);
        if (!others_.empty()) {
            // Debug only: other players' live positions as solid characters in their colour.
            const double now = net::nowSeconds();
            for (const OtherView& o : others_) {
                float t = host_ ? 1.0f
                                : static_cast<float>(std::clamp((now - o.received) / (net::kSnapshotEveryTicks / 60.0), 0.0, 1.0));
                Vec3 p = lerp(o.prev, o.current, t);
                if (chars_.loaded()) {
                    ModelStyle style;
                    XMFLOAT3 c = playerColor(o.id);
                    style.tint = {0.35f + c.x * 0.65f, 0.35f + c.y * 0.65f, 0.35f + c.z * 0.65f, 1};
                    style.emissive = 0.25f;
                    const bool moving = o.speed > 0.8f;
                    chars_.draw(*renderer_, outfitOf(o.id), p, o.yaw, moving ? CharAnim::Jog : CharAnim::Idle,
                                timeSeconds, style);
                } else {
                    BoxInstance b;
                    b.center = {p.x, p.y + 0.9f, p.z};
                    b.size = {0.7f, 1.8f, 0.7f};
                    b.color = {0.9f, 0.15f, 0.7f, 1.0f};
                    b.glow = 1.5f;
                    renderer_->drawBoxes({b});
                }
            }
        }
        renderGrenades(serverNowTick(alpha), timeSeconds, fxScratch_);
        renderCorpses(fxScratch_);
        hud_.buildFx(fxScratch_, Vec3{cam.pos.x, cam.pos.y, cam.pos.z});
        // Glow last: additive, no depth writes.
        renderer_->drawFx(fxScratch_);
        drawFigures(figures_);
        renderer_->drawFx(xrayScratch_, false);  // Pulse Scan and killer replay: through walls
        // First-person gun on top of everything (its own depth), with a short muzzle flash.
        if (local_.state().alive && hud_.alive()) {
            renderer_->clearDepth();
            const ViewGunPose pose = hud_.gunPose(local_.state().weapons);
            const Vec3 muzzle = guns_.drawFirstPerson(*renderer_, cam, pose);
            if (pose.flash > 0.05f) {
                fxScratch_.clear();
                const float r = 0.05f + 0.05f * pose.flash;
                fx::addBox(fxScratch_, muzzle, {r, r, r}, cam.yaw, {1.0f, 0.8f, 0.45f, 0.9f * pose.flash}, 5.0f);
                renderer_->drawFx(fxScratch_, false);
            }
        }
    } else {
        // Menu backdrop: slow orbit over the arena. Lobby: your character in front of a still camera.
        Camera cam;
        float a = timeSeconds * 0.06f;
        cam.pos = {std::sin(a) * 24.0f, 9.0f, std::cos(a) * 24.0f};
        cam.yaw = a + kPi + 0.5f;  // centre of the arena (and its runners) to the left of the menu panel
        cam.pitch = -0.32f;
        cam.fovDeg = fov;
        const bool lobby = screen_ == Screen::Lobby;
        if (lobby) {
            updateLobbyMap();
            cam = lobbyCamera(timeSeconds);
        }
        renderer_->beginFrame(cam, timeSeconds);
        renderer_->drawBoxes(lobby ? lobbyMap_.boxes : menuMap_.boxes);
        MapScene::draw(*renderer_, lobby ? lobbyScene_ : menuScene_);
        if (lobby) renderLobbyBackdrop(timeSeconds, cam);
        else renderMenuBackdrop(timeSeconds, cam);
    }

#ifdef __EMSCRIPTEN__
    if (const float d = uiDpiScale(*window_); d != dpiScale_) {  // the page's frame changed size
        dpiScale_ = d;
        styleDirty_ = true;
    }
#endif
    if (styleDirty_) {
        applyStyle();
        styleDirty_ = false;
    }
    uiNewFrame();
    ImGui::NewFrame();
    drawUI();
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsAnyItemHovered()) audio_.play("ui_click");
    ImGui::Render();
    renderer_->beginUI();
    uiRender();
}

void App::drawUI() {
    switch (screen_) {
    case Screen::MainMenu: settingsOpen_ ? drawSettings() : creditsOpen_ ? drawCredits() : kWebVersion ? drawWebMenu() : drawMainMenu(); break;
    case Screen::Join: drawJoin(); break;
    case Screen::Connecting: drawConnecting(); break;
    case Screen::Lobby: settingsOpen_ ? drawSettings() : mapView_ ? drawMapView() : drawLobby(); break;
    case Screen::Match:
        drawHud();
        if (showResults_) drawResults();
        else if (settingsOpen_) drawSettings();
        else if (pauseOpen_ && !howTo_.isOpen()) drawPauseMenu();
        break;
    }
    if (screen_ == Screen::Lobby && lobbyLoading_) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::GetForegroundDrawList()->AddText(ImVec2(vp->Pos.x + vp->Size.x - 190 * uiScale_, vp->Pos.y + 24 * uiScale_),
                                                IM_COL32(120, 220, 255, 255), "Loading map...");
    }
    if (echoPanelOpen_ && (screen_ == Screen::Lobby || screen_ == Screen::Match)) drawEchoPanel();
    if (kWebVersion) drawNews();
    if (howTo_.draw(uiScale_, titleFont_) && !tutorialSeen_) {
        tutorialSeen_ = true;
        saveUserSettings();
    }
    drawErrorPopup();
}

void App::drawMainMenu() {
    const float s = uiScale_;
    if (beginPanel("##main", 460 * s, 650 * s)) {
        heading(titleFont_, "AFTERTRACE");
        ImGui::TextColored(kAccent, "ECHOES OF THE UNSEEN");
        ImGui::TextColored(kMuted, "Nobody is seen. Everyone is traced.");
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextUnformatted("Your name");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##name", nameBuf_, net::kMaxNameLength + 1);
        ImGui::Spacing();
        const float w = ImGui::GetContentRegionAvail().x;
        if (bigButton("Host game", w)) hostGame();
        if (bigButton("Practice vs bots", w)) hostGame(true);
        if (bigButton("Join game", w)) {
            saveUserSettings();
            browser_.start(static_cast<uint16_t>(config_->getInt("net.discovery_port", net::kDefaultDiscoveryPort)));
            screen_ = Screen::Join;
        }
        if (bigButton("Settings", w)) settingsOpen_ = true;
        const float half = (w - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (bigButton("How to play", half)) howTo_.open();
        ImGui::SameLine();
        if (bigButton("Credits", half)) creditsOpen_ = true;
        if (bigButton("Quit", w)) quit_ = true;
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetTextLineHeightWithSpacing() - 16 * s);
        ImGui::TextColored(kMuted, "Version %s", AT_VERSION_STRING);
    }
    ImGui::End();
}

// ============================================================================ browser version

void App::drawLevel(float width) {
    const Reward* next = progress_.next();
    char text[96];
    if (next)
        std::snprintf(text, sizeof(text), "Level %d   next: %s", progress_.level(),
                      next->outfit ? outfitName(next->index) : "a new colour");
    else
        std::snprintf(text, sizeof(text), "Level %d   everything unlocked", progress_.level());
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, kAccentDim);
    ImGui::ProgressBar(next ? progress_.levelFraction() : 1.0f, ImVec2(width, ImGui::GetFrameHeight()), text);
    ImGui::PopStyleColor();
}

void App::drawWebMenu() {
    const float s = uiScale_;
    if (beginPanel("##web", 470 * s, 500 * s)) {
        heading(titleFont_, "AFTERTRACE");
        ImGui::TextColored(kMuted, "Nobody is seen. Everyone is traced.");
        ImGui::Spacing();
        const float w = ImGui::GetContentRegionAvail().x, gap = ImGui::GetStyle().ItemSpacing.x, half = (w - gap) * 0.5f;
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.05f, 0.62f, 0.80f, 1.0f));
        ImGui::PushFont(titleFont_, 34.0f);
        const bool play = ImGui::Button("PLAY", ImVec2(w, 96 * s));
        ImGui::PopFont();
        ImGui::PopStyleColor();
        ImGui::Spacing();
        drawLevel(w);
        ImGui::Spacing();
        const bool change = bigButton("Map, bots, character", w);
        if (bigButton("Settings", half)) settingsOpen_ = true;
        ImGui::SameLine();
        const bool train = bigButton("Training", half);
        if (bigButton("How to play", half)) howTo_.open();
        ImGui::SameLine();
        if (bigButton("Credits", half)) creditsOpen_ = true;
        if (change) hostGame(true);
        else if (train) startTraining();
        else if (play || (!howTo_.isOpen() && ImGui::IsKeyPressed(ImGuiKey_Enter))) trained_ ? quickPlay() : startTraining();
    }
    ImGui::End();
}

void App::quickPlay() {
    hostGame(true);
    if (host_) hostStartMatch();
}

void App::startTraining() {
    hostGame(true);
    if (!host_) return;
    net::BotParams target;
    target.training = true;
    host_->setBots(1, net::BotSkill::Easy, target, kOutfitCount);
    training_.begin();
    trainingHit_ = trainingKill_ = false;
    hostStartMatch();
    trainingPos_ = local_.state().pos;
    trainingYaw_ = local_.yaw();
}

void App::endTraining() {
    trained_ = true;
    saveUserSettings();
    quickPlay();  // straight on into a real match
}

void App::updateTraining(float dt) {
    const Vec3 pos = local_.state().pos;
    Training::Seen seen;
    seen.moved = lengthXZ(pos - trainingPos_);
    seen.turned = std::fabs(std::remainder(local_.yaw() - trainingYaw_, 2.0f * kPi));
    seen.echo = echoView_.visibleCount() > 0;
    seen.hit = trainingHit_;
    seen.kill = trainingKill_;
    trainingPos_ = pos;
    trainingYaw_ = local_.yaw();
    trainingHit_ = trainingKill_ = false;
    const Training::Step before = training_.step();
    training_.update(seen, dt);
    if (training_.step() != before) audio_.play(training_.step() == Training::Step::Done ? "round_win" : "pickup");
    if (training_.finished() || input_->pressed(VK_RETURN)) endTraining();
}

void App::drawTraining(ImDrawList* dl) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImFont* font = ImGui::GetFont();
    const float s = uiScale_, fs = ImGui::GetFontSize(), cx = vp->Pos.x + vp->Size.x * 0.5f;
    const float big = fs * 1.6f;
    const ImVec2 a = font->CalcTextSizeA(big, FLT_MAX, 0, training_.title()), b = font->CalcTextSizeA(fs * 1.1f, FLT_MAX, 0, training_.hint());
    const float w = std::max(a.x, b.x) + 48 * s, y = vp->Pos.y + 24 * s, h = a.y + b.y + 34 * s;
    dl->AddRectFilled(ImVec2(cx - w * 0.5f, y), ImVec2(cx + w * 0.5f, y + h), IM_COL32(4, 10, 24, 215), 10 * s);
    dl->AddRect(ImVec2(cx - w * 0.5f, y), ImVec2(cx + w * 0.5f, y + h), IM_COL32(60, 200, 255, 200), 10 * s, 2 * s);
    dl->AddText(font, big, ImVec2(cx - a.x * 0.5f, y + 12 * s), IM_COL32(120, 230, 255, 255), training_.title());
    dl->AddText(font, fs * 1.1f, ImVec2(cx - b.x * 0.5f, y + 18 * s + a.y), IM_COL32(230, 240, 255, 240), training_.hint());
    const char* skip = "Enter: skip training";
    dl->AddText(ImVec2(vp->Pos.x + 16 * s, vp->Pos.y + 14 * s), IM_COL32(170, 185, 210, 220), skip);
}

void App::addNews(const std::vector<Reward>& got) {
    static const char* const kColors[8] = {"cyan", "magenta", "orange", "lime", "yellow", "violet", "red", "white"};
    for (const Reward& r : got)
        news_.push_back("Level " + std::to_string(r.level) + "!  Unlocked: " +
                        (r.outfit ? std::string(outfitName(r.index)) + " character" : std::string(kColors[r.index & 7]) + " colour"));
    if (got.empty()) return;
    if (news_.size() > 3) news_.erase(news_.begin(), news_.end() - 3);
    newsAt_ = net::nowSeconds();
    audio_.play("round_win");
}

void App::drawNews() {
    if (news_.empty()) return;
    const float age = static_cast<float>(net::nowSeconds() - newsAt_);
    if (age > 5.0f) {
        news_.clear();
        return;
    }
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float s = uiScale_, fs = ImGui::GetFontSize() * 1.25f, alpha = std::clamp((5.0f - age) * 2.0f, 0.0f, 1.0f);
    float y = vp->Pos.y + vp->Size.y * 0.70f;
    for (const std::string& n : news_) {
        const ImVec2 t = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, n.c_str());
        const float x = vp->Pos.x + (vp->Size.x - t.x) * 0.5f;
        dl->AddRectFilled(ImVec2(x - 18 * s, y - 8 * s), ImVec2(x + t.x + 18 * s, y + t.y + 8 * s), IM_COL32(6, 30, 24, static_cast<int>(220 * alpha)), 8 * s);
        dl->AddText(ImGui::GetFont(), fs, ImVec2(x, y), IM_COL32(120, 255, 170, static_cast<int>(255 * alpha)), n.c_str());
        y += t.y + 24 * s;
    }
}

void App::setPersonalColor(int color) {
    personalColor_ = color;
    saveUserSettings();
}

void App::filesArrived() {
    charactersDue_ = true;
    if (screen_ == Screen::Match || !host_) return;  // the map list is made anew for every session
    const std::string current = mapChoices_.empty() ? std::string() : mapChoices_[static_cast<size_t>(mapChoice_)].first;
    const bool view = mapView_;
    const std::string shown = lobbyMapName_;
    listMapChoices();
    mapView_ = view;
    lobbyMapName_ = shown;
    for (size_t i = 0; i < mapChoices_.size(); ++i)
        if (mapChoices_[i].first == current) mapChoice_ = static_cast<int>(i);
}

void App::drawCredits() {
    const float s = uiScale_;
    if (beginPanel("##credits", 640 * s, 520 * s)) {
        heading(titleFont_, "Credits");
        ImGui::TextColored(kMuted, "Aftertrace: Echoes of the Unseen is built with these generous free works.");
        ImGui::Spacing();
        auto entry = [](const char* who, const char* what) {
            ImGui::TextColored(kAccent, "%s", who);
            ImGui::TextWrapped("%s", what);
            ImGui::Spacing();
        };
        entry("Quaternius  -  quaternius.com",
              "Characters, animations, weapons and every arena's building pieces (public domain, CC0).");
        entry("Kenney  -  kenney.nl", kWebVersion ? "Sound effects and title font (public domain, CC0)." : "Sound effects (public domain, CC0).");
        entry("ENet, by Lee Salzman", "Networking library (MIT licence).");
        entry("Dear ImGui, by Omar Cornut and contributors", "Menus and HUD library (MIT licence).");
        ImGui::TextColored(kMuted, "Full licences are in the game's licenses and assets folders.");
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeight() * 1.5f - 20 * s);
        if (bigButton("Back", 180 * s) || ImGui::IsKeyPressed(ImGuiKey_Escape)) creditsOpen_ = false;
    }
    ImGui::End();
}

void App::drawJoin() {
    const float s = uiScale_;
    if (beginPanel("##join", 760 * s, 560 * s)) {
        heading(titleFont_, "Join game");
        ImGui::TextColored(kMuted, "Games hosted on your local network appear here automatically.");
        ImGui::Spacing();

        const auto& sessions = browser_.sessions();
        if (ImGui::BeginTable("sessions", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH,
                              ImVec2(0, 230 * s))) {
            ImGui::TableSetupColumn("Game", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Players", ImGuiTableColumnFlags_WidthFixed, 80 * s);
            ImGui::TableSetupColumn("Address", ImGuiTableColumnFlags_WidthFixed, 190 * s);
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 110 * s);
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < sessions.size(); ++i) {
                const net::DiscoveredSession& d = sessions[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(d.advert.sessionName.c_str());
                if (!d.compatible) ImGui::TextColored(kWarn, "Different build: %s", d.advert.version.c_str());
                else if (d.advert.inMatch) ImGui::TextColored(kMuted, "Match in progress");
                ImGui::TableNextColumn();
                ImGui::Text("%u / %u", d.advert.players, d.advert.maxPlayers);
                ImGui::TableNextColumn();
                ImGui::Text("%s:%u", d.address.c_str(), d.advert.gamePort);
                ImGui::TableNextColumn();
                ImGui::BeginDisabled(!d.compatible || d.advert.inMatch || d.advert.players >= d.advert.maxPlayers);
                if (ImGui::Button("Join", ImVec2(-1, 0)))
                    joinGame(d.address + ":" + std::to_string(d.advert.gamePort));
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        if (sessions.empty())
            ImGui::TextColored(kMuted, "Searching... make sure the host has pressed Host game and is in the lobby.");

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextUnformatted("Join by IP address (shown in the host's lobby)");
        ImGui::SetNextItemWidth(320 * s);
        bool enter = ImGui::InputTextWithHint("##ip", "e.g. 192.168.1.20", addressBuf_, sizeof(addressBuf_),
                                              ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsNoBlank);
        ImGui::SameLine();
        if ((ImGui::Button("Connect") || enter) && addressBuf_[0]) joinGame(addressBuf_);

        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeight() * 1.5f - 20 * s);
        if (bigButton("Back", 140 * s)) {
            browser_.stop();
            screen_ = Screen::MainMenu;
        }
    }
    ImGui::End();
}

void App::drawConnecting() {
    const float s = uiScale_;
    if (beginPanel("##connecting", 460 * s, 210 * s)) {
        heading(titleFont_, "Connecting");
        ImGui::Text("Joining %s ...", connectingTo_.c_str());
        ImGui::Spacing();
        if (bigButton("Cancel", 140 * s)) leaveSession();
    }
    ImGui::End();
}

// "View map": just the map, with a small bar to browse maps (host) and go back.
void App::drawMapView() {
    const float s = uiScale_;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y - 24 * s),
                            ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    if (ImGui::Begin("##mapview", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        const int count = static_cast<int>(mapChoices_.size());
        auto pick = [&](int step) {
            mapChoice_ = (mapChoice_ + step + count) % count;
            host_->setLobbyMapName(mapChoices_[static_cast<size_t>(mapChoice_)].second);
        };
        if (host_ && count > 1) {
            if (bigButton("<", 50 * s)) pick(-1);
            ImGui::SameLine();
        }
        const std::string name = host_ ? host_->lobby().mapName : client_->lobby().mapName;
        ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::Button((name + "##name").c_str(), ImVec2(240 * s, ImGui::GetFrameHeight() * 1.5f));
        ImGui::PopItemFlag();
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (host_ && count > 1) {
            if (bigButton(">", 50 * s)) pick(1);
            ImGui::SameLine();
        }
        if (bigButton("Back to lobby", 180 * s)) mapView_ = false;
    }
    ImGui::End();
}

void App::drawLobby() {
    const float s = uiScale_;
    const net::LobbyInfo& lobby = host_ ? host_->lobby() : client_->lobby();
    if (beginLobbyPanel(s)) {
        heading(titleFont_, kWebVersion ? "Your match" : "Lobby");
        if (kWebVersion) drawLevel(420 * s);
        else ImGui::Text("%s", lobby.sessionName.c_str());
        if (host_ && !mapChoices_.empty()) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kMuted, "Map");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(220 * s);
            if (ImGui::BeginCombo("##map", mapChoices_[static_cast<size_t>(mapChoice_)].second.c_str())) {
                for (size_t i = 0; i < mapChoices_.size(); ++i)
                    if (ImGui::Selectable(mapChoices_[i].second.c_str(), static_cast<int>(i) == mapChoice_)) {
                        mapChoice_ = static_cast<int>(i);
                        host_->setLobbyMapName(mapChoices_[i].second);
                        if (kWebVersion) {
                            lastMap_ = mapChoices_[i].first;
                            saveUserSettings();
                        }
                    }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("View map")) mapView_ = true;
            ImGui::SameLine();
            ImGui::TextColored(kMuted, "  Mode: %s    Players: %zu / %u", host_->practice() ? "Practice" : "Echo Hunt",
                               lobby.players.size(), lobby.maxPlayers);
        } else {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kMuted, "Map: %s    Mode: Echo Hunt    Players: %zu / %u", lobby.mapName.c_str(),
                               lobby.players.size(), lobby.maxPlayers);
            ImGui::SameLine();
            if (lobbyMapKnown_) {
                if (ImGui::Button("View map")) mapView_ = true;
            } else {
                ImGui::TextColored(kWarn, "(not on this PC)");
            }
        }
        // Character: arrows cycle through the outfits; the preview stands beside this panel.
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kMuted, "Character");
        ImGui::SameLine();
        if (ImGui::ArrowButton("##prevOutfit", ImGuiDir_Left)) setOutfit(outfit_ - 1);
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
        ImGui::Button(outfitName(outfit_), ImVec2(160 * s, 0));
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::ArrowButton("##nextOutfit", ImGuiDir_Right)) setOutfit(outfit_ + 1);
        if (kWebVersion) {  // your colour: tracers and your name on the scoreboard
            ImGui::SameLine();
            ImGui::TextColored(kMuted, "  Colour");
            for (int i = 0; i < 8; ++i) {
                if (!progress_.colorUnlocked(i)) continue;
                const XMFLOAT3 c = playerColor(static_cast<uint8_t>(i));
                ImGui::SameLine();
                ImGui::PushID(100 + i);
                if (i == personalColor_) ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 3.0f * s);
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1, 1, 1, 1));
                const bool pick = ImGui::ColorButton("##color", ImVec4(c.x, c.y, c.z, 1), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop);
                ImGui::PopStyleColor();
                if (i == personalColor_) ImGui::PopStyleVar();
                ImGui::PopID();
                if (pick) setPersonalColor(i);
            }
        }
        // Weapons: two different ones, swapped in the match with 1 / 2 / Q / mouse wheel.
        for (int slot = 0; slot < 2; ++slot) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kMuted, slot == 0 ? "Weapon 1 " : "Weapon 2 ");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(220 * s);
            ImGui::PushID(slot);
            if (ImGui::BeginCombo("##weapon", weaponName(loadout_[static_cast<size_t>(slot)]))) {
                for (int wpn = 0; wpn < kWeaponCount; ++wpn) {
                    const bool taken = wpn == loadout_[static_cast<size_t>(slot ^ 1)];
                    if (ImGui::Selectable(weaponName(wpn), wpn == loadout_[static_cast<size_t>(slot)],
                                          taken ? ImGuiSelectableFlags_Disabled : 0))
                        setLoadout(slot, wpn);
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
            if (slot == 0) ImGui::SameLine();
        }
        ImGui::Spacing();

        if (ImGui::BeginTable("players", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH, ImVec2(0, 215 * s))) {
            ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Character", ImGuiTableColumnFlags_WidthFixed, 110 * s);
            ImGui::TableSetupColumn("Weapons", ImGuiTableColumnFlags_WidthFixed, 200 * s);
            ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 100 * s);
            ImGui::TableHeadersRow();
            const uint8_t me = host_ ? net::HostServer::kLocalId : client_->localId();
            for (const net::LobbyPlayer& p : lobby.players) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%s%s%s", p.name.c_str(), p.isHost ? "  (host)" : "", p.id == me ? "  - you" : "");
                ImGui::TableNextColumn();
                const XMFLOAT3 pc = playerColor(p.id);
                ImGui::TextColored(ImVec4(pc.x, pc.y, pc.z, 1), "%s", p.outfit < kOutfitCount ? outfitName(p.outfit) : "?");
                ImGui::TableNextColumn();
                ImGui::TextColored(kMuted, "%s + %s", weaponShortName(p.loadout[0]), weaponShortName(p.loadout[1]));
                ImGui::TableNextColumn();
                if (p.isHost) ImGui::TextColored(kAccent, "Host");
                else if (p.isBot) ImGui::TextColored(kMuted, "Bot");
                else if (p.ready) ImGui::TextColored(kGood, "Ready");
                else ImGui::TextColored(kMuted, "Not ready");
            }
            ImGui::EndTable();
        }

        if (host_) {
            if (host_->practice()) {
                if (!kWebVersion) ImGui::TextColored(kAccent, "Practice: just you and the bots. Nobody on the LAN can see or join this game.");
                ImGui::TextColored(kMuted, "Bots play by your rules: they only see echoes, not you.");
            } else {
                ImGui::TextUnformatted("Friends can join from Join game, or by IP:");
                for (const net::LocalAddress& a : localAddresses_)
                    ImGui::TextColored(kAccent, "   %s   (%s)", a.ip.c_str(), a.adapter.c_str());
                if (localAddresses_.empty()) ImGui::TextColored(kWarn, "   No network adapter found.");
                if (!host_->discoveryActive())
                    ImGui::TextColored(kWarn, "LAN discovery unavailable on this PC; friends must join by IP.");
            }
            {
                int& count = host_->practice() ? practiceBots_ : lanBots_;
                const int minBots = host_->practice() ? 1 : 0;
                const int humans = static_cast<int>(lobby.players.size()) - host_->botCount();
                const int maxBots = std::max(minBots, static_cast<int>(lobby.maxPlayers) - humans);
                char label[24];
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(kMuted, "Bots");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120 * s);
                std::snprintf(label, sizeof(label), count == 0 ? "None" : "%d", count);
                if (ImGui::BeginCombo("##bots", label)) {
                    for (int n = minBots; n <= maxBots; ++n) {
                        std::snprintf(label, sizeof(label), n == 0 ? "None" : "%d", n);
                        if (ImGui::Selectable(label, n == count)) {
                            count = n;
                            applyBots();
                            saveUserSettings();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                ImGui::TextColored(kMuted, "  Difficulty");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(140 * s);
                if (ImGui::BeginCombo("##botskill", net::botSkillName(static_cast<net::BotSkill>(botSkill_)))) {
                    for (int k = 0; k < 3; ++k)
                        if (ImGui::Selectable(net::botSkillName(static_cast<net::BotSkill>(k)), k == botSkill_)) {
                            botSkill_ = k;
                            applyBots();
                            saveUserSettings();
                        }
                    ImGui::EndCombo();
                }
            }
            {
                static const int kMinutes[] = {3, 5, 6, 8, 10, 15, 0};
                char label[32];
                auto name = [&](int m) {
                    if (m == 0) std::snprintf(label, sizeof(label), "No time limit");
                    else std::snprintf(label, sizeof(label), "%d minutes", m);
                    return label;
                };
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(kMuted, matchRounds_ > 1 && matchMinutes_ > 0 ? "Round length" : "Match length");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(200 * s);
                if (ImGui::BeginCombo("##length", name(matchMinutes_))) {
                    for (int m : kMinutes)
                        if (ImGui::Selectable(name(m), m == matchMinutes_)) {
                            matchMinutes_ = m;
                            saveUserSettings();
                        }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                ImGui::TextColored(kMuted, "  Rounds");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(170 * s);
                ImGui::BeginDisabled(matchMinutes_ == 0);
                static const int kRounds[] = {1, 3, 5};
                auto roundsName = [](int r) { return r == 1 ? "1 (one match)" : r == 3 ? "Best of 3" : "Best of 5"; };
                if (ImGui::BeginCombo("##rounds", roundsName(matchMinutes_ == 0 ? 1 : matchRounds_))) {
                    for (int r : kRounds)
                        if (ImGui::Selectable(roundsName(r), r == matchRounds_)) {
                            matchRounds_ = r;
                            saveUserSettings();
                        }
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
                ImGui::TextColored(kMuted, matchRounds_ > 1 && matchMinutes_ > 0
                                               ? "Each round lasts the match length; most points takes the round, most rounds "
                                                 "takes the match. Ties go to sudden death."
                                               : "Most points wins; a tie goes to sudden death.");
            }
            if (options_.debugPlayers)  // developers only: it shows the invisible players
                ImGui::Checkbox("Debug: show players' live positions (testing only)", &debugShowPlayers_);

            ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeight() * 1.5f - 20 * s);
            const bool ready = host_->allClientsReady();
            ImGui::BeginDisabled(!ready);
            if (bigButton("Start match", 180 * s)) hostStartMatch();
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (bigButton(kWebVersion ? "Back" : "End session", 150 * s)) leaveSession();
            ImGui::SameLine();
            if (bigButton("How to play", 130 * s)) howTo_.open();
            ImGui::SameLine();
            if (bigButton("Settings", 100 * s)) settingsOpen_ = true;
            if (!ready) {
                ImGui::SameLine();
                ImGui::TextColored(kMuted, "Waiting for players");
            }
        } else {
            ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeight() * 1.5f - 20 * s);
            if (bigButton(clientReady_ ? "Not ready" : "Ready", 160 * s)) {
                clientReady_ = !clientReady_;
                client_->setReady(clientReady_);
            }
            ImGui::SameLine();
            if (bigButton("Leave", 110 * s)) leaveSession();
            ImGui::SameLine();
            if (bigButton("How to play", 130 * s)) howTo_.open();
            ImGui::SameLine();
            if (bigButton("Settings", 100 * s)) settingsOpen_ = true;
            ImGui::SameLine();
            ImGui::TextColored(kMuted, "The host starts the match");
        }
    }
    ImGui::End();
}

void App::drawHud() {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 c(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f);
    const float s = uiScale_;

    HudOptions ho;
    ho.reduceFlashes = reduceFlashes_;
    ho.uiScale = s;
    if (!showResults_) hud_.draw(dl, vp->Pos.x, vp->Pos.y, vp->Size.x, vp->Size.y, local_.state(), local_.yaw(),
              [this](uint8_t id) { return playerName(id); }, input_->down(settings_.key(Action::Scoreboard)) && !showResults_ && !settingsOpen_, ho);
    if (!pauseOpen_ && !settingsOpen_ && !howTo_.isOpen()) drawMatchClock(dl, c, vp->Pos.y, s);
    if (showResults_) return;
    if (!hud_.alive()) return;

    // Tips for the first seconds of a match.
    if (training_.on()) drawTraining(dl);
    if (const char* tip = matchTips_ && !pauseOpen_ && !options_.promo && !training_.on() ? matchTip(matchSeconds()) : nullptr) {
        const float fs = ImGui::GetFontSize() * 1.1f;
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, tip);
        // below the clock (sudden death and multi-round matches put more text there)
        const bool busyTop = matchPhase_ == net::MatchPhase::SuddenDeath || matchRules_.rounds > 1;
        const ImVec2 p(c.x - ts.x * 0.5f, vp->Pos.y + (busyTop ? 125 : 70) * s);
        dl->AddRectFilled(ImVec2(p.x - 16 * s, p.y - 8 * s), ImVec2(p.x + ts.x + 16 * s, p.y + ts.y + 8 * s),
                          IM_COL32(4, 10, 24, 190), 8 * s);
        dl->AddRect(ImVec2(p.x - 16 * s, p.y - 8 * s), ImVec2(p.x + ts.x + 16 * s, p.y + ts.y + 8 * s),
                    IM_COL32(60, 200, 255, 160), 8 * s, 1.5f * s);
        dl->AddText(ImGui::GetFont(), fs, p, IM_COL32(230, 245, 255, 255), tip);
    }

    // Crosshair
    const ImU32 white = IM_COL32(235, 250, 255, 230);
    const ImU32 shadow = IM_COL32(0, 0, 0, 160);
    for (int pass = 0; pass < 2; ++pass) {
        ImU32 col = pass == 0 ? shadow : white;
        float t = pass == 0 ? 4.0f * s : 2.0f * s;
        dl->AddLine(ImVec2(c.x - 12 * s, c.y), ImVec2(c.x - 4 * s, c.y), col, t);
        dl->AddLine(ImVec2(c.x + 4 * s, c.y), ImVec2(c.x + 12 * s, c.y), col, t);
        dl->AddLine(ImVec2(c.x, c.y - 12 * s), ImVec2(c.x, c.y - 4 * s), col, t);
        dl->AddLine(ImVec2(c.x, c.y + 4 * s), ImVec2(c.x, c.y + 12 * s), col, t);
    }

    // Status line
    char status[160];
    if (host_)
        snprintf(status, sizeof(status), "%s  |  %d players", host_->practice() ? "Practice" : "Hosting", host_->playerCount());
    else
        snprintf(status, sizeof(status), "%s  |  ping %u ms", client_ ? client_->lobby().sessionName.c_str() : "",
                 client_ ? client_->rttMs() : 0);
    if (options_.promo || kWebVersion) status[0] = 0;
    dl->AddText(ImVec2(vp->Pos.x + 16 * s, vp->Pos.y + 12 * s), IM_COL32(200, 230, 255, 220), status);
    if (matchDebugPlayers_)
        dl->AddText(ImVec2(vp->Pos.x + 16 * s, vp->Pos.y + 12 * s + ImGui::GetFontSize() * 1.3f),
                    IM_COL32(255, 120, 220, 230), "DEBUG: live player positions visible");

    if (!input_->captured() && !pauseOpen_ && !options_.promo) {
        const char* hint = "Click to play  -  Esc for menu";
        ImVec2 size = ImGui::CalcTextSize(hint);
        dl->AddText(ImVec2(c.x - size.x * 0.5f, c.y + 60 * s), IM_COL32(255, 255, 255, 230), hint);
    }
}

void App::applyRoundState(const net::Snapshot& snap) {
    if (snap.round != round_) {
        local_.faceSpawn(snap.spawnYaw);  // everyone starts the new round back at a spawn
        corpses_.clear();
    }
    round_ = snap.round;
    roundWinner_ = snap.roundWinner;
    hud_.setRounds(matchRules_.rounds, round_);
}

bool App::inputFrozen() const {
    if (matchPhase_ == net::MatchPhase::Countdown || matchPhase_ == net::MatchPhase::Over ||
        matchPhase_ == net::MatchPhase::RoundOver || showResults_)
        return true;
    // Until the first snapshot says otherwise, sit out the countdown locally too (never shorter than the host's).
    return matchRules_.countdown > 0 && matchTicks_ < static_cast<uint32_t>(matchRules_.countdown * kTickRate);
}

void App::drawMatchClock(ImDrawList* dl, ImVec2 c, float top, float s) {
    const float now = serverNowTick(0.0f);
    const float left = phaseEndTick_ > 0 ? std::max(0.0f, (static_cast<float>(phaseEndTick_) - now) / kTickRate) : -1.0f;
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    ImFont* digits = kWebVersion ? titleFont_ : font;
    auto centred = [&](float size, float y, ImU32 col, const char* text, ImFont* face = nullptr) {
        ImFont* font = face ? face : ImGui::GetFont();
        const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, text);
        dl->AddText(font, size, ImVec2(c.x - ts.x * 0.5f + 2, y + 2), IM_COL32(0, 0, 0, 160), text);
        dl->AddText(font, size, ImVec2(c.x - ts.x * 0.5f, y), col, text);
    };
    char buf[64];
    switch (matchPhase_) {
    case net::MatchPhase::Countdown: {
        const int n = std::max(1, static_cast<int>(std::ceil(left)));
        std::snprintf(buf, sizeof(buf), "%d", n);
        centred(fs * 5.0f, c.y - 160 * s, IM_COL32(120, 220, 255, 255), buf, digits);
        if (matchRules_.rounds > 1) {
            std::snprintf(buf, sizeof(buf), "Get ready - round %u of %u starts in", round_, matchRules_.rounds);
            centred(fs * 1.3f, c.y - 60 * s, IM_COL32(230, 240, 255, 230), buf);
        } else {
            centred(fs * 1.3f, c.y - 60 * s, IM_COL32(230, 240, 255, 230), "Get ready - the match starts in");
        }
        break;
    }
    case net::MatchPhase::RoundOver: {
        const uint8_t me = host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 0);
        if (roundWinner_ == 255) std::snprintf(buf, sizeof(buf), "ROUND %u: DRAW", round_);
        else if (roundWinner_ == me) std::snprintf(buf, sizeof(buf), "YOU WIN ROUND %u", round_);
        else std::snprintf(buf, sizeof(buf), "%s WINS ROUND %u", playerName(roundWinner_).c_str(), round_);
        centred(fs * 2.6f, c.y - 170 * s, roundWinner_ == me ? IM_COL32(120, 255, 160, 255) : IM_COL32(255, 220, 120, 255), buf);
        // round wins so far, best first
        std::vector<net::ScoreLine> lines = host_ ? host_->scores() : client_->scores();
        std::stable_sort(lines.begin(), lines.end(),
                         [](const net::ScoreLine& a, const net::ScoreLine& b) { return a.roundWins > b.roundWins; });
        std::string standing;
        for (size_t i = 0; i < lines.size() && i < 4; ++i) {
            if (i) standing += "    ";
            standing += (lines[i].id == me ? std::string("You") : playerName(lines[i].id)) + " " +
                        std::to_string(lines[i].roundWins);
        }
        centred(fs * 1.2f, c.y - 100 * s, IM_COL32(230, 240, 255, 230), ("Round wins:  " + standing).c_str());
        std::snprintf(buf, sizeof(buf), "Next round in %d", std::max(1, static_cast<int>(std::ceil(left))));
        centred(fs * 1.1f, c.y - 60 * s, IM_COL32(150, 200, 230, 220), buf);
        break;
    }
    case net::MatchPhase::Playing: {
        // "GO!" for the first second after the countdown.
        const float since = matchRules_.duration > 0 && left >= 0 ? matchRules_.duration - left : 99.0f;
        if (matchRules_.countdown > 0 && since < 1.2f)
            centred(fs * 4.0f, c.y - 150 * s, IM_COL32(120, 255, 160, static_cast<int>(255 * (1.2f - since) / 1.2f)), "GO!", digits);
        if (left < 0) return;
        const int secs = static_cast<int>(std::ceil(left));
        std::snprintf(buf, sizeof(buf), "%d:%02d", secs / 60, secs % 60);
        const ImU32 col = left < 30 ? IM_COL32(255, 200, 80, 255) : IM_COL32(230, 240, 255, 240);
        const ImVec2 ts = digits->CalcTextSizeA(fs * 1.6f, FLT_MAX, 0, buf);
        dl->AddRectFilled(ImVec2(c.x - ts.x * 0.5f - 14 * s, top + 10 * s), ImVec2(c.x + ts.x * 0.5f + 14 * s, top + 16 * s + ts.y),
                          IM_COL32(4, 10, 24, 170), 6 * s);
        centred(fs * 1.6f, top + 13 * s, col, buf, digits);
        if (matchRules_.rounds > 1) {
            std::snprintf(buf, sizeof(buf), "ROUND %u / %u", round_, matchRules_.rounds);
            centred(std::max(fs * 0.9f, 11.0f), top + 20 * s + ts.y, IM_COL32(150, 200, 230, 220), buf);
        }
        break;
    }
    case net::MatchPhase::SuddenDeath: {
        const int secs = static_cast<int>(std::ceil(std::max(0.0f, left)));
        std::snprintf(buf, sizeof(buf), "SUDDEN DEATH  %d:%02d", secs / 60, secs % 60);
        centred(fs * 1.6f, top + 13 * s, IM_COL32(255, 90, 80, 255), buf, digits);
        centred(fs, top + 13 * s + fs * 1.8f, IM_COL32(255, 210, 200, 230), "Scores are tied - the next point wins");
        if (matchRules_.rounds > 1) {
            std::snprintf(buf, sizeof(buf), "ROUND %u / %u", round_, matchRules_.rounds);
            centred(std::max(fs * 0.9f, 11.0f), top + 13 * s + fs * 3.0f, IM_COL32(150, 200, 230, 220), buf);
        }
        break;
    }
    case net::MatchPhase::Over:
        break;
    }
}

void App::drawResults() {
    const float s = uiScale_;
    const uint8_t me = host_ ? net::HostServer::kLocalId : (client_ ? client_->localId() : 0);
    if (beginPanel("##results", 720 * s, 560 * s)) {
        const bool draw = result_.winner == 255;
        const bool won = !draw && result_.winner == me;
        ImGui::PushFont(titleFont_, 52.0f);
        const char* title = draw ? "DRAW" : won ? "VICTORY" : "DEFEAT";
        const ImVec4 tc = draw ? kWarn : won ? kGood : ImVec4(1.0f, 0.35f, 0.35f, 1.0f);
        ImGui::SetCursorPosX((ImGui::GetWindowWidth() - ImGui::CalcTextSize(title).x) * 0.5f);
        ImGui::TextColored(tc, "%s", title);
        ImGui::PopFont();
        std::string sub;
        if (draw) sub = "Nobody broke the tie.";
        else {
            std::string name = std::to_string(result_.winner);
            for (size_t i = 0; i < result_.scores.size(); ++i)
                if (result_.scores[i].id == result_.winner && i < result_.names.size()) name = result_.names[i];
            if (result_.rounds > 1) {
                int wins = 0;
                for (const net::ScoreLine& l : result_.scores)
                    if (l.id == result_.winner) wins = l.roundWins;
                sub = (won ? std::string("You win") : name + " wins") + " the match, " + std::to_string(wins) + " round" +
                      (wins == 1 ? "" : "s") + " to " + std::to_string(result_.rounds - wins) + "!";
            } else {
                sub = (won ? std::string("You win") : name + " wins") + (result_.suddenDeath ? " in sudden death!" : "!");
            }
        }
        ImGui::SetCursorPosX((ImGui::GetWindowWidth() - ImGui::CalcTextSize(sub.c_str()).x) * 0.5f);
        ImGui::TextUnformatted(sub.c_str());
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        const bool multi = result_.rounds > 1;
        if (ImGui::BeginTable("##final", multi ? 6 : 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 30 * s);
            ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthStretch);
            if (multi) ImGui::TableSetupColumn("Rounds", ImGuiTableColumnFlags_WidthFixed, 80 * s);
            ImGui::TableSetupColumn(multi ? "Last round" : "Score", ImGuiTableColumnFlags_WidthFixed, 100 * s);
            ImGui::TableSetupColumn("Kills", ImGuiTableColumnFlags_WidthFixed, 70 * s);
            ImGui::TableSetupColumn("Deaths", ImGuiTableColumnFlags_WidthFixed, 70 * s);
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < result_.scores.size(); ++i) {
                const net::ScoreLine& l = result_.scores[i];
                ImGui::TableNextRow();
                const bool mine = l.id == me;
                const XMFLOAT3 pc = playerColor(l.id);
                ImGui::TableNextColumn();
                ImGui::Text("%zu", i + 1);
                ImGui::TableNextColumn();
                ImGui::TextColored(ImVec4(pc.x, pc.y, pc.z, 1.0f), "%s%s", i < result_.names.size() ? result_.names[i].c_str() : "?",
                                   mine ? "  (you)" : "");
                if (multi) {
                    ImGui::TableNextColumn();
                    ImGui::TextColored(mine ? kAccent : ImVec4(1, 1, 1, 1), "%u", l.roundWins);
                }
                ImGui::TableNextColumn();
                ImGui::TextColored(mine ? kAccent : ImVec4(1, 1, 1, 1), "%d", l.score);
                ImGui::TableNextColumn();
                ImGui::Text("%u", l.kills);
                ImGui::TableNextColumn();
                ImGui::Text("%u", l.deaths);
            }
            ImGui::EndTable();
        }
        if (kWebVersion) {
            ImGui::Spacing();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kGood, "+%d XP", matchXp_);
            ImGui::SameLine();
            drawLevel(ImGui::GetContentRegionAvail().x);
        }
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeight() * 1.5f - 20 * s);
        if (host_) {
            if (bigButton(kWebVersion ? "Play again" : "Rematch", 200 * s)) hostStartMatch();
            ImGui::SameLine();
            if (bigButton(kWebVersion ? "Change match" : "Back to lobby", 200 * s)) hostReturnToLobby();
            ImGui::SameLine();
            if (bigButton(kWebVersion ? "Menu" : "End session", 180 * s)) leaveSession();
        } else {
            if (bigButton("Leave", 180 * s)) leaveSession();
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kMuted, "Waiting for the host: rematch or back to the lobby");
        }
    }
    ImGui::End();
}

void App::drawSettings() {
    const float s = uiScale_;
    if (beginPanel("##settings", 760 * s, 640 * s)) {
        heading(titleFont_, "Settings");
        bool changed = false;
        if (ImGui::BeginTabBar("##settingsTabs")) {
            const int forcedTab = settingsTab_;
            if (ImGui::BeginTabItem("Mouse & view", nullptr, settingsTab_ == 0 ? ImGuiTabItemFlags_SetSelected : 0)) {
                ImGui::Spacing();
                ImGui::SetNextItemWidth(360 * s);
                changed |= ImGui::SliderFloat("Mouse sensitivity", &settings_.sensitivity, 0.1f, 5.0f, "%.2f x");
                changed |= ImGui::Checkbox("Invert mouse Y (pull back to look up)", &settings_.invertY);
                ImGui::SetNextItemWidth(360 * s);
                changed |= ImGui::SliderFloat("Field of view", &settings_.fov, 70.0f, 120.0f, "%.0f degrees");
                ImGui::TextColored(kMuted, "Field of view is horizontal. 90 is the default.");
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Display", nullptr, settingsTab_ == 1 ? ImGuiTabItemFlags_SetSelected : 0)) {
                ImGui::Spacing();
                if (!kWebVersion) {  // the web site has its own fullscreen button and frame
                if (ImGui::Checkbox("Fullscreen (borderless)", &settings_.fullscreen)) {
                    applyDisplay();
                    changed = true;
                }
                static const int kSizes[][2] = {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
                char label[32];
                std::snprintf(label, sizeof(label), "%d x %d", settings_.windowW, settings_.windowH);
                ImGui::BeginDisabled(settings_.fullscreen);
                ImGui::SetNextItemWidth(220 * s);
                if (ImGui::BeginCombo("Window size", label)) {
                    for (const auto& sz : kSizes) {
                        std::snprintf(label, sizeof(label), "%d x %d", sz[0], sz[1]);
                        if (ImGui::Selectable(label, sz[0] == settings_.windowW && sz[1] == settings_.windowH)) {
                            settings_.windowW = sz[0];
                            settings_.windowH = sz[1];
                            applyDisplay();
                            changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
                ImGui::TextColored(kMuted, "Fullscreen uses your desktop resolution. You can also drag the window's edges.");
                if (ImGui::Checkbox("VSync (no tearing; off = lower input delay)", &settings_.vsync)) {
                    renderer_->setVsync(settings_.vsync);
                    changed = true;
                }
                }
                ImGui::SetNextItemWidth(360 * s);
                int pct = static_cast<int>(std::lround(settings_.uiScale * 100.0f));
                if (ImGui::SliderInt("Menu and HUD size", &pct, 75, 150, "%d%%")) {
                    settings_.uiScale = static_cast<float>(pct) / 100.0f;
                    changed = true;
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) styleDirty_ = true;  // rebuild once the slider is let go
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Audio", nullptr, settingsTab_ == 2 ? ImGuiTabItemFlags_SetSelected : 0)) {
                ImGui::Spacing();
                ImGui::SetNextItemWidth(360 * s);
                float master = settings_.masterVolume * 100.0f, fx = settings_.effectsVolume * 100.0f;
                if (ImGui::SliderFloat("Master volume", &master, 0.0f, 100.0f, "%.0f%%")) {
                    settings_.masterVolume = master / 100.0f;
                    changed = true;
                }
                ImGui::SetNextItemWidth(360 * s);
                if (ImGui::SliderFloat("Effects volume", &fx, 0.0f, 100.0f, "%.0f%%")) {
                    settings_.effectsVolume = fx / 100.0f;
                    changed = true;
                }
                if (ImGui::Button("Play a test sound")) audio_.play("shot_pistol");
                ImGui::TextColored(kMuted, "Echoes make muffled sounds from where they appear: listen for them behind you.");
                if (changed) audio_.setVolumes(settings_.masterVolume, settings_.effectsVolume);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Keys", nullptr, settingsTab_ == 3 ? ImGuiTabItemFlags_SetSelected : 0)) {
                ImGui::Spacing();
                ImGui::TextColored(kMuted, "Click a key, then press the new key or mouse button (Esc cancels).");
                ImGui::TextColored(kMuted, "A key already in use swaps places. Esc, F3, F5 and F12 are reserved.");
                if (ImGui::BeginTable("##keys", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 340 * s))) {
                    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 220 * s);
                    for (int i = 0; i < kActionCount; ++i) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted(actionName(static_cast<Action>(i)));
                        ImGui::TableNextColumn();
                        ImGui::PushID(i);
                        const bool waiting = rebinding_ == i;
                        const std::string text = waiting ? std::string("Press a key...") : keyName(settings_.keys[static_cast<size_t>(i)]);
                        if (waiting) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.35f, 0.05f, 1.0f));
                        if (ImGui::Button(text.c_str(), ImVec2(200 * s, 0))) rebinding_ = waiting ? -1 : i;
                        if (waiting) ImGui::PopStyleColor();
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::TextColored(kMuted, "The mouse wheel always swaps weapons too.");
                if (ImGui::Button("Reset keys to defaults")) {
                    settings_.keys = GameSettings::defaultKeys();
                    rebinding_ = -1;
                    changed = true;
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
            if (forcedTab >= 0) settingsTab_ = -1;
        }
        if (changed) {
            local_.setKeys({settings_.key(Action::Forward), settings_.key(Action::Back), settings_.key(Action::Left),
                            settings_.key(Action::Right), settings_.key(Action::Fire)});
            saveUserSettings();
        }
        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeight() * 1.5f - 20 * s);
        if (bigButton("Done", 180 * s)) {
            settingsOpen_ = false;
            rebinding_ = -1;
            saveUserSettings();
        }
        ImGui::SameLine();
        if (kWebVersion) {
            ImGui::TextColored(kMuted, "Saved in this browser.");
        } else {
            if (bigButton("Open settings folder", 220 * s)) openFolder(userDir_.c_str());
            ImGui::SameLine();
            ImGui::TextColored(kMuted, "Settings, log and screenshots are saved there.");
        }
    }
    ImGui::End();
}

void App::drawPauseMenu() {
    const float s = uiScale_;
    if (beginPanel("##pause", 380 * s, host_ ? 530 * s : 470 * s)) {
        heading(titleFont_, "Paused");
        ImGui::TextColored(kMuted, "The match keeps running.");
        if (ImGui::Checkbox("Reduce flashes", &reduceFlashes_)) {
            hud_.setReduceFlashes(reduceFlashes_);
            saveUserSettings();
        }
        if (ImGui::Checkbox("Tips at match start", &matchTips_)) saveUserSettings();
        const float w = ImGui::GetContentRegionAvail().x;
        if (bigButton("Settings", w)) settingsOpen_ = true;
        if (bigButton("How to play", w)) howTo_.open();
        if (bigButton("Resume", w)) {
            pauseOpen_ = false;
            setCaptured(true);
        }
        if (host_) {
            if (training_.on()) {
                if (bigButton("Skip training", w)) endTraining();
            } else if (bigButton(kWebVersion ? "Change match" : "Back to lobby (everyone)", w)) {
                hostReturnToLobby();
            }
            if (host_ && bigButton(kWebVersion ? "Menu" : "End session", w)) leaveSession();
        } else if (bigButton("Leave match", w)) {
            leaveSession();
        }
    }
    ImGui::End();
}

void App::drawEchoPanel() {
    const float s = uiScale_;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - 16 * s, vp->WorkPos.y + 16 * s), ImGuiCond_Always,
                            ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(440 * s, 0), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.88f);
    if (!ImGui::Begin("Echo tuning  (F3)", &echoPanelOpen_,
                      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }
    const bool editable = host_ != nullptr;
    EchoSettings e = editable ? hostEcho_ : echoView_.settings();
    if (!editable) ImGui::TextColored(kMuted, "Set by the host (read only).");

    bool changed = false;
    ImGui::BeginDisabled(!editable);
    ImGui::PushItemWidth(200 * s);
    changed |= ImGui::SliderFloat("Echo delay (s)", &e.delay, 0.5f, 4.0f, "%.2f");
    changed |= ImGui::SliderFloat("Lifetime (s)", &e.lifetime, 0.3f, 4.0f, "%.2f");
    changed |= ImGui::SliderInt("Max per player", &e.maxActive, 1, 6);
    changed |= ImGui::SliderFloat("Move distance (m)", &e.moveDistance, 1.0f, 8.0f, "%.1f");
    changed |= ImGui::SliderFloat("Min interval (s)", &e.minInterval, 0.1f, 2.0f, "%.2f");
    changed |= ImGui::SliderFloat("Idle pulse every (s)", &e.idleInterval, 0.0f, 10.0f, e.idleInterval > 0 ? "%.1f" : "off");
    changed |= ImGui::SliderFloat("Trail length (s)", &e.trailDuration, 0.5f, 3.0f, "%.1f");
    changed |= ImGui::SliderFloat("Own echo opacity", &e.ownOpacity, 0.0f, 1.0f, "%.2f");
    ImGui::PopItemWidth();
    ImGui::EndDisabled();

    if (editable && changed) {
        hostEcho_ = e;
        if (host_->phase() == net::HostServer::Phase::Match) {
            host_->setEchoSettings(e);  // applies to new echoes immediately, clients are told
            echoView_.setSettings(host_->echoSettings());
        }
        echoPanelStatus_.clear();
    }

    if (screen_ == Screen::Match)
        ImGui::TextColored(kMuted, "Visible echoes: %d   hidden by walls: %d", echoView_.visibleCount(),
                           echoView_.hiddenByWalls());
    if (editable) {
        if (ImGui::Button("Save to tuning.cfg")) {
            char buf[16];
            auto f = [&](float v) {
                snprintf(buf, sizeof(buf), "%.2f", v);
                return std::string(buf);
            };
            bool ok = config_->saveValues({{"echo.delay", f(e.delay)},
                                           {"echo.lifetime", f(e.lifetime)},
                                           {"echo.max_active_per_player", std::to_string(e.maxActive)},
                                           {"echo.move_distance", f(e.moveDistance)},
                                           {"echo.min_interval", f(e.minInterval)},
                                           {"echo.idle_interval", f(e.idleInterval)},
                                           {"echo.trail_duration", f(e.trailDuration)},
                                           {"echo.own_echo_opacity", f(e.ownOpacity)}});
            echoPanelStatus_ = ok ? "Saved." : "Could not write tuning.cfg.";
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset to file")) {
            hostEcho_ = EchoSettings::fromConfig(*config_);
            if (host_->phase() == net::HostServer::Phase::Match) {
                host_->setEchoSettings(hostEcho_);
                echoView_.setSettings(host_->echoSettings());
            }
            echoPanelStatus_ = "Reset to tuning.cfg values.";
        }
        if (!echoPanelStatus_.empty()) ImGui::TextColored(kGood, "%s", echoPanelStatus_.c_str());
    }
    ImGui::End();
}

void App::drawErrorPopup() {
    if (errorText_.empty()) return;
    if (!ImGui::IsPopupOpen("Notice")) ImGui::OpenPopup("Notice");
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(520 * uiScale_, 0));
    if (ImGui::BeginPopupModal("Notice", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(errorText_.c_str());
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        if (ImGui::Button("OK", ImVec2(120 * uiScale_, 0))) {
            errorText_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace at
