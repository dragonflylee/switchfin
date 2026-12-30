//
// Copyright 2023 dragonflylee
//

#pragma once

#include <borealis.hpp>
#include <borealis/core/singleton.hpp>
#include <api/jellyfin/media.hpp>
#include <client/client.hpp>
#include <utils/event.hpp>

class VideoProgressSlider;
class SVGImage;

class MusicView : public brls::Box {
    enum RepeatMode { RepeatNone, RepeatOne, RepeatAll };

public:
    MusicView();
    ~MusicView() override;

    bool isTranslucent() override { return true; }

    static void registerViewAction(brls::View* view);

    /// Id of the track currently playing, empty when nothing is playing
    inline static std::string itemId;

    void load(const std::vector<jellyfin::Track>& items, size_t index);

    void load(const std::vector<remote::DirEntry>& items, size_t index, const std::string& extra);

    static bool showVolumePopup();

    void setActive(bool active);

    void stop();

public:
    struct Track {
        std::string Id;
        std::string Title;
        std::string Album;
        std::string ImageId;
        std::string ImageTag;

        Track() = default;
        explicit Track(const std::string& title) : Title(title) {}
        Track(jellyfin::Track* item) : Id(item->Id), Title(item->Name) {
            this->Album = item->Album;
            this->ImageId = item->AlbumId;
            this->ImageTag = item->AlbumPrimaryImageTag;
        }
    };

private:
    BRLS_BIND(brls::Box, btnPrev, "music/prev");
    BRLS_BIND(brls::Box, btnNext, "music/next");
    BRLS_BIND(brls::Box, btnToggle, "music/toggle");
    BRLS_BIND(brls::Box, btnStop, "music/stop");
    BRLS_BIND(brls::Box, btnSuffle, "music/shuffle");
    BRLS_BIND(brls::Box, btnRepeat, "music/repeat");
    BRLS_BIND(SVGImage, btnRepeatIcon, "music/repeat/icon");
    BRLS_BIND(SVGImage, btnToggleIcon, "music/toggle/icon");
    BRLS_BIND(VideoProgressSlider, osdSlider, "music/progress");
    BRLS_BIND(brls::Label, leftStatusLabel, "music/left/status");
    BRLS_BIND(brls::Label, rightStatusLabel, "music/right/status");
    BRLS_BIND(brls::Label, titleLabel, "music/title");
    BRLS_BIND(brls::Label, albumLabel, "music/album");
    BRLS_BIND(brls::Box, btnVolume, "music/volume");
    BRLS_BIND(SVGImage, volumeIcon, "music/volume/icon");
    BRLS_BIND(brls::Slider, volumeSlider, "music/volume/slider");
    BRLS_BIND(brls::Image, cover, "music/cover");

    bool toggleShuffle();

    bool toggleLoop();

    void registerMpvEvent();

    void unregisterMpvEvent();

    void reset();

    void setTrackInfo(const Track& track);

    MPVEvent::Subscription eventSubscribeID;
    MPVCommandReply::Subscription replySubscribeID;

    using MusicList = std::unordered_map<int64_t, Track>;
    int64_t playSession = 0;
    MusicList playList;

    bool loading = false;

    RepeatMode repeat = RepeatNone;
};