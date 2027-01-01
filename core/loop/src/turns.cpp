#include "turns.hpp"

#include <algorithm>
#include <tuple>

namespace callsign {

std::vector<std::size_t> take_turns(std::vector<Turn> turns, std::size_t room) {
    std::sort(turns.begin(), turns.end(), [](const Turn& a, const Turn& b) {
        return std::tuple(a.rank, -a.weight, -a.waited, a.lot, a.index) < std::tuple(b.rank, -b.weight, -b.waited, b.lot, b.index);
    });
    std::vector<std::size_t> taken;
    for (std::size_t place = 0; place < turns.size(); ++place) {
        if (place < room || turns[place].must) taken.push_back(turns[place].index);
    }
    return taken;
}

}  // namespace callsign
