#include "callsign/ballistics/stub.hpp"

namespace callsign {
namespace {

class Stub final : public Ballistics {
public:
    BallisticsResult advance(const BallisticsInput& input) const override { return {input.previous, {}}; }
};

}  // namespace

std::unique_ptr<Ballistics> make_stub_ballistics() { return std::make_unique<Stub>(); }

}  // namespace callsign
