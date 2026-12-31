//
// Copyright 2023 dragonflylee
//

#pragma once

#include <borealis.hpp>

struct FilterState {
    int sort = 1;
    int order = 1;
    bool played = false;
    bool unplayed = false;
    bool favorite = false;

    static inline const std::string sortList[] = {
        "SortName",
        "DateCreated",
        "DatePlayed",
        "PremiereDate",
        "PlayCount",
        "CommunityRating",
        "Random",
    };

    const std::string& getSortBy() const { return sortList[(size_t)sort]; }
    const char* getSortOrder() const { return order ? "Descending" : "Ascending"; }

    friend bool operator==(const FilterState& lhs, const FilterState& rhs) {
        return lhs.sort == rhs.sort && lhs.order == rhs.order && lhs.played == rhs.played &&
               lhs.unplayed == rhs.unplayed && lhs.favorite == rhs.favorite;
    }
};

class MediaFilter : public brls::Box {
public:
    explicit MediaFilter(const FilterState& state);
    ~MediaFilter() override;

    bool isTranslucent() override { return true; }

    brls::Event<FilterState>* getEvent() { return &this->event; }

    const FilterState& getState() const { return this->state; }

private:
    BRLS_BIND(brls::Box, cancel, "filter/cancel");
    BRLS_BIND(brls::SelectorCell, sortBy, "media/sort/by");
    BRLS_BIND(brls::SelectorCell, sortOrder, "media/sort/order");
    BRLS_BIND(brls::BooleanCell, filterPlayed, "media/filter/played");
    BRLS_BIND(brls::BooleanCell, filterUnplayed, "media/filter/unplayed");
    BRLS_BIND(brls::BooleanCell, filterFavorite, "media/filter/favorite");

    FilterState state;
    bool closed = false;
    brls::Event<FilterState> event;
};