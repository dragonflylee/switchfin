#include <algorithm>
#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_map>

#include "tab/remote_view.hpp"
#include "activity/gallery_activity.hpp"
#include "view/recycling_grid.hpp"
#include "view/svg_image.hpp"
#include "view/ebook_view.hpp"
#include "view/video_view.hpp"
#include "view/video_profile.hpp"
#include "view/mpv_core.hpp"
#include "view/music_view.hpp"
#include "view/player_setting.hpp"
#include "client/local.hpp"
#include "utils/thread.hpp"
#include "utils/misc.hpp"
#include "utils/config.hpp"
#include "api/jellyfin.hpp"

using namespace brls::literals;

class RemotePlayer : public brls::Box {
public:
    RemotePlayer(const remote::DirEntry& item, const std::string& itemId = "") : itemId(itemId) {
        PlayerSetting::resetTrackSelection();

        float width = brls::Application::contentWidth;
        float height = brls::Application::contentHeight;
        view->setDimensions(width, height);
        view->setWidthPercentage(100);
        view->setHeightPercentage(100);
        view->setId("video");
        view->setTitie(item.name);
        view->hideVideoQuality();
        this->setDimensions(width, height);
        this->addView(view);

        if (item.type == remote::EntryType::PLAYLIST) {
            view->hideVideoProgressSlider();
        } else if (!item.name.empty()) {
            titles.push_back(item.name);
        }

        auto& mpv = MPVCore::instance();
        eventSubscribeID = mpv.getEvent()->subscribe([this](MpvEventEnum event) {
            auto& mpv = MPVCore::instance();
            switch (event) {
            case MpvEventEnum::MPV_LOADED: {
                if (titles.empty()) this->loadList();
                view->getProfile()->init("Local");
                for (auto& it : this->subtitles) {
                    mpv.command("sub-add", it.second.c_str(), "select", it.first.c_str());
                }

                // Only fetch server subtitles when a Jellyfin session is available
                auto& conf = AppConfig::instance();
                if (!this->itemId.empty() && !conf.getToken().empty() && !conf.getUserId().empty()) {
                    ASYNC_RETAIN
                    jellyfin::getJSON<jellyfin::Detail>(
                        [ASYNC_TOKEN](const jellyfin::Detail& detail) {
                            ASYNC_RELEASE
                            if (detail.MediaSources.empty()) return;
                            auto& src = detail.MediaSources.front();
                            auto& svr = AppConfig::instance().getUrl();
                            auto& mpv = MPVCore::instance();
                            for (const auto& s : src.MediaStreams) {
                                if (s.Type != jellyfin::streamTypeSubtitle) continue;
                                std::string subUrl = misc::buildSubtitleUrl(
                                    svr, this->itemId, src.Id, s.Index, s.Codec, s.IsExternal, s.DeliveryUrl);
                                if (subUrl.empty()) continue;
                                const char* flag = s.Index == src.DefaultSubtitleStreamIndex ? "select" : "auto";
                                mpv.command("sub-add", subUrl.c_str(), flag, s.DisplayTitle.c_str());
                            }
                            PlayerSetting::applyTrackSelection(src, true);
                        },
                        [ASYNC_TOKEN](const std::string& error) {
                            ASYNC_RELEASE
                            brls::Logger::warning("remote subtitle fetch failed: {}", error);
                        },
                        jellyfin::apiUserItem, conf.getUserId(), this->itemId);
                }
                break;
            }
            default:;
            }
        });
        settingSubscribeID = view->getSettingEvent()->subscribe([]() {
            brls::View* setting = new PlayerSetting();
            brls::Application::pushActivity(new brls::Activity(setting));
        });

        playSubscribeID = view->getPlayEvent()->subscribe([this](int index) {
            if (!this->playHandler) return VideoView::close();
            return this->playHandler(index);
        });
    }

    ~RemotePlayer() override {
        auto& mpv = MPVCore::instance();
        mpv.getEvent()->unsubscribe(eventSubscribeID);
        view->getPlayEvent()->unsubscribe(playSubscribeID);
        view->getSettingEvent()->unsubscribe(settingSubscribeID);
        mpv.command("write-watch-later-config");
    }

#ifdef ANDROID
    void willDisappear(bool resetState) override {
        brls::Application::getTheme().addColor("brls/clear", savedClearColor);
    }

    void willAppear(bool resetState) override {
        savedClearColor = brls::Application::getTheme().getColor("brls/clear");
        brls::Application::getTheme().addColor("brls/clear", nvgRGBA(0, 0, 0, 0));
    }
#endif

    void setList(const DirList& list, size_t index, const std::string& extra) {
        DirList urls;
        size_t target = SIZE_MAX;
        for (size_t i = 0; i < list.size(); i++) {
            auto& it = list.at(i);
            if (it.type != remote::EntryType::VIDEO) continue;
            if (i == index && target == SIZE_MAX) target = urls.size();
            urls.push_back(it);
        }
        if (target == SIZE_MAX) target = 0;

        this->titles.clear();
        for (auto& it : urls) titles.push_back(it.name);
        if (titles.size() > 1) view->setList(titles, (int)target);

        this->playHandler = [this, list, urls, extra](int index) {
            if (index < 0 || index >= (int)urls.size()) {
                return VideoView::close(true);
            }
            MPVCore::instance().reset();
            auto& item = urls.at(index);

            std::string name = item.name;
            auto pos = name.find_last_of('.');
            if (pos != std::string::npos) {
                name = name.substr(0, pos);
            }

            // Match a subtitle whose base name equals the video's; the key is the subtitle's own extension
            this->subtitles.clear();
            for (auto& s : list) {
                if (s.type != remote::EntryType::SUBTITLE) continue;
                auto sPos = s.name.find_last_of('.');
                if (sPos == std::string::npos) continue;
                if (s.name.compare(0, sPos, name) != 0) continue;
                this->subtitles.insert(std::make_pair(s.name.substr(sPos), s.url()));
            }
            this->url = item.url();
            MPVCore::instance().setUrl(this->url, extra);
            view->setTitie(name);
            return true;
        };

        view->getPlayEvent()->fire((int)target);
    }

    void setUrl(const std::string& path, const std::string& extra = "") {
        this->titles.clear();
        this->playHandler = [](int index) { return VideoView::close(true); };
        MPVCore::instance().setUrl(path, extra);
    }

    void loadList() {
        auto& mpv = MPVCore::instance();
        int64_t count = mpv.getInt("playlist-count");
        this->titles.clear();
        for (int64_t n = 0; n < count; n++) {
            auto key = fmt::format("playlist/{}/title", n);
            titles.push_back(mpv.getString(key));
        }
        if (titles.size() > 1) view->setList(titles, 0);
        else if (!titles.empty()) view->setTitie(titles.front());

        this->playHandler = [this](int index) {
            if (index < 0 || index >= (int)titles.size()) {
                return VideoView::close();
            }
            MPVCore::instance().reset();
            view->setTitie(titles.at(index));
            MPVCore::instance().command("playlist-play-index", std::to_string(index).c_str());
            return true;
        };
    }

private:
    std::string itemId;
#ifdef ANDROID
    NVGcolor savedClearColor = nvgRGBA(0, 0, 0, 0);
#endif
    VideoView* view = new VideoView();
    std::string url;
    std::vector<std::string> titles;
    std::unordered_map<std::string, std::string> subtitles;
    MPVEvent::Subscription eventSubscribeID;
    brls::Event<int>::Subscription playSubscribeID;
    brls::VoidEvent::Subscription settingSubscribeID;
    std::function<bool(int)> playHandler;
};

class FileCard : public RecyclingGridItem {
public:
    FileCard() { this->inflateFromXMLRes("xml/view/dir_entry.xml"); }

    void setCard(const remote::DirEntry& item) {
        if (item.type == remote::EntryType::UP) {
            this->icon->setImageFromSVGRes("icon/ico-folder-up.svg");
            this->name->setText("main/remote/up"_i18n);
            this->size->setText("");
            return;
        }
        this->name->setText(item.name);
        if (item.type == remote::EntryType::DIR) {
            this->icon->setImageFromSVGRes("icon/ico-folder.svg");
            this->size->setText("main/remote/folder"_i18n);
            return;
        }
        if (item.type == remote::EntryType::DEVICE) {
            this->icon->setImageFromSVGRes("icon/ico-folder.svg");
            this->size->setText(item.path);
            return;
        }
        this->size->setText(misc::formatSize(item.fileSize));
        switch (item.type) {
        case remote::EntryType::VIDEO:
            this->icon->setImageFromSVGRes("icon/ico-file-video.svg");
            break;
        case remote::EntryType::AUDIO:
            this->icon->setImageFromSVGRes("icon/ico-file-audio.svg");
            break;
        case remote::EntryType::IMAGE:
            this->icon->setImageFromSVGRes("icon/ico-file-image.svg");
            break;
        case remote::EntryType::BOOK:
            this->icon->setImageFromSVGRes("icon/ico-file-book.svg");
            break;
        case remote::EntryType::PLAYLIST:
            this->icon->setImageFromSVGRes("icon/ico-list.svg");
            break;
        default:
            this->icon->setImageFromSVGRes("icon/ico-file.svg");
        }
    }

private:
    BRLS_BIND(SVGImage, icon, "file/icon");
    BRLS_BIND(brls::Label, name, "file/name");
    BRLS_BIND(brls::Label, size, "file/misc");
};

namespace {
const std::unordered_map<std::string_view, remote::EntryType> kExtTypes = {
    {".mp4", remote::EntryType::VIDEO},    {".mkv", remote::EntryType::VIDEO},
    {".avi", remote::EntryType::VIDEO},    {".flv", remote::EntryType::VIDEO},
    {".mov", remote::EntryType::VIDEO},    {".wmv", remote::EntryType::VIDEO},
    {".webm", remote::EntryType::VIDEO},   {".rm", remote::EntryType::VIDEO},
    {".rmvb", remote::EntryType::VIDEO},   {".mpg", remote::EntryType::VIDEO},
    {".mp3", remote::EntryType::AUDIO},    {".flac", remote::EntryType::AUDIO},
    {".wav", remote::EntryType::AUDIO},    {".ogg", remote::EntryType::AUDIO},
    {".m4a", remote::EntryType::AUDIO},    {".aac", remote::EntryType::AUDIO},
    {".wma", remote::EntryType::AUDIO},    {".ape", remote::EntryType::AUDIO},
    {".jpg", remote::EntryType::IMAGE},    {".jpeg", remote::EntryType::IMAGE},
    {".png", remote::EntryType::IMAGE},    {".bmp", remote::EntryType::IMAGE},
    {".gif", remote::EntryType::IMAGE},    {".webp", remote::EntryType::IMAGE},
    {".pdf", remote::EntryType::BOOK},     {".epub", remote::EntryType::BOOK},
    {".mobi", remote::EntryType::BOOK},    {".azw3", remote::EntryType::BOOK},
    {".txt", remote::EntryType::BOOK},     {".m3u", remote::EntryType::PLAYLIST},
    {".m3u8", remote::EntryType::PLAYLIST},{".srt", remote::EntryType::SUBTITLE},
    {".ass", remote::EntryType::SUBTITLE}, {".ssa", remote::EntryType::SUBTITLE},
    {".sub", remote::EntryType::SUBTITLE}, {".smi", remote::EntryType::SUBTITLE},
    {".vtt", remote::EntryType::SUBTITLE},
};
}  // namespace

class FileDataSource : public RecyclingGridDataSource {
public:
    FileDataSource(const DirList& r, RemoteView::Client c) : list(std::move(r)), client(c) {
        for (auto& it : this->list) {
            if (it.type != remote::EntryType::FILE) continue;

            auto pos = it.name.find_last_of('.');
            if (pos == std::string::npos) continue;
            std::string ext = it.name.substr(pos);
            std::transform(ext.begin(), ext.end(), ext.begin(),
                [](unsigned char ch) { return (char)std::tolower(ch); });
            auto found = kExtTypes.find(ext);
            if (found != kExtTypes.end()) it.type = found->second;
        }
    }

    size_t getItemCount() override { return this->list.size(); }

    RecyclingGridItem* cellForRow(RecyclingView* recycler, size_t index) override {
        FileCard* cell = dynamic_cast<FileCard*>(recycler->dequeueReusableCell("Cell"));
        auto& item = this->list.at(index);
        cell->setCard(item);
        return cell;
    }

    void onItemSelected(brls::Box* recycler, size_t index) override {
        auto& item = this->list.at(index);
        if (item.type == remote::EntryType::UP) {
            auto* view = dynamic_cast<RemoteView*>(recycler->getParent());
            if (view) {
                view->dismiss();
            } else {
                recycler->getParent()->dismiss();
            }
            return;
        }

        if (item.type == remote::EntryType::DIR || item.type == remote::EntryType::DEVICE) {
            auto* view = dynamic_cast<RemoteView*>(recycler->getParent());
            if (view) view->push(item.path);
            return;
        }

        if (item.type == remote::EntryType::VIDEO) {
            RemotePlayer* view = new RemotePlayer(item);
            view->setList(this->list, index, client->extraOption());
            brls::Application::pushActivity(new brls::Activity(view), brls::TransitionAnimation::NONE);
            return;
        }

        if (item.type == remote::EntryType::AUDIO) {
            DirList urls;
            size_t selected = 0;
            for (size_t i = 0; i < this->list.size(); i++) {
                auto& it = this->list.at(i);
                if (it.type != remote::EntryType::AUDIO) continue;
                if (i == index) selected = urls.size();
                urls.push_back(it);
            }
            MusicView::instance().load(urls, selected, client->extraOption());
            return;
        }

        if (item.type == remote::EntryType::IMAGE) {
            std::vector<std::string> urls;
            size_t start = 0;
            for (size_t i = 0; i < this->list.size(); i++) {
                auto& it = this->list.at(i);
                if (it.type == remote::EntryType::IMAGE) {
                    if (i == index) start = urls.size();
                    urls.push_back(it.url());
                }
            }
            brls::Application::pushActivity(new GalleryActivity(urls, start, client->getHeaders()));
            return;
        }
#ifdef USE_MUPDF
        if (item.type == remote::EntryType::BOOK) {
            EBookView* view = new EBookView();
            view->open(item.url(), 0, client->getHeaders());
            brls::Application::pushActivity(new brls::Activity(view));
            return;
        }
#endif
        if (item.type == remote::EntryType::PLAYLIST) {
            RemotePlayer* view = new RemotePlayer(item);
            brls::Application::pushActivity(new brls::Activity(view));
            view->setUrl(item.url(), client->extraOption());
        }
    }

    void clearData() override { this->list.clear(); }

private:
    DirList list;
    RemoteView::Client client;
};

UmsView::UmsView() : RemoteView(std::make_shared<remote::Local>()) {
    RecyclingGrid* view = this->newRecycler();
    this->stack.push_back(view);
    this->setContent(view);

    auto ev = Ums::instance().getEvent();
    deviceSubscribeID = ev->subscribe([this](const Ums::DeviceList& r) {
        DirList dirs;
        dirs.reserve(r.size());
        for (auto& it : r) {
            remote::DirEntry entry;
            entry.type = it.id < 0 ? remote::EntryType::DIR : remote::EntryType::DEVICE;
            entry.name = it.name;
            entry.path = it.mount + "/";
            dirs.push_back(entry);
        }
        this->recycler->setDataSource(new FileDataSource(dirs, this->client));
    });
    ev->fire(Ums::instance().getDevice());
}

UmsView::~UmsView() { Ums::instance().getEvent()->unsubscribe(deviceSubscribeID); }

RemoteView::RemoteView(Client c) : client(c) { brls::Logger::debug("RemoteView: create"); }

RemoteView::~RemoteView() {
    brls::Logger::debug("RemoteView: deleted");
    this->setDimensions(View::AUTO, View::AUTO);

    /// 通知 MusicView 已关闭
    MusicView::instance().setParent(nullptr);
}

brls::View* RemoteView::getDefaultFocus() { return this->recycler; }

void RemoteView::push(const std::string& path) {
    RecyclingGrid* view = this->newRecycler();
    this->stack.push_back(view);
    this->setContent(view);
    this->path = path;
    this->load(path);
}

void RemoteView::reload(Client c) {
    this->client = c;
    this->load(this->path);
}

void RemoteView::load(const std::string& path) {
    ASYNC_RETAIN
    const unsigned int id = ++this->loadId;
    Client c = this->client;
    ThreadPool::instance().submit([ASYNC_TOKEN, path, id, c](HTTP&) {
        try {
            auto r = c->list(path);
            brls::sync([ASYNC_TOKEN, r, id, c]() {
                ASYNC_RELEASE
                if (id != this->loadId) return;
                this->recycler->setDataSource(new FileDataSource(r, c));
                if (this->stack.size() > 1) brls::Application::giveFocus(this->recycler);
            });
        } catch (const std::exception& ex) {
            std::string error = ex.what();
            brls::sync([ASYNC_TOKEN, error, id]() {
                ASYNC_RELEASE
                if (id != this->loadId) return;
                this->recycler->setError(error);
            });
        }
    });
}

void RemoteView::dismiss(std::function<void(void)> cb) {
    if (this->stack.size() > 1) {
        brls::View* lastView = this->recycler;
        this->stack.pop_back();
        this->setContent(this->stack.back());
        cb();
        lastView->freeView();
    } else if (brls::Application::getInputType() == brls::InputType::TOUCH) {
        brls::View::dismiss(cb);
    } else {
        // Still run the callback so the caller's follow-up logic is not lost
        cb();
        AutoTabFrame::focus2Sidebar(this);
    }
}

void RemoteView::setContent(RecyclingGrid* view) {
    if (this->recycler) {
        this->removeView(this->recycler, false);
        this->recycler = nullptr;
    }

    this->recycler = view;
    this->recycler->setDimensions(View::AUTO, View::AUTO);
    this->recycler->setGrow(1.0f);
    this->addView(this->recycler);
    brls::Application::giveFocus(this->recycler);
}

RecyclingGrid* RemoteView::newRecycler() {
    RecyclingGrid* view = new RecyclingGrid();
    view->spanCount = 1;
    view->estimatedRowHeight = 48;
    view->estimatedRowSpace = 10;
    view->setDefaultCellFocus(1);
    view->registerCell("Cell", []() { return new FileCard(); });
    view->registerAction("hints/back"_i18n, brls::BUTTON_B, [this](...) {
        this->dismiss();
        return true;
    });
    return view;
}

void RemoteView::play(const std::string& path, const std::string& name, const std::string& itemId) {
    RemotePlayer* view = new RemotePlayer({remote::EntryType::VIDEO, name, path}, itemId);
    brls::Application::pushActivity(new brls::Activity(view), brls::TransitionAnimation::NONE);
    view->setUrl(path);
}