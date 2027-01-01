#include "callsign/decision/stub.hpp"

namespace callsign {
namespace {

class Stub final : public DecisionPart {
public:
    Decision decide(const DecisionInput&) const override {
        Decision decision;
        decision.action.kind = ActionKind::Wait;
        decision.reason.text = "заглушка: жду";
        return decision;
    }
};

}  // namespace

std::unique_ptr<DecisionPart> make_stub_decision() { return std::make_unique<Stub>(); }

}  // namespace callsign
