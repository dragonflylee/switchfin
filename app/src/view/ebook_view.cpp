
#include "view/ebook_view.hpp"

#ifdef USE_MUPDF

#include "utils/keybind.hpp"
#include <mupdf/fitz.h>

#include <cmath>

namespace mupdf {

// MuPDF 仅在 context 具有真实 lock 回调时才允许 fz_clone_context()。
std::mutex gFzLocks[FZ_LOCK_MAX];

void fzLockCB(void* user, int lock) {
    if (lock >= 0 && lock < FZ_LOCK_MAX) gFzLocks[lock].lock();
}
void fzUnlockCB(void* user, int lock) {
    if (lock >= 0 && lock < FZ_LOCK_MAX) gFzLocks[lock].unlock();
}

// Register borealis fonts (Latin + CJK + fallback) as MuPDF system font hooks.
void install_font(fz_context* ctx);

fz_locks_context gFzLocksCtx = {nullptr, fzLockCB, fzUnlockCB};
}  // namespace mupdf

class fz_error : public std::exception {
public:
    explicit fz_error(fz_context* ctx) : msg(ctx ? ctx->error.message : "") {}
    const char* what() const noexcept override { return msg.c_str(); }

private:
    std::string msg;
};

using namespace brls::literals;

namespace {
constexpr long HUD_TIMEOUT_MS = 1800;
}  // namespace

EBookView::EBookView() {
    this->setFocusable(true);
    this->setHideHighlight(true);
    this->setHideHighlightBackground(true);
    this->left = new brls::Image();
    this->left->setFreeTexture(true);  // 逐页持有并释放纹理，避免翻页泄漏
    this->left->setMarginRight(10);
    this->right = new brls::Image();
    this->right->setFreeTexture(true);
    this->addView(this->left);
    this->addView(this->right);
    this->loading = new brls::ProgressSpinner(brls::ProgressSpinnerSize::LARGE);
    this->loading->setWidth(100);
    this->loading->setHeight(100);
    // 绝对定位铺满容器并居中，避免参与主内容（左/右页）的横向布局
    auto* loadingBox = new brls::Box();
    loadingBox->setPositionType(brls::PositionType::ABSOLUTE);
    loadingBox->setPositionLeft(0.f);
    loadingBox->setPositionTop(0.f);
    loadingBox->setPositionRight(0.f);
    loadingBox->setPositionBottom(0.f);
    loadingBox->setJustifyContent(brls::JustifyContent::CENTER);
    loadingBox->setAlignItems(brls::AlignItems::CENTER);
    loadingBox->setFocusable(false);
    loadingBox->addView(this->loading);
    this->loadingBox = loadingBox;
    this->loadingBox->setVisibility(brls::Visibility::GONE);
    this->addView(this->loadingBox);
    this->setJustifyContent(brls::JustifyContent::FLEX_START);
    this->setAlignItems(brls::AlignItems::CENTER);
    this->setPaddingTop(20.f);
    this->setPaddingBottom(20.f);
    this->setClipsToBounds(true);
    this->updateSidePadding();

    // 页码 / 缩放 HUD：底部居中的胶囊，宽度自适应文字
    auto* hudBox = new brls::Box();
    hudBox->setPositionType(brls::PositionType::ABSOLUTE);
    hudBox->setPositionBottom(18.f);
    hudBox->setPositionLeft(0.f);
    hudBox->setPositionRight(0.f);
    hudBox->setJustifyContent(brls::JustifyContent::CENTER);
    hudBox->setAlignItems(brls::AlignItems::CENTER);
    hudBox->setFocusable(false);
    hudBox->setVisibility(brls::Visibility::GONE);

    auto* pill = new brls::Box();
    pill->setAxis(brls::Axis::ROW);
    pill->setJustifyContent(brls::JustifyContent::CENTER);
    pill->setAlignItems(brls::AlignItems::CENTER);
    pill->setBackgroundColor(nvgRGBA(0, 0, 0, 140));
    pill->setCornerRadius(12.f);
    pill->setPadding(6.f, 16.f, 6.f, 16.f);
    pill->setFocusable(false);

    this->hudLabel = new brls::Label();
    this->hudLabel->setFontSize(20.f);
    this->hudLabel->setTextColor(nvgRGB(255, 255, 255));
    this->hudLabel->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    this->hudLabel->setFocusable(false);
    pill->addView(this->hudLabel);
    hudBox->addView(pill);
    this->hudBox = hudBox;
    this->addView(this->hudBox);

    this->registerAction("hints/back"_i18n, brls::BUTTON_B,
        [](brls::View* view) { return brls::Application::popActivity(brls::TransitionAnimation::NONE); });

    this->registerAction("main/player/prev"_i18n, brls::BUTTON_UP,
        [this](brls::View* view) {
            float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
            this->scrollBy(-availH * 0.9f);
            return true;
        },
        false, true);

    this->registerAction("main/player/next"_i18n, brls::BUTTON_DOWN,
        [this](brls::View* view) {
            float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
            this->scrollBy(availH * 0.9f);
            return true;
        },
        false, true);

    this->registerAction("main/ebook/double_page"_i18n, brls::BUTTON_BACK, [this](brls::View* view) {
        this->togglePageMode();
        return true;
    });
    this->registerAction(KeyBind::getSetting(), [this](brls::View* view) {
        this->togglePageMode();
        return true;
    });

    this->registerAction("main/ebook/outline"_i18n, brls::BUTTON_X, [this](brls::View* view) {
        this->showOutline();
        return true;
    });

    this->registerAction(KeyBind::getRefresh(), [this](brls::View* view) {
        this->showOutline();
        return true;
    });

    this->registerAction("main/player/prev"_i18n, brls::BUTTON_LEFT, [this](brls::View* view) {
        float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
        return this->scrollBy(-availH);
    });

    this->registerAction("main/player/next"_i18n, brls::BUTTON_RIGHT, [this](brls::View* view) {
        float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
        return this->scrollBy(availH);
    });

    this->addGestureRecognizer(
        new brls::TapGestureRecognizer([this](brls::TapGestureStatus status, brls::Sound* soundToPlay) {
            if (status.state != brls::GestureState::END) return;
            if (this->count <= 0) return;
            auto frame = this->getFrame();
            if (frame.getWidth() <= 0) return;

            float relX = (status.position.x - frame.getMinX()) / frame.getWidth();
            float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
            if (relX < 0.4f) {
                this->scrollBy(-availH);
            } else if (relX > 0.6f) {
                this->scrollBy(availH);
            } else {
                this->updateHud();
            }
        }));

    this->addGestureRecognizer(new brls::PanGestureRecognizer(
        [this](brls::PanGestureStatus status, brls::Sound* soundToPlay) {
            if (status.state != brls::GestureState::START && status.state != brls::GestureState::STAY) return;
            // 触摸拖动同样走连续滚动，拖到页末可无缝翻页；内容跟随手指移动
            this->scrollBy(status.delta.y);
        },
        brls::PanAxis::VERTICAL));

    this->ctx = fz_new_context(nullptr, &mupdf::gFzLocksCtx, FZ_STORE_DEFAULT);
    if (this->ctx) {
        mupdf::install_font(this->ctx);
        fz_register_document_handlers(this->ctx);
    }

    this->sizeSubscription = brls::Application::getWindowSizeChangedEvent()->subscribe([this]() {
        if (this->count <= 0) return;
        this->updateLayout();
    });
}

EBookView::~EBookView() {
    brls::Application::getWindowSizeChangedEvent()->unsubscribe(this->sizeSubscription);
    if (this->hudTimer != 0) brls::cancelDelay(this->hudTimer);
    this->notifyProgress();
    this->close();
    if (this->ctx) {
        fz_drop_context(this->ctx);
        this->ctx = nullptr;
    }
}

float EBookView::currentProgress() const {
    if (this->count <= 0) return 0.f;
    int reached = this->page + 1;
    if (!this->singlePage && reached < this->count) reached++;
    return std::clamp((float)reached / (float)this->count, 0.f, 1.f);
}

void EBookView::notifyProgress() {
    if (!this->onProgress) return;
    float progress = this->currentProgress();
    if (progress <= 0.f) return;
    this->onProgress(progress);
}

EBookView::LoadResult EBookView::loadInBackground(const std::string& url, const HTTP::Header& headers) {
    LoadResult result;
    // 后台仅做网络 IO，不触碰共享的 fz_context
    try {
        if (url.find("://") == std::string::npos) {
            result.local = true;
        } else {
            result.data = HTTP::get(url, HTTP::Timeout{}, headers);
        }
        result.ok = true;
    } catch (const std::exception& ex) {
        result.error = ex.what();
        result.ok = false;
    }
    return result;
}

void EBookView::close() {
    if (this->doc) {
        fz_drop_document(this->ctx, this->doc);
        this->doc = nullptr;
    }
    this->count = 0;
    this->renderedPage = -1;
}

void EBookView::open(const std::string& url, float percent, const HTTP::Header& headers) {
    this->close();

    if (!this->ctx) {
        brls::Logger::error("EBookView: MuPDF context unavailable");
        this->dismiss([]() { brls::Application::notify("main/player/error"_i18n); });
        return;
    }

    this->loadingBox->setVisibility(brls::Visibility::VISIBLE);

    ASYNC_RETAIN
    brls::async([ASYNC_TOKEN, url, headers, percent]() {
        LoadResult result = EBookView::loadInBackground(url, headers);
        brls::sync([ASYNC_TOKEN, url, result = std::move(result), percent]() mutable {
            ASYNC_RELEASE
            this->loadingBox->setVisibility(brls::Visibility::GONE);
            this->applyLoadResult(url, std::move(result), percent);
        });
    });
}

void EBookView::applyLoadResult(const std::string& url, LoadResult&& result, float percent) {
    // 关闭上一次打开的文档（若 open 被重复调用）
    if (this->doc) {
        fz_drop_document(this->ctx, this->doc);
        this->doc = nullptr;
    }
    this->count = 0;
    this->pageWidth = 0;
    this->pageHeight = 0;
    this->renderedPage = -1;
    this->outline.clear();
    this->outlineLoaded = false;

    if (!result.ok) {
        std::string msg = result.error.empty() ? "main/player/error"_i18n : result.error;
        brls::Logger::warning("EBookView open failed: {}", msg);
        this->dismiss([msg]() { brls::Application::notify(fmt::format("open: {}", msg)); });
        return;
    }

    fz_stream* stream = nullptr;
    fz_buffer* buf = nullptr;
    try {
        if (result.local) {
            stream = fz_open_file(this->ctx, url.c_str());
        } else {
            buf = fz_new_buffer_from_copied_data(this->ctx, (const uint8_t*)result.data.data(), result.data.size());
            stream = fz_open_buffer(this->ctx, buf);
        }
        fz_try(this->ctx) this->doc = fz_open_document_with_stream(this->ctx, url.c_str(), stream);
        fz_catch(this->ctx) throw fz_error(this->ctx);

        fz_try(this->ctx) this->count = fz_count_pages(this->ctx, this->doc);
        fz_catch(this->ctx) throw fz_error(this->ctx);

        fz_try(this->ctx) {
            fz_page* p = fz_load_page(this->ctx, this->doc, 0);
            fz_rect bounds = fz_bound_page(this->ctx, p);
            this->pageWidth = bounds.x1 - bounds.x0;
            this->pageHeight = bounds.y1 - bounds.y0;
            fz_drop_page(this->ctx, p);
        }
        fz_catch(this->ctx) {}

        this->loadOutline();
    } catch (const std::exception& ex) {
        std::string msg = ex.what();
        if (buf) fz_drop_buffer(this->ctx, buf);
        if (stream) fz_drop_stream(this->ctx, stream);
        if (this->doc) {
            fz_drop_document(this->ctx, this->doc);
            this->doc = nullptr;
        }
        this->count = 0;
        brls::Logger::warning("EBookView load exception: {}", msg);
        this->dismiss([msg]() { brls::Application::notify(fmt::format("load: {}", msg)); });
        return;
    }
    if (buf) fz_drop_buffer(this->ctx, buf);
    if (stream) fz_drop_stream(this->ctx, stream);

    // percent 为页码，夹取到有效范围
    this->page = (int)std::floor(percent);
    if (this->count > 0)
        this->page = std::clamp(this->page, 0, this->count - 1);
    else
        this->page = 0;
    this->panX = 0;
    this->panY = 0;
    this->pageModeOverridden = false;

    this->renderCurrent();
}

void EBookView::render(brls::Image* view, int n) {
    if (!view) return;
    if (n < 0 || n >= this->count || !this->ctx || !this->doc) {
        view->clear();
        return;
    }
    fz_pixmap* pix = nullptr;
    // 按实际显示宽度计算渲染倍率，让纹理像素接近屏幕像素，避免放大后的颗粒感
    float scale = 1.5f;
    if (this->pageWidth > 0 && this->pageHeight > 0) {
        float dispW = 0, dispH = 0, groupW = 0, groupH = 0;
        if (this->getWidth() > 0 && this->getHeight() > 0) {
            this->computeLayout(dispW, dispH, groupW, groupH);
        }
        if (dispW > 0) scale = std::max(scale, dispW / this->pageWidth);
        // 纹理尺寸上限，防止超出 GPU 限制
        float maxDim = std::max(this->pageWidth, this->pageHeight);
        if (maxDim > 0) scale = std::min(scale, 4000.0f / maxDim);
    }
    fz_matrix ctm = fz_scale(scale, scale);
    fz_try(this->ctx) pix = fz_new_pixmap_from_page_number(this->ctx, this->doc, n, ctm, fz_device_rgb(this->ctx), 1);
    fz_catch(this->ctx) return;
    auto* vg = brls::Application::getNVGContext();
    int tex = nvgCreateImageRGBA(vg, pix->w, pix->h, 0, pix->samples);
    fz_drop_pixmap(this->ctx, pix);
    if (tex <= 0) return;
    // innerSetImage 会在 freeTexture=true 时释放旧纹理
    view->innerSetImage(tex);
    view->setBackgroundColor(nvgRGB(245, 246, 247));
}

void EBookView::renderPages() {
    if (this->count <= 0) return;
    if (!this->singlePage) this->page &= ~1;  // 双页模式对齐到左页
    this->page = std::clamp(this->page, 0, this->count - 1);
    if (this->renderedPage == this->page) return;
    this->renderedPage = this->page;
    this->render(this->left, this->page);

    // 单页：right 显示下一页作为滚动衔接的下段；双页：right 显示右页
    int next = this->page + 1;
    if (next < this->count)
        this->render(this->right, next);
    else
        this->right->clear();
}

void EBookView::renderCurrent() {
    this->renderPages();
    this->updateHud();
    this->updateLayout();
}

int EBookView::pageStep() const { return this->singlePage ? 1 : 2; }

void EBookView::goToPage(int target) {
    const int last = std::max(0, this->count - 1);
    int p = std::clamp(target, 0, last);
    if (!this->singlePage) p &= ~1;  // 双页对齐
    this->page = p;
    this->panX = 0;
    this->panY = 0;
    this->renderCurrent();
}

// 连续滚动：单页时当前页与下一页垂直串接、滚过页末即提升下段，双页按整页跨度翻页。
bool EBookView::scrollBy(float dy) {
    if (this->count <= 0 || this->pageWidth <= 0 || this->pageHeight <= 0) return false;
    float availW = this->getWidth() - this->getPaddingLeft() - this->getPaddingRight();
    float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    if (availW <= 0 || availH <= 0) return false;

    float dispW, dispH, groupW, groupH;
    this->computeLayout(dispW, dispH, groupW, groupH);
    const float gap = this->left ? this->left->getMarginRight() : 0.f;
    const float minPan = -std::max(0.0f, groupH - availH);
    const float target = this->panY - dy;  // 向下滚动时 panY 减小

    if (this->singlePage) {
        const float stride = dispH + gap;  // 一段页面（含间距）的高度
        if (target < -stride && this->page + 1 < this->count) {
            // 向下滚过当前页末尾：提升下段
            this->page++;
            this->panY = target + stride;
            this->renderPages();
            this->updateHud();
        } else if (target > 0.f && this->page > 0) {
            // 向上滚过当前页顶部：回退到上一页
            this->page--;
            this->panY = target - stride;
            this->renderPages();
            this->updateHud();
        } else {
            this->panY = target;
        }
        this->panY = std::clamp(this->panY, minPan, 0.f);
        this->updateLayout();
        return true;  // 按键已由阅读器消费（到达边界也只改变 panY）
    }

    // 双页：按整页跨度翻页（翻页后延续滚动连续性，落在相邻页的对应边界）
    if (target >= minPan && target <= 0.f) {
        this->panY = target;
        this->updateLayout();
        return true;
    }
    if (target < minPan) {
        int next = this->page + this->pageStep();
        if (next >= this->count) {
            this->panY = minPan;
            this->updateLayout();
            return true;
        }
        this->page = next;
        this->panX = 0;
        this->panY = -std::min(-minPan, target - minPan);  // 从新页顶部继续
        this->renderPages();
        this->updateLayout();
        this->updateHud();
        return true;
    }
    // target > 0：向上超出页顶
    int prev = this->page - this->pageStep();
    if (prev < 0) {
        this->panY = 0.f;
        this->updateLayout();
        return true;
    }
    this->page = prev;
    this->panX = 0;
    this->panY = -std::min(-minPan, target);  // 落在上一页底部附近
    this->renderPages();
    this->updateLayout();
    this->updateHud();
    return true;
}

void EBookView::updateHud() {
    if (this->count <= 0) {
        this->hudBox->setVisibility(brls::Visibility::GONE);
        return;
    }

    int first = this->page + 1;
    int last = this->singlePage ? first : std::min(this->page + 2, this->count);
    std::string page = first == last ? fmt::format("{} / {}", first, this->count)
                                     : fmt::format("{}-{} / {}", first, last, this->count);
    this->hudLabel->setText(page);
    this->hudBox->setVisibility(brls::Visibility::VISIBLE);
    this->hideHudLater();
}

void EBookView::hideHudLater() {
    if (this->hudTimer != 0) brls::cancelDelay(this->hudTimer);
    this->hudTimer = brls::delay(HUD_TIMEOUT_MS, [this]() {
        this->hudTimer = 0;
        this->hudBox->setVisibility(brls::Visibility::GONE);
    });
}

void EBookView::loadOutline() {
    this->outline.clear();
    this->outlineLoaded = false;
    if (!this->doc || !this->ctx) return;

    fz_outline* root = nullptr;
    fz_try(this->ctx) root = fz_load_outline(this->ctx, this->doc);
    fz_catch(this->ctx) return;
    if (!root) return;

    // Walk the (possibly nested) outline tree and flatten it into a flat list.
    std::function<void(fz_outline*, int)> walk = [&](fz_outline* node, int depth) {
        for (fz_outline* cur = node; cur; cur = cur->next) {
            Bookmark bm;
            if (cur->title)
                bm.title = std::string(cur->title);
            else
                bm.title = cur->uri ? std::string(cur->uri) : "";
            // Prefer the resolved page number, fall back to the page location.
            int p = -1;
            if (cur->page.chapter >= 0 && cur->page.page >= 0)
                p = fz_page_number_from_location(this->ctx, this->doc, cur->page);
            if (p < 0 && cur->uri) {
                float xp, yp;
                fz_location loc = fz_resolve_link(this->ctx, this->doc, cur->uri, &xp, &yp);
                if (loc.chapter >= 0 && loc.page >= 0) p = fz_page_number_from_location(this->ctx, this->doc, loc);
            }
            if (p < 0 || p >= this->count) p = 0;
            bm.page = p;
            // Prefix indentation based on outline depth for readability.
            if (depth > 0) bm.title = std::string(depth * 2, ' ') + bm.title;
            this->outline.push_back(bm);
            if (cur->down) walk(cur->down, depth + 1);
        }
    };
    walk(root, 0);

    fz_drop_outline(this->ctx, root);
    this->outlineLoaded = true;
}

void EBookView::showOutline() {
    if (!this->outlineLoaded) {
        // Outline may not have been loaded yet (e.g. still opening); try now.
        this->loadOutline();
    }
    if (this->outline.empty()) {
        brls::Logger::info("EBookView outline empty");
        brls::Application::notify("main/ebook/no_outline"_i18n);
        return;
    }

    std::vector<std::string> titles;
    titles.reserve(this->outline.size());
    int selected = 0;
    for (size_t i = 0; i < this->outline.size(); i++) {
        titles.push_back(this->outline[i].title);
        if (this->outline[i].page <= this->page) selected = (int)i;
    }

    brls::Dropdown* dropdown = new brls::Dropdown(
        "main/ebook/outline"_i18n, titles,
        [this](int index) {
            if (index < 0 || index >= (int)this->outline.size()) return;
            this->goToPage(this->outline[index].page);
        },
        selected);
    brls::Application::pushActivity(new brls::Activity(dropdown));
}

void EBookView::switchPageMode(bool single) {
    if (single == this->singlePage) return;
    this->singlePage = single;
    this->panX = 0;
    this->panY = 0;
    this->renderedPage = -1;
    if (!single) this->page &= ~1;
    this->updateActionHint(
        brls::BUTTON_BACK, this->singlePage ? "main/ebook/double_page"_i18n : "main/ebook/single_page"_i18n);
    brls::Application::getGlobalHintsUpdateEvent()->fire();
}

void EBookView::togglePageMode() {
    this->pageModeOverridden = true;
    this->switchPageMode(!this->singlePage);
    this->renderCurrent();
}

void EBookView::fitPageModeToWidth() {
    if (this->pageModeOverridden || this->pageWidth <= 0 || this->pageHeight <= 0) return;
    const float windowW = (float)brls::Application::windowWidth;
    if (windowW <= 0) return;
    const float minPageW = std::max(windowW * 0.35f, 960.0f);
    const bool single = windowW / 2.0f < minPageW;
    if (single == this->singlePage) return;
    brls::Logger::debug("fitPageMode: windowW={} minPageW={} single={}", windowW, minPageW, single);
    this->switchPageMode(single);
}

void EBookView::updateSidePadding() {
    // 左右保留统一留白，避免内容贴边
    float sides = brls::getStyle().getMetric("main/content_padding_sides");
    this->setPaddingLeft(sides);
    this->setPaddingRight(sides);
}

void EBookView::onLayout() {
    Box::onLayout();
    this->updateLayout();
}

void EBookView::computeLayout(float& dispW, float& dispH, float& groupW, float& groupH) {
    float availW = this->getWidth() - this->getPaddingLeft() - this->getPaddingRight();
    float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    const float gap = this->left ? this->left->getMarginRight() : 0.f;
    float aspect = (this->pageWidth > 0 && this->pageHeight > 0) ? this->pageWidth / this->pageHeight : 1.0f;

    if (this->singlePage) {
        // 单页：按宽度铺满，高度超出可滚动
        dispW = availW;
    } else {
        // 双页：按宽度取半宽，超出可视高度则按高度收缩
        dispW = (availW - gap) / 2.0f;
        if (dispW / aspect > availH) dispW = availH * aspect;
    }
    dispH = dispW / aspect;

    groupW = this->singlePage ? dispW : dispW * 2.0f + gap;
    groupH = this->singlePage ? dispH * 2.0f + gap : dispH;  // 单页含下段
}

void EBookView::clampPan() {
    if (this->pageHeight <= 0) {
        this->panX = 0;
        this->panY = 0;
        return;
    }
    float availW = this->getWidth() - this->getPaddingLeft() - this->getPaddingRight();
    float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    if (availW <= 0 || availH <= 0) {
        this->panX = 0;
        this->panY = 0;
        return;
    }
    float dispW, dispH, groupW, groupH;
    this->computeLayout(dispW, dispH, groupW, groupH);

    // 垂直方向：容器顶部对齐，panY=0 显示页顶，向下滚动时 panY 减小
    float maxPanX = std::max(0.0f, (groupW - availW) / 2.0f);
    float maxPanY = std::max(0.0f, groupH - availH);
    if (groupW <= availW) {
        this->panX = (availW - groupW) / 2.0f;  // 不足一屏宽时水平居中
    } else {
        this->panX = std::clamp(this->panX, -maxPanX, maxPanX);
    }
    this->panY = std::clamp(this->panY, -maxPanY, 0.f);
}

void EBookView::updateLayout() {
    // Guard against re-entrancy: setWidth/setVisibility trigger a synchronous
    // re-layout (invalidate -> YGNodeCalculateLayout) that calls back into
    // onLayout -> updateLayout. Running a nested layout from inside onLayout
    // corrupts yoga and crashes, so skip the nested call.
    if (this->layouting) return;
    if (this->count <= 0 || this->pageWidth <= 0 || this->pageHeight <= 0) return;

    this->fitPageModeToWidth();

    float availW = this->getWidth() - this->getPaddingLeft() - this->getPaddingRight();
    float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    if (availW <= 0 || availH <= 0) return;

    this->layouting = true;

    float dispW, dispH, groupW, groupH;
    this->computeLayout(dispW, dispH, groupW, groupH);
    this->clampPan();

    // 单页：right 作为下段串在 left 下方；双页：left/right 水平并排
    const bool showRight = !this->singlePage || groupH > availH + 0.5f;
    this->right->setVisibility(showRight ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);

    const float gap = this->left ? this->left->getMarginRight() : 0.f;
    const float leftY = this->panY;
    const float rightY = this->singlePage ? (this->panY + dispH + gap) : this->panY;
    const float rightX = this->singlePage ? (this->panX - (dispW + gap)) : this->panX;

    // 仅当值变化时才更新，避免重排死循环
    if (std::abs(this->lastW - dispW) > 1e-3f || std::abs(this->lastH - dispH) > 1e-3f) {
        bool first = this->lastW < 0;
        this->lastW = dispW;
        this->lastH = dispH;
        this->left->setWidth(dispW);
        this->left->setHeight(dispH);
        this->right->setWidth(dispW);
        this->right->setHeight(dispH);
        // 显示尺寸变化后纹理分辨率需同步，否则会被拉伸变糊
        if (!first) {
            this->renderedPage = -1;
            this->renderPages();
        }
    }
    if (std::abs(this->lastPanX - this->panX) > 1e-3f || std::abs(this->lastPanY - this->panY) > 1e-3f) {
        this->lastPanX = this->panX;
        this->lastPanY = this->panY;
        this->left->setTranslationX(this->panX);
        this->left->setTranslationY(leftY);
        this->right->setTranslationX(rightX);
        this->right->setTranslationY(rightY);
    }

    this->layouting = false;
}

#endif