#include "callsign/squad/stub.hpp"

namespace callsign {
namespace {

class Stub final : public SquadPart {
public:
    std::vector<OrderGiven> command(const CommandInput&) const override { return {}; }
};

}  // namespace

std::unique_ptr<SquadPart> make_stub_squad() { return std::make_unique<Stub>(); }

}  // namespace callsign
