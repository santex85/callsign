#include "callsign/journal/stub.hpp"

namespace callsign {
namespace {

class Stub final : public Journal {
public:
    void begin(const BattleSetup&, const Catalog&) override {}
    void record(const Frame&) override {}
    void finish() override {}
};

}  // namespace

std::unique_ptr<Journal> make_stub_journal() { return std::make_unique<Stub>(); }

}  // namespace callsign
