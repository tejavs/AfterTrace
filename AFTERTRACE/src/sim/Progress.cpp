#include "sim/Progress.h"

#include <algorithm>

namespace at {

int Progress::xpForLevel(int level) {
    const int n = std::max(0, level - 1);
    return 40 * n + 15 * n * (n - 1);
}

int Progress::levelOf(int xp) {
    int level = 1;
    while (xpForLevel(level + 1) <= xp) ++level;
    return level;
}

const std::vector<Reward>& Progress::rewards() {
    // Outfit numbers as in game/CharacterKit.cpp. Free from the start: Hoodie, Spacesuit, Suit and cyan.
    static const std::vector<Reward> list = [] {
        const std::pair<bool, int> order[] = {{true, 2}, {false, 1}, {true, 4}, {false, 2}, {true, 10}, {false, 3}, {true, 1}, {true, 6},
                                              {false, 4}, {true, 0}, {false, 5}, {true, 9}, {false, 6}, {false, 7}, {true, 5}};
        std::vector<Reward> r;
        int level = 2;
        for (auto [outfit, index] : order) r.push_back({level++, outfit, index});
        return r;
    }();
    return list;
}

float Progress::levelFraction() const {
    const int l = level(), a = xpForLevel(l), b = xpForLevel(l + 1);
    return static_cast<float>(xp_ - a) / static_cast<float>(b - a);
}

bool Progress::outfitUnlocked(int outfit) const {
    for (const Reward& r : rewards())
        if (r.outfit && r.index == outfit) return level() >= r.level;
    return true;
}

bool Progress::colorUnlocked(int color) const {
    for (const Reward& r : rewards())
        if (!r.outfit && r.index == color) return level() >= r.level;
    return true;
}

const Reward* Progress::next() const {
    for (const Reward& r : rewards())
        if (r.level > level()) return &r;
    return nullptr;
}

std::vector<Reward> Progress::add(int points) {
    const int before = level();
    xp_ += std::max(0, points);
    std::vector<Reward> got;
    for (const Reward& r : rewards())
        if (r.level > before && r.level <= level()) got.push_back(r);
    return got;
}

std::vector<Reward> Progress::finishMatch(bool won, int today, int& earned) {
    earned = kPerMatch + (won ? kPerWin : 0) + (today != lastDay_ ? kFirstToday : 0);
    lastDay_ = today;
    return add(earned);
}

} // namespace at
