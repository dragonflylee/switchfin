#pragma once

#include <borealis.hpp>
#include <api/http.hpp>
#include <functional>

struct fz_context;
struct fz_document;

class EBookView : public brls::Box {
public:
    EBookView();
    ~EBookView() override;

    void onLayout() override;

    void open(const std::string& input, float percent = 0, const HTTP::Header& headers = {});
    void close();
    void render(brls::Image* view, int n);

    // 退出阅读器时回调当前阅读进度（0~1），由调用方决定如何持久化
    void setProgressCallback(std::function<void(float progress)> cb) { this->onProgress = std::move(cb); }

private:
    struct Bookmark {
        std::string title;
        int page = 0;
    };

    // 后台线程只做网络下载，文档解析与渲染都在 UI 线程
    struct LoadResult {
        bool ok = false;
        bool local = false;
        std::string error;
        std::string data;
    };

    /// 翻页
    int pageStep() const;
    void renderCurrent();
    void renderPages();
    void goToPage(int target);
    bool scrollBy(float dy);
    void stepPages(int delta);
    float pagePercent() const;

    /// 排版与缩放
    void computeLayout(float& dispW, float& dispH, float& groupW, float& groupH);
    void updateLayout();
    void clampPan();

    /// 页模式
    void fitPageModeToWidth();
    void switchPageMode(bool single);

    /// 字号
    void adjustFontSize(int delta);

    /// 目录
    void loadOutline();
    void showOutline();

    /// 样式
    void applyBookStyle();
    bool relayoutDoc();
    void relayoutAndRestore(float anchor);
    void scheduleRelayout();
    void cancelRelayout();

    /// HUD
    void updateHud();
    void hideHudLater();

    static LoadResult loadInBackground(const std::string& url, const HTTP::Header& headers);
    void applyLoadResult(const std::string& url, LoadResult&& result, float percent);
    float currentProgress() const;

    BRLS_BIND(brls::Image, left, "ebook/left");
    BRLS_BIND(brls::Image, right, "ebook/right");
    BRLS_BIND(brls::Box, loadingBox, "ebook/loading_box");
    BRLS_BIND(brls::Box, hudBox, "ebook/hud");
    BRLS_BIND(brls::Label, hudLabel, "ebook/hud_label");
    size_t hudTimer = 0;

    fz_context* ctx = nullptr;
    fz_document* doc = nullptr;
    int page = 0;
    int count = 0;
    bool singlePage = true;
    bool pageModeOverridden = false;
    float pageWidth = 0;
    float pageHeight = 0;
    float panX = 0;
    float panY = 0;
    float lastW = -1;
    float lastH = -1;
    float lastPanX = 1;
    float lastPanY = 1;
    int renderedPage = -1;
    bool layouting = false;
    bool outlineLoaded = false;
    bool pendingLayout = false;  // 排版仍按文档原始尺寸做的（窗口尺寸当时不可用），待补排
    size_t relayoutTimer = 0;
    std::vector<Bookmark> outline;
    brls::VoidEvent::Subscription sizeSubscription;

    int fontSizeIndex = 1;  // 见 kFontSizes
    std::function<void(float)> onProgress;
};
