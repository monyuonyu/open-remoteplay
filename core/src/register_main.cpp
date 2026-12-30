// Registers with a PS5 and prints the credentials as JSON, for
// tools/register.py to store. Reads the account ID and the number shown on
// the console from standard input, so they never show in the process list.
#include <cstdio>
#include <iostream>
#include "rp/language.h"
#include "rp/registration.h"
#include "text.h"

int main(int argc, char** argv) {
    rp::setLanguage(rp::Language::Japanese);  // a tool of our own
    std::string account, pin;
    if (argc != 2 || !std::getline(std::cin, account) || !std::getline(std::cin, pin)) return 2;
    const auto bytes = rp::text::parseHex(account);
    rp::AccountId id;
    if (!bytes || bytes->size() != id.size()) return 2;
    std::copy(bytes->begin(), bytes->end(), id.begin());
    const auto r = rp::registerWith(argv[1], id, pin);
    std::fprintf(stderr, "%s", rp::describe(r.error));
    if (r.reason) std::fprintf(stderr, "（理由 %08x）", r.reason);
    std::fputs("\n", stderr);
    if (r.error != rp::RegisterError::None) return 1;
    std::printf("{\"regist_key\":\"%s\",\"session_key\":\"", r.credentials.registKey.c_str());
    for (auto b : r.credentials.sessionKey) std::printf("%02x", b);
    std::printf("\",\"mac\":\"");
    for (auto b : r.credentials.mac) std::printf("%02x", b);
    std::puts("\"}");
}
