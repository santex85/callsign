#include "callsign/data/stub.hpp"

namespace callsign {
namespace {

class Stub final : public DataLoader {
public:
    ParameterTable load_parameters(const std::filesystem::path&) const override { return {}; }
    Catalog load_catalog(const std::filesystem::path&) const override { return {}; }
    std::vector<FighterSpec> load_fighters(const std::filesystem::path&, const Catalog&) const override { return {}; }
    MapDesc load_map(const std::filesystem::path&) const override { return make_flat_map(100.0f, 100.0f); }
};

}  // namespace

std::unique_ptr<DataLoader> make_stub_data() { return std::make_unique<Stub>(); }

}  // namespace callsign
