#include "utils/config.hpp"
#include "view/button_close.hpp"
#include "view/mpv_core.hpp"
#include "view/player_setting.hpp"
#include "view/video_view.hpp"

using namespace brls::literals;

/// "title - lang", or whichever is present.
static std::string trackLabel(const MPVTrackInfo& t) {
    if (t.title.empty()) return t.lang;
    if (t.lang.empty()) return t.title;
    return fmt::format("{} - {}", t.title, t.lang);
}

PlayerSetting::PlayerSetting(const jellyfin::Source* src, const std::string& playMethod) {
    this->inflateFromXMLRes("xml/view/player_setting.xml");
    brls::Logger::debug("PlayerSetting: create");
    this->audioTrack->detail->setVisibility(brls::Visibility::GONE);
    this->subtitleTrack->detail->setVisibility(brls::Visibility::GONE);

    this->registerAction("hints/cancel"_i18n, brls::BUTTON_B, [](brls::View* view) {
        brls::Application::popActivity();
        return true;
    });

    this->cancel->registerClickAction([](...) {
        brls::Application::popActivity();
        return true;
    });
    this->cancel->addGestureRecognizer(new brls::TapGestureRecognizer(this->cancel));

    auto& mpv = MPVCore::instance();

    // Direct play: ff-index is Stream.Index. Transcode: no such mapping.
    const bool direct = playMethod != jellyfin::methodTranscode;
    TrackOptions subs, audios;
    makeOptions(subs, audios, src, direct ? mpv.getTrackList() : std::vector<MPVTrackInfo>{}, direct);

    applyTrackOptions(this->subtitleTrack, subs, subTracks.selected, direct);
    applyTrackOptions(this->audioTrack, audios, audioTracks.selected, direct);
    this->audioTrack->detail->setVisibility(brls::Visibility::GONE);

    auto& conf = AppConfig::instance();

/// Fullscreen
#if (defined(__APPLE__) || defined(__linux__) || defined(_WIN32)) && !defined(ANDROID)
    btnFullscreen->init(
        "main/setting/others/fullscreen"_i18n, conf.getItem(AppConfig::FULLSCREEN, false), [](bool value) {
            brls::VideoContext::FULLSCREEN = value;
            AppConfig::instance().setItem(AppConfig::FULLSCREEN, value);
            brls::Application::getPlatform()->getVideoContext()->fullScreen(value);
        });

    btnAlwaysOnTop->init(
        "main/setting/others/always_on_top"_i18n, conf.getItem(AppConfig::ALWAYS_ON_TOP, false), [](bool value) {
            AppConfig::instance().setItem(AppConfig::ALWAYS_ON_TOP, value);
            brls::Application::getPlatform()->setWindowAlwaysOnTop(value);
        });
#else
    btnFullscreen->setVisibility(brls::Visibility::GONE);
    btnAlwaysOnTop->setVisibility(brls::Visibility::GONE);
#endif

    btnBottomBar->init(
        "main/setting/playback/bottom_bar"_i18n, conf.getItem(AppConfig::PLAYER_BOTTOM_BAR, true), [&conf](bool value) {
            MPVCore::BOTTOM_BAR = value;
            conf.setItem(AppConfig::PLAYER_BOTTOM_BAR, value);
        });

    btnOSDOnToggle->init(
        "main/setting/playback/osd_on_toggle"_i18n, conf.getItem(AppConfig::OSD_ON_TOGGLE, true), [&conf](bool value) {
            MPVCore::OSD_ON_TOGGLE = value;
            conf.setItem(AppConfig::OSD_ON_TOGGLE, value);
        });

    /// 片头/片尾跳过方式
    btnSegmentMode->init("main/setting/playback/segment"_i18n,
        {
            "main/setting/playback/segment_off"_i18n,
            "main/setting/playback/segment_ask"_i18n,
            "main/setting/playback/segment_skip"_i18n,
        },
        conf.getValueIndex(AppConfig::PLAYER_SEGMENT_MODE, 1), [&conf](int selected) {
            VideoView::SEGMENT_MODE = segment::toMode(selected);
            conf.setItem(AppConfig::PLAYER_SEGMENT_MODE, selected);
        });

    /// Player mirror
    btnVideoMirror->init("main/setting/filter/mirror"_i18n,
        {
            "hints/off"_i18n,
            "main/setting/filter/hflip"_i18n,
            "main/setting/filter/vflip"_i18n,
        },
        MPVCore::VIDEO_FILTER, [&mpv](int value) {
            MPVCore::VIDEO_FILTER = value;
            switch (value) {
            case 1:
                mpv.command("set", "vf", "hflip");
                break;
            case 2:
                mpv.command("set", "vf", "vflip");
                break;
            default:
                mpv.command("set", "vf", "");
            }
            // 如果正在使用硬解，那么将硬解更新为 auto-copy，避免直接硬解因为不经过 cpu 处理导致镜像翻转无效
            if (MPVCore::HARDWARE_DEC) {
                const char* hwdec = value > 0 ? "auto-copy" : MPVCore::PLAYER_HWDEC_METHOD.c_str();
                mpv.command("set", "hwdec", hwdec);
                brls::Logger::info("MPV hardware decode: {}", hwdec);
            }
        });

    btnVideoRotation->init("main/setting/filter/rotation"_i18n,
        {
            "hints/off"_i18n,
            "90",
            "180",
            "270",
        },
        MPVCore::VIDEO_ROTATION, [&mpv](int value) {
            MPVCore::VIDEO_ROTATION = value;
            switch (value) {
            case 1:
                mpv.command("set", "video-rotate", "90");
                return;
            case 2:
                mpv.command("set", "video-rotate", "180");
                return;
            case 3:
                mpv.command("set", "video-rotate", "270");
                return;
            default:
                mpv.command("set", "video-rotate", "0");
            }
        });

    /// Player aspect
    btnVideoAspect->init("main/setting/aspect/header"_i18n,
        {
            "main/setting/aspect/auto"_i18n,
            "main/setting/aspect/stretch"_i18n,
            "main/setting/aspect/crop"_i18n,
            "4:3",
            "16:9",
        },
        conf.getOptionIndex(AppConfig::PLAYER_ASPECT), [&mpv, &conf](int value) {
            auto& opt = conf.getOptions(AppConfig::PLAYER_ASPECT);
            MPVCore::VIDEO_ASPECT = opt.options.at(value);
            mpv.setAspect(MPVCore::VIDEO_ASPECT);
            conf.setItem(AppConfig::PLAYER_ASPECT, MPVCore::VIDEO_ASPECT);
        });

    /// Subsync
    double subDelay = mpv.getDouble("sub-delay");
    btnSubsync->title->setMarginRight(0);
    btnSubsync->slider->setMarginRight(0);
    btnSubsync->slider->setPointerSize(20);
    btnSubsync->setDetailText(fmt::format("{:.1f}", subDelay));
    btnSubsync->init("main/setting/playback/subsync"_i18n, (subDelay + 10) * 0.05f, [this](float value) {
        float data = value * 20 - 10.f;
        MPVCore::instance().setDouble("sub-delay", data);
        btnSubsync->setDetailText(fmt::format("{:.1f}", data));
    });

    btnEqualizerReset->registerClickAction([this](View* view) {
        btnEqualizerBrightness->slider->setProgress(0.5f);
        btnEqualizerContrast->slider->setProgress(0.5f);
        btnEqualizerSaturation->slider->setProgress(0.5f);
        btnEqualizerGamma->slider->setProgress(0.5f);
        btnEqualizerHue->slider->setProgress(0.5f);
        return true;
    });
    registerHideBackground(btnEqualizerReset);
    setupEqualizer(btnEqualizerBrightness, "main/setting/equalizer/brightness"_i18n, Equalizer::BRIGHTNESS,
        mpv.getDouble("brightness"));
    setupEqualizer(
        btnEqualizerContrast, "main/setting/equalizer/contrast"_i18n, Equalizer::CONTRAST, mpv.getDouble("contrast"));
    setupEqualizer(btnEqualizerSaturation, "main/setting/equalizer/saturation"_i18n, Equalizer::SATURATION,
        mpv.getDouble("saturation"));
    setupEqualizer(btnEqualizerGamma, "main/setting/equalizer/gamma"_i18n, Equalizer::GAMMA, mpv.getDouble("hue"));
    setupEqualizer(btnEqualizerHue, "main/setting/equalizer/hue"_i18n, Equalizer::HUE, mpv.getDouble("gamma"));
}

PlayerSetting::~PlayerSetting() { brls::Logger::debug("PlayerSetting: delete"); }

void PlayerSetting::setupEqualizer(brls::SliderCell* cell, const std::string& title, Equalizer item, double initValue) {
    if (initValue < -100)
        initValue = -100;
    else if (initValue > 100)
        initValue = 100;

    cell->detail->setWidth(50);
    cell->title->setWidth(116);
    cell->title->setMarginRight(0);
    cell->slider->setStep(0.05f);
    cell->slider->setMarginRight(0);
    cell->slider->setPointerSize(20);
    cell->setDetailText(fmt::format("{:.0f}", initValue));
    cell->init(title, (initValue + 100) * 0.005f, [cell, item](float value) {
        auto& mpv = MPVCore::instance();
        int data = (int)(value * 200 - 100);
        cell->setDetailText(std::to_string(data));
        switch (item) {
        case Equalizer::BRIGHTNESS:
            mpv.setInt("brightness", data);
            break;
        case Equalizer::CONTRAST:
            mpv.setInt("contrast", data);
            break;
        case Equalizer::SATURATION:
            mpv.setInt("saturation", data);
            break;
        case Equalizer::GAMMA:
            mpv.setInt("gamma", data);
            break;
        case Equalizer::HUE:
            mpv.setInt("hue", data);
            break;
        default:;
        }
    });
    registerHideBackground(cell->getDefaultFocus());
}

void PlayerSetting::applyTrackOptions(
    brls::SelectorCell* cell, const TrackOptions& options, int& selected, bool direct) {
    if (options.entries.size() < 2) {
        cell->setVisibility(brls::Visibility::GONE);
        return;
    }

    std::vector<std::string> labels;
    labels.reserve(options.entries.size());
    for (const auto& o : options.entries) labels.push_back(o.label);

    // direct: match by mpv track id; transcode: match by Stream.Index
    const int64_t currentId = direct ? MPVCore::instance().getInt(options.mpvProperty, options.defaultMpvId) : 0;
    int value = 0;
    for (size_t i = 0; i < options.entries.size(); i++) {
        const auto& o = options.entries[i];
        if (direct ? o.mpvId == currentId : o.index == selected) value = (int)i;
    }

    cell->init(brls::getStr(options.titleKey), std::move(labels), value,
        [entries = options.entries, direct, property = options.mpvProperty, &selected](int index) {
            auto& mpv = MPVCore::instance();
            const TrackOption& opt = entries[index];
            mpv.setInt(property, opt.mpvId);
            selected = opt.index;
            // Transcode rebuilds the URL; direct just reports the new pick
            CustomEvent::instance().fire(direct ? TRACK_CHANGE : QUALITY_CHANGE, nullptr);
        });
}

void PlayerSetting::registerHideBackground(brls::View* view) {
    view->getFocusEvent()->subscribe([this](...) { this->setBackgroundColor(nvgRGBAf(0.0f, 0.0f, 0.0f, 0.0f)); });
    view->getFocusLostEvent()->subscribe(
        [this](...) { this->setBackgroundColor(brls::Application::getTheme().getColor("brls/backdrop")); });
}

void PlayerSetting::makeOptions(TrackOptions& subs, TrackOptions& audios, const jellyfin::Source* src,
    const std::vector<MPVTrackInfo>& list, bool direct) {
    subs.titleKey = "main/player/subtitle";
    subs.mpvProperty = "sid";
    subs.defaultMpvId = 0;
    audios.titleKey = "main/player/audio";
    audios.mpvProperty = "aid";
    audios.defaultMpvId = 1;

    // mpv track id 0 is the reserved "off" value, matching kNoSubtitle
    subs.entries.push_back({"main/player/none"_i18n, 0, kNoSubtitle});
    if (direct) {
        for (const auto& t : list) {
            TrackList* out;
            const char* kindName;
            if (t.type == MPVTrackType::Subtitle) {
                out = &subs.entries;
                kindName = "sub";
            } else if (t.type == MPVTrackType::Audio) {
                out = &audios.entries;
                kindName = "audio";
            } else {
                continue;
            }

            std::string label = trackLabel(t);
            if (label.empty()) label = fmt::format("{} track {}", kindName, t.id);
            // Sub-add tracks have no ff-index and map to no Jellyfin stream
            const int index = t.ffIndex >= 0 ? static_cast<int>(t.ffIndex) : kUnset;
            out->push_back({label, t.id, index});
        }
        // mpv already reported both kinds
        if (subs.entries.size() > 1 && audios.entries.size() > 0) return;
    }

    // Transcode, or mpv tracks pending (sub-add): fill from MediaStreams
    if (src == nullptr) return;
    const bool hasSubs = subs.entries.size() > 1;
    const bool hasAudios = !audios.entries.empty();
    for (const auto& s : src->MediaStreams) {
        TrackList* out;
        bool filled;
        if (s.Type == jellyfin::streamTypeSubtitle) {
            out = &subs.entries;
            filled = hasSubs;
        } else if (s.Type == jellyfin::streamTypeAudio) {
            out = &audios.entries;
            filled = hasAudios;
        } else {
            continue;
        }
        // Keep mpv entries for kinds that already have real tracks
        if (filled) continue;
        out->push_back({s.DisplayTitle, 0, static_cast<int>(s.Index)});
    }
}

void PlayerSetting::updateTracks(const std::vector<MPVTrackInfo>& list, bool direct) {
    auto fill = [&list](TrackState& state, MPVTrackType type) {
        state.clear();
        for (const auto& t : list) {
            if (t.ffIndex < 0 || t.type != type) continue;
            const int index = static_cast<int>(t.ffIndex);
            if (!state.index2Id.count(index)) state.index2Id[index] = t.id;
        }
    };
    fill(audioTracks, MPVTrackType::Audio);
    fill(subTracks, MPVTrackType::Subtitle);

    // Transcode has no Stream.Index mapping: validating would drop a fresh selection
    if (!direct) return;
    if (audioTracks.selected >= 0 && audioTracks.idOf(audioTracks.selected) < 0) audioTracks.selected = kUnset;
    if (subTracks.selected >= 0 && subTracks.idOf(subTracks.selected) < 0) subTracks.selected = kUnset;
}

void PlayerSetting::applyTrackSelection(
    const std::vector<MPVTrackInfo>& list, const jellyfin::Source* src, bool direct) {
    updateTracks(list, direct);
    // Transcode tracks come from the server; only direct play can switch them here
    if (!direct) return;

    auto& mpv = MPVCore::instance();

    // Untouched selections fall through to the server default, then to mpv's own
    // slang / subs-fallback logic
    if (const auto sub = subtitleIndex()) {
        const int64_t id = *sub == kNoSubtitle ? 0 : subTracks.idOf(*sub);  // kNoSubtitle = sid 0
        if (id >= 0) mpv.setInt("sid", id);
    } else if (src != nullptr && src->DefaultSubtitleStreamIndex >= 0) {
        const int64_t id = subTracks.idOf(src->DefaultSubtitleStreamIndex);
        if (id >= 0) mpv.setInt("sid", id);
    }

    if (const auto audio = audioIndex()) {
        const int64_t id = audioTracks.idOf(*audio);
        if (id >= 0) mpv.setInt("aid", id);
    } else if (src != nullptr && src->DefaultAudioStreamIndex > 0) {
        const int64_t id = audioTracks.idOf(src->DefaultAudioStreamIndex);
        if (id >= 0) mpv.setInt("aid", id);
    }
}
