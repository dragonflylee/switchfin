#pragma once

#include <string>
#include <vector>
#include <api/jellyfin/media.hpp>
#include <client/client.hpp>

/// MUSIC_LOAD_TRACKS payload.
struct MusicTrackList {
    const std::vector<jellyfin::Track>& items;
    size_t index = 0;

    MusicTrackList(const std::vector<jellyfin::Track>& items, size_t index) : items(items), index(index) {}
};

/// MUSIC_LOAD_REMOTE payload
struct MusicRemoteList {
    const std::vector<remote::DirEntry>& items;
    size_t index = 0;
    const std::string& extra;

    MusicRemoteList(const std::vector<remote::DirEntry>& items, size_t index, const std::string& extra)
        : items(items), index(index), extra(extra) {}
};
