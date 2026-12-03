/*
    Copyright 2023 dragonflylee
*/

#pragma once

#include <borealis.hpp>
#include "api/discovery.hpp"

class ServerAdd : public brls::Box {
public:
    ServerAdd();
    ~ServerAdd() override;

    brls::View* getDefaultFocus() override;

private:
    bool onConnect();
    void onDiscover();
    void showServers(const std::vector<discovery::Server>& servers);

    BRLS_BIND(brls::InputCell, inputUrl, "server/url");
    BRLS_BIND(brls::DetailCell, btnConnect, "server/connect");
    BRLS_BIND(brls::Button, btnDiscover, "server/discover");
    BRLS_BIND(brls::Label, discoverHint, "server/discover/hint");
    BRLS_BIND(brls::ScrollingFrame, discoverScroll, "server/discover/scroll");
    BRLS_BIND(brls::Box, discoverList, "server/discover/list");
};
