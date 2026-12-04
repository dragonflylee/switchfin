#include "utils/bandwidth.hpp"
#include "utils/config.hpp"
#include "api/http.hpp"
#include <borealis/core/logger.hpp>
#include <borealis/core/thread.hpp>
#include <fmt/format.h>
#include <chrono>
#include <sstream>
#include <string>
#include <vector>

namespace bandwidth {

// Results are reused for an hour, like jellyfin-web.
static constexpr auto MAX_AGE = std::chrono::hours(1);
// Ask for 70% of the measured rate: a deliberate safety margin, so that a
// stream close to the measured rate doesn't buffer on a fluctuating link.
static constexpr int64_t MARGIN_PERCENT = 70;
// A timed-out test still measures the link if at least this much arrived.
static constexpr size_t MIN_PARTIAL_BYTES = 64 * 1024;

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
        std::ostringstream body;
        HTTP s;
        HTTP::set_option(s, header, HTTP::Timeout{10000});
        auto start = std::chrono::steady_clock::now();
        bool complete = true;
        try {
            s._get(fmt::format("{}/Playback/BitrateTest?size={}", url, size), &body);
        } catch (const std::exception& ex) {
            // A slow link runs out of time: what arrived until then is still a
            // measurement (a low one), unlike no connection at all.
            if (body.tellp() < static_cast<std::streamoff>(MIN_PARTIAL_BYTES)) throw;
            brls::Logger::info("Bitrate test cut short ({}), using the partial download", ex.what());
            complete = false;
        }
        double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        size_t bytes = static_cast<size_t>(body.tellp());
        if ((complete && bytes < size / 2) || seconds <= 0) return 0;
        int64_t bps = static_cast<int64_t>(bytes * 8 / seconds);
        brls::Logger::info("Bitrate test: {} bytes in {:.2f}s = {:.1f} Mbps", bytes, seconds, bps / 1e6);
        if (!complete) return bps;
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
    // A failed test isn't kept: the next request measures again instead of
    // reusing the failure.
    resultKey = key;
    result = bps > 0 ? bps * MARGIN_PERCENT / 100 : 0;
    resultTime = std::chrono::steady_clock::now();

    // the server or user changed while testing: the waiting players need a new result
    if (key != currentKey() && !pending.empty()) return start();
    flush(result > 0 ? result : -1);
}

int64_t cached() {
    if (result == 0 || resultKey != currentKey()) return 0;
    if (std::chrono::steady_clock::now() - resultTime > MAX_AGE) return 0;
    return result;
}

void reset() {
    if (running) return;  // a test is already measuring the link right now
    result = 0;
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
