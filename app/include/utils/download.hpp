#pragma once

#include <borealis/core/singleton.hpp>
#include <nlohmann/json.hpp>
#include <mutex>

#include "api/http.hpp"

enum class DownloadStatus { Queued, Downloading, Completed, Failed, Cancelled, NotFound };
enum class DownloadQuality { Original, Q1080p, Q720p, Q480p };

NLOHMANN_JSON_SERIALIZE_ENUM(DownloadStatus, {
    {DownloadStatus::Queued, "Queued"},
    {DownloadStatus::Downloading, "Downloading"},
    {DownloadStatus::Completed, "Completed"},
    {DownloadStatus::Failed, "Failed"},
    {DownloadStatus::Cancelled, "Cancelled"},
    {DownloadStatus::NotFound, "NotFound"},
})

NLOHMANN_JSON_SERIALIZE_ENUM(DownloadQuality, {
    {DownloadQuality::Original, "Original"},
    {DownloadQuality::Q1080p, "1080p"},
    {DownloadQuality::Q720p, "720p"},
    {DownloadQuality::Q480p, "480p"},
})

struct DownloadItem {
    std::string itemId;
    std::string name;
    std::string type;
    std::string seriesId;
    std::string seriesName;
    int seasonIndex = 0;
    int episodeIndex = 0;
    long productionYear = 0;
    uint64_t runTimeTicks = 0;
    std::string imagePrimaryTag;
    std::string mediaSourceId;
    std::string etag;  // source ETag captured when the download started
    DownloadQuality quality = DownloadQuality::Original;
    DownloadStatus status = DownloadStatus::Queued;
    std::string filePath;
    uint64_t totalBytes = 0;
    uint64_t downloadedBytes = 0;
    std::string errorMessage;
    bool pendingRemove = false;  // transient, not persisted
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DownloadItem, itemId, name, type, seriesId, seriesName,
    seasonIndex, episodeIndex, productionYear, runTimeTicks, imagePrimaryTag, mediaSourceId, etag, quality, status,
    filePath, totalBytes, downloadedBytes, errorMessage);

class DownloadManager : public brls::Singleton<DownloadManager> {
public:
    using ProgressEvent = brls::Event<std::string, int64_t, int64_t>;
    using StatusEvent = brls::Event<std::string, DownloadStatus>;

    void init();

    void addDownload(const std::string& itemId, DownloadQuality quality);
    void cancelDownload(const std::string& itemId);
    void removeDownload(const std::string& itemId);
    void resumeQueue();

    DownloadStatus findItem(const std::string& itemId) const;
    std::pair<size_t, size_t> findSeries(const std::string& seriesId) const;
    std::string getLocalPath(const std::string& itemId) const;

    std::vector<DownloadItem> getItems() const;
    std::string downloadDir() const;
    std::string itemPath(const DownloadItem& item) const;
    std::string itemThumbPath(const DownloadItem& item) const;

    ProgressEvent* getProgressEvent() { return &progressEvent; }
    StatusEvent* getStatusEvent() { return &statusEvent; }

private:
    void saveIndex(const std::string& itemId);
    bool loadIndex();
    void saveIndexLocked(const std::string& dirName);
    void loadDirIndex(const std::string& dirName, std::vector<DownloadItem>& out) const;
    void removeItemFilesAsync(const std::string& itemId, const std::string& dirName);
    void processQueue();
    void doDownload(const std::string& itemId);
    std::string buildDownloadUrl(const DownloadItem& item) const;

    // Calls fn while holding mutex: fn must not call any locking method (findItem, saveIndex...).
    template <typename F>
    bool withItem(const std::string& itemId, F&& fn) {
        std::lock_guard<std::mutex> lock(this->mutex);
        for (auto& it : this->items) {
            if (it.itemId == itemId) {
                fn(it);
                return true;
            }
        }
        return false;
    }

    mutable std::mutex mutex;
    std::vector<DownloadItem> items;
    std::string currentId;
    HTTP::Cancel cancel;

    ProgressEvent progressEvent;
    StatusEvent statusEvent;
};
