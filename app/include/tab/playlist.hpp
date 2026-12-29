#pragma once

#include <borealis.hpp>
#include <api/jellyfin/media.hpp>
#include <utils/event.hpp>

class RecyclingGrid;

class Playlist : public brls::Box {
public:
    Playlist(const jellyfin::Item& item);
    ~Playlist() override;

    brls::View* getDefaultFocus() override;

private:
    BRLS_BIND(brls::Label, title, "album/label/title");
    BRLS_BIND(brls::Label, subtitle, "album/label/artist");
    BRLS_BIND(brls::Label, misc, "album/label/year");
    BRLS_BIND(brls::Image, cover, "album/image/cover");
    BRLS_BIND(RecyclingGrid, list, "album/tracks");

    void doList();

    std::string itemId;
    MPVCustomEvent::Subscription customEventSubscribeID;
};