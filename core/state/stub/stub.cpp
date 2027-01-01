#include "callsign/state/stub.hpp"

namespace callsign {
namespace {

class Stub final : public StatePart {
public:
    FighterState update(const StateInput& input) const override { return input.previous; }
};

}  // namespace

std::unique_ptr<StatePart> make_stub_state() { return std::make_unique<Stub>(); }

}  // namespace callsign
