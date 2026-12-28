//
// Created by fang on 2023/3/4.
//

#pragma once

#include <optional>
#include <borealis.hpp>
#include <api/jellyfin/media.hpp>

struct MPVTrackInfo;

class PlayerSetting : public brls::Box {
public:
    PlayerSetting(const jellyfin::Source* src = nullptr, const std::string& playMethod = {});
    ~PlayerSetting() override;

    bool isTranslucent() override { return true; }

    View* getDefaultFocus() override { return this->settings->getDefaultFocus(); }

    /// Local sentinel for "not selected", never sent to the server.
    static constexpr int kUnset = -2;
    /// "No subtitle", matching Jellyfin's SubtitleStreamIndex = -1.
    static constexpr int kNoSubtitle = -1;

    /// The user's choice for one track kind, as a Stream.Index.
    struct TrackState {
        int selected;
        int preferred;

        TrackState() : selected(kUnset), preferred(kUnset) {}

        void clear() {
            selected = kUnset;
            preferred = kUnset;
        }
    };
    inline static TrackState audioTracks;
    inline static TrackState subTracks;

    static std::optional<int> audioIndex() {
        return audioTracks.selected >= 0 ? std::optional<int>(audioTracks.selected) : std::nullopt;
    }

    /// nullopt when not chosen; kNoSubtitle means subtitles off.
    static std::optional<int> subtitleIndex() {
        return subTracks.selected >= kNoSubtitle ? std::optional<int>(subTracks.selected) : std::nullopt;
    }

    /// Excludes "no subtitle".
    static bool hasSubtitleStream() { return subTracks.selected >= 0; }
    /// Rebuild the maps and switch mpv to the selection: user choice, then server default, then mpv.
    static void applyTrackSelection(const jellyfin::Source& src, bool direct);

    static void resetTrackSelection() {
        audioTracks.clear();
        subTracks.clear();
    }

private:
    struct TrackOption {
        std::string label;
        /// mpv track id, or kUnset when mpv does not carry this track locally.
        int64_t mpvId = kUnset;
        int index = kUnset;
    };
    using TrackList = std::vector<TrackOption>;

    /// A dropdown's contents plus the mpv property that switches it.
    struct TrackOptions {
        TrackList entries;
        const char* titleKey = nullptr;
        const char* mpvProperty = nullptr;
        int64_t defaultMpvId = 0;
    };

    /// mpv track id by Stream.Index; a missing key means mpv does not hold that track.
    static std::map<int, int64_t> buildTrackMap(const jellyfin::Source* src, bool direct);

    static void makeOptions(TrackOptions& subs, TrackOptions& audios, const jellyfin::Source* src, bool direct);

    /// Fill one dropdown; `selected` is updated when the user picks an entry.
    static void applyTrackOptions(brls::SelectorCell* cell, const TrackOptions& options, TrackState& state);

    BRLS_BIND(brls::ScrollingFrame, settings, "player/settings");
    BRLS_BIND(brls::Box, cancel, "player/cancel");

    BRLS_BIND(brls::SelectorCell, subtitleTrack, "setting/track/subtitle");
    BRLS_BIND(brls::SelectorCell, audioTrack, "setting/track/audio");
    BRLS_BIND(brls::BooleanCell, btnBottomBar, "setting/player/bottom_bar");
    BRLS_BIND(brls::BooleanCell, btnOSDOnToggle, "setting/player/osd_on_toggle");
    BRLS_BIND(brls::SelectorCell, btnSegmentMode, "setting/player/segment");
    BRLS_BIND(brls::BooleanCell, btnFullscreen, "setting/fullscreen");
    BRLS_BIND(brls::BooleanCell, btnAlwaysOnTop, "setting/always_on_top");
    BRLS_BIND(brls::SelectorCell, btnVideoMirror, "setting/video/mirror");
    BRLS_BIND(brls::SelectorCell, btnVideoRotation, "setting/video/rotation");
    BRLS_BIND(brls::SelectorCell, btnVideoAspect, "setting/video/aspect");
    BRLS_BIND(brls::SliderCell, btnSubsync, "setting/video/subsync");
    // equalizer setting
    BRLS_BIND(brls::RadioCell, btnEqualizerReset, "setting/equalizer/reset");
    BRLS_BIND(brls::SliderCell, btnEqualizerBrightness, "setting/equalizer/brightness");
    BRLS_BIND(brls::SliderCell, btnEqualizerContrast, "setting/equalizer/contrast");
    BRLS_BIND(brls::SliderCell, btnEqualizerSaturation, "setting/equalizer/saturation");
    BRLS_BIND(brls::SliderCell, btnEqualizerGamma, "setting/equalizer/gamma");
    BRLS_BIND(brls::SliderCell, btnEqualizerHue, "setting/equalizer/hue");

    void setupEqualizer(brls::SliderCell* cell, const std::string& title, const char* mpvProperty, double initValue);

    void registerHideBackground(brls::View* view);
};
