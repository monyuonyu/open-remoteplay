#include "erasure.h"

#include <array>
#include <utility>

namespace rp {
namespace {

struct Field {
    std::array<uint8_t, 510> power{};
    std::array<uint8_t, 256> log{};
    constexpr Field() {
        unsigned x = 1;
        for (unsigned i = 0; i < 255; ++i) {
            power[i] = power[i + 255] = static_cast<uint8_t>(x);
            log[x] = static_cast<uint8_t>(i);
            x <<= 1;
            if (x & 0x100) x ^= 0x11d;
        }
    }
    constexpr uint8_t multiply(uint8_t a, uint8_t b) const {
        return a && b ? power[size_t{log[a]} + log[b]] : uint8_t{0};
    }
    constexpr uint8_t inverse(uint8_t a) const { return power[255u - log[a]]; }
};
constexpr Field kField;

void addScaled(uint8_t* to, const uint8_t* from, uint8_t factor, size_t size) {
    if (factor == 0) return;
    if (factor == 1) {
        for (size_t i = 0; i < size; ++i) to[i] ^= from[i];
        return;
    }
    std::array<uint8_t, 256> table;
    for (unsigned i = 0; i < 256; ++i) table[i] = kField.multiply(static_cast<uint8_t>(i), factor);
    for (size_t i = 0; i < size; ++i) to[i] ^= table[from[i]];
}

}  // namespace

bool restore(uint8_t* units, size_t size, size_t stride, size_t sources, size_t parities,
             const std::vector<bool>& present) {
    if (sources + parities > 256 || present.size() != sources + parities) return false;
    std::vector<size_t> missing, rows;
    for (size_t i = 0; i < sources; ++i)
        if (!present[i]) missing.push_back(i);
    for (size_t i = 0; i < parities && rows.size() < missing.size(); ++i)
        if (present[sources + i]) rows.push_back(i);
    const size_t n = missing.size();
    if (rows.size() < n) return false;

    const auto factor = [&](size_t row, size_t column) {
        return kField.inverse(static_cast<uint8_t>(row ^ (parities + column)));
    };
    // Each parity unit used gives one equation for the missing units. First
    // take out what the units that did arrive contribute.
    std::vector<uint8_t*> right(n);
    std::vector<uint8_t> left(n * n);
    for (size_t r = 0; r < n; ++r) {
        right[r] = units + (sources + rows[r]) * stride;
        for (size_t c = 0; c < sources; ++c)
            if (present[c]) addScaled(right[r], units + c * stride, factor(rows[r], c), size);
        for (size_t c = 0; c < n; ++c) left[r * n + c] = factor(rows[r], missing[c]);
    }
    // Then solve them. Every square part of a Cauchy matrix can be inverted.
    for (size_t p = 0; p < n; ++p) {
        size_t pivot = p;
        while (pivot < n && left[pivot * n + p] == 0) ++pivot;
        if (pivot == n) return false;
        if (pivot != p) {
            std::swap(right[pivot], right[p]);
            for (size_t c = 0; c < n; ++c) std::swap(left[pivot * n + c], left[p * n + c]);
        }
        const uint8_t scale = kField.inverse(left[p * n + p]);
        for (size_t c = 0; c < n; ++c) left[p * n + c] = kField.multiply(left[p * n + c], scale);
        uint8_t* const row = right[p];
        for (size_t i = 0; i < size; ++i) row[i] = kField.multiply(row[i], scale);
        for (size_t r = 0; r < n; ++r) {
            const uint8_t f = left[r * n + p];
            if (r == p || f == 0) continue;
            for (size_t c = 0; c < n; ++c)
                left[r * n + c] ^= kField.multiply(left[p * n + c], f);
            addScaled(right[r], row, f, size);
        }
    }
    for (size_t i = 0; i < n; ++i) {
        uint8_t* const to = units + missing[i] * stride;
        for (size_t k = 0; k < size; ++k) to[k] = right[i][k];
    }
    return true;
}

}  // namespace rp
