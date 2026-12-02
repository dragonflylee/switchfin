/*
    Copyright 2026 dragonflylee
*/

#include "api/discovery.hpp"
#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/platform.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <nlohmann/json.hpp>
#include <optional>
#include <thread>

#if !defined(_WIN32)

// POSIX (Switch, Vita, PS4, Android, macOS, Linux, BSD)
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {
using socket_t = int;
using sock_len_t = socklen_t;
constexpr socket_t INVALID_SOCKET_VALUE = -1;

void close_socket(socket_t fd) { close(fd); }

void set_recv_timeout(socket_t fd, unsigned int ms) {
    struct timeval tv = {static_cast<time_t>(ms / 1000), static_cast<suseconds_t>((ms % 1000) * 1000)};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

}  // namespace

#else

// WinSock (Windows)
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>

#include <cerrno>

namespace {
using socket_t = SOCKET;
using sock_len_t = int;
constexpr socket_t INVALID_SOCKET_VALUE = INVALID_SOCKET;

void close_socket(socket_t fd) { closesocket(fd); }

void set_recv_timeout(socket_t fd, unsigned int ms) {
    DWORD timeout = ms;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
}

}  // namespace

#endif

namespace {

constexpr const char* DISCOVERY_MESSAGE = "who is JellyfinServer?";
constexpr uint16_t DISCOVERY_PORT = 7359;
constexpr size_t BUFFER_SIZE = 2048;
constexpr size_t MAX_SERVERS = 15;
constexpr int PROBE_ROUNDS = 2;
constexpr auto PROBE_INTERVAL = std::chrono::milliseconds(150);
constexpr auto DEFAULT_RECV_TIMEOUT = std::chrono::milliseconds(300);
constexpr const char* DEFAULT_PORT_SUFFIX = ":8096";

/// @brief RAII 关闭 socket，任何返回路径都不会泄漏。
struct SocketGuard {
    socket_t fd;
    ~SocketGuard() { close_socket(fd); }
};

std::string source_address(const sockaddr_in& from) {
    char buf[INET_ADDRSTRLEN];
    if (inet_ntop(AF_INET, &from.sin_addr, buf, sizeof(buf)) == nullptr) return {};
    return std::string(buf);
}

/// @brief 解析一条发现应答；无效或缺少 Id 时返回 std::nullopt。
std::optional<discovery::Server> parse_reply(const char* payload, size_t length, const sockaddr_in& from) {
    try {
        auto json = nlohmann::json::parse(payload, payload + length);
        discovery::Server server;
        server.id = json.value("Id", "");
        server.name = json.value("Name", "");
        server.address = json.value("Address", "");
        if (server.id.empty()) return std::nullopt;
        if (server.address.empty()) {
            std::string host = source_address(from);
            if (host.empty()) return std::nullopt;
            server.address = "http://" + host + DEFAULT_PORT_SUFFIX;
        }
        return server;
    } catch (const std::exception& ex) {
        brls::Logger::warning("Server discovery: invalid reply: {}", ex.what());
        return std::nullopt;
    }
}

}  // namespace

std::vector<discovery::Server> discovery::findServers(unsigned int duration_ms) {
    std::vector<Server> result;

    SocketGuard sock{socket(AF_INET, SOCK_DGRAM, 0)};
    if (sock.fd == INVALID_SOCKET_VALUE) {
        brls::Logger::error("Server discovery: socket() failed");
        return result;
    }

    int on = 1;
    setsockopt(sock.fd, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof(on));
#ifdef SO_REUSEADDR
    setsockopt(sock.fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof(on));
#endif

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(0);
    if (bind(sock.fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) < 0) {
        brls::Logger::error("Server discovery: bind() failed");
        return result;
    }

    // 向各网卡广播地址 + 全局广播地址探测，重复两轮提高到达率
    std::vector<in_addr> targets = brls::Application::getPlatform()->getBroadcastAddress();
    in_addr limited{};
    limited.s_addr = htonl(INADDR_BROADCAST);
    targets.push_back(limited);

    auto probe = [&sock](const in_addr& addr) {
        sockaddr_in dest{};
        dest.sin_family = AF_INET;
        dest.sin_port = htons(DISCOVERY_PORT);
        dest.sin_addr = addr;
        if (sendto(sock.fd, DISCOVERY_MESSAGE, std::strlen(DISCOVERY_MESSAGE), 0,
                reinterpret_cast<sockaddr*>(&dest), sizeof(dest)) < 0)
            brls::Logger::warning("Server discovery: sendto {} failed (errno {})", source_address(dest), errno);
    };

    for (int round = 0; round < PROBE_ROUNDS; ++round) {
        for (const auto& addr : targets) probe(addr);
        std::this_thread::sleep_for(PROBE_INTERVAL);
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(duration_ms);
    std::vector<std::string> seen;

    while (result.size() < MAX_SERVERS) {
        auto remain = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (remain.count() <= 0) break;
        // 超时跟随剩余时间，避免超时后长时间空转
        auto timeout = remain < DEFAULT_RECV_TIMEOUT ? remain : DEFAULT_RECV_TIMEOUT;
        set_recv_timeout(sock.fd, static_cast<unsigned int>(timeout.count()));

        char buffer[BUFFER_SIZE];
        sockaddr_in from{};
        sock_len_t from_len = sizeof(from);
        auto received = recvfrom(sock.fd, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (received <= 0) continue;

        auto server = parse_reply(buffer, static_cast<size_t>(received), from);
        if (!server) continue;
        if (std::find(seen.begin(), seen.end(), server->id) != seen.end()) continue;

        brls::Logger::debug("Server discovery: found {} at {}", server->name, server->address);
        seen.push_back(server->id);
        result.push_back(std::move(*server));
    }

    return result;
}
