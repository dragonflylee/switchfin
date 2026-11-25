#include "utils/bandwidth.hpp"
#include "utils/config.hpp"
#include "api/http.hpp"
#include <borealis/core/logger.hpp>
#include <borealis/core/thread.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

namespace bandwidth {

// Results are reused for an hour, like jellyfin-web.
static constexpr auto MAX_AGE = std::chrono::hours(1);
// Ask for 70% of the measured rate: a deliberate safety margin, so that a
// stream close to the measured rate doesn't buffer on a fluctuating link.
static constexpr int64_t MARGIN_PERCENT = 70;
static constexpr int64_t MAX_BITRATE = 120000000;

static std::string resultKey;
static int64_t result = 0;
static std::chrono::steady_clock::time_point resultTime;
static bool running = false;
static std::vector<std::function<void(int64_t)>> pending;

static std::string currentKey() {
    auto& c = AppConfig::instance();
    return c.getUrl() + "|" + c.getUserId();
}

static int64_t measureBitrate(const std::string& url, const HTTP::Header& header) {
    size_t size = 1000000;
    for (int i = 0; i < 2; i++) {
        auto start = std::chrono::steady_clock::now();
        std::string data = HTTP::get(fmt::format("{}/Playback/BitrateTest?size={}", url, size), header,
            HTTP::Timeout{10000});
        double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (data.size() < size / 2 || seconds <= 0) return 0;
        int64_t bps = static_cast<int64_t>(data.size() * 8 / seconds);
        brls::Logger::info("Bitrate test: {} bytes in {:.2f}s = {:.1f} Mbps", data.size(), seconds, bps / 1e6);
        // a sample that arrives too quickly is dominated by latency: retry bigger
        if (seconds >= 1.0 || i == 1) return bps;
        size = 3000000;
    }
    return 0;
}

static void flush(int64_t value) {
    auto callbacks = std::move(pending);
    pending.clear();
    for (auto& cb : callbacks) cb(value);
}

static void finish(const std::string& key, int64_t bps) {
    running = false;
    resultKey = key;
    result = bps > 0 ? std::min(bps * MARGIN_PERCENT / 100, MAX_BITRATE) : -1;
    resultTime = std::chrono::steady_clock::now();

    // the server or user changed while testing: the waiting players need a new result
    if (key != currentKey() && !pending.empty()) return start();
    flush(result);
}

int64_t cached() {
    if (result == 0 || resultKey != currentKey()) return 0;
    if (std::chrono::steady_clock::now() - resultTime > MAX_AGE) return 0;
    return result;
}

void start() {
    if (running || cached() != 0) return;
    auto& c = AppConfig::instance();
    // not logged in: nothing to measure, don't leave players waiting
    if (c.getUrl().empty() || c.getToken().empty()) return flush(-1);

    running = true;
    std::string key = currentKey();
    std::string url = c.getUrl();
    HTTP::Header header = {c.getAuth(c.getToken())};
    brls::async([key, url, header]() {
        int64_t bps = 0;
        try {
            bps = measureBitrate(url, header);
            if (bps <= 0) brls::Logger::warning("Bitrate test failed: short response");
        } catch (const std::exception& ex) {
            brls::Logger::warning("Bitrate test failed: {}", ex.what());
        }
        brls::sync([key, bps]() { finish(key, bps); });
    });
}

void request(std::function<void(int64_t)> cb) {
    int64_t value = cached();
    if (value != 0) return cb(value);
    pending.push_back(std::move(cb));
    start();
}

}  // namespace bandwidth
