#pragma once
#include <pthread.h>
#include <syslog.h>

#include <string>

namespace rp {
inline void log(const std::string& s) { ::syslog(LOG_INFO, "RemotePlay: %s", s.c_str()); }
// So that measurements say which thread is which. At most 15 characters.
inline void nameThread(const char* name) { ::pthread_setname_np(::pthread_self(), name); }
}  // namespace rp
