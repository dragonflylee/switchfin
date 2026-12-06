#pragma once

#include <borealis/core/singleton.hpp>
#include <chrono>
#include <cstdint>
#include <map>
#include <string>

// Bandwidth to the server for Auto quality. Measured once after login and
// cached per server URL for an hour. All functions are for the main thread only.
class Bandwidth : public brls::Singleton<Bandwidth> {
public:
    void start();
    void reset();
    int64_t cached();

private:
    struct Result {
        int64_t bps = 0;
        std::chrono::steady_clock::time_point time;
    };

    int64_t fresh();
    void update(const std::string& url, int64_t bps);

    std::map<std::string, Result> results;
    bool testing = false;
};
