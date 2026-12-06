#include "utils/bandwidth.hpp"
#include "utils/config.hpp"
#include "utils/misc.hpp"
#include "api/http.hpp"
#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/platform.hpp>
#include <borealis/core/thread.hpp>
#include <fmt/format.h>

// Results are reused for an hour, like jellyfin-web.
static constexpr auto MAX_AGE = std::chrono::hours(1);
// Ask for 70% of the measured rate: a deliberate safety margin, so that a
// stream close to the measured rate doesn't buffer on a fluctuating link.
static constexpr int64_t MARGIN_PERCENT = 70;
// A timed-out test still measures the link if at least this much arrived.
static constexpr size_t MIN_PARTIAL_BYTES = 64 * 1024;

static int64_t measureBitrate(const std::string& url, const std::string& token) {
    HTTP::Header header = {AppConfig::instance().getAuth(token)};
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
        brls::Logger::info("Bitrate test: {} in {:.2f}s = {:.1f} Mbps", misc::formatSize(bytes), seconds, bps / 1e6);
        if (!complete) return bps;
        // a sample that arrives too quickly is dominated by latency: retry bigger
        if (seconds >= 1.0 || i == 1) return bps;
        size = 3000000;
    }
    return 0;
}

// The test measures the real link; when it fails, fall back to what the device
// is connected to: Ethernet for the wired rate, otherwise Wi-Fi.
static int64_t fallback() {
    auto* platform = brls::Application::getPlatform();
#ifdef __PS4__
    return platform->hasEthernetConnection() ? 8000000 : 4000000;
#elif defined(__PSV__)
    return 4000000;
#else
    bool wired = platform->hasEthernetConnection() || !platform->hasWirelessConnection();
    return wired ? 120000000 : 20000000;
#endif
}

int64_t Bandwidth::fresh() {
    auto& c = AppConfig::instance();
    auto it = this->results.find(c.getUrl());
    if (it == this->results.end() || it->second.bps == 0) return 0;
    return std::chrono::steady_clock::now() - it->second.time > MAX_AGE ? 0 : it->second.bps;
}

int64_t Bandwidth::cached() {
    int64_t value = this->fresh();
    return value > 0 ? value : fallback();
}

void Bandwidth::reset() {
    if (this->testing) return;  // a test is already measuring the link right now
    this->results.erase(AppConfig::instance().getUrl());
}

void Bandwidth::update(const std::string& url, int64_t bps) {
    this->testing = false;
    // a failed test isn't kept, so the next start() measures again
    this->results[url] = {bps > 0 ? bps * MARGIN_PERCENT / 100 : 0, std::chrono::steady_clock::now()};
}

void Bandwidth::start() {
    if (this->testing || this->fresh()) return;
    auto& c = AppConfig::instance();
    if (c.getUrl().empty() || c.getToken().empty()) return;

    this->testing = true;
    std::string url = c.getUrl();
    std::string token = c.getToken();
    brls::async([url, token]() {
        int64_t bps = 0;
        try {
            bps = measureBitrate(url, token);
            if (bps <= 0) brls::Logger::warning("Bitrate test failed: short response");
        } catch (const std::exception& ex) {
            brls::Logger::warning("Bitrate test failed: {}", ex.what());
        }
        brls::sync([url, bps]() { Bandwidth::instance().update(url, bps); });
    });
}
