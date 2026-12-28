#include "utils/download.hpp"
#include "utils/config.hpp"
#include "utils/thread.hpp"
#include "utils/misc.hpp"
#include "api/jellyfin.hpp"
#include "view/mpv_core.hpp"

#include <set>

namespace {

// Episodes of a series share one directory named after the series id;
// everything else gets a directory named after its own item id.
std::string downloadDirName(const DownloadItem& item) {
    return item.seriesId.empty() ? item.itemId : item.seriesId;
}

void removeItemFiles(const std::string& dir, const std::string& itemId) {
    std::error_code ec;
    std::string prefix = itemId + ".";
    std::string subPrefix = itemId + "_";
    if (!fs::exists(dir, ec)) return;

    for (auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string name = entry.path().filename().string();
        if (name.rfind(prefix, 0) == 0 || name.rfind(subPrefix, 0) == 0) {
            fs::remove(entry.path(), ec);
        }
    }

    // The directory may be shared by a whole series; drop it only once empty.
    if (fs::is_empty(dir, ec)) fs::remove(dir, ec);
}

std::string extensionOf(const std::string& path, const std::string& fallback) {
    auto dot = path.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= path.size()) return fallback;
    std::string ext = path.substr(dot + 1);
    std::transform(
        ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(::tolower(c)); });
    return ext;
}

}  // namespace

std::string DownloadManager::downloadDir() const { return AppConfig::instance().configDir() + "/downloads"; }

void DownloadManager::init() {
    if (!this->loadIndex()) return;

    std::lock_guard<std::mutex> lock(this->mutex);
    std::set<std::string> dirs;
    for (auto& item : this->items) {
        if (item.status == DownloadStatus::Downloading) item.status = DownloadStatus::Queued;
        dirs.insert(downloadDirName(item));
    }
    for (auto& d : dirs) this->saveIndexLocked(d);
}

bool DownloadManager::loadIndex() {
    const std::string root = this->downloadDir();
    std::error_code ec;
    if (!fs::exists(root, ec)) return true;

    this->items.clear();
    for (auto& entry : fs::directory_iterator(root, ec)) {
        if (!entry.is_directory()) continue;
        this->loadDirIndex(entry.path().filename().string(), this->items);
    }
    return true;
}

void DownloadManager::loadDirIndex(const std::string& dirName, std::vector<DownloadItem>& out) const {
    std::string path = this->downloadDir() + "/" + dirName + "/items.json";
    if (!fs::exists(path)) return;

    try {
        std::ifstream f(path);
        nlohmann::json j = nlohmann::json::parse(f);
        auto part = j.get<std::vector<DownloadItem>>();
        for (auto& it : part) {
            if (it.status == DownloadStatus::Downloading) it.status = DownloadStatus::Queued;
            out.push_back(std::move(it));
        }
    } catch (const std::exception& e) {
        brls::Logger::error("Failed to load download index {}: {}", path, e.what());
    }
}

void DownloadManager::saveIndex(const std::string& itemId) {
    std::lock_guard<std::mutex> lock(this->mutex);
    for (auto& it : this->items) {
        if (it.itemId == itemId) {
            this->saveIndexLocked(downloadDirName(it));
            return;
        }
    }
}

// Caller must hold `mutex`.
void DownloadManager::saveIndexLocked(const std::string& dirName) {
    std::vector<DownloadItem> dirItems;
    for (auto& it : this->items) {
        if (downloadDirName(it) == dirName) dirItems.push_back(it);
    }

    std::string dir = this->downloadDir() + "/" + dirName;
    std::string path = dir + "/items.json";
    try {
        std::error_code ec;
        if (dirItems.empty()) {
            fs::remove(path, ec);
            return;
        }
        if (!fs::exists(dir, ec)) fs::create_directories(dir, ec);
        std::ofstream f(path);
        f << nlohmann::json(dirItems).dump(2);
    } catch (const std::exception& e) {
        brls::Logger::error("Failed to save download index {}: {}", path, e.what());
    }
}

void DownloadManager::addDownload(const std::string& itemId, DownloadQuality quality) {
    {
        std::lock_guard<std::mutex> lock(this->mutex);
        for (auto& existing : this->items) {
            if (existing.itemId == itemId && existing.status != DownloadStatus::Failed &&
                existing.status != DownloadStatus::Cancelled) {
                brls::Logger::info("Download already queued: {}", itemId);
                return;
            }
        }
    }

    jellyfin::getJSON<jellyfin::Episode>(
        [this, quality](const jellyfin::Episode& item) {
            {
                std::lock_guard<std::mutex> lock(this->mutex);

                auto dl = std::find_if(this->items.begin(), this->items.end(),
                    [&item](const DownloadItem& existing) { return existing.itemId == item.Id; });
                bool isNew = dl == this->items.end();
                if (isNew) {
                    this->items.emplace_back();
                    dl = std::prev(this->items.end());
                }

                dl->itemId = item.Id;
                dl->name = item.Name;
                dl->type = item.Type;
                dl->seriesName = item.SeriesName;
                dl->seasonIndex = item.ParentIndexNumber;
                dl->episodeIndex = item.IndexNumber;
                dl->productionYear = item.ProductionYear;
                dl->runTimeTicks = item.RunTimeTicks;
                dl->quality = quality;
                dl->status = DownloadStatus::Queued;
                dl->errorMessage.clear();
                dl->filePath.clear();
                dl->downloadedBytes = 0;
                dl->totalBytes = 0;
                dl->pendingRemove = false;
                if (!item.MediaSources.empty()) dl->mediaSourceId = item.MediaSources.front().Id;
                // Keep the ETag across re-queues; doDownload re-validates it.
                if (isNew && !item.MediaSources.empty()) dl->etag = item.MediaSources.front().ETag;
                if (item.SeriesId.is_string()) dl->seriesId = item.SeriesId.get<std::string>();

                auto primaryTag = item.ImageTags.find(jellyfin::imageTypePrimary);
                if (primaryTag != item.ImageTags.end()) dl->imagePrimaryTag = primaryTag->second;

                this->saveIndexLocked(downloadDirName(*dl));
            }
            brls::Logger::info("Download queued: {}", item.Name);
            this->processQueue();
        },
        [](const std::string& ex) {
            brls::Logger::warning("Download fetch item detail failed: {}", ex);
            brls::Application::notify(fmt::format("item detail: {}", ex));
        }, jellyfin::apiUserItem,
        AppConfig::instance().getUserId(), itemId);
}

void DownloadManager::resumeQueue() { this->processQueue(); }

void DownloadManager::cancelDownload(const std::string& itemId) {
    DownloadStatus result = DownloadStatus::NotFound;
    bool active = false;
    {
        std::lock_guard<std::mutex> lock(this->mutex);

        if (itemId == this->currentId) {
            this->cancel->store(true);
            active = true;
        }

        for (auto d = this->items.begin(); d != this->items.end(); ++d) {
            if (d->itemId == itemId && d->status == DownloadStatus::Queued) {
                std::string dirName = downloadDirName(*d);
                d = this->items.erase(d);
                this->saveIndexLocked(dirName);
                result = DownloadStatus::Cancelled;
                break;
            }
        }
    }

    // Fire outside the lock: subscribers re-enter findItem(), which locks it.
    if (!active) this->statusEvent.fire(itemId, result);
    // A queued item was dropped: the next entry may now be schedulable.
    if (result == DownloadStatus::Cancelled) this->processQueue();
}

void DownloadManager::removeItemFilesAsync(const std::string& itemId, const std::string& dirName) {
    std::string dir = this->downloadDir() + "/" + dirName;
    brls::async([dir, itemId]() {
        try {
            removeItemFiles(dir, itemId);
        } catch (const std::exception& e) {
            brls::Logger::error("Failed to remove download files {}: {}", itemId, e.what());
        }
    });
}

void DownloadManager::removeDownload(const std::string& itemId) {
    bool removed = false;
    std::string removedDir;
    {
        std::lock_guard<std::mutex> lock(this->mutex);

        if (itemId == this->currentId) {
            for (auto& item : this->items) {
                if (item.itemId == itemId) {
                    item.pendingRemove = true;
                    break;
                }
            }
            this->cancel->store(true);
        } else {
            for (auto d = this->items.begin(); d != this->items.end(); ++d) {
                if (d->itemId == itemId) {
                    removedDir = downloadDirName(*d);
                    this->items.erase(d);
                    this->saveIndexLocked(removedDir);
                    removed = true;
                    break;
                }
            }
        }
    }

    if (removed) {
        this->removeItemFilesAsync(itemId, removedDir);
        this->statusEvent.fire(itemId, DownloadStatus::NotFound);
        // Removing an idle entry may unblock a queued one.
        this->processQueue();
    }
}

DownloadStatus DownloadManager::findItem(const std::string& itemId) const {
    std::lock_guard<std::mutex> lock(this->mutex);
    for (auto& item : this->items) {
        if (item.itemId == itemId) return item.status;
    }
    return DownloadStatus::NotFound;
}

std::pair<size_t, size_t> DownloadManager::findSeries(const std::string& seriesId) const {
    std::lock_guard<std::mutex> lock(this->mutex);
    size_t count = 0, done = 0;
    for (auto& item : this->items) {
        if (item.seriesId == seriesId) {
            if (item.status == DownloadStatus::Completed) done++;
            ++count;
        }
    }
    return std::make_pair(count, done);
}

std::string DownloadManager::getLocalPath(const std::string& itemId) const {
    std::lock_guard<std::mutex> lock(this->mutex);
    for (auto& item : this->items) {
        if (item.itemId == itemId && item.status == DownloadStatus::Completed) {
            return this->itemPath(item);
        }
    }
    return "";
}

std::string DownloadManager::itemPath(const DownloadItem& item) const {
    return this->downloadDir() + "/" + downloadDirName(item) + "/" + item.filePath;
}

std::string DownloadManager::itemThumbPath(const DownloadItem& item) const {
    return this->downloadDir() + "/" + downloadDirName(item) + "/" + item.itemId + ".png";
}

std::vector<DownloadItem> DownloadManager::getItems() const {
    std::lock_guard<std::mutex> lock(this->mutex);
    return this->items;
}

std::string DownloadManager::buildDownloadUrl(const DownloadItem& item) const {
    auto& conf = AppConfig::instance();
    const std::string& server = conf.getUrl();
    const std::string& token = conf.getToken();

    if (item.quality == DownloadQuality::Original) {
        std::string query = HTTP::encode_form({{"ApiKey", token}});
        return server + fmt::format(fmt::runtime(jellyfin::apiDownload), item.itemId, query);
    }

    struct Preset {
        DownloadQuality quality;
        const char* bitrate;
        const char* height;
    };
    static const Preset presets[] = {
        {DownloadQuality::Q1080p, "4000000", "1080"},
        {DownloadQuality::Q720p, "2000000", "720"},
        {DownloadQuality::Q480p, "1000000", "480"},
    };

    for (const auto& p : presets) {
        if (p.quality == item.quality) {
            std::string query = HTTP::encode_form({
                {"static", "false"},
                {"mediaSourceId", item.mediaSourceId.empty() ? item.itemId : item.mediaSourceId},
#if defined(__PSV__)
                {"AlwaysBurnInSubtitleWhenTranscoding", "true"},
#endif
                {"videoCodec", MPVCore::VIDEO_CODEC},
                {"audioCodec", "aac"},
                {"maxStreamingBitrate", p.bitrate},
                {"maxHeight", p.height},
                {"container", "mp4"},
                {"ApiKey", token},
            });
            return server + fmt::format(fmt::runtime(jellyfin::apiStream), item.itemId, query);
        }
    }
    return "";
}

// Must run outside `mutex`: subscribers re-enter findItem() and would self-deadlock.
void DownloadManager::processQueue() {
    std::string itemId;
    {
        std::lock_guard<std::mutex> lock(this->mutex);
        if (!this->currentId.empty()) return;

        for (auto& item : this->items) {
            if (item.status != DownloadStatus::Queued) continue;

            item.status = DownloadStatus::Downloading;
            this->currentId = item.itemId;
            this->cancel = std::make_shared<std::atomic_bool>(false);
            itemId = item.itemId;
            this->saveIndexLocked(downloadDirName(item));
            break;
        }
    }

    if (itemId.empty()) {
        if (MPVCore::instance().isStopped()) {
            brls::Application::getPlatform()->disableScreenDimming(false, "Downloading");
        }
        return;
    }

    brls::Application::getPlatform()->disableScreenDimming(true, "Downloading");
    this->statusEvent.fire(itemId, DownloadStatus::Downloading);
    this->doDownload(itemId);
}

void DownloadManager::doDownload(const std::string& itemId) {
    std::string imagePrimaryTag;
    DownloadQuality quality = DownloadQuality::Original;
    std::string url;
    std::string etag;
    std::string itemDir;
    HTTP::Cancel cancel;
    {
        std::lock_guard<std::mutex> lock(this->mutex);
        auto it = std::find_if(this->items.begin(), this->items.end(),
            [&itemId](const DownloadItem& item) { return item.itemId == itemId; });
        if (it == this->items.end()) return;

        imagePrimaryTag = it->imagePrimaryTag;
        quality = it->quality;
        etag = it->etag;
        url = this->buildDownloadUrl(*it);
        itemDir = this->downloadDir() + "/" + downloadDirName(*it);

        cancel = this->cancel;
    }

    ThreadPool::instance().submit([this, itemId, imagePrimaryTag, quality, url, itemDir, etag, cancel](HTTP&) {
        auto& conf = AppConfig::instance();
        std::string server = conf.getUrl();
        std::string detailUrl = server + fmt::format(fmt::runtime(jellyfin::apiUserItem), conf.getUserId(), itemId);
        auto finish = [this, itemId](DownloadStatus status, const std::string& error) {
            brls::sync([this, itemId, status, error]() {
                bool removed = false;
                std::string removedDir;
                {
                    std::lock_guard<std::mutex> lock(this->mutex);

                    for (auto it = this->items.begin(); it != this->items.end(); ++it) {
                        if (it->itemId == itemId) {
                            std::string dirName = downloadDirName(*it);
                            if (it->pendingRemove) {
                                removed = true;
                                removedDir = dirName;
                                this->items.erase(it);
                            } else {
                                it->status = status;
                                it->errorMessage = error;
                            }
                            this->saveIndexLocked(dirName);
                            break;
                        }
                    }
                    this->currentId.clear();
                    this->cancel.reset();
                }

                // Fire outside the lock: subscribers re-enter findItem().
                this->statusEvent.fire(itemId, removed ? DownloadStatus::NotFound : status);
                if (removed) this->removeItemFilesAsync(itemId, removedDir);

                this->processQueue();
            });
        };

        if (!cancel->load()) {
            try {
                if (!fs::exists(itemDir)) fs::create_directories(itemDir);
            } catch (const std::exception& e) {
                brls::Logger::error("Failed to create download dir: {}", e.what());
                finish(DownloadStatus::Failed, e.what());
                return;
            }
        }

        HTTP::Header header = {AppConfig::instance().getAuth(AppConfig::instance().getToken())};

        jellyfin::Detail detail;
        if (!cancel->load()) {
            try {
                auto resp = HTTP::get(detailUrl, header, HTTP::Timeout{});
                if (!resp.empty()) detail = nlohmann::json::parse(resp).get<jellyfin::Detail>();
            } catch (const std::exception& e) {
                brls::Logger::warning("Failed to fetch item detail for {}: {}", itemId, e.what());
            }
        }

        // A changed ETag means the media was replaced; any partial is unusable.
        std::string currentEtag =
            detail.MediaSources.empty() ? std::string() : detail.MediaSources.front().ETag;
        bool sourceChanged = !etag.empty() && !currentEtag.empty() && etag != currentEtag;
        if (etag.empty() && !currentEtag.empty()) {
            this->withItem(itemId, [&currentEtag](DownloadItem& it) { it.etag = currentEtag; });
            this->saveIndex(itemId);
        }

        std::string ext = "mp4";
        if (quality == DownloadQuality::Original && !detail.MediaSources.empty()) {
            ext = extensionOf(detail.MediaSources.front().Path, "mp4");
        }

        std::string fileName = itemId + "." + ext;
        this->withItem(itemId, [&fileName](DownloadItem& it) { it.filePath = fileName; });
        this->saveIndex(itemId);

        if (!imagePrimaryTag.empty() && !cancel->load()) {
            try {
                std::string thumbUrl = fmt::format("{}/Items/{}/Images/Primary?format=Png&{}", server, itemId,
                    HTTP::encode_form({{"tag", imagePrimaryTag}, {"maxWidth", "300"}}));
                HTTP::download(thumbUrl, itemDir + "/" + itemId + ".png", HTTP::Timeout{}, cancel);
            } catch (const std::exception& e) {
                std::error_code ec;
                fs::remove(itemDir + "/" + itemId + ".png", ec);
                brls::Logger::warning("Failed to download thumbnail: {}", e.what());
            }
        }

        if (!cancel->load()) {
            for (const auto& src : detail.MediaSources) {
                if (cancel->load()) break;
                for (const auto& stream : src.MediaStreams) {
                    if (stream.Type != jellyfin::streamTypeSubtitle) continue;
                    std::string subUrl = misc::buildSubtitleUrl(
                        server, itemId, src.Id, stream.Index, stream.Codec, stream.IsExternal, stream.DeliveryUrl);
                    if (subUrl.empty()) continue;

                    std::string subFileName = fmt::format("{}_{}.{}", itemId, stream.Index, misc::codec2Ext(stream.Codec));
                    try {
                        HTTP::download(subUrl, itemDir + "/" + subFileName, HTTP::Timeout{}, cancel);
                        brls::Logger::info("Downloaded subtitle: {}", subFileName);
                    } catch (const std::exception& e) {
                        brls::Logger::warning("Failed to download subtitle stream {}: {}", stream.Index, e.what());
                    }
                }
            }
        }

        auto lastProgress = std::make_shared<std::chrono::steady_clock::time_point>();
        auto resumeOffset = std::make_shared<curl_off_t>(0);
        HTTP::Progress::Callback progressCb = [this, itemId, lastProgress, resumeOffset](
                                                  curl_off_t total, curl_off_t now) {
            auto tp = std::chrono::steady_clock::now();
            if (tp - *lastProgress < std::chrono::seconds(1)) return;
            *lastProgress = tp;

            // A ranged request reports only the remaining bytes; add the offset back.
            curl_off_t absTotal = total > 0 ? total + *resumeOffset : 0;
            curl_off_t absNow = now + *resumeOffset;

            brls::sync([this, itemId, absTotal, absNow]() {
                this->withItem(itemId, [absTotal, absNow](DownloadItem& item) {
                    if (absTotal > 0) item.totalBytes = absTotal;
                    item.downloadedBytes = absNow;
                });
                this->progressEvent.fire(itemId, absNow, absTotal);
            });
        };

        std::string filePath = itemDir + "/" + fileName;
        // Written to a `.part` sibling, renamed on success so a partial never looks complete.
        std::string partPath = filePath + ".part";

        std::string error;
        try {
            // Transcode streams cannot be resumed; only the original supports Range.
            bool tryResume = quality == DownloadQuality::Original;
            curl_off_t offset = 0;
            if (tryResume && fs::exists(partPath)) {
                if (sourceChanged) {
                    // Source was replaced.
                    brls::Logger::info("ETag changed for {}, discarding partial", itemId);
                    std::error_code ec;
                    fs::remove(partPath, ec);
                } else {
                    std::error_code ec;
                    auto size = fs::file_size(partPath, ec);
                    if (!ec) offset = static_cast<curl_off_t>(size);
                }
            }
            *resumeOffset = offset;

            auto openFile = [&partPath](bool append) {
                std::ofstream of(partPath, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
                if (!of) throw std::runtime_error("Failed to open file for writing");
                return of;
            };

            bool append = offset > 0;
            auto attempt = [&](bool resume) -> int {
                auto of = openFile(resume);
                HTTP s;
                HTTP::set_option(s, header, cancel, progressCb);
                if (resume) HTTP::set_option(s, HTTP::Range{offset, 0});
                try {
                    s._get(url, &of);
                } catch (const std::exception&) {
                    // 416 means the partial already covers the whole file.
                    if (s.responseCode() == 416) return 416;
                    throw;
                }
                of.close();
                return s.responseCode();
            };

            int code = attempt(append);
            if (code == 416 && append) {
                // Partial already complete -> keep it as is.
                brls::Logger::info("Partial for {} already complete (416)", itemId);
            } else if (append && code != 206) {
                // Server ignored Range and sent the whole file (200): restart from 0.
                brls::Logger::warning("Server ignored range for {}, restarting from 0", itemId);
                *resumeOffset = 0;
                openFile(false).close();
                attempt(false);
            }
        } catch (const std::exception& ex) {
            error = ex.what();
            brls::Logger::error("Download failed: {} - {}", itemId, error);
        }

        if (cancel->load()) {
            // Keep the .part file so a later attempt can resume.
            finish(DownloadStatus::Cancelled, "");
            return;
        }
        if (!error.empty()) {
            // Keep the .part file so a later attempt can resume.
            finish(DownloadStatus::Failed, error);
            return;
        }

        // Promote the completed .part file to its final name.
        try {
            std::error_code ec;
            // Windows rename() refuses to overwrite; drop any stale target first.
            fs::remove(filePath, ec);
            fs::rename(partPath, filePath, ec);
            if (ec) throw std::system_error(ec);
        } catch (const std::exception& ex) {
            error = fmt::format("Failed to finalize download: {}", ex.what());
            brls::Logger::error("Download finalize failed: {} - {}", itemId, error);
            finish(DownloadStatus::Failed, error);
            return;
        }

        if (quality != DownloadQuality::Original) {
            std::error_code ec;
            auto size = fs::file_size(filePath, ec);
            if (!ec) {
                this->withItem(itemId, [size](DownloadItem& it) {
                    it.totalBytes = size;
                    it.downloadedBytes = size;
                });
                this->saveIndex(itemId);
            }
        }

        brls::Logger::info("Download completed: {}", itemId);
        finish(DownloadStatus::Completed, "");
    });
}
