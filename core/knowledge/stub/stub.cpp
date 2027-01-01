#include "callsign/knowledge/stub.hpp"

namespace callsign {
namespace {

class Stub final : public KnowledgePart {
public:
    KnowledgeResult update(const KnowledgeInput& input) const override { return {input.previous, false}; }
};

}  // namespace

std::unique_ptr<KnowledgePart> make_stub_knowledge() { return std::make_unique<Stub>(); }

}  // namespace callsign
