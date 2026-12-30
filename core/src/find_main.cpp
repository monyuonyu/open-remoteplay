#include <cstdio>
#include "rp/language.h"
#include "rp/discovery.h"

int main(int argc, char** argv) {
    rp::setLanguage(rp::Language::Japanese);  // a tool of our own
    rp::SearchOptions options;
    options.targets.assign(argv + 1, argv + argc);
    const auto consoles = rp::search(options);
    for (const auto& c : consoles)
        std::printf("%s  %s  %s  %s\n", c.model == rp::Model::PS5 ? "PS5" : "PS4",
                    c.address.c_str(), c.name.c_str(),
                    c.state == rp::PowerState::Ready     ? "起動中"
                    : c.state == rp::PowerState::Standby ? "スタンバイ"
                                                         : "状態不明");
    if (consoles.empty()) std::puts("見つかりませんでした");
    return consoles.empty();
}
