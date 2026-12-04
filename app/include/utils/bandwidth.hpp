#pragma once

#include <cstdint>
#include <functional>

// Bandwidth to the server for Auto quality. Like jellyfin-web, it is measured
// once in the background shortly after login and reused for an hour, until
// the server or user changes. All functions are for the main thread only.
namespace bandwidth {

// Starts a background test unless there is a fresh result for the current
// server and user, or a test is already running.
void start();

// Calls cb on the main thread with the result: the bitrate to request (> 0),
// or -1 if the test failed. Right away if a fresh result exists, otherwise
// when the running (or a newly started) test finishes. A failed test is not
// kept, so the next call measures again.
void request(std::function<void(int64_t)> cb);

// Drops the current result, so the next request measures again (picking
// Auto in the player). Does nothing while a test is running.
void reset();

// The fresh result for the current server and user (> 0), or 0 if there is
// none (never measured, too old, or the last test failed).
int64_t cached();

}  // namespace bandwidth
