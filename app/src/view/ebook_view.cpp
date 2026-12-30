
#include "view/ebook_view.hpp"

#ifdef USE_MUPDF

#include "utils/keybind.hpp"
#include <mupdf/fitz.h>

#include <algorithm>
#include <cmath>
#include <vector>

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

// MuPDF 用 setjmp/longjmp 抛异常，错误信息需在 fz_catch 内取快照
class fz_error : public std::exception {
public:
    explicit fz_error(fz_context* ctx) : msg(ctx ? fz_caught_message(ctx) : "") {}
    const char* what() const noexcept override { return msg.c_str(); }

private:
    std::string msg;
};

using namespace brls::literals;

namespace {
constexpr long HUD_TIMEOUT_MS = 1800;

// 字号档位（pt），作用于 fz_layout_document 的 em
constexpr float kFontSizes[] = {9.f, 11.f, 13.f, 15.f, 17.f, 20.f};
constexpr int kFontCount     = sizeof(kFontSizes) / sizeof(kFontSizes[0]);

// 两页间距
constexpr float kPageGap = 10.f;
}  // namespace

EBookView::EBookView() {
    this->inflateFromXMLRes("xml/view/ebook_view.xml");

    this->setFocusable(true);
    this->setHideHighlight(true);
    this->setHideHighlightBackground(true);
    this->left->setFreeTexture(true);  // 逐页持有并释放纹理，避免翻页泄漏
    this->left->setMarginRight(kPageGap);
    this->right->setFreeTexture(true);

    float sides = brls::getStyle().getMetric("main/content_padding_sides");
    this->setPaddingLeft(sides);
    this->setPaddingRight(sides);

    this->registerAction("hints/back"_i18n, brls::BUTTON_B, [this](brls::View* view) {
        return brls::Application::popActivity(brls::TransitionAnimation::NONE);
    });

    // Select / Start 调整字号
    this->registerAction("main/ebook/zoom_out"_i18n, brls::BUTTON_BACK, [this](brls::View*) {
        this->adjustFontSize(-1);
        return true;
    });
    this->registerAction("main/ebook/zoom_in"_i18n, brls::BUTTON_START, [this](brls::View*) {
        this->adjustFontSize(1);
        return true;
    });

    this->registerAction("main/player/prev"_i18n, brls::BUTTON_UP,
        [this](brls::View*) {
            this->scrollBy(-(this->getHeight() - this->getPaddingTop() - this->getPaddingBottom()) * 0.9f);
            return true;
        },
        false, true);
    this->registerAction("main/player/next"_i18n, brls::BUTTON_DOWN,
        [this](brls::View*) {
            this->scrollBy((this->getHeight() - this->getPaddingTop() - this->getPaddingBottom()) * 0.9f);
            return true;
        },
        false, true);

    // 单/双页切换
    auto togglePage = [this](brls::View*) {
        this->pageModeOverridden = true;
        this->switchPageMode(!this->singlePage);
        this->renderCurrent();
        return true;
    };
    this->registerAction("main/ebook/double_page"_i18n, brls::BUTTON_Y, togglePage);
    this->registerAction(KeyBind::getSetting(), togglePage);

    auto prev = [this](brls::View*) {
        this->stepPages(-this->pageStep());
        return true;
    };
    auto next = [this](brls::View*) {
        this->stepPages(this->pageStep());
        return true;
    };

    this->registerAction("main/ebook/outline"_i18n, brls::BUTTON_X, [this](brls::View*) {
        this->showOutline();
        return true;
    });
    this->registerAction(KeyBind::getRefresh(), [this](brls::View*) {
        this->showOutline();
        return true;
    });

    // 方向键 / L·R 整页翻页，ZL·ZR 跳 10 页
    this->registerAction("main/player/prev"_i18n, brls::BUTTON_LEFT, prev);
    this->registerAction("main/player/next"_i18n, brls::BUTTON_RIGHT, next);
    this->registerAction("main/player/prev"_i18n, brls::BUTTON_LB, prev);
    this->registerAction("main/player/next"_i18n, brls::BUTTON_RB, next);
    this->registerAction("main/player/prev"_i18n, brls::BUTTON_LT, [this](brls::View*) {
        this->stepPages(-10);
        return true;
    });
    this->registerAction("main/player/next"_i18n, brls::BUTTON_RT, [this](brls::View*) {
        this->stepPages(10);
        return true;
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
        this->scheduleRelayout();
    });
}

EBookView::~EBookView() {
    brls::Application::getWindowSizeChangedEvent()->unsubscribe(this->sizeSubscription);
    if (this->hudTimer != 0) brls::cancelDelay(this->hudTimer);
    this->cancelRelayout();
    // 退出时回调当前阅读进度，由调用方决定如何持久化
    if (this->onProgress) {
        float progress = this->currentProgress();
        if (progress > 0.f) this->onProgress(progress);
    }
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

EBookView::LoadResult EBookView::loadInBackground(const std::string& url, const HTTP::Header& headers) {
    LoadResult result;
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
            this->applyLoadResult(url, std::move(result), percent);
        });
    });
}

void EBookView::applyLoadResult(const std::string& url, LoadResult&& result, float percent) {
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

        // 取原始页边界，作为后续排版尺寸的兜底
        fz_try(this->ctx) {
            fz_page* p = fz_load_page(this->ctx, this->doc, 0);
            fz_rect bounds = fz_bound_page(this->ctx, p);
            this->pageWidth = bounds.x1 - bounds.x0;
            this->pageHeight = bounds.y1 - bounds.y0;
            fz_drop_page(this->ctx, p);
        }
        fz_catch(this->ctx) {}

        this->applyBookStyle();
        this->pendingLayout = !this->relayoutDoc();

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

    // percent：调用方传入的是阅读百分比（0~1）；兼容旧的“页码”用法（>1）
    if (this->count > 0) {
        int target;
        if (percent > 1.f)
            target = (int)std::floor(percent);
        else
            target = (int)std::lround(std::clamp(percent, 0.f, 1.f) * (this->count - 1));
        this->page = std::clamp(target, 0, this->count - 1);
    } else {
        this->page = 0;
    }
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
    // 按实际显示宽度算倍率，让纹理像素贴近屏幕像素，避免放大后发糊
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
    view->setBackgroundColor(brls::Application::getTheme()["color/surface"]);
}

void EBookView::renderPages() {
    if (this->count <= 0) return;
    if (!this->singlePage) this->page &= ~1;  // 双页模式对齐到左页
    this->page = std::clamp(this->page, 0, this->count - 1);
    if (this->renderedPage == this->page) return;
    this->renderedPage = this->page;
    this->render(this->left, this->page);

    int next = this->page + 1;
    if (next < this->count)
        this->render(this->right, next);
    else
        this->right->clear();
}

void EBookView::renderCurrent() {
    this->updateLayout();
    this->renderPages();
    this->updateHud();
    // 排版仍待窗口尺寸补排时保留加载圈
    if (!this->pendingLayout) this->loadingBox->setVisibility(brls::Visibility::GONE);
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

float EBookView::pagePercent() const {
    if (this->count <= 1) return 0.f;
    return std::clamp((float)this->page / (float)(this->count - 1), 0.f, 1.f);
}

void EBookView::stepPages(int delta) {
    if (this->count <= 0 || delta == 0) return;
    this->goToPage(this->page + delta);
}

// 连续滚动：单页时当前页与下一页垂直串接；双页按整页跨度翻页。
bool EBookView::scrollBy(float dy) {
    if (this->count <= 0 || this->pageWidth <= 0 || this->pageHeight <= 0) return false;
    const float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    if (this->getWidth() - this->getPaddingLeft() - this->getPaddingRight() <= 0 || availH <= 0) return false;

    float dispW, dispH, groupW, groupH;
    this->computeLayout(dispW, dispH, groupW, groupH);
    const float minPan = -std::max(0.0f, groupH - availH);
    const float target = this->panY - dy;  // 向下滚动时 panY 减小

    if (this->singlePage) {
        const float stride = dispH + kPageGap;
        if (target < -stride && this->page + 1 < this->count) {
            this->page++;
            this->panY = target + stride;
            this->renderPages();
            this->updateHud();
        } else if (target > 0.f && this->page > 0) {
            this->page--;
            this->panY = target - stride;
            this->renderPages();
            this->updateHud();
        } else {
            this->panY = target;
        }
        this->panY = std::clamp(this->panY, minPan, 0.f);
        this->updateLayout();
        return true;
    }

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
        this->panY = -std::min(-minPan, target - minPan);  // 从新页顶部继续
    } else {
        int prev = this->page - this->pageStep();
        if (prev < 0) {
            this->panY = 0.f;
            this->updateLayout();
            return true;
        }
        this->page = prev;
        this->panY = -std::min(-minPan, target);  // 落在上一页底部附近
    }
    this->panX = 0;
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

void EBookView::onLayout() {
    Box::onLayout();
    this->updateLayout();
}

void EBookView::computeLayout(float& dispW, float& dispH, float& groupW, float& groupH) {
    const float availW = this->getWidth() - this->getPaddingLeft() - this->getPaddingRight();
    const float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    const float aspect = (this->pageWidth > 0 && this->pageHeight > 0) ? this->pageWidth / this->pageHeight : 1.0f;

    if (this->singlePage) {
        dispW = availW;
    } else {
        dispW = (availW - kPageGap) / 2.0f;
        if (dispW / aspect > availH) dispW = availH * aspect;
    }
    dispH = dispW / aspect;

    groupW = this->singlePage ? dispW : dispW * 2.0f + kPageGap;
    groupH = this->singlePage ? dispH * 2.0f + kPageGap : dispH;
}

void EBookView::clampPan() {
    if (this->pageHeight <= 0) {
        this->panX = 0;
        this->panY = 0;
        return;
    }
    const float availW = this->getWidth() - this->getPaddingLeft() - this->getPaddingRight();
    const float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    if (availW <= 0 || availH <= 0) {
        this->panX = 0;
        this->panY = 0;
        return;
    }
    float dispW, dispH, groupW, groupH;
    this->computeLayout(dispW, dispH, groupW, groupH);

    float maxPanX = std::max(0.0f, (groupW - availW) / 2.0f);
    float maxPanY = std::max(0.0f, groupH - availH);
    if (groupW <= availW) {
        this->panX = (availW - groupW) / 2.0f;  // 水平居中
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

    const float availW = this->getWidth() - this->getPaddingLeft() - this->getPaddingRight();
    const float availH = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    if (availW <= 0 || availH <= 0) return;

    this->layouting = true;

    float dispW, dispH, groupW, groupH;
    this->computeLayout(dispW, dispH, groupW, groupH);
    this->clampPan();

    const bool showRight = !this->singlePage || groupH > availH + 0.5f;
    this->right->setVisibility(showRight ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);

    const float leftY = this->panY;
    const float rightY = this->singlePage ? (this->panY + dispH + kPageGap) : this->panY;
    const float rightX = this->singlePage ? (this->panX - (dispW + kPageGap)) : this->panX;

    if (std::abs(this->lastW - dispW) > 1e-3f || std::abs(this->lastH - dispH) > 1e-3f) {
        bool first = this->lastW < 0;
        this->lastW = dispW;
        this->lastH = dispH;
        this->left->setWidth(dispW);
        this->left->setHeight(dispH);
        this->right->setWidth(dispW);
        this->right->setHeight(dispH);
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

    if (this->pendingLayout) this->scheduleRelayout();
}

/// 排版 / 样式
void EBookView::applyBookStyle() {
    if (!this->ctx || !this->doc) return;
    // 只有可重排文档（EPUB/MOBI/HTML）支持 user_css；PDF 等保持原样
    int reflowable = 0;
    fz_try(this->ctx) reflowable = fz_is_document_reflowable(this->ctx, this->doc);
    fz_catch(this->ctx) return;
    if (!reflowable) return;

    // 用主题正文色 + surface 底色生成 CSS，让 epub 内容跟随主题
    auto theme = brls::Application::getTheme();
    auto hex = [](NVGcolor c) {
        return fmt::format("#{:02x}{:02x}{:02x}", (int)(c.r * 255), (int)(c.g * 255), (int)(c.b * 255));
    };
    std::string fg = hex(theme["brls/text"]);
    std::string css = fmt::format("body{{color:{};background-color:{}}}"
                                  "p,a,h1,h2,h3,h4,h5,h6,li,span,div{{color:{}}}",
        fg, hex(theme["color/surface"]), fg);

    fz_try(this->ctx) fz_style_document(this->ctx, this->doc, 0, css.c_str());
    fz_catch(this->ctx) {
        brls::Logger::warning("EBookView apply style failed");
    }
}

// 按窗口可用区重排（宽固定为双页半宽，保证单/双页每行字数一致）。
// 返回 false 表示窗口尺寸尚未可用，退回文档原始尺寸排版，需调用方安排补排。
bool EBookView::relayoutDoc() {
    if (!this->ctx || !this->doc) return false;

    float w = (this->getWidth() - this->getPaddingLeft() - this->getPaddingRight() - kPageGap) / 2.0f;
    float h = this->getHeight() - this->getPaddingTop() - this->getPaddingBottom();
    const bool ready = (w > 0 && h > 0);
    if (!ready) {
        w = this->pageWidth > 0 ? this->pageWidth : 420.f;
        h = this->pageHeight > 0 ? this->pageHeight : 595.f;
    }
    const float em = kFontSizes[std::clamp(this->fontSizeIndex, 0, kFontCount - 1)];
    fz_try(this->ctx) fz_layout_document(this->ctx, this->doc, w, h, em);
    fz_catch(this->ctx) {
        brls::Logger::warning("EBookView relayout failed");
        return ready;
    }
    fz_try(this->ctx) this->count = fz_count_pages(this->ctx, this->doc);
    fz_catch(this->ctx) {
        brls::Logger::warning("EBookView recount failed");
        return ready;
    }
    fz_try(this->ctx) {
        if (this->count > 0) {
            fz_page* p = fz_load_page(this->ctx, this->doc, 0);
            fz_rect bounds = fz_bound_page(this->ctx, p);
            if (bounds.x1 > bounds.x0 && bounds.y1 > bounds.y0) {
                this->pageWidth = bounds.x1 - bounds.x0;
                this->pageHeight = bounds.y1 - bounds.y0;
            }
            fz_drop_page(this->ctx, p);
        }
    }
    fz_catch(this->ctx) {}
    return ready;
}

// 窗口尺寸变化后延迟重排（防抖）
void EBookView::scheduleRelayout() {
    if (this->relayoutTimer != 0) brls::cancelDelay(this->relayoutTimer);
    this->relayoutTimer = brls::delay(200, [this]() {
        this->relayoutTimer = 0;
        if (this->count <= 0 || !this->doc) return;
        this->relayoutAndRestore(this->pagePercent());
    });
}

void EBookView::cancelRelayout() {
    if (this->relayoutTimer != 0) {
        brls::cancelDelay(this->relayoutTimer);
        this->relayoutTimer = 0;
    }
}

// 重排后按阅读百分比回到相同位置（页码会变，目录映射需重建）
void EBookView::relayoutAndRestore(float anchor) {
    this->pendingLayout = !this->relayoutDoc();
    this->renderedPage = -1;
    this->loadOutline();
    const int target = this->count > 1 ? (int)std::lround(anchor * (this->count - 1)) : 0;
    this->goToPage(target);
}

void EBookView::adjustFontSize(int delta) {
    const int index = std::clamp(this->fontSizeIndex + delta, 0, kFontCount - 1);
    if (index == this->fontSizeIndex) return;
    const float anchor = this->pagePercent();
    this->fontSizeIndex = index;
    this->relayoutAndRestore(anchor);
}

#endif