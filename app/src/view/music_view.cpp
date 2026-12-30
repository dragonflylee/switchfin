#include "view/music_view.hpp"
#include "view/mpv_core.hpp"
#include "view/svg_image.hpp"
#include "view/video_progress_slider.hpp"
#include "utils/config.hpp"
#include "utils/keybind.hpp"
#include "utils/misc.hpp"
#include "utils/image.hpp"
#include "api/http.hpp"

using namespace brls::literals;

MusicView::MusicView() {
    this->inflateFromXMLRes("xml/view/music_view.xml");
    brls::Logger::debug("MusicView: create");

    auto& mpv = MPVCore::instance();

    /// 播放控制
    this->btnToggle->registerClickAction([&mpv](...) {
        if (mpv.isStopped())
            mpv.command("playlist-play-index", "current");
        else
            mpv.togglePlay();
        return true;
    });
    this->btnToggle->addGestureRecognizer(new brls::TapGestureRecognizer(this->btnToggle));

    this->btnStop->registerClickAction([this](...) {
        this->stop();
        return true;
    });
    this->btnStop->addGestureRecognizer(new brls::TapGestureRecognizer(this->btnStop));

    this->btnPrev->registerClickAction([&mpv](...) {
        mpv.command("playlist-prev");
        return true;
    });
    this->btnPrev->addGestureRecognizer(new brls::TapGestureRecognizer(this->btnPrev));

    this->btnNext->registerClickAction([&mpv](...) {
        mpv.command("playlist-next");
        return true;
    });
    this->btnNext->addGestureRecognizer(new brls::TapGestureRecognizer(this->btnNext));

    this->btnSuffle->registerClickAction([this](...) { return this->toggleShuffle(); });
    this->btnSuffle->addGestureRecognizer(new brls::TapGestureRecognizer(this->btnSuffle));

    this->btnRepeat->registerClickAction([this](...) { return this->toggleLoop(); });
    this->btnRepeat->addGestureRecognizer(new brls::TapGestureRecognizer(this->btnRepeat));

    this->btnVolume->registerClickAction([this](...) { return MusicView::showVolumePopup(); });
    this->btnVolume->addGestureRecognizer(new brls::TapGestureRecognizer(this->btnVolume));

    this->volumeSlider->setStep(2.0f / 200.0f);
    this->volumeSlider->setPointerSize(16);
    this->volumeSlider->setProgress(MPVCore::instance().getInt("volume") / 200.0f);
    this->volumeSlider->getProgressEvent()->subscribe(
        [](float progress) { MPVCore::instance().setInt("volume", progress * 200); });

    osdSlider->getProgressSetEvent().subscribe([](float progress) {
        brls::Logger::verbose("Set progress: {}", progress);
        MPVCore::instance().seek(progress * 100, "absolute-percent");
    });
}

MusicView::~MusicView() {
    this->stop();
    brls::Logger::debug("MusicView: delete");
}

void MusicView::setActive(bool active) {
    const auto target = active ? brls::Visibility::VISIBLE : brls::Visibility::GONE;
    if (this->getVisibility() != target) this->setVisibility(target);
}

void MusicView::registerMpvEvent() {
    auto& mpv = MPVCore::instance();
    // 生成播放 ID
    const auto ts = std::chrono::system_clock::now().time_since_epoch();
    this->playSession = std::chrono::duration_cast<std::chrono::milliseconds>(ts).count();
    // 注册播放事件回调
    this->eventSubscribeID = mpv.getEvent()->subscribe([this](MpvEventEnum event) {
        auto& mpv = MPVCore::instance();
        switch (event) {
        case MpvEventEnum::START_FILE:
            this->loading = false;
            if (!this->playSession) break;
            this->setActive(true);
            {
                std::string key = fmt::format("playlist/{}/id", mpv.getInt("playlist-playing-pos"));
                auto it = playList.find(mpv.getInt(key));
                if (it != playList.end()) {
                    this->setTrackInfo(it->second);
                    MusicView::itemId = it->second.Id;
                    MusicEvent::instance().fire(MUSIC_TRACK_START, &it->second);
                } else {
                    const std::string title = mpv.getString("media-title");
                    if (!title.empty()) this->setTrackInfo(Track(title));
                }
            }
            break;
        case MpvEventEnum::MPV_RESUME:
            this->btnToggleIcon->setImageFromSVGRes("icon/ico-pause.svg");
            break;
        case MpvEventEnum::MPV_PAUSE:
            this->btnToggleIcon->setImageFromSVGRes("icon/ico-play.svg");
            break;
        case MpvEventEnum::VIDEO_MUTE:
            this->volumeIcon->setImageFromSVGRes("icon/ico-volume-off.svg");
            this->volumeSlider->setProgress(mpv.volume / 200.0f);
            break;
        case MpvEventEnum::VIDEO_UNMUTE:
            this->volumeIcon->setImageFromSVGRes("icon/ico-volume.svg");
            this->volumeSlider->setProgress(mpv.volume / 200.0f);
            break;
        case MpvEventEnum::UPDATE_DURATION:
            this->leftStatusLabel->setText(misc::sec2Time(0));
            this->rightStatusLabel->setText(misc::sec2Time(mpv.duration));
            this->osdSlider->setProgress((float)mpv.playback_time / mpv.duration);
            break;
        case MpvEventEnum::UPDATE_PROGRESS:
            this->leftStatusLabel->setText(misc::sec2Time(mpv.video_progress));
            this->osdSlider->setProgress((float)mpv.playback_time / mpv.duration);
            break;
        case MpvEventEnum::END_OF_FILE:
            this->stop();
            break;
        case MpvEventEnum::MPV_STOP:
            this->reset();
            break;
        default:;
        }
    });
    // 注冊命令回調
    replySubscribeID = mpv.getCommandReply()->subscribe([this](uint64_t userdata, int64_t entryId) {
        auto item = reinterpret_cast<jellyfin::Track*>(userdata);
        if (item) playList.insert(std::make_pair(entryId, item));
    });

    brls::Logger::info("MusicView: registerMpvEvent {}", this->playSession);
}

void MusicView::unregisterMpvEvent() {
    auto& mpv = MPVCore::instance();
    mpv.getEvent()->unsubscribe(eventSubscribeID);
    mpv.getCommandReply()->unsubscribe(replySubscribeID);

    brls::Logger::info("MusicView: unregisterMpvEvent {}", this->playSession);
    this->playSession = 0;
    this->loading = false;
}

void MusicView::stop() {
    if (this->playSession) {
        // Unsubscribe before stopping so the resulting MPV events do not re-enter reset()
        this->unregisterMpvEvent();
        auto& mpv = MPVCore::instance();
        mpv.command("playlist-clear");
        mpv.stop();
    }
    this->playList.clear();
    this->reset();
    this->setActive(false);
}

void MusicView::registerViewAction(brls::View* view) {
    auto& mpv = MPVCore::instance();

    view->registerAction(
        "main/player/toggle"_i18n, brls::BUTTON_Y,
        [&mpv](brls::View* view) {
            if (mpv.isStopped())
                mpv.command("playlist-play-index", "current");
            else
                mpv.togglePlay();
            return true;
        },
        true);

    const auto playCommand = [](const char* cmd) {
        return [cmd](brls::View* view) {
            MPVCore::instance().command(cmd);
            return true;
        };
    };

    view->registerAction("main/player/prev"_i18n, brls::BUTTON_LB, playCommand("playlist-prev"));
    view->registerAction(KeyBind::getLast(), playCommand("playlist-prev"));

    view->registerAction("main/player/next"_i18n, brls::BUTTON_RB, playCommand("playlist-next"));
    view->registerAction(KeyBind::getNext(), playCommand("playlist-next"));
}

bool MusicView::showVolumePopup() {
    auto theme = brls::Application::getTheme();
    auto container = new brls::Box();
    container->setHideClickAnimation(true);
    container->registerAction("hints/back"_i18n, brls::BUTTON_B, [container](brls::View* view) {
        container->dismiss();
        return true;
    });
    container->addGestureRecognizer(new brls::TapGestureRecognizer(container, [container]() {
        container->dismiss();
        return true;
    }));

    auto sliderBox = new brls::Box();
    sliderBox->setAlignItems(brls::AlignItems::CENTER);
    sliderBox->setJustifyContent(brls::JustifyContent::CENTER);
    sliderBox->setHeight(40);
    sliderBox->setCornerRadius(4);
    sliderBox->setWidth(340);
    sliderBox->setBackgroundColor(theme.getColor("color/grey_1"));
    container->setAlignItems(brls::AlignItems::CENTER);
    container->setJustifyContent(brls::JustifyContent::CENTER);

    auto slider = new brls::Slider();
    slider->setMargins(8, 16, 8, 16);
    slider->setWidth(300);
    slider->setHeight(20);
    slider->setProgress(MPVCore::instance().volume / 200.0f);
    slider->getProgressEvent()->subscribe([](float progress) { MPVCore::instance().setInt("volume", progress * 200); });
    sliderBox->addView(slider);
    container->addView(sliderBox);

    auto frame = new brls::AppletFrame(container);
    frame->setInFadeAnimation(true);
    frame->setHeaderVisibility(brls::Visibility::GONE);
    frame->setFooterVisibility(brls::Visibility::GONE);
    frame->setBackgroundColor(theme.getColor("brls/backdrop"));
    brls::Application::pushActivity(new brls::Activity(frame));
    return true;
}

void MusicView::load(const std::vector<jellyfin::Track>& items, size_t index) {
    auto& conf = AppConfig::instance();
    auto& mpv = MPVCore::instance();
    std::stringstream ssextra;
    ssextra << fmt::format("network-timeout={}", HTTP::TIMEOUT / 100);
    if (HTTP::PROXY_STATUS) ssextra << ",http-proxy=\"" << HTTP::PROXY << "\"";

    this->loading = true;
    mpv.stop();
    mpv.enableVO(false);
    mpv.command("playlist-clear");
    this->playList.clear();
    this->btnSuffle->setBorderThickness(0);

    if (!this->playSession) this->registerMpvEvent();

    std::string query = HTTP::encode_form({
        {"static", "true"},
        {"PlaySessionId", std::to_string(playSession)},
        {"ApiKey", conf.getToken()},
    });

    for (auto& item : items) {
        uint64_t userdata = reinterpret_cast<uint64_t>(&item);
        std::string url = fmt::format(fmt::runtime(jellyfin::apiAudio), item.Id, query);
        mpv.setUrl(conf.getUrl() + url, ssextra.str(), "append", userdata);
    }

    mpv.command("playlist-play-index", std::to_string(index).c_str());
}
void MusicView::load(const std::vector<remote::DirEntry>& items, size_t index, const std::string& extra) {
    auto& mpv = MPVCore::instance();

    this->loading = true;
    mpv.stop();
    mpv.enableVO(false);
    mpv.command("playlist-clear");
    this->playList.clear();
    this->btnSuffle->setBorderThickness(0);

    if (!this->playSession) this->registerMpvEvent();

    for (auto& item : items) {
        mpv.setUrl(item.url(), extra, "append");
    }

    mpv.command("playlist-play-index", std::to_string(index).c_str());
}

void MusicView::reset() {
    this->btnToggleIcon->setImageFromSVGRes("icon/ico-play.svg");
    this->rightStatusLabel->setText("--:--");
    this->leftStatusLabel->setText("--:--");
    this->osdSlider->setProgress(0);
    MusicView::itemId.clear();
    this->titleLabel->setText("-");
    this->albumLabel->setText("");
    Image::cancel(this->cover);
    this->cover->setImageFromRes("img/video-card-bg.png");
}

void MusicView::setTrackInfo(const Track& track) {
    this->titleLabel->setText(track.Title);
    this->albumLabel->setText(track.Album);

    if (!track.ImageId.empty()) {
        Image::load(
            this->cover, 240, jellyfin::apiPrimaryImage, track.ImageId, HTTP::encode_form({{"tag", track.ImageTag}}));
    } else {
        Image::cancel(this->cover);
        this->cover->setImageFromRes("img/video-card-bg.png");
    }
}

bool MusicView::toggleShuffle() {
    auto& mpv = MPVCore::instance();

    if (this->btnSuffle->getBorderThickness() > 0) {
        mpv.command("playlist-unshuffle");
        this->btnSuffle->setBorderThickness(0);
    } else {
        mpv.command("playlist-shuffle");
        this->btnSuffle->setBorderThickness(2.0f);
    }
    return true;
}

bool MusicView::toggleLoop() {
    auto& mpv = MPVCore::instance();
    switch (this->repeat) {
    case RepeatNone:
        mpv.command("set", "loop-file", "inf");
        this->repeat = RepeatOne;
        this->btnRepeatIcon->setImageFromSVGRes("icon/ico-repeat-song.svg");
        break;
    case RepeatOne:
        mpv.command("set", "loop-file", "no");
        mpv.command("set", "loop-playlist", "inf");
        this->repeat = RepeatAll;
        this->btnRepeatIcon->setImageFromSVGRes("icon/ico-repeat-list.svg");
        break;
    default:
        mpv.command("set", "loop-playlist", "no");
        this->repeat = RepeatNone;
        this->btnRepeatIcon->setImageFromSVGRes("icon/ico-playlist.svg");
    }
    return true;
}