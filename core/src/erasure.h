#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rp {

// Rebuilds lost packets. `units` holds `sources` data units and then
// `parities` parity units, `stride` bytes apart, each `size` bytes long;
// `present` says which arrived. False when too many are missing.
// The code is Reed-Solomon over GF(256) with a Cauchy matrix.
bool restore(uint8_t* units, size_t size, size_t stride, size_t sources, size_t parities,
             const std::vector<bool>& present);

}  // namespace rp
