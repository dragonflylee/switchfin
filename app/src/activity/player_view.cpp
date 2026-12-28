#include "activity/player_view.hpp"
#include "api/jellyfin.hpp"
#include "utils/bandwidth.hpp"
#include "utils/dialog.hpp"
#include "utils/misc.hpp"
#include "utils/event.hpp"
#include "view/danmaku_core.hpp"
#include "view/mpv_core.hpp"
#include "view/player_setting.hpp"
#include "view/video_view.hpp"
#include "view/video_profile.hpp"
#include <tinyxml2.h>

using namespace brls::literals;

PlayerView::PlayerView(const jellyfin::Item& item, const uint64_t seekTicks, const std::string& sourceId)
    : itemId(item.Id) {
    PlayerSetting::resetTrackSelection();

    float width = brls::Application::contentWidth;
    float height = brls::Application::contentHeight;
    view = new VideoView();
    view->setDimensions(width, height);
    view->setWidthPercentage(100);
    view->setHeightPercentage(100);
    view->setId("video");
    this->setDimensions(width, height);
    this->addView(view);
    view->registerVideoQuality([this](...) { return this->toggleQuality(); });

    auto& mpv = MPVCore::instance();

    brls::Application::pushActivity(new brls::Activity(this), brls::TransitionAnimation::NONE);

    playSubscribeID = view->getPlayEvent()->subscribe([this](int index) { this->playIndex(index); });

    chapterSelectSubscribeID = view->getChapterSelectEvent()->subscribe([this](int index) {
        if (index < 0 || index >= (int)this->chapters.size()) return;
        MPVCore::instance().seek(this->chapters[index].StartPositionTicks / jellyfin::PLAYTICKS);
    });

    settingSubscribeID = view->getSettingEvent()->subscribe([this]() {
        brls::View* setting = new PlayerSetting(&this->stream, this->playMethod);
        brls::Application::pushActivity(new brls::Activity(setting));
    });

    eventSubscribeID = mpv.getEvent()->subscribe([this](MpvEventEnum event) {
        auto& mpv = MPVCore::instance();
        // brls::Logger::info("mpv event => : {}", event);
        switch (event) {
        case MpvEventEnum::MPV_RESUME:
            this->reportPlay();
            view->getProfile()->init(this->playMethod);
            break;
        case MpvEventEnum::MPV_PAUSE:
            this->reportPlay(true);
            break;
        case MpvEventEnum::LOADING_END:
            this->reportStart();
            break;
        case MpvEventEnum::MPV_STOP:
            this->reportStop();
            break;
        case MpvEventEnum::MPV_LOADED: {
            // Added via sub-add/audio-add, not loadfile options: sub-files is a
            // PATHLIST option that splits URLs on ':'.
            const bool direct = this->playMethod != jellyfin::methodTranscode;
            auto& svr = AppConfig::instance().getUrl();
            for (auto& s : this->stream.MediaStreams) {
                if (s.Type != jellyfin::streamTypeSubtitle && s.Type != jellyfin::streamTypeAudio) continue;
                if (s.DeliveryUrl.empty() || (direct && !s.IsExternal)) continue;
                std::string url = svr + s.DeliveryUrl;
                mpv.command(s.Type == jellyfin::streamTypeSubtitle ? "sub-add" : "audio-add", url.c_str(), "auto",
                    s.DisplayTitle.c_str());
            }
            PlayerSetting::applyTrackSelection(
                this->stream, this->playMethod != jellyfin::methodTranscode);
            if (DanmakuCore::PLUGIN_ACTIVE && !this->stream.IsInfiniteStream) {
                this->requestDanmaku();
            }
            break;
        }
        case MpvEventEnum::TRACKS_CHANGED: {
            PlayerSetting::applyTrackSelection(this->stream, this->playMethod != jellyfin::methodTranscode);
            break;
        }
        case MpvEventEnum::UPDATE_PROGRESS:
            if (mpv.video_progress % 10 == 0) this->reportPlay();
            break;
        default:;
        }
    });
    // 自定义的mpv事件
    customEventSubscribeID = CustomEvent::instance().subscribe([this](const std::string& event, void* data) {
        if (event == QUALITY_CHANGE) {
            this->playMedia(MPVCore::instance().playback_time * jellyfin::PLAYTICKS);
        } else if (event == TRACK_CHANGE) {
            this->reportPlay();
        } else if (event == SYNC_STOP) {
            VideoView::close();
        } else if (event == "PreviousTrack") {
            this->view->playNext(-1);
        } else if (event == "NextTrack") {
            this->view->playNext(1);
        }
    });

    if (item.Type != jellyfin::mediaTypeTvChannel) {
        this->requestedSourceId = sourceId.empty() ? item.Id : sourceId;
    }

    this->setChapters(item.Chapters, item.RunTimeTicks);
    if (item.Type != jellyfin::mediaTypeTvChannel) this->requestSegments(this->itemId);
    this->playMedia(seekTicks > 0 ? seekTicks : item.UserData.PlaybackPositionTicks);

    // Report stop when application exit
    this->exitSubscribeID = brls::Application::getExitEvent()->subscribe([this]() {
        if (!MPVCore::instance().isStopped() || !this->liveStreamId.empty()) this->reportStop();
    });
}

PlayerView::~PlayerView() {
    // Don't let an in-flight MediaSegments request keep the single brls::async
    // worker busy (and delay Threading::stop) after the player is gone.
    if (this->segmentCancel) this->segmentCancel->store(true);

    auto& mpv = MPVCore::instance();
    mpv.getEvent()->unsubscribe(eventSubscribeID);
    CustomEvent::instance().unsubscribe(customEventSubscribeID);
    view->getPlayEvent()->unsubscribe(playSubscribeID);
    view->getSettingEvent()->unsubscribe(settingSubscribeID);
    view->getChapterSelectEvent()->unsubscribe(chapterSelectSubscribeID);

    brls::sync([]() { CustomEvent::instance().fire(VIDEO_CLOSE, nullptr); });

    if (DanmakuCore::PLUGIN_ACTIVE) {
        DanmakuCore::instance().reset();
    }

    if (!mpv.isStopped() || !this->liveStreamId.empty()) this->reportStop();
    brls::Application::getExitEvent()->unsubscribe(this->exitSubscribeID);
    brls::Logger::debug("trying delete PlayerView...");
}

void PlayerView::setSeries(const std::string& seriesId) {
    std::string query = HTTP::encode_form({
        {"isVirtualUnaired", "false"},
        {"isMissing", "false"},
        {"userId", AppConfig::instance().getUserId()},
        {"fields", "Chapters"},
    });

    ASYNC_RETAIN
    jellyfin::getJSON<jellyfin::Result<jellyfin::Episode>>(
        [ASYNC_TOKEN](const jellyfin::Result<jellyfin::Episode>& r) {
            ASYNC_RELEASE
            int index = -1;
            std::vector<std::string> values;
            for (size_t i = 0; i < r.Items.size(); i++) {
                auto& item = r.Items.at(i);
                if (item.Id == this->itemId) index = i;
                values.push_back(fmt::format("S{}E{} - {}", item.ParentIndexNumber, item.IndexNumber, item.Name));
            }
            view->setList(values, index);
            this->episodes = std::move(r.Items);
        },
        [ASYNC_TOKEN](const std::string& error) {
            ASYNC_RELEASE
            Dialog::show(error);
        },
        jellyfin::apiShowEpisodes, seriesId, query);
}

void PlayerView::setTitie(const std::string& title) { this->view->setTitie(title); }

void PlayerView::setChapters(const std::vector<jellyfin::MediaChapter>& chaps, uint64_t duration) {
    this->chapters = chaps;
    std::vector<ChapterMark> marks;
    marks.reserve(chaps.size());
    for (auto& c : chaps) {
        float position = duration > 0 ? float(c.StartPositionTicks) / float(duration) : 0.f;
        marks.push_back({c.Name, position});
    }
    this->view->setChapters(marks);
}

void PlayerView::requestSegments(const std::string& mediaId) {
    this->view->clearSegments();

    // Abort the request for the previous item (if any) before starting a new
    // one; the old response is also ignored by the mediaId check below.
    if (this->segmentCancel) this->segmentCancel->store(true);
    auto cancel = std::make_shared<std::atomic_bool>(false);
    this->segmentCancel = cancel;

    // 不传 includeSegmentTypes：MediaSegmentType 的枚举值在不同 Jellyfin 版本中不同
    // （10.10 为 Outro，后续版本改名 Credits），未知类型会让服务端返回 400。
    // 超时设短一些：退出时若仍有请求在飞，会拖慢关闭速度。
    auto& conf = AppConfig::instance();
    const std::string url =
        conf.getUrl() + fmt::format(fmt::runtime(jellyfin::apiMediaSegments), mediaId);
    const std::string auth = conf.getAuth(conf.getToken());

    ASYNC_RETAIN
    brls::async([ASYNC_TOKEN, mediaId, url, auth, cancel]() {
        // Every exit path must release the async token, including 404/network
        // errors; otherwise the token counter for this view leaks forever.
        auto release = [ASYNC_TOKEN]() {
            brls::sync([ASYNC_TOKEN]() { ASYNC_RELEASE });
        };

        if (cancel->load()) {
            release();
            return;
        }

        std::string body;
        try {
            body = HTTP::get(url, HTTP::Header{auth}, HTTP::Timeout{1500}, HTTP::Cancel{cancel});
        } catch (const std::exception& ex) {
            // A cancelled request is expected when the player closes; don't
            // report it as a server problem.
            if (!cancel->load())
                brls::Logger::warning("PlayerView: no media segments for {} ({})", mediaId, ex.what());
            release();
            return;
        }
        if (body.empty()) {  // 204/404 等，无片段
            release();
            return;
        }
        try {
            auto r = nlohmann::json::parse(body).get<jellyfin::Result<jellyfin::MediaSegment>>();
            brls::sync([ASYNC_TOKEN, mediaId, items = std::move(r.Items)]() {
                ASYNC_RELEASE
                if (mediaId != this->itemId) return;
                this->view->setSegments(mediaId, items);
            });
        } catch (const std::exception& ex) {
            brls::Logger::warning("PlayerView: bad media segments for {} ({})", mediaId, ex.what());
            release();
        }
    });
}

bool PlayerView::playIndex(int index) {
    if (index < 0 || index >= (int)this->episodes.size()) {
        return VideoView::close();
    }
    MPVCore::instance().reset();

    auto& item = this->episodes.at(index);
    this->itemId = item.Id;
    this->requestedSourceId.clear();
    this->setChapters(item.Chapters, item.RunTimeTicks);
    this->requestSegments(this->itemId);
    this->playMedia(0);
    view->setTitie(fmt::format("S{}E{} - {}", item.ParentIndexNumber, item.IndexNumber, item.Name));
    return true;
}

static std::string staticStreamUrl(
    const std::string& itemId, const jellyfin::Source& src, const std::string& playSessionId) {
    std::string query = HTTP::encode_form({
        {"static", "true"},
        {"liveStreamId", src.LiveStreamId},
        {"mediaSourceId", src.Id},
        {"playSessionId", playSessionId},
        {"tag", src.ETag},
    });

    if (!src.IsInfiniteStream && !src.Container.empty()) {
        return fmt::format("/Videos/{}/stream.{}?{}", itemId, src.Container, query);
    }
    return fmt::format(fmt::runtime(jellyfin::apiStream), itemId, query);
}

void PlayerView::playMedia(const uint64_t seekTicks) {
#if defined(__PS4__)
    int maxAllowedHeight = 1080;
#elif defined(__PSV__)
    // Like other platforms use the window size: by default don't ask for
    // more than the 960x544 screen can show (less to stream and decode).
    int maxAllowedHeight = 544;
#else
    int maxAllowedHeight = brls::Application::windowHeight;
#endif
    if (MPVCore::VIDEO_QUALITY <= 0) {
    } else if (MPVCore::VIDEO_QUALITY <= 420000) {
        maxAllowedHeight = 360;
    } else if (MPVCore::VIDEO_QUALITY <= 720000) {
        maxAllowedHeight = 480;
    } else if (MPVCore::VIDEO_QUALITY <= 4000000) {
        maxAllowedHeight = 720;
#ifndef __PSV__
    } else if (MPVCore::VIDEO_QUALITY <= 8000000) {
        maxAllowedHeight = 1080;
    } else if (MPVCore::VIDEO_QUALITY <= 15000000) {
        maxAllowedHeight = 1440;
    } else if (MPVCore::VIDEO_QUALITY <= 120000000) {
        maxAllowedHeight = 2160;
#endif
    }
    int64_t autoBitrate = Bandwidth::instance().cached();

    nlohmann::json conditions = {
#if defined(__PSV__)
        {
            {"Condition", "EqualsAny"},
            {"Property", "VideoProfile"},
            {"Value", "baseline|constrained baseline|main|high"},
            {"IsRequired", false},
        },
        {
            {"Condition", "LessThanEqual"},
            {"Property", "VideoLevel"},
            {"Value", 40},
            {"IsRequired", false},
        },
        {
            {"Condition", "LessThanEqual"},
            {"Property", "VideoBitDepth"},
            {"Value", 8},
            {"IsRequired", false},
        },
        {
            {"Condition", "LessThanEqual"},
            {"Property", "Width"},
            {"Value", (maxAllowedHeight * 16 / 9) & ~15},
            {"IsRequired", false},
        },
#elif defined(__SWITCH__)
        {
            {"Condition", "EqualsAny"},
            {"Property", "VideoRangeType"},
            {"Value", "SDR"},
            {"IsRequired", false},
        },
#endif
        {
            {"Condition", "LessThanEqual"},
            {"Property", "Height"},
            {"Value", maxAllowedHeight},
            {"IsRequired", false},
        },
    };

    nlohmann::json profile = {
        {"MaxStreamingBitrate", MPVCore::VIDEO_QUALITY > 0 ? MPVCore::VIDEO_QUALITY : autoBitrate},
        {
            "DirectPlayProfiles",
            {
                {
                    {"Type", "Audio"},
#if defined(__PSV__)
                    {"AudioCodec", "aac,mp3"},
#endif
                },
                {
                    {"Type", "Video"},
#ifdef __SWITCH__
                    {"VideoCodec", "h264,hevc,av1,vp9"},
#elif defined(__PSV__)
                    {"AudioCodec", "aac,mp3"},
                    {"VideoCodec", "h264"},
#endif
                },
            },
        },
#if defined(__PSV__)
        {
            "CodecProfiles",
            {
                {
                    {"Type", "Video"},
                    {"Codec", "h264"},
                    {"Conditions", conditions},
                },
            },
        },
#endif
        {
            "TranscodingProfiles",
            {
                {{"Type", "Audio"}},
                {
                    {"Container", "ts"},
                    {"Type", "Video"},
#if defined(__PSV__)
                    {"VideoCodec", "h264"},
                    {"AudioCodec", "aac,mp3"},
#else
                    {"VideoCodec", MPVCore::VIDEO_CODEC},
                    {"AudioCodec", "aac,mp3,ac3,opus,vorbis"},
#endif
                    {"Protocol", "hls"},
                    {"Conditions", conditions},
                },
            },
        },
        {
            "SubtitleProfiles",
            {
                {{"Format", "srt"}, {"Method", "External"}},
                {{"Format", "srt"}, {"Method", "Embed"}},
                {{"Format", "ass"}, {"Method", "External"}},
                {{"Format", "ass"}, {"Method", "Embed"}},
                {{"Format", "ssa"}, {"Method", "External"}},
                {{"Format", "ssa"}, {"Method", "Embed"}},
                {{"Format", "sub"}, {"Method", "External"}},
                {{"Format", "sub"}, {"Method", "Embed"}},
                {{"Format", "smi"}, {"Method", "External"}},
                {{"Format", "smi"}, {"Method", "Embed"}},
                {{"Format", "vtt"}, {"Method", "External"}},
                {{"Format", "dvdsub"}, {"Method", "Embed"}},
                {{"Format", "dvbsub"}, {"Method", "Embed"}},
                {{"Format", "pgssub"}, {"Method", "Embed"}},
                {{"Format", "pgs"}, {"Method", "Embed"}},
            },
        },
    };

    nlohmann::json param = {
        {"UserId", AppConfig::instance().getUserId()},
#if defined(__PSV__)
        {"AlwaysBurnInSubtitleWhenTranscoding", PlayerSetting::hasSubtitleStream()},
#endif
        {"AllowAudioStreamCopy", true},
        {"AutoOpenLiveStream", true},
        {"EnableDirectPlay", true},
        {"EnableDirectStream", true},
        {"DeviceProfile", profile},
    };

    if (auto audio = PlayerSetting::audioIndex()) param["AudioStreamIndex"] = *audio;
    if (auto subtitle = PlayerSetting::subtitleIndex()) param["SubtitleStreamIndex"] = *subtitle;
    if (!this->requestedSourceId.empty()) param["MediaSourceId"] = this->requestedSourceId;
    else if (!this->liveStreamId.empty()) param["MediaSourceId"] = this->stream.Id;
    // Reuse the already opened tuner when playback is restarted (e.g. quality change)
    if (!this->liveStreamId.empty()) param["LiveStreamId"] = this->liveStreamId;

    ASYNC_RETAIN
    jellyfin::postJSON(
        param,
        [ASYNC_TOKEN, seekTicks](const jellyfin::PlaybackResult& r) {
            ASYNC_RELEASE

            if (r.MediaSources.empty()) {
                Dialog::show(r.ErrorCode, []() { VideoView::close(); });
                return;
            }

            auto& mpv = MPVCore::instance();
            auto& svr = AppConfig::instance().getUrl();
            this->playSessionId = r.PlaySessionId;

            for (auto& item : r.MediaSources) {
                std::stringstream ssextra;
                ssextra << fmt::format("network-timeout={}", HTTP::TIMEOUT / 100);
                if (item.IsInfiniteStream)
                    view->hideVideoProgressSlider();
                else if (seekTicks > 0)
                    ssextra << ",start=" << misc::sec2Time(seekTicks / jellyfin::PLAYTICKS);


                if (HTTP::PROXY_STATUS) ssextra << ",http-proxy=\"" << HTTP::PROXY << "\"";

                // Pick the cheapest stream the server offers: DirectPlay > DirectStream > Transcode.
                std::string url, method;
                if (!item.LiveStreamId.empty() && item.IsInfiniteStream) {
                    method = jellyfin::methodDirectPlay;
                } else if (item.SupportsDirectPlay || MPVCore::FORCE_DIRECTPLAY) {
                    method = jellyfin::methodDirectPlay;
                } else if (item.SupportsDirectStream) {
                    method = jellyfin::methodDirectStream;
                } else if (item.SupportsTranscoding) {
                    url = svr + item.TranscodingUrl;
                    method = jellyfin::methodTranscode;
                } else {
                    continue;
                }

                if (!item.LiveStreamId.empty()) this->liveStreamId = item.LiveStreamId;
                // DirectPlay and DirectStream share the static stream; only the reported method differs
                if (url.empty()) url = svr + staticStreamUrl(this->itemId, item, r.PlaySessionId);
                brls::Logger::debug("PlaybackInfo {} {}", method, nlohmann::json(item).dump());

                this->playMethod = std::move(method);
                this->stream = std::move(item);
                mpv.setUrl(url, ssextra.str());
                return;
            }

            VideoView::close();
        },
        [ASYNC_TOKEN](const std::string& ex) {
            ASYNC_RELEASE
            Dialog::show(ex, []() { VideoView::close(); });
        },
        jellyfin::apiPlayback, this->itemId);
}

void PlayerView::reportStart() {
    uint64_t ticks = MPVCore::instance().playback_time * jellyfin::PLAYTICKS;
    nlohmann::json param = {
        {"ItemId", this->itemId},
        {"PlayMethod", this->playMethod},
        {"PlaySessionId", this->playSessionId},
        {"PositionTicks", ticks},
        {"MediaSourceId", this->stream.Id},
        {"MaxStreamingBitrate", MPVCore::VIDEO_QUALITY},
    };
    if (!this->liveStreamId.empty()) param["LiveStreamId"] = this->liveStreamId;

    jellyfin::postJSON(param, [](...) {}, nullptr, jellyfin::apiPlayStart);
}

void PlayerView::reportStop() {
    uint64_t ticks = MPVCore::instance().playback_time * jellyfin::PLAYTICKS;
    nlohmann::json param = {
        {"ItemId", this->itemId},
        {"PlayMethod", this->playMethod},
        {"PlaySessionId", this->playSessionId},
        {"PositionTicks", ticks},
        {"MediaSourceId", this->stream.Id},
    };
    if (!this->liveStreamId.empty()) param["LiveStreamId"] = this->liveStreamId;

    jellyfin::postJSON(param, [](...) {}, nullptr, jellyfin::apiPlayStop);

    brls::Logger::debug("PlayerView reportStop {}", this->playSessionId);
    this->playSessionId.clear();
    this->liveStreamId.clear();
}

void PlayerView::reportPlay(bool isPaused) {
    // video_progress only advances on whole seconds and could move the position backwards
    uint64_t ticks = MPVCore::instance().playback_time * jellyfin::PLAYTICKS;
    nlohmann::json param = {
        {"ItemId", this->itemId},
        {"PlayMethod", this->playMethod},
        {"PlaySessionId", this->playSessionId},
        {"MediaSourceId", this->stream.Id},
        {"IsPaused", isPaused},
        {"PositionTicks", ticks},
    };
    if (!this->liveStreamId.empty()) param["LiveStreamId"] = this->liveStreamId;
    if (auto audio = PlayerSetting::audioIndex()) param["AudioStreamIndex"] = *audio;
    if (auto subtitle = PlayerSetting::subtitleIndex()) param["SubtitleStreamIndex"] = *subtitle;

    jellyfin::postJSON(param, [](...) {}, nullptr, jellyfin::apiPlaying);
}

/// 获取视频弹幕
void PlayerView::requestDanmaku() {
    ASYNC_RETAIN
    brls::async([ASYNC_TOKEN]() {
        auto& c = AppConfig::instance();
        HTTP::Header header = {"X-Emby-Token: " + c.getToken()};
        std::string url = fmt::format(fmt::runtime(jellyfin::apiDanmuku), this->itemId);

        try {
            std::string resp = HTTP::get(c.getUrl() + url, header, HTTP::Timeout{});

            ASYNC_RELEASE
            brls::Logger::debug("DANMAKU: start decode");

            // Load XML
            tinyxml2::XMLDocument document = tinyxml2::XMLDocument();
            tinyxml2::XMLError error = document.Parse(resp.c_str());

            if (error != tinyxml2::XMLError::XML_SUCCESS) {
                brls::Logger::error("Parse danmaku xml[1]: {}", std::to_string(error));
                return;
            }
            tinyxml2::XMLElement* element = document.RootElement();
            if (!element) {
                brls::Logger::error("Decode danmaku xml[2]: no root element");
                return;
            }

            std::vector<DanmakuItem> items;
            for (auto child = element->FirstChildElement(); child != nullptr; child = child->NextSiblingElement()) {
                if (strcmp(child->Name(), "d")) continue;  // 简易判断是不是弹幕
                const char* content = child->GetText();
                if (!content) continue;
                try {
                    items.emplace_back(content, child->Attribute("p"));
                } catch (...) {
                    brls::Logger::error("DANMAKU: error decode: {}", child->GetText());
                }
            }

            brls::sync([items, this]() {
                DanmakuCore::instance().loadDanmakuData(items);
                view->setDanmakuEnable(brls::Visibility::VISIBLE);
            });

            brls::Logger::debug("DANMAKU: decode done: {}", items.size());

        } catch (const std::exception& ex) {
            ASYNC_RELEASE
            brls::Logger::warning("request danmu: {}", ex.what());

            brls::sync([this]() {
                DanmakuCore::instance().reset();
                view->setDanmakuEnable(brls::Visibility::GONE);
            });
        }
    });
}

bool PlayerView::toggleQuality() {
    int64_t measured = Bandwidth::instance().cached();
    auto& streams = this->stream.MediaStreams;
    auto efficient = [](const auto& s) {
        static const std::set<std::string> codecs = {"hevc", "av1", "vp9"};
        return s.Type == "Video" && codecs.count(s.Codec) > 0;
    };
    // hevc/av1/vp9 look as good at a lower bitrate: raise the threshold so one step higher stays offered
    int64_t videoBitRate = this->stream.Bitrate;
    if (videoBitRate <= 20000000 && std::any_of(streams.begin(), streams.end(), efficient)) {
        videoBitRate = round(videoBitRate * 1.5);
    }

    // Auto is not in the table: its value is 0, and its label shows the bitrate it requests now
    std::vector<int64_t> values = {0};
    std::vector<std::string> options = {fmt::format("{} ({:.1f} Mbps)", "main/player/auto"_i18n, measured / 1e6)};
    static constexpr std::pair<const char*, int64_t> steps[] = {
#ifndef __PSV__
        {"20 Mbps", 20000000}, {"15 Mbps", 15000000}, {"10 Mbps", 10000000},
        {"8 Mbps", 8000000},   {"6 Mbps", 6000000},
#endif
        {"4 Mbps", 4000000}, {"3 Mbps", 3000000}, {"1.5 Mbps", 1500000},
        {"720 kbps", 720000}, {"420 kbps", 420000},
    };
    for (auto [label, bitrate] : steps) {
        if (bitrate > videoBitRate && bitrate > 720000) continue;
        options.push_back(label), values.push_back(bitrate);
    }
    auto it = std::find(values.begin(), values.end(), MPVCore::VIDEO_QUALITY);
    if (it == values.end()) it = values.begin();

    brls::Dropdown* dropdown = new brls::Dropdown(
        "main/player/quality"_i18n, options,
        [values](int selected) {
            MPVCore::VIDEO_QUALITY = values[selected];
            // picking Auto measures the bandwidth again before the stream restarts
            if (MPVCore::VIDEO_QUALITY <= 0) Bandwidth::instance().reset();
            CustomEvent::instance().fire(QUALITY_CHANGE, nullptr);
            return true;
        },
        std::distance(values.begin(), it));

    brls::Application::pushActivity(new brls::Activity(dropdown));
    return true;
}
