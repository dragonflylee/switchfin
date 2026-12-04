//
// Created by fang on 2022/8/22.
//

#include "view/custom_button.hpp"
#include "view/svg_image.hpp"

CustomButton::CustomButton() {
    brls::Logger::debug("View CustomButton: create");
    this->icon = new SVGImage();
    this->icon->setHeight(35.f);
    this->icon->setWidth(35.f);
    this->addView(this->icon);
    this->setAlignItems(brls::AlignItems::CENTER);
    this->setJustifyContent(brls::JustifyContent::CENTER);
    this->setFocusable(true);

    this->registerFilePathXMLAttribute("icon", [this](std::string value) {
        this->iconDefault = value;
        this->icon->setTintColor(brls::Application::getTheme()["icon/default"]);
        this->icon->setVisibility(brls::Visibility::VISIBLE);
        this->icon->setImageFromSVGFile(value);
    });
}

CustomButton::~CustomButton() { brls::Logger::debug("View CustomButton: delete"); }

brls::View* CustomButton::create() { return new CustomButton(); }

void CustomButton::onFocusLost() {
    this->focusEvent.fire(false);
    brls::Theme theme = brls::Application::getTheme();
    this->icon->setTintColor(theme["icon/default"]);
    this->icon->setImageFromSVGFile(this->iconDefault);
    Box::onFocusLost();
}

void CustomButton::onFocusGained() {
    this->focusEvent.fire(true);
    brls::Theme theme = brls::Application::getTheme();
    this->icon->setTintColor(theme["icon/active"]);
    this->icon->setImageFromSVGFile(this->iconDefault);
    Box::onFocusGained();
}

brls::Event<bool>* CustomButton::getFocusEvent() { return &this->focusEvent; }

brls::View* CustomButton::getNextFocus(brls::FocusDirection direction, brls::View* currentView) {
    brls::View* next = nullptr;
    if (this->customNavigation) next = this->customNavigation(direction);
    if (!next) next = Box::getNextFocus(direction, currentView);
    return next;
}

void CustomButton::setCustomNavigation(std::function<brls::View*(brls::FocusDirection)> navigation) {
    this->customNavigation = navigation;
}
