/*
    Copyright 2026 dragonflylee
*/

#pragma once

#include <string>
#include <vector>

/// @brief Jellyfin LAN server discovery (UDP broadcast on port 7359).
namespace discovery {
struct Server {
    std::string id;
    std::string name;
    std::string address;
};

/// @brief Blocking scan; run inside brls::async().
std::vector<Server> findServers(unsigned int duration_ms = 3000);
}  // namespace discovery
