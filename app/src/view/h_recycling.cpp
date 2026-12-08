#include "view/h_recycling.hpp"

brls::View* HRecyclerFrame::getNextCellFocus(brls::FocusDirection direction, brls::View* currentView) {
    void* parentUserData = currentView->getParentUserData();

    // Return nullptr immediately if focus direction mismatches the box axis (clang-format refuses to split it in multiple lines...)
    if ((this->contentBox->getAxis() == brls::Axis::ROW && direction != brls::FocusDirection::LEFT &&
            direction != brls::FocusDirection::RIGHT) ||
        (this->contentBox->getAxis() == brls::Axis::COLUMN && direction != brls::FocusDirection::UP &&
            direction != brls::FocusDirection::DOWN)) {
        View* next = getParentNavigationDecision(this, nullptr, direction);
        if (!next && hasParent()) next = getParent()->getNextFocus(direction, this);
        return next;
    }

    // Traverse the children
    size_t offset = 1;  // which way we are going in the children list
    if ((this->contentBox->getAxis() == brls::Axis::ROW && direction == brls::FocusDirection::LEFT) ||
        (this->contentBox->getAxis() == brls::Axis::COLUMN && direction == brls::FocusDirection::UP)) {
        offset = -1;
    }

    size_t currentFocusIndex = *((size_t*)parentUserData) + offset;
    View* currentFocus = nullptr;

    while (!currentFocus && currentFocusIndex >= 0 && currentFocusIndex < this->dataSource->getItemCount()) {
        for (auto it : this->contentBox->getChildren()) {
            if (*((size_t*)it->getParentUserData()) == currentFocusIndex) {
                currentFocus = it->getDefaultFocus();
                break;
            }
        }
        currentFocusIndex += offset;
    }

    if (!currentFocus && hasParent()) currentFocus = getParent()->getNextFocus(direction, this);
    return currentFocus;
}

HRecyclerFrame::HRecyclerFrame() {
    brls::Logger::debug("View HRecyclerFrame: create");

    this->setFocusable(false);
    this->setScrollingBehavior(brls::ScrollingBehavior::CENTERED);

    // Create content box
    this->contentBox = new RecyclingGridContentBox(this);
    this->setContentView(this->contentBox);

    this->registerFloatXMLAttribute("itemWidth", [this](float value) {
        this->estimatedRowWidth = value;
        this->reloadData();
    });

    this->registerFloatXMLAttribute("itemSpace", [this](float value) {
        this->estimatedRowSpace = value;
        this->reloadData();
    });

    this->registerCell("Skeleton", []() { return SkeletonCell::create(); });
    this->showSkeleton();
}

HRecyclerFrame::~HRecyclerFrame() {
    brls::Logger::debug("View HRecyclerFrame: delete");

    if (this->dataSource) delete dataSource;

    for (const auto& it : queueMap) {
        for (auto item : *it.second) {
            item->setParent(nullptr);
            if (item->isPtrLocked())
                item->freeView();
            else
                delete item;
        }
        delete it.second;
    }
}

brls::View* HRecyclerFrame::getDefaultFocus() {
    if (this->dataSource && this->dataSource->getItemCount() > 0) return HScrollingFrame::getDefaultFocus();
    return nullptr;
}

void HRecyclerFrame::setDataSource(RecyclingGridDataSource* source) {
    if (this->dataSource) delete this->dataSource;

    // 允许自动加载下一页
    this->requestNextPage = false;
    this->dataSource = source;
    if (this->dataSource) this->updateContentWidth();
    if (layouted) reloadData();
    brls::Logger::debug("HRecyclerFrame setDataSource: count={}, requestNextPage reset",
        this->dataSource ? this->dataSource->getItemCount() : 0);
}

void HRecyclerFrame::clearData() {
    if (dataSource) {
        dataSource->clearData();
        this->reloadData();
    }
}

void HRecyclerFrame::showSkeleton(unsigned int num) {
    this->applySkeleton(num > 0 ? num : 12);
}

void HRecyclerFrame::reloadData() {
    if (!layouted) return;

    auto children = this->contentBox->getChildren();
    for (auto const& child : children) {
        queueReusableCell((RecyclingGridItem*)child);
        this->removeCell(child);
    }

    visibleMin = UINT_MAX;
    visibleMax = 0;

    renderedFrame = brls::Rect();
    renderedFrame.size.height = getHeight();

    setContentOffsetX(0, false);

    if (this->dataSource) {
        this->updateContentWidth();
        // 填充足够多的cell到屏幕上
        brls::Rect frame = getLocalFrame();
        for (size_t row = 0; row < dataSource->getItemCount(); row++) {
            addCellAt(row, true);
            if (renderedFrame.getMaxX() > frame.getMaxX()) break;
        }
        this->selectRowAt(this->defaultCellFocus, false);
    }
}

void HRecyclerFrame::notifyDataChanged() {
    // todo: 目前仅能处理data在原本的基础上增加的情况，需要考虑data减少或更换时的情况
    if (!layouted) return;

    if (this->dataSource) {
        this->updateContentWidth();
        this->setContentOffsetX(this->getContentOffsetX() + estimatedRowSpace, true);
    }
    // 数据增加，允许再次请求下一页
    this->requestNextPage = false;
    brls::Logger::debug("HRecyclerFrame notifyDataChanged: count={}, requestNextPage reset",
        this->dataSource ? this->dataSource->getItemCount() : 0);
}

void HRecyclerFrame::selectRowAt(size_t index, bool animated) {
    this->setContentOffsetX(getWidthByCellIndex(index), animated);
    this->cellsRecyclingLoop();

    for (View* view : contentBox->getChildren()) {
        if (*((size_t*)view->getParentUserData()) == index) {
            contentBox->setLastFocusedView(view);
            break;
        }
    }
}

float HRecyclerFrame::getWidthByCellIndex(size_t index, size_t start) {
    if (index <= start) return 0;
    return (estimatedRowWidth + estimatedRowSpace) * (index - start);
}

void HRecyclerFrame::cellsRecyclingLoop() {
    if (!dataSource) return;
    brls::Rect visibleFrame = getVisibleFrame();
    float cellWidth = estimatedRowWidth + estimatedRowSpace;

    // 左侧元素自动销毁
    while (true) {
        RecyclingGridItem* minCell = nullptr;
        for (auto it : contentBox->getChildren())
            if (*((size_t*)it->getParentUserData()) == visibleMin) minCell = (RecyclingGridItem*)it;

        if (!minCell || minCell->getDetachedPosition().x + cellWidth >= visibleFrame.getMinX()) break;

        renderedFrame.origin.x += cellWidth;
        renderedFrame.size.width -= cellWidth;

        queueReusableCell(minCell);
        this->removeCell(minCell);

        brls::Logger::verbose("HRecyclerFrame Cell #{} - destroyed", visibleMin);

        visibleMin++;
    }

    // 右侧元素自动销毁
    while (true) {
        RecyclingGridItem* maxCell = nullptr;
        for (auto it : contentBox->getChildren())
            if (*((size_t*)it->getParentUserData()) == visibleMax) maxCell = (RecyclingGridItem*)it;

        if (!maxCell || maxCell->getDetachedPosition().x - cellWidth <= visibleFrame.getMaxX()) break;

        renderedFrame.size.width -= cellWidth;

        queueReusableCell(maxCell);
        this->removeCell(maxCell);

        brls::Logger::verbose("HRecyclerFrame Cell #{} - destroyed", visibleMax);

        visibleMax--;
    }

    // 左侧元素自动添加
    while (visibleMin - 1 < dataSource->getItemCount()) {
        if (renderedFrame.getMinX() + cellWidth < visibleFrame.getMinX() - paddingLeft) break;
        addCellAt(visibleMin - 1, false);
    }

    // 右侧元素自动添加
    while (visibleMax + 1 < dataSource->getItemCount()) {
        if (renderedFrame.getMaxX() - cellWidth > visibleFrame.getMaxX() - paddingRight) {
            // 不要在此复位 requestNextPage：draw() 每帧都会走到这里，
            // 复位会导致数据未变时每帧重复请求下一页。
            break;
        }
        brls::Logger::debug("HRecyclerFrame Cell #{} - added right", visibleMax + 1);
        addCellAt(visibleMax + 1, true);
    }

    if (this->visibleMax + 1 >= dataSource->getItemCount()) {
        // 只有当 requestNextPage 为false时，才可以请求下一页，避免多次重复请求
        if (!this->requestNextPage && this->nextPageCallback && dataSource->getItemCount() > 0) {
            brls::Logger::debug("HRecyclerFrame request next page (count={}, visibleMax={})",
                dataSource->getItemCount(), visibleMax);
            requestNextPage = true;
            this->nextPageCallback();
        }
    }
}

void HRecyclerFrame::addCellAt(size_t index, int downSide) {
    //获取到一个填充好数据的cell
    RecyclingGridItem* cell = dataSource->cellForRow(this, index);

    float cellWidth = estimatedRowWidth + estimatedRowSpace;

    cell->setHeight(renderedFrame.getHeight() - paddingTop - paddingBottom);
    cell->setWidth(estimatedRowWidth);

    cell->setDetachedPositionX(index * cellWidth + paddingLeft);
    cell->setDetachedPositionY(renderedFrame.getMinY() + paddingTop);
    cell->setIndex(index);

    this->contentBox->getChildren().insert(this->contentBox->getChildren().end(), cell);

    // Allocate and set parent userdata
    size_t* userdata = (size_t*)malloc(sizeof(size_t));
    *userdata = index;
    cell->setParent(this->contentBox, userdata);

    // Layout and events
    this->contentBox->invalidate();
    cell->View::willAppear();

    if (index < visibleMin) visibleMin = index;

    if (index > visibleMax) visibleMax = index;

    if (!downSide) renderedFrame.origin.x -= cellWidth;
    renderedFrame.size.width += cellWidth;

    brls::Logger::verbose("HRecyclerFrame Cell #{} - added", index);
}

void HRecyclerFrame::updateContentWidth() {
    this->contentBox->setWidth(
        (estimatedRowWidth + estimatedRowSpace) * dataSource->getItemCount() + paddingLeft + paddingRight);
}

void HRecyclerFrame::onLayout() {
    HScrollingFrame::onLayout();
    this->contentBox->setHeight(this->getHeight());
    if (checkHeight()) {
        brls::Logger::debug("HRecyclerFrame::onLayout reloadData()");
        layouted = true;
        reloadData();
    }
}

void HRecyclerFrame::draw(
    NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) {
    this->cellsRecyclingLoop();
    HScrollingFrame::draw(vg, x, y, width, height, style, ctx);
}

bool HRecyclerFrame::checkHeight() {
    float height = getHeight();
    if (oldHeight == -1) {
        oldHeight = height;
    }
    if ((int)oldHeight != (int)height && height != 0) {
        oldHeight = height;
        return true;
    }
    oldHeight = height;
    return false;
}

void HRecyclerFrame::setPadding(float padding) { this->setPadding(padding, padding, padding, padding); }

void HRecyclerFrame::setPadding(float top, float right, float bottom, float left) {
    paddingTop = top;
    paddingRight = right;
    paddingBottom = bottom;
    paddingLeft = left;

    this->reloadData();
}

void HRecyclerFrame::setPaddingTop(float top) {
    paddingTop = top;
    this->reloadData();
}

void HRecyclerFrame::setPaddingRight(float right) {
    paddingRight = right;
    this->reloadData();
}

void HRecyclerFrame::setPaddingBottom(float bottom) {
    paddingBottom = bottom;
    this->reloadData();
}

void HRecyclerFrame::setPaddingLeft(float left) {
    paddingLeft = left;
    this->reloadData();
}

void HRecyclerFrame::onNextPage(const std::function<void()>& callback) { this->nextPageCallback = callback; }

brls::View* HRecyclerFrame::create() { return new HRecyclerFrame(); }
