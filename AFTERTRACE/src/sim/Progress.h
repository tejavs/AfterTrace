#pragma once
// Browser version: experience, levels and what they unlock (characters and personal colours).
#include <cstdint>
#include <vector>

namespace at {

struct Reward {
    int level = 0;
    bool outfit = false;  // else a colour
    int index = 0;        // outfit number or playerColor() number
};

class Progress {
public:
    static constexpr int kPerKill = 10, kPerMatch = 20, kPerWin = 30, kFirstToday = 50;

    static int xpForLevel(int level);  // total needed to reach it (level 1 = 0)
    static int levelOf(int xp);
    static const std::vector<Reward>& rewards();  // level 2 and up, one each

    void set(int xp, int lastDay) {
        xp_ = xp < 0 ? 0 : xp;
        lastDay_ = lastDay;
    }
    int xp() const { return xp_; }
    int lastDay() const { return lastDay_; }
    int level() const { return levelOf(xp_); }
    float levelFraction() const;       // 0..1 towards the next level
    bool outfitUnlocked(int outfit) const;
    bool colorUnlocked(int color) const;
    const Reward* next() const;        // the next thing to unlock, nullptr when everything is

    // Adds points; returns what they unlocked.
    std::vector<Reward> add(int points);
    // A finished match. `today` = any number that changes every day; the first match of a day pays extra.
    std::vector<Reward> finishMatch(bool won, int today, int& earned);

private:
    int xp_ = 0;
    int lastDay_ = 0;
};

} // namespace at
