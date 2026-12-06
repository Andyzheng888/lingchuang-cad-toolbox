// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <chrono>

// An interactive caller can service its event loop at import checkpoints.
// Console tools and unattended readers have no callback.
class DRW_LoadProgress {
public:
    enum class Phase { Reading, Expanding, Finishing, Rendering };
    DRW_LoadProgress() : previous(current) { current = this; }
    virtual ~DRW_LoadProgress() { current = previous; }
    DRW_LoadProgress(const DRW_LoadProgress&) = delete;
    DRW_LoadProgress& operator=(const DRW_LoadProgress&) = delete;

    static bool active() { return current != nullptr; }
    static bool preparingFrame() { return current && current->phase == Phase::Rendering; }
    static bool cancelled() { return current && current->stop; }
    static void setPhase(Phase phase) {
        if (current) current->phase = phase;
    }
    static bool checkpoint() {
        auto* session = current;
        if (!session) return true;
        if ((++session->ticks & 15U) == 0 && !session->dispatching) {
            const auto now = Clock::now();
            if (now >= session->nextTick) {
                session->nextTick = now + std::chrono::milliseconds(75);
                session->dispatching = true;
                session->service(session->phase);
                session->dispatching = false;
            }
        }
        return !session->stop;
    }

protected:
    void requestStop() { stop = true; }
    virtual void service(Phase) = 0;

private:
    using Clock = std::chrono::steady_clock;
    inline static thread_local DRW_LoadProgress* current = nullptr;
    DRW_LoadProgress* previous;
    Clock::time_point nextTick{};
    unsigned ticks = 0;
    Phase phase = Phase::Reading;
    bool dispatching = false;
    bool stop = false;
};
