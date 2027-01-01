#include "callsign/perception/stub.hpp"

namespace callsign {
namespace {

class Stub final : public Perception {
public:
    std::vector<Percept> observe(const PerceptionInput&) const override { return {}; }
};

}  // namespace

std::unique_ptr<Perception> make_stub_perception() { return std::make_unique<Stub>(); }

}  // namespace callsign
