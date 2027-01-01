#include "callsign/actions/stub.hpp"

namespace callsign {
namespace {

class Stub final : public Actions {
public:
    ActionResult advance(const ActionInput& input) const override {
        ActionResult result{input.self.pose, input.self.loadout, input.progress, {}, {}};
        result.progress.elapsed_s += input.clock.dt();
        return result;
    }
};

}  // namespace

std::unique_ptr<Actions> make_stub_actions() { return std::make_unique<Stub>(); }

}  // namespace callsign
