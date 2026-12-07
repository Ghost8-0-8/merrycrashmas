#include "core/contract.hpp"

// THREAD_DEADLOCK : tout ce qui bouge se fige (plateformes, presses, lasers).
namespace {
class Deadlock : public Glitch {
public:
    const char* name() const override { return "THREAD_DEADLOCK"; }
    const char* description() const override { return "Fige tout ce qui bouge (pieges compris)"; }
    void start(World& w) override
    {
        owned = !w.frozen;
        w.frozen = true;
    }
    void update(World&, float) override {}
    void stop(World& w) override
    {
        if (owned) w.frozen = false;
        owned = false;
    }

private:
    bool owned = false;
};
}

std::unique_ptr<Glitch> makeDeadlock() { return std::make_unique<Deadlock>(); }
