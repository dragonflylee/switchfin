#include "utils/config.hpp"
#include "view/button_close.hpp"
#include "view/mpv_core.hpp"
#include "view/player_setting.hpp"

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

    // Direct play resolves tracks against the server list; transcode has only server tracks.
    const bool direct = playMethod != jellyfin::methodTranscode;
    TrackOptions subs, audios;
    makeOptions(subs, audios, src, direct);

    applyTrackOptions(this->subtitleTrack, subs, subTracks, direct);
    applyTrackOptions(this->audioTrack, audios, audioTracks, direct);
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
    brls::SelectorCell* cell, const TrackOptions& options, TrackState& state, bool direct) {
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
        if (direct ? o.mpvId == currentId : o.index == state.selected) value = (int)i;
    }

    cell->init(brls::getStr(options.titleKey), std::move(labels), value,
        [entries = options.entries, direct, property = options.mpvProperty, &state](int index) {
            auto& mpv = MPVCore::instance();
            const TrackOption& opt = entries[index];
            mpv.setInt(property, opt.mpvId);
            state.selected = opt.index;
            state.preferred = opt.index;
            // Transcode rebuilds the URL; direct just reports the new pick
            CustomEvent::instance().fire(direct ? TRACK_CHANGE : QUALITY_CHANGE, nullptr);
        });
}

void PlayerSetting::registerHideBackground(brls::View* view) {
    view->getFocusEvent()->subscribe([this](...) { this->setBackgroundColor(nvgRGBAf(0.0f, 0.0f, 0.0f, 0.0f)); });
    view->getFocusLostEvent()->subscribe(
        [this](...) { this->setBackgroundColor(brls::Application::getTheme().getColor("brls/backdrop")); });
}

void PlayerSetting::makeOptions(TrackOptions& subs, TrackOptions& audios, const jellyfin::Source* src, bool direct) {
    subs.titleKey = "main/player/subtitle";
    subs.mpvProperty = "sid";
    subs.defaultMpvId = 0;
    audios.titleKey = "main/player/audio";
    audios.mpvProperty = "aid";
    audios.defaultMpvId = 1;

    // mpv track id 0 is the reserved "off" value, matching kNoSubtitle
    subs.entries.push_back({"main/player/none"_i18n, 0, kNoSubtitle});

    // Server titles are the canonical labels; mpv only names external files after their path.
    std::map<int, std::string> titles;
    if (src != nullptr) {
        for (const auto& s : src->MediaStreams) titles[static_cast<int>(s.Index)] = s.DisplayTitle;
    }
    auto titleOf = [&titles](int index) -> const std::string* {
        const auto it = titles.find(index);
        return it != titles.end() && !it->second.empty() ? &it->second : nullptr;
    };

    // Transcode: the tracks only exist on the server.
    if (!direct) {
        if (src == nullptr) return;
        for (const auto& s : src->MediaStreams) {
            if (s.Type == jellyfin::streamTypeSubtitle)
                subs.entries.push_back({s.DisplayTitle, 0, static_cast<int>(s.Index)});
            else if (s.Type == jellyfin::streamTypeAudio)
                audios.entries.push_back({s.DisplayTitle, 0, static_cast<int>(s.Index)});
        }
        return;
    }

    // Direct play: list whatever mpv loaded. Stream.Index mapping is only
    // available when a server stream list was supplied (nullptr = local file).
    for (const auto& t : MPVCore::instance().getTrackList()) {
        const int index = src != nullptr ? streamIndexOf(t, *src) : kUnset;
        const std::string* title = titleOf(index);
        const std::string label = title ? *title : trackLabel(t);
        if (t.trackType == jellyfin::streamTypeSubtitle) subs.entries.push_back({label, t.id, index});
        else if (t.trackType == jellyfin::streamTypeAudio) audios.entries.push_back({label, t.id, index});
    }
}

int PlayerSetting::streamIndexOf(const MPVTrackInfo& t, const jellyfin::Source& src) {
    if (src.MediaStreams.empty()) return kUnset;
    if (t.external) {
        // External tracks are identified by the URL mpv echoes back, not by ff-index.
        const auto& svr = AppConfig::instance().getUrl();
        for (const auto& s : src.MediaStreams)
            if (s.IsExternal && svr + s.DeliveryUrl == t.externalFilename) return static_cast<int>(s.Index);
        return kUnset;
    }
    // Embedded tracks: mpv's ff-index counts container streams in order, so
    // walk the non-external streams the same way and compare with ff-index.
    int embedded = 0;
    for (const auto& s : src.MediaStreams) {
        if (s.IsExternal) continue;
        if (embedded++ == t.ffIndex) return s.Type == t.trackType ? static_cast<int>(s.Index) : kUnset;
    }
    return kUnset;
}

void PlayerSetting::updateTracks(const std::vector<MPVTrackInfo>& list, const jellyfin::Source& src) {
    auto fill = [&list, &src](TrackState& state, const std::string& type) {
        state.index2Id.clear();
        for (const auto& t : list) {
            if (t.trackType != type) continue;
            const int index = streamIndexOf(t, src);
            if (index != kUnset && !state.index2Id.count(index)) state.index2Id[index] = t.id;
        }
    };
    fill(audioTracks, jellyfin::streamTypeAudio);
    fill(subTracks, jellyfin::streamTypeSubtitle);
}

void PlayerSetting::applyTrackSelection(const jellyfin::Source& src, bool direct) {
    auto& mpv = MPVCore::instance();
    updateTracks(mpv.getTrackList(), src);

    // Transcode carries over only the user's pick; a stale pick is checked against
    // Stream.Index in direct play.
    auto resolve = [direct](TrackState& state) {
        if (state.preferred != kUnset) {
            const bool ok = state.preferred == kNoSubtitle || !direct || state.idOf(state.preferred) >= 0;
            state.selected = ok ? state.preferred : kUnset;
        } else if (direct && state.selected >= 0 && state.idOf(state.selected) < 0) {
            state.selected = kUnset;
        }
    };
    resolve(audioTracks);
    resolve(subTracks);

    auto setTrack = [&mpv](const char* property, int64_t id) {
        if (mpv.getInt(property, -1) != id) mpv.setInt(property, id);
    };

    // Untouched selections fall through to the server default, then to mpv's own
    // slang / subs-fallback logic
    if (const auto sub = subtitleIndex()) {
        const int64_t id = *sub == kNoSubtitle ? 0 : subTracks.idOf(*sub);  // kNoSubtitle = sid 0
        if (id >= 0) setTrack("sid", id);
    } else if (src.DefaultSubtitleStreamIndex >= 0) {
        // sub-add already selected the default subtitle, so only sync the state
        const int64_t id = subTracks.idOf(src.DefaultSubtitleStreamIndex);
        if (id >= 0) {
            setTrack("sid", id);
            subTracks.selected = src.DefaultSubtitleStreamIndex;
        }
    }

    if (const auto audio = audioIndex()) {
        const int64_t id = audioTracks.idOf(*audio);
        if (id >= 0) setTrack("aid", id);
    } else if (src.DefaultAudioStreamIndex > 0) {
        const int64_t id = audioTracks.idOf(src.DefaultAudioStreamIndex);
        if (id >= 0) {
            setTrack("aid", id);
            audioTracks.selected = src.DefaultAudioStreamIndex;
        }
    }
}
