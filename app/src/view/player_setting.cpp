#include "utils/config.hpp"
#include "view/mpv_core.hpp"
#include "view/player_setting.hpp"
#include "view/video_view.hpp"

using namespace brls::literals;

/// "title - lang", or whichever is present; falls back to "Track 2".
static std::string trackLabel(const MPVTrackInfo& t) {
    std::string label;
    if (t.title.empty()) label = t.lang;
    else if (t.lang.empty()) label = t.title;
    else label = fmt::format("{} - {}", t.title, t.lang);
    return label.empty() ? fmt::format("Track {}", t.id) : label;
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

    const bool direct = playMethod != jellyfin::methodTranscode;
    TrackOptions subs, audios;
    makeOptions(subs, audios, src, direct);

    applyTrackOptions(this->subtitleTrack, subs, subTracks);
    applyTrackOptions(this->audioTrack, audios, audioTracks);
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
    setupEqualizer(
        btnEqualizerBrightness, "main/setting/equalizer/brightness"_i18n, "brightness", mpv.getDouble("brightness"));
    setupEqualizer(btnEqualizerContrast, "main/setting/equalizer/contrast"_i18n, "contrast", mpv.getDouble("contrast"));
    setupEqualizer(
        btnEqualizerSaturation, "main/setting/equalizer/saturation"_i18n, "saturation", mpv.getDouble("saturation"));
    setupEqualizer(btnEqualizerGamma, "main/setting/equalizer/gamma"_i18n, "gamma", mpv.getDouble("gamma"));
    setupEqualizer(btnEqualizerHue, "main/setting/equalizer/hue"_i18n, "hue", mpv.getDouble("hue"));
}

PlayerSetting::~PlayerSetting() { brls::Logger::debug("PlayerSetting: delete"); }

void PlayerSetting::setupEqualizer(
    brls::SliderCell* cell, const std::string& title, const char* mpvProperty, double initValue) {
    if (initValue < -100)
        initValue = -100;
    else if (initValue > 100)
        initValue = 100;

    auto& mpv = MPVCore::instance();
    cell->detail->setWidth(50);
    cell->title->setWidth(116);
    cell->title->setMarginRight(0);
    cell->slider->setStep(0.05f);
    cell->slider->setMarginRight(0);
    cell->slider->setPointerSize(20);
    cell->setDetailText(fmt::format("{:.0f}", initValue));
    cell->init(title, (initValue + 100) * 0.005f, [cell, mpvProperty, &mpv](float value) {
        int data = (int)(value * 200 - 100);
        cell->setDetailText(std::to_string(data));
        mpv.setInt(mpvProperty, data);
    });
    registerHideBackground(cell->getDefaultFocus());
}

void PlayerSetting::applyTrackOptions(
    brls::SelectorCell* cell, const TrackOptions& options, TrackState& state) {
    if (options.entries.size() < 2) {
        cell->setVisibility(brls::Visibility::GONE);
        return;
    }

    std::vector<std::string> labels;
    labels.reserve(options.entries.size());
    for (const auto& o : options.entries) labels.push_back(o.label);

    const int64_t currentId = MPVCore::instance().getInt(options.mpvProperty, options.defaultMpvId);
    int value = 0;
    for (size_t i = 0; i < options.entries.size(); i++) {
        const auto& o = options.entries[i];
        if (o.mpvId != kUnset ? o.mpvId == currentId : o.index == state.selected) {
            value = (int)i;
            break;
        }
    }

    cell->init(brls::getStr(options.titleKey), std::move(labels), value,
        [entries = options.entries, property = options.mpvProperty, &state](int index) {
            const TrackOption& opt = entries[index];
            state.selected = opt.index;
            state.preferred = opt.index;
            const bool local = opt.mpvId != kUnset;
            if (local) MPVCore::instance().setInt(property, opt.mpvId);
            CustomEvent::instance().fire(local ? TRACK_CHANGE : QUALITY_CHANGE, nullptr);
        });
}

void PlayerSetting::registerHideBackground(brls::View* view) {
    view->getFocusEvent()->subscribe([this](...) { this->setBackgroundColor(nvgRGBAf(0.0f, 0.0f, 0.0f, 0.0f)); });
    view->getFocusLostEvent()->subscribe(
        [this](...) { this->setBackgroundColor(brls::Application::getTheme().getColor("brls/backdrop")); });
}

void PlayerSetting::makeOptions(
    TrackOptions& subs, TrackOptions& audios, const jellyfin::Source* src, bool direct) {
    subs.titleKey = "main/player/subtitle";
    subs.mpvProperty = "sid";
    subs.defaultMpvId = 0;
    audios.titleKey = "main/player/audio";
    audios.mpvProperty = "aid";
    audios.defaultMpvId = 1;

    // mpv track id 0 is the reserved "off" value, matching kNoSubtitle
    subs.entries.push_back({"main/player/none"_i18n, 0, kNoSubtitle});

    if (src == nullptr) {
        for (const auto& t : MPVCore::instance().getTrackList()) {
            if (t.trackType == jellyfin::streamTypeSubtitle)
                subs.entries.push_back({trackLabel(t), t.id, kUnset});
            else if (t.trackType == jellyfin::streamTypeAudio)
                audios.entries.push_back({trackLabel(t), t.id, kUnset});
        }
        return;
    }

    const auto local = buildTrackMap(src, direct);
    for (const auto& s : src->MediaStreams) {
        if (s.Type != jellyfin::streamTypeSubtitle && s.Type != jellyfin::streamTypeAudio) continue;
        TrackOptions& opts = s.Type == jellyfin::streamTypeSubtitle ? subs : audios;
        const auto it = local.find(static_cast<int>(s.Index));
        opts.entries.push_back({s.DisplayTitle, it != local.end() ? it->second : kUnset, static_cast<int>(s.Index)});
    }
}

std::map<int, int64_t> PlayerSetting::buildTrackMap(const jellyfin::Source* src, bool direct) {
    std::map<int, int64_t> map;
    if (src == nullptr || src->MediaStreams.empty()) return map;

    // Match a mpv track to its Stream.Index: sub-add'ed tracks by the URL mpv
    // echoes back, embedded tracks by counting container streams like ff-index.
    auto streamIndexOf = [src](const MPVTrackInfo& t) {
        if (t.external) {
            const auto& svr = AppConfig::instance().getUrl();
            for (const auto& s : src->MediaStreams) {
                if (s.DeliveryUrl.empty() || s.Type != t.trackType) continue;
                if (svr + s.DeliveryUrl == t.externalFilename) return static_cast<int>(s.Index);
            }
            return kUnset;
        }
        int embedded = 0;
        for (const auto& s : src->MediaStreams) {
            if (s.IsExternal) continue;
            if (embedded++ == t.ffIndex) return s.Type == t.trackType ? static_cast<int>(s.Index) : kUnset;
        }
        return kUnset;
    };

    for (const auto& t : MPVCore::instance().getTrackList()) {
        int index;
        if (!direct && t.trackType == jellyfin::streamTypeAudio) {
            // The server re-muxes around the requested AudioStreamIndex, so mpv's
            // ff-index no longer lines up with the MediaStreams order. Only one
            // audio track ends up in the container, so every entry maps to it.
            index = audioIndex().value_or(src->DefaultAudioStreamIndex);
        } else {
            index = streamIndexOf(t);
        }
        if (index != kUnset && !map.count(index)) map[index] = t.id;
    }
    return map;
}

void PlayerSetting::applyTrackSelection(const jellyfin::Source& src, bool direct) {
    const auto local = buildTrackMap(&src, direct);
    auto idOf = [&local](int index) {
        const auto it = local.find(index);
        return it != local.end() ? it->second : int64_t{-1};
    };

    auto resolve = [&idOf](TrackState& state) {
        if (state.preferred != kUnset) {
            const bool ok = state.preferred == kNoSubtitle || idOf(state.preferred) >= 0;
            state.selected = ok ? state.preferred : kUnset;
        } else if (state.selected >= 0 && idOf(state.selected) < 0) {
            state.selected = kUnset;
        }
    };
    resolve(audioTracks);
    resolve(subTracks);

    auto setTrack = [](const char* property, int64_t id) {
        auto& mpv = MPVCore::instance();
        if (mpv.getInt(property, -1) != id) mpv.setInt(property, id);
    };

    // Untouched selections fall through to the server default, then to mpv's own
    // slang / subs-fallback logic
    auto apply = [&](TrackState& state, const char* property, const std::string& type, int preferred,
                     const std::optional<int>& chosen) {
        if (chosen) {
            const int64_t id = *chosen == kNoSubtitle ? 0 : idOf(*chosen);  // kNoSubtitle = sid 0
            if (id >= 0) setTrack(property, id);
            return;
        }
        // Default: the server's pick, then a track flagged IsDefault, then the first one.
        std::optional<int> def, flagged, first;
        for (const auto& s : src.MediaStreams) {
            if (s.Type != type) continue;
            if (!first) first = static_cast<int>(s.Index);
            if (static_cast<int>(s.Index) == preferred) def = static_cast<int>(s.Index);
            if (!flagged && s.IsDefault) flagged = static_cast<int>(s.Index);
        }
        if (!def) def = flagged ? flagged : first;
        if (!def) return;
        const int64_t id = idOf(*def);
        if (id >= 0) {
            setTrack(property, id);
            state.selected = *def;
        }
    };
    apply(subTracks, "sid", jellyfin::streamTypeSubtitle, src.DefaultSubtitleStreamIndex, subtitleIndex());
    apply(audioTracks, "aid", jellyfin::streamTypeAudio, src.DefaultAudioStreamIndex, audioIndex());
}
