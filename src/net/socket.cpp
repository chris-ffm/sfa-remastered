#include "net/socket.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <utility>

namespace sfa::net {

namespace {

sockaddr_in to_addr(const Endpoint& e) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(e.ip);
    a.sin_port = htons(e.port);
    return a;
}

// Differences between the systems. Windows: according to Microsoft SOCKET always fits into 32 bits, hence int everywhere
#ifdef _WIN32
using SendSize = int;
int new_socket(int type) {
    static const bool started = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    return started ? int(::socket(AF_INET, type, 0)) : -1;
}
SOCKET raw(int fd) { return SOCKET(fd); }
void close_socket(int fd) { closesocket(raw(fd)); }
bool nonblocking(int fd) { u_long on = 1; return ioctlsocket(raw(fd), FIONBIO, &on) == 0; }
bool would_block() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool connecting() { return WSAGetLastError() == WSAEWOULDBLOCK; }
template <class T> int set_option(int fd, int level, int name, const T& v) { return setsockopt(raw(fd), level, name, reinterpret_cast<const char*>(&v), sizeof v); }
#else
using SendSize = size_t;
int new_socket(int type) { return ::socket(AF_INET, type, 0); }
int raw(int fd) { return fd; }
void close_socket(int fd) { ::close(fd); }
bool nonblocking(int fd) {
    const int fl = fcntl(fd, F_GETFL, 0);
    return fl >= 0 && fcntl(fd, F_SETFL, fl | O_NONBLOCK) == 0;
}
bool would_block() { return errno == EAGAIN || errno == EWOULDBLOCK; }
bool connecting() { return errno == EINPROGRESS; }
template <class T> int set_option(int fd, int level, int name, const T& v) { return setsockopt(fd, level, name, &v, sizeof v); }
#endif

void no_sigpipe(int fd) {
#ifdef SO_NOSIGPIPE
    const int one = 1;
    set_option(fd, SOL_SOCKET, SO_NOSIGPIPE, one);
#else
    (void)fd;
#endif
}

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

} // namespace

std::optional<uint32_t> resolve_ipv4(const std::string& host) {
    in_addr a{};
    if (inet_pton(AF_INET, host.c_str(), &a) == 1) return ntohl(a.s_addr);
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return std::nullopt;
    const uint32_t ip = ntohl(reinterpret_cast<const sockaddr_in*>(res->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(res);
    return ip;
}

std::string ip_text(uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 255) + "." + std::to_string((ip >> 8) & 255) + "." + std::to_string(ip & 255);
}

// --- Udp ---

Udp::Udp(Udp&& o) noexcept : fd_(std::exchange(o.fd_, -1)) {}
Udp& Udp::operator=(Udp&& o) noexcept { if (this != &o) { close(); fd_ = std::exchange(o.fd_, -1); } return *this; }
Udp::~Udp() { close(); }

bool Udp::open(uint16_t port) {
    close();
    fd_ = new_socket(SOCK_DGRAM);
    if (fd_ < 0) return false;
    const int one = 1;
    set_option(fd_, SOL_SOCKET, SO_REUSEADDR, one);
    set_option(fd_, SOL_SOCKET, SO_BROADCAST, one);
    const sockaddr_in a = to_addr({0, port});
    if (!nonblocking(fd_) || bind(raw(fd_), reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0) { close(); return false; }
    return true;
}

void Udp::close() { if (fd_ >= 0) close_socket(fd_); fd_ = -1; }

bool Udp::send(const Endpoint& to, const std::string& data) {
    if (fd_ < 0) return false;
    const sockaddr_in a = to_addr(to);
    return sendto(raw(fd_), data.data(), SendSize(data.size()), 0, reinterpret_cast<const sockaddr*>(&a), sizeof a) == ssize_t(data.size());
}

bool Udp::recv(std::string& data, Endpoint& from) {
    if (fd_ < 0) return false;
    char buf[1500];
    sockaddr_in a{};
    socklen_t len = sizeof a;
    const ssize_t n = recvfrom(raw(fd_), buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&a), &len);
    if (n < 0) return false;
    data.assign(buf, size_t(n));
    from = {ntohl(a.sin_addr.s_addr), ntohs(a.sin_port)};
    return true;
}

// --- TcpStream ---

TcpStream::TcpStream(TcpStream&& o) noexcept
    : fd_(std::exchange(o.fd_, -1)), connected_(o.connected_), in_(std::move(o.in_)), out_(std::move(o.out_)) {}
TcpStream& TcpStream::operator=(TcpStream&& o) noexcept {
    if (this != &o) { close(); fd_ = std::exchange(o.fd_, -1); connected_ = o.connected_; in_ = std::move(o.in_); out_ = std::move(o.out_); }
    return *this;
}
TcpStream::~TcpStream() { close(); }

bool TcpStream::connect(const Endpoint& to) {
    close();
    fd_ = new_socket(SOCK_STREAM);
    if (fd_ < 0 || !nonblocking(fd_)) { close(); return false; }
    no_sigpipe(fd_);
    const int one = 1;
    set_option(fd_, IPPROTO_TCP, TCP_NODELAY, one);
    const sockaddr_in a = to_addr(to);
    if (::connect(raw(fd_), reinterpret_cast<const sockaddr*>(&a), sizeof a) == 0) connected_ = true;
    else if (!connecting()) { close(); return false; }
    return true;
}

bool TcpStream::connected() {
    if (fd_ < 0) return false;
    if (connected_) return true;
#ifdef _WIN32   // select reports success (writable) and refusal (exception)
    fd_set ready, failed;
    FD_ZERO(&ready); FD_ZERO(&failed);
    FD_SET(raw(fd_), &ready); FD_SET(raw(fd_), &failed);
    const timeval now{0, 0};
    if (select(0, nullptr, &ready, &failed, &now) <= 0) return false;
    if (FD_ISSET(raw(fd_), &failed)) close();
    else connected_ = true;
    return connected_;
#else
    sockaddr_in a{};
    socklen_t len = sizeof a;
    if (getpeername(raw(fd_), reinterpret_cast<sockaddr*>(&a), &len) == 0) { connected_ = true; return true; }
    int err = 0;
    len = sizeof err;
    getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len);
    if (err != 0 && err != EINPROGRESS && err != EALREADY) close();   // refused
    return false;
#endif
}

std::optional<Endpoint> TcpStream::peer() const {
    if (fd_ < 0) return std::nullopt;
    sockaddr_in a{};
    socklen_t len = sizeof a;
    if (getpeername(raw(fd_), reinterpret_cast<sockaddr*>(&a), &len) != 0) return std::nullopt;
    return Endpoint{ntohl(a.sin_addr.s_addr), ntohs(a.sin_port)};
}

void TcpStream::close() { if (fd_ >= 0) close_socket(fd_); fd_ = -1; connected_ = false; in_.clear(); out_.clear(); }

void TcpStream::send_line(const std::string& line) { out_ += line; out_ += '\n'; }

std::vector<std::string> TcpStream::poll() {
    std::vector<std::string> lines;
    if (!connected()) return lines;
    while (!out_.empty()) {
        const ssize_t n = ::send(raw(fd_), out_.data(), SendSize(out_.size()), kSendFlags);
        if (n > 0) { out_.erase(0, size_t(n)); continue; }
        if (n < 0 && would_block()) break;
        close();
        return lines;
    }
    char buf[4096];
    for (;;) {
        const ssize_t n = ::recv(raw(fd_), buf, sizeof buf, 0);
        if (n > 0) { in_.append(buf, size_t(n)); continue; }
        if (n < 0 && would_block()) break;
        // the other side has closed: hand out the remaining complete lines, then close
        size_t p;
        while ((p = in_.find('\n')) != std::string::npos) { lines.push_back(in_.substr(0, p)); in_.erase(0, p + 1); }
        close();
        return lines;
    }
    size_t p;
    while ((p = in_.find('\n')) != std::string::npos) { lines.push_back(in_.substr(0, p)); in_.erase(0, p + 1); }
    return lines;
}

// --- TcpListener ---

TcpListener::~TcpListener() { close(); }

bool TcpListener::open(uint16_t port) {
    close();
    fd_ = new_socket(SOCK_STREAM);
    if (fd_ < 0) return false;
    const int one = 1;
    set_option(fd_, SOL_SOCKET, SO_REUSEADDR, one);
    const sockaddr_in a = to_addr({0, port});
    if (!nonblocking(fd_) || bind(raw(fd_), reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0 || listen(raw(fd_), 16) != 0) { close(); return false; }
    return true;
}

void TcpListener::close() { if (fd_ >= 0) close_socket(fd_); fd_ = -1; }

std::optional<TcpStream> TcpListener::accept() {
    if (fd_ < 0) return std::nullopt;
    const int c = int(::accept(raw(fd_), nullptr, nullptr));
    if (c < 0) return std::nullopt;
    if (!nonblocking(c)) { close_socket(c); return std::nullopt; }
    no_sigpipe(c);
    const int one = 1;
    set_option(c, IPPROTO_TCP, TCP_NODELAY, one);
    return TcpStream(c);
}

} // namespace sfa::net
