/*
    Copyright 2023 dragonflylee
*/

#include "tab/server_add.hpp"
#include "tab/server_login.hpp"
#include "utils/config.hpp"
#include "utils/dialog.hpp"
#include "api/jellyfin.hpp"

using namespace brls::literals;  // for _i18n

ServerAdd::ServerAdd() {
    // Inflate the tab from the XML file
    this->inflateFromXMLRes("xml/tabs/server_add.xml");
    brls::Logger::debug("ServerAdd: create");

    inputUrl->init("URL", "", [](std::string) {}, "http://<Server IP>:8096", "", 255);

    btnConnect->registerClickAction([this](...) { return this->onConnect(); });
    btnDiscover->registerClickAction([this](brls::View*) {
        this->onDiscover();
        return true;
    });
}

ServerAdd::~ServerAdd() { brls::Logger::debug("ServerAdd Activity: delete"); }

brls::View* ServerAdd::getDefaultFocus() { return this->inputUrl; }

bool ServerAdd::onConnect() {
    brls::Application::blockInputs();
    std::string baseUrl = this->inputUrl->getValue();
    if (baseUrl.length() < 10 || baseUrl.substr(0, 4).compare("http")) {
        brls::Application::unblockInputs();
        Dialog::show("main/setting/server/invalid"_i18n);
        return false;
    }
    while (baseUrl.back() == '/') baseUrl.pop_back();
    this->btnConnect->setTextColor(brls::Application::getTheme().getColor("font/grey"));

    brls::Logger::debug("ServerAdd onConnect: click {}", baseUrl);

    ASYNC_RETAIN
    brls::async([ASYNC_TOKEN, baseUrl]() {
        try {
            auto resp = HTTP::get(baseUrl + jellyfin::apiPublicInfo, HTTP::Timeout{3000});
            jellyfin::PublicSystemInfo info = nlohmann::json::parse(resp);
            AppServer s = {
                .name = info.ServerName,
                .id = info.Id,
                .urls = {baseUrl},
            };
            brls::sync([ASYNC_TOKEN, s]() {
                ASYNC_RELEASE
                brls::Application::unblockInputs();
                if (AppConfig::instance().addServer(s)) {
                    brls::Application::popActivity(brls::TransitionAnimation::NONE);
                } else {
                    this->present(new ServerLogin(s.name, s.urls.front()));
                }
            });
        } catch (const std::exception& ex) {
            std::string msg = ex.what();
            brls::sync([ASYNC_TOKEN, msg]() {
                ASYNC_RELEASE
                this->btnConnect->setTextColor(brls::Application::getTheme().getColor("brls/text"));
                brls::Application::unblockInputs();
                Dialog::show(msg);
            });
        }
    });
    return false;
}

void ServerAdd::onDiscover() {
    this->discoverHint->setText("main/setting/server/discovering"_i18n);
    this->discoverList->clearViews();
    this->btnDiscover->setState(brls::ButtonState::DISABLED);

    ASYNC_RETAIN
    brls::async([ASYNC_TOKEN]() {
        auto servers = discovery::findServers(3000);
        brls::sync([ASYNC_TOKEN, servers]() {
            ASYNC_RELEASE
            this->btnDiscover->setState(brls::ButtonState::ENABLED);
            this->showServers(servers);
        });
    });
}

void ServerAdd::showServers(const std::vector<discovery::Server>& servers) {
    // 滚动区高度固定，只替换内容，避免列表增减牵动上方控件位置
    this->discoverList->clearViews();

    if (servers.empty()) {
        this->discoverHint->setText("main/setting/server/discover_empty"_i18n);
        return;
    }

    this->discoverHint->setText(brls::getStr("main/setting/server/discover_found", servers.size()));

    for (const auto& server : servers) {
        brls::Button* button = new brls::Button();
        button->setStyle(&brls::BUTTONSTYLE_BORDERLESS);
        button->setText(fmt::format("{}  ({})", server.name.empty() ? "-" : server.name, server.address));
        button->setFontSize(20);
        button->setHighlightCornerRadius(8);
        button->registerClickAction([this, server](brls::View*) {
            this->inputUrl->setValue(server.address);
            return true;
        });
        this->discoverList->addView(button);
    }
}
