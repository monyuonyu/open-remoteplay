#pragma once
#include <android/log.h>
#define RP_LOG(...) __android_log_print(ANDROID_LOG_INFO, "RemotePlay", __VA_ARGS__)
