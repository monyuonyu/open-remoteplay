#pragma once
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <optional>
#include <string>

namespace rp::net {

using Clock = std::chrono::steady_clock;

inline std::optional<sockaddr_in> parseAddress(const std::string& address, uint16_t port) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    if (::inet_pton(AF_INET, address.c_str(), &to.sin_addr) != 1) return std::nullopt;
    return to;
}

// A non-blocking socket. The waits end early when `wakeFd` becomes readable.
class Socket {
public:
    explicit Socket(int type, int wakeFd = -1)
        : fd_(::socket(AF_INET, type | SOCK_CLOEXEC | SOCK_NONBLOCK, 0)), wakeFd_(wakeFd) {}
    ~Socket() { if (fd_ >= 0) ::close(fd_); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    int fd() const { return fd_; }

    bool waitFor(short events, Clock::time_point deadline) const {
        for (;;) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - Clock::now()).count();
            if (left <= 0) return false;
            pollfd p[2] = {{fd_, events, 0}, {wakeFd_, POLLIN, 0}};
            const int n = ::poll(p, 2, static_cast<int>(left));
            if (n > 0) return p[1].revents == 0;
            if (n < 0 && errno != EINTR) return false;
        }
    }

    bool connect(const sockaddr_in& to, Clock::time_point deadline) const {
        if (::connect(fd_, reinterpret_cast<const sockaddr*>(&to), sizeof to) == 0) return true;
        if (errno != EINPROGRESS || !waitFor(POLLOUT, deadline)) return false;
        int error = 0;
        socklen_t size = sizeof error;
        if (::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0) return true;
        errno = error;
        return false;
    }

    bool sendAll(const void* data, size_t size, Clock::time_point deadline) const {
        auto at = static_cast<const char*>(data);
        while (size > 0) {
            const auto n = ::send(fd_, at, size, MSG_NOSIGNAL);
            if (n > 0) {
                at += n;
                size -= static_cast<size_t>(n);
            } else if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
                if (!waitFor(POLLOUT, deadline)) return false;
            } else {
                return false;
            }
        }
        return true;
    }

    // Reads until the blank line that ends an HTTP header. What follows it, if
    // anything came along, goes to `rest`.
    std::optional<std::string> readHeader(std::string& rest, Clock::time_point deadline) const {
        std::string in;
        for (;;) {
            char buffer[2048];
            const auto n = ::recv(fd_, buffer, sizeof buffer, 0);
            if (n > 0) {
                in.append(buffer, static_cast<size_t>(n));
                const auto end = in.find("\r\n\r\n");
                if (end != std::string::npos) {
                    rest = in.substr(end + 4);
                    in.resize(end);
                    return in;
                }
                if (in.size() > 16384) return std::nullopt;
            } else if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
                if (!waitFor(POLLIN, deadline)) return std::nullopt;
            } else {
                return std::nullopt;
            }
        }
    }

private:
    int fd_;
    int wakeFd_;
};

}  // namespace rp::net
