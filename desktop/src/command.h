#pragma once
#include <string>
#include <vector>

namespace rp {

// Runs a program with `input` on its standard input, and returns what it
// printed: nothing if there's no such program. No window opens on Windows.
std::string runCommand(const std::vector<std::string>& command, const std::string& input = {});

}  // namespace rp
