#pragma once
#include <cstdio>
inline int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { ++failures; std::printf("失敗 %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
inline int finish() {
    std::puts(failures ? "失敗あり" : "すべて合格");
    return failures != 0;
}
