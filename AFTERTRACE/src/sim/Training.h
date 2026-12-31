#pragma once
// Browser version: the playable first minute. Decides which step the player is on; App shows it.

namespace at {

class Training {
public:
    enum class Step { Move, Echo, Lead, Done };
    struct Seen {
        float moved = 0;     // metres walked this tick
        float turned = 0;    // radians turned this tick
        bool echo = false;   // an echo is on screen
        bool hit = false, kill = false;
    };

    void begin() {
        *this = Training{};
        on_ = true;
    }
    void stop() { on_ = false; }
    bool on() const { return on_; }
    Step step() const { return step_; }

    void update(const Seen& s, float dt) {
        if (!on_) return;
        time_ += dt;
        moved_ += s.moved;
        turned_ += s.turned;
        if (s.echo) echoTime_ += dt;
        if (s.hit) hit_ = true;
        if (s.kill && step_ != Step::Done) return go(Step::Done);  // quick learners finish at once
        if (step_ == Step::Move && moved_ > 2.5f && turned_ > 0.3f) go(Step::Echo);
        else if (step_ == Step::Echo && time_ > 4.0f && echoTime_ > 2.0f) go(Step::Lead);
    }

    // The target's real position is shown while the idea is explained, and again if the player keeps missing.
    bool showTarget() const {
        return step_ == Step::Echo || (step_ == Step::Lead && (time_ < 4.0f || (!hit_ && time_ > 14.0f)));
    }
    bool finished() const { return step_ == Step::Done && time_ > 3.0f; }

    const char* title() const {
        switch (step_) {
        case Step::Move: return "Walk with W A S D, look with the mouse";
        case Step::Echo: return "The glow is an ECHO: where they were 2 seconds ago";
        case Step::Lead: return hit_ ? "Hit! Keep going" : "Don't shoot the echo. Shoot ahead of it";
        default: return "That's the whole trick";
        }
    }
    const char* hint() const {
        switch (step_) {
        case Step::Move: return "Someone is in front of you. You can't see them: nobody can.";
        case Step::Echo: return "The white outline is where they really are now. In a match you never see it.";
        case Step::Lead: return hit_ ? "One more should do it." : "They walk to and fro. Aim where the trail is heading.";
        default: return "Now against bots. They can't see you either, only your echoes.";
        }
    }

private:
    void go(Step s) {
        step_ = s;
        time_ = echoTime_ = 0;
    }
    bool on_ = false, hit_ = false;
    Step step_ = Step::Move;
    float time_ = 0, moved_ = 0, turned_ = 0, echoTime_ = 0;
};

} // namespace at
