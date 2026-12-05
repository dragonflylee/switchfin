/*
    Copyright 2023 dragonflylee
*/

#pragma once

#include <borealis.hpp>
#include <nlohmann/json.hpp>
#include "view/media_filter.hpp"

class RecyclingGrid;
class AutoTabFrame;

class MediaCollection : public brls::Box {
public:
    explicit MediaCollection(
        const std::string& itemId, const std::string& itemType = "", const std::string& genresId = "");

    brls::View* getDefaultFocus() override;

private:
    BRLS_BIND(RecyclingGrid, recycler, "media/series");
    BRLS_BIND(AutoTabFrame, tabFrame, "media/tabFrame");

    /// @brief 获取显示配置
    void doPreferences();
    void doRequest();

    void openFilter();
    void loadFilter();
    void saveFilter();

    std::string itemId;
    std::string genresId;
    std::string itemType;
    size_t pageSize;
    size_t startIndex;

    unsigned int requestId = 0;

    FilterState filter;
    nlohmann::json displayPrefs;
    bool prefsLoaded = false;
};