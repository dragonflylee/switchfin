#include "view/recyling_video.hpp"
#include "view/h_recycling.hpp"
#include "view/video_card.hpp"
#include "view/video_source.hpp"
#include "api/jellyfin.hpp"

const std::string recylingVideoContentXML = R"xml(
    <brls:Box
        width="auto"
        height="auto"
        axis="column">

        <brls:Header
            height="40"
            id="recycler/title" />

        <HRecyclerFrame
            id="recycler/videos" />

    </brls:Box>
)xml";

brls::View* RecylingVideo::create() { return new RecylingVideo(); }

RecylingVideo::RecylingVideo() {
    this->inflateFromXMLString(recylingVideoContentXML);

    this->registerStringXMLAttribute("title", [this](std::string value) { this->setTitle(value); });

    this->registerFloatXMLAttribute("frameHeight", [this](float value) { this->setFrameHeight(value); });

    this->registerFloatXMLAttribute("itemWidth", [this](float value) { this->setItemWidth(value); });

    this->registerFloatXMLAttribute("itemSpace", [this](float value) {
        this->recycler->estimatedRowSpace = value;
        this->recycler->reloadData();
        this->updatePageSize();
    });

    this->registerAutoXMLAttribute("nextPage", [this]() { this->setNextPage(); });

    this->recycler->registerCell("Cell", VideoCardCell::create);
}

RecylingVideo::~RecylingVideo() {}

void RecylingVideo::setTitle(const std::string& text) { this->title->setTitle(text); }

void RecylingVideo::setFrameHeight(float height) { this->recycler->setHeight(height); }

void RecylingVideo::setItemWidth(float width) {
    this->recycler->estimatedRowWidth = width;
    this->recycler->reloadData();
    this->updatePageSize();
}

void RecylingVideo::updatePageSize() {
    // 每页条数按当前逻辑宽度可容纳的列数（向上取整）推导，铺满两屏以便提前预取下一页
    const float cellWidth = this->recycler->estimatedRowWidth + this->recycler->estimatedRowSpace;
    const float totalWidth = (float)brls::Application::ORIGINAL_WINDOW_WIDTH;
    size_t columns = cellWidth > 0 ? (size_t)std::ceil(totalWidth / cellWidth) : 4;
    this->pageSize = columns * 2;
}

void RecylingVideo::setNextPage() {
    this->recycler->onNextPage([this]() { this->doRequest(); });
}

void RecylingVideo::onQuery(const Callback& callback) { this->queryCallback = callback; }

void RecylingVideo::doRequest(bool refresh) {
    if (refresh) {
        this->start = 0;
        this->recycler->showSkeleton(this->pageSize);
    }
    ASYNC_RETAIN
    jellyfin::getJSON<jellyfin::Result<jellyfin::Episode>>(
        [ASYNC_TOKEN](const jellyfin::Result<jellyfin::Episode>& r) {
            ASYNC_RELEASE
            if (r.TotalRecordCount == 0 && this->start == 0) {
                this->setVisibility(brls::Visibility::GONE);
                this->recycler->clearData();
            } else if (this->start == 0) {
                this->setVisibility(brls::Visibility::VISIBLE);
                this->recycler->setDataSource(new VideoDataSource(r.Items));
                this->title->setSubtitle(std::to_string(r.TotalRecordCount));
                this->start += this->pageSize;
            } else if (r.Items.size() > 0 && this->start < r.TotalRecordCount) {
                auto dataSrc = dynamic_cast<VideoDataSource*>(this->recycler->getDataSource());
                dataSrc->appendData(r.Items);
                this->recycler->notifyDataChanged();
                this->start += this->pageSize;
            }
        },
        [ASYNC_TOKEN](const std::string& ex) {
            ASYNC_RELEASE
            this->title->setSubtitle(ex);
            brls::Logger::warning("RecylingVideo doRequest: {}", ex);
            brls::Application::notify(fmt::format("request: {}", ex));
        },
        this->queryCallback(this->start, this->pageSize));
}

void RecylingVideo::doLatest(bool refresh) {
    if (refresh) {
        this->start = 0;
        this->recycler->showSkeleton(this->pageSize);
    }
    ASYNC_RETAIN
    jellyfin::getJSON<std::vector<jellyfin::Episode>>(
        [ASYNC_TOKEN](const std::vector<jellyfin::Episode>& r) {
            ASYNC_RELEASE
            if (r.empty()) {
                this->setVisibility(brls::Visibility::GONE);
                this->recycler->clearData();
            } else {
                this->setVisibility(brls::Visibility::VISIBLE);
                this->recycler->setDataSource(new VideoDataSource(r));
            }
        },
        [ASYNC_TOKEN](const std::string& ex) {
            ASYNC_RELEASE
            this->recycler->setVisibility(brls::Visibility::GONE);
            this->title->setSubtitle(ex);
            brls::Logger::warning("RecylingVideo doLatest: {}", ex);
            brls::Application::notify(fmt::format("latest: {}", ex));
        },
        this->queryCallback(0, this->pageSize));
}

void RecylingVideo::doLiveTV(bool refresh) {
    if (refresh) {
        this->start = 0;
        this->recycler->showSkeleton(this->pageSize);
    }
    ASYNC_RETAIN
    jellyfin::getJSON<jellyfin::Result<jellyfin::ProgramInfo>>(
        [ASYNC_TOKEN](const jellyfin::Result<jellyfin::ProgramInfo>& r) {
            ASYNC_RELEASE
            if (r.TotalRecordCount == 0) {
                this->setVisibility(brls::Visibility::GONE);
                this->recycler->clearData();
            } else if (this->start == 0) {
                this->setVisibility(brls::Visibility::VISIBLE);
                this->recycler->setDataSource(new ProgramDataSource(r.Items));
                this->start += this->pageSize;
            } else if (r.Items.size() > 0 && this->start < r.TotalRecordCount) {
                auto dataSrc = dynamic_cast<ProgramDataSource*>(this->recycler->getDataSource());
                dataSrc->appendData(r.Items);
                this->recycler->notifyDataChanged();
                this->start += this->pageSize;
            }
        },
        [ASYNC_TOKEN](const std::string& ex) {
            ASYNC_RELEASE
            this->title->setSubtitle(ex);
            brls::Logger::warning("RecylingVideo doLiveTV: {}", ex);
            brls::Application::notify(fmt::format("live tv: {}", ex));
        },
        this->queryCallback(this->start, this->pageSize));
}