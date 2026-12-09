#include <view/presenter.hpp>
#include <utils/event.hpp>

Presenter::Presenter() {
    this->customEventSubscribeID = CustomEvent::instance().subscribe([this](const std::string& event, void* data) {
        if (event == VIDEO_CLOSE) {
            this->doRequest();
        }
    });
}

Presenter::~Presenter() {
    CustomEvent::instance().unsubscribe(this->customEventSubscribeID);
}