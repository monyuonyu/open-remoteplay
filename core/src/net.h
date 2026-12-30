// Sockets the same way on every platform.
#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>

namespace rp::net {

using Clock = std::chrono::steady_clock;

#ifdef _WIN32
using Handle = SOCKET;
using Poll = WSAPOLLFD;
constexpr Handle kNone = INVALID_SOCKET;
inline void closeHandle(Handle h) { ::closesocket(h); }
inline int poll(Poll* p, unsigned count, int ms) {
    // Unlike the others it fails, rather than skips, entries without a socket.
    Poll valid[8];
    unsigned index[8], n = 0;
    for (unsigned i = 0; i < count; ++i) {
        p[i].revents = 0;
        if (p[i].fd == kNone) continue;
        valid[n] = p[i];
        index[n++] = i;
    }
    if (n == 0) {
        ::Sleep(static_cast<DWORD>(ms));
        return 0;
    }
    const int result = ::WSAPoll(valid, n, ms);
    for (unsigned i = 0; i < n; ++i) p[index[i]].revents = valid[i].revents;
    return result;
}
inline int lastError() { return ::WSAGetLastError(); }
inline bool wouldBlock(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
inline bool interrupted(int e) { return e == WSAEINTR; }
inline bool outOfRoom(int e) { return e == WSAEWOULDBLOCK || e == WSAENOBUFS; }
using Size = int;
constexpr int kSendFlags = 0;
struct Startup {
    Startup() {
        WSADATA data;
        ok = ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~Startup() { if (ok) ::WSACleanup(); }
    bool ok;
};
inline void prepare() { static const Startup startup; }
#else
using Handle = int;
using Poll = pollfd;
constexpr Handle kNone = -1;
inline void closeHandle(Handle h) { ::close(h); }
inline int poll(Poll* p, unsigned count, int ms) { return ::poll(p, count, ms); }
inline int lastError() { return errno; }
inline bool wouldBlock(int e) { return e == EAGAIN || e == EWOULDBLOCK || e == EINPROGRESS; }
inline bool interrupted(int e) { return e == EINTR; }
inline bool outOfRoom(int e) { return wouldBlock(e) || e == ENOBUFS; }
using Size = size_t;
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif
inline void prepare() {}
#endif

inline void dontWait(Handle h) {
#ifdef _WIN32
    u_long on = 1;
    ::ioctlsocket(h, FIONBIO, &on);
#else
    ::fcntl(h, F_SETFL, ::fcntl(h, F_GETFL) | O_NONBLOCK);
#endif
}

inline Handle open(int type) {
    prepare();
    const Handle h = ::socket(AF_INET, type, 0);
    if (h == kNone) return h;
    dontWait(h);
#ifdef _WIN32
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
    if (type == SOCK_DGRAM) {  // or one refused packet would break the socket
        BOOL off = FALSE;
        DWORD unused = 0;
        ::WSAIoctl(h, SIO_UDP_CONNRESET, &off, sizeof off, nullptr, 0, &unused, nullptr, nullptr);
    }
#else
    ::fcntl(h, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    const int on = 1;
    ::setsockopt(h, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
#endif
    return h;
}

template <typename T>
bool setOption(Handle h, int name, T value) {
    return ::setsockopt(h, SOL_SOCKET, name, reinterpret_cast<const char*>(&value), sizeof value) == 0;
}
inline long long send(Handle h, const void* data, size_t size) {
    return ::send(h, static_cast<const char*>(data), static_cast<Size>(size), kSendFlags);
}
inline long long receive(Handle h, void* data, size_t size) {
    return ::recv(h, static_cast<char*>(data), static_cast<Size>(size), 0);
}

inline std::optional<sockaddr_in> parseAddress(const std::string& address, uint16_t port) {
    prepare();
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    if (::inet_pton(AF_INET, address.c_str(), &to.sin_addr) != 1) return std::nullopt;
    return to;
}

// Something to wait for along with sockets, that other threads can set off: a
// socket connected to itself, since that works everywhere.
class Signal {
public:
    Signal() : handle_(open(SOCK_DGRAM)) {
        auto self = *parseAddress("127.0.0.1", 0);
        socklen_t size = sizeof self;
        const auto address = reinterpret_cast<sockaddr*>(&self);
        if (handle_ == kNone || ::bind(handle_, address, sizeof self) != 0 ||
            ::getsockname(handle_, address, &size) != 0 || ::connect(handle_, address, size) != 0)
            throw std::runtime_error("no loopback socket");
    }
    ~Signal() { closeHandle(handle_); }
    Signal(const Signal&) = delete;
    Signal& operator=(const Signal&) = delete;
    void set() const { net::send(handle_, "", 1); }
    bool isSet() const {
        Poll p{handle_, POLLIN, 0};
        return net::poll(&p, 1, 0) > 0;
    }
    void clear() const {
        char unused[16];
        while (net::receive(handle_, unused, sizeof unused) > 0) {}
    }
    Handle handle() const { return handle_; }

private:
    Handle handle_;
};

// A non-blocking socket. The waits end early when `stop` is set.
class Socket {
public:
    explicit Socket(int type, const Signal* stop = nullptr)
        : handle_(open(type)), stop_(stop ? stop->handle() : kNone) {}
    // Takes over one that's already connected.
    Socket(Handle handle, const Signal& stop) : handle_(handle), stop_(stop.handle()) { dontWait(handle_); }
    ~Socket() { if (handle_ != kNone) closeHandle(handle_); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Handle handle() const { return handle_; }

    bool waitFor(short events, Clock::time_point deadline) const {
        for (;;) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - Clock::now()).count();
            if (left <= 0) return false;
            Poll p[2] = {{handle_, events, 0}, {stop_, POLLIN, 0}};
            const int n = net::poll(p, 2, static_cast<int>(left));
            if (n > 0) return p[1].revents == 0;
            if (n < 0 && !interrupted(lastError())) return false;
        }
    }

    bool connect(const sockaddr_in& to, Clock::time_point deadline) const {
        if (::connect(handle_, reinterpret_cast<const sockaddr*>(&to), sizeof to) == 0) return true;
        if (!wouldBlock(lastError()) || !waitFor(POLLOUT, deadline)) return false;
        int error = 0;
        socklen_t size = sizeof error;
        return ::getsockopt(handle_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) == 0 &&
               error == 0;
    }

    bool sendAll(const void* data, size_t size, Clock::time_point deadline) const {
        auto at = static_cast<const char*>(data);
        while (size > 0) {
            const auto n = net::send(handle_, at, size);
            if (n > 0) {
                at += n;
                size -= static_cast<size_t>(n);
                continue;
            }
            const int e = lastError();
            if (n == 0 || !(wouldBlock(e) || interrupted(e)) || !waitFor(POLLOUT, deadline)) return false;
        }
        return true;
    }

    // Waits for data. 0 when the connection has ended, or the wait has.
    size_t read(void* data, size_t size, Clock::time_point deadline) const {
        for (;;) {
            const auto n = net::receive(handle_, data, size);
            if (n >= 0) return static_cast<size_t>(n);
            const int e = lastError();
            if (!(wouldBlock(e) || interrupted(e)) || !waitFor(POLLIN, deadline)) return 0;
        }
    }

    // Reads until the blank line that ends an HTTP header. What follows it, if
    // anything came along, goes to `rest`.
    std::optional<std::string> readHeader(std::string& rest, Clock::time_point deadline) const {
        std::string in;
        while (in.size() < 16384) {
            char buffer[2048];
            const auto n = read(buffer, sizeof buffer, deadline);
            if (n == 0) return std::nullopt;
            in.append(buffer, n);
            const auto end = in.find("\r\n\r\n");
            if (end == std::string::npos) continue;
            rest = in.substr(end + 4);
            in.resize(end);
            return in;
        }
        return std::nullopt;
    }

private:
    Handle handle_;
    Handle stop_;
};

}  // namespace rp::net
