#include "activity/main_activity.hpp"
#include "utils/config.hpp"
#include "api/http.hpp"
#include "utils/bandwidth.hpp"
#include "utils/music_event.hpp"
#include "view/music_view.hpp"

MainActivity::MainActivity() {
    brls::Logger::debug("MainActivity: create");

    auto& conf = AppConfig::instance();
    conf.checkDanmuku();

    std::string query = HTTP::encode_form({
        {"ApiKey", conf.getToken()},
        {"deviceId", conf.getDeviceId()},
    });

    std::string url = fmt::format("{}/socket?{}", "ws" + conf.getUrl().substr(4), query);
    this->ws = std::make_unique<websocket>(url);

    // like jellyfin-web, measure the bandwidth for Auto quality once, shortly after login
    brls::delay(6000, [] { Bandwidth::instance().start(); });
}

void MainActivity::onContentAvailable() {
    brls::Logger::debug("MainActivity: onContentAvailable");

    auto ensureMusicView = [this]() -> MusicView* {
        if (!this->musicView) {
            this->musicView = new MusicView();
            this->frame->addView(this->musicView, 2);
            this->musicView->setActive(false);
        }
        return this->musicView;
    };

    this->musicSubscribeID = MusicEvent::instance().subscribe([this, ensureMusicView](MusicEventEnum event, void* data) {
        switch (event) {
        case MUSIC_LOAD_TRACKS: {
            auto* params = reinterpret_cast<MusicTrackList*>(data);
            ensureMusicView()->load(params->items, params->index);
            break;
        }
        case MUSIC_LOAD_REMOTE: {
            auto* params = reinterpret_cast<MusicRemoteList*>(data);
            ensureMusicView()->load(params->items, params->index, params->extra);
            break;
        }
        case MUSIC_STOP:
            if (this->musicView) this->musicView->stop();
            break;
        default:
            break;
        }
    });
}

MainActivity::~MainActivity() {
    brls::Logger::debug("MainActivity: delete");
    MusicEvent::instance().unsubscribe(this->musicSubscribeID);
}
