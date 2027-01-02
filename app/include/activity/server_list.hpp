/*
    Copyright 2023 dragonflylee
*/

#pragma once

#include <view/auto_tab_frame.hpp>
#include "utils/config.hpp"

class RecyclingGrid;

class ServerActivity : public brls::Activity {
public:
    CONTENT_FROM_XML_RES("activity/server_list.xml");
};

class ServerList : public AttachedView {
public:
    ServerList();
    ~ServerList();

    void onCreate() override;
    std::string getUrl();
    void onUser(const std::string& id);

    static brls::View* create();

private:
    BRLS_BIND(brls::Button, btnServerAdd, "btn/server/add");
    BRLS_BIND(brls::Box, sidebarServers, "server/sidebar");
    BRLS_BIND(brls::Box, serverDetail, "server/detail");
    BRLS_BIND(RecyclingGrid, recyclerUsers, "user/recycler");
    BRLS_BIND(brls::DetailCell, inputUrl, "selector/server/urls");
    BRLS_BIND(brls::Button, btnSignin, "btn/server/signin");

    void onServer(const AppServer &s);
    void setActive(brls::View *active);
    void syncServers();

    brls::Event<>::Subscription serversSubscription{};
};