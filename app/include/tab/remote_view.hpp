/*
    Copyright 2023 dragonflylee
*/

#pragma once

#include <view/auto_tab_frame.hpp>
#include <client/client.hpp>
#include <utils/ums.hpp>

class RecyclingGrid;

using DirList = std::vector<remote::DirEntry>;

class RemoteView : public AttachedView {
public:
    using Client = std::shared_ptr<remote::Client>;

    RemoteView(Client c);
    ~RemoteView() override;

    brls::View* getDefaultFocus() override;

    void push(const std::string& path);

    /// Swap the client and re-list the current path in place.
    void reload(Client c);

    void dismiss(std::function<void(void)> cb = [] {}) override;

    static void play(const std::string& path, const std::string& name = "", const std::string& itemId = "");

protected:
    void setContent(RecyclingGrid* view);
    RecyclingGrid* newRecycler();
    void load(const std::string& path);

    std::vector<RecyclingGrid*> stack;
    RecyclingGrid* recycler = nullptr;
    Client client;
    std::string path;
    unsigned int loadId = 0;
};

class UmsView : public RemoteView {
public:
    UmsView();
    ~UmsView() override;

private:
    Ums::DeviceEvent::Subscription deviceSubscribeID;
};