#pragma once

// Thin wrapper around POSIX sockets or Winsock (IPv4, non-blocking) for the network lobby (port addition, project decision:
// TCP/IP instead of the IPX/modem/direct connection of the original, which uses WSOCK32 directly). No waiting: every function returns immediately,
// the engine polls at its own pace.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sfa::net {

struct Endpoint {
    uint32_t ip = 0;     // host byte order
    uint16_t port = 0;
    bool operator==(const Endpoint&) const = default;
};

constexpr uint32_t kLoopback = 0x7f000001;    // 127.0.0.1
constexpr uint32_t kBroadcast = 0xffffffff;   // 255.255.255.255

std::optional<uint32_t> resolve_ipv4(const std::string& host);   // numeric form or name (getaddrinfo, blocks briefly for names)
std::string ip_text(uint32_t ip);

class Udp {
public:
    Udp() = default;
    Udp(const Udp&) = delete;
    Udp& operator=(const Udp&) = delete;
    Udp(Udp&& o) noexcept;
    Udp& operator=(Udp&& o) noexcept;
    ~Udp();
    bool open(uint16_t port);   // 0 = any port; broadcast allowed
    bool is_open() const { return fd_ >= 0; }
    void close();
    bool send(const Endpoint& to, const std::string& data);
    bool recv(std::string& data, Endpoint& from);   // false = nothing there
private:
    int fd_ = -1;
};

// TCP connection with a line protocol ('\n'); connecting happens in the background.
class TcpStream {
public:
    TcpStream() = default;
    explicit TcpStream(int fd) : fd_(fd), connected_(true) {}
    TcpStream(const TcpStream&) = delete;
    TcpStream& operator=(const TcpStream&) = delete;
    TcpStream(TcpStream&& o) noexcept;
    TcpStream& operator=(TcpStream&& o) noexcept;
    ~TcpStream();
    bool connect(const Endpoint& to);
    bool is_open() const { return fd_ >= 0; }
    bool connected();                         // connection established (checks the pending attempt)
    std::optional<Endpoint> peer() const;     // address of the other side
    void close();
    void send_line(const std::string& line);  // buffered, goes out with the next poll
    std::vector<std::string> poll();          // send, receive; complete lines without '\n'; other side gone → is_open() == false
private:
    int fd_ = -1;
    bool connected_ = false;
    std::string in_, out_;
};

class TcpListener {
public:
    TcpListener() = default;
    TcpListener(const TcpListener&) = delete;
    TcpListener& operator=(const TcpListener&) = delete;
    ~TcpListener();
    bool open(uint16_t port);
    bool is_open() const { return fd_ >= 0; }
    void close();
    std::optional<TcpStream> accept();
private:
    int fd_ = -1;
};

} // namespace sfa::net
