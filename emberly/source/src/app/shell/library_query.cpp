#include "app/shell/library_query.hpp"

#include <algorithm>

namespace playfin::app {

namespace {

constexpr int kPage = 100;

std::vector<std::string> typesFor(const std::string& collectionType) {
    if (collectionType == "movies") {
        return {"Movie"};
    }
    if (collectionType == "tvshows") {
        return {"Series"};
    }
    if (collectionType == "boxsets") {
        return {"BoxSet"};
    }
    if (collectionType == "music") {
        return {"MusicAlbum"};
    }
    return {};
}

const char* sortByFor(LibrarySort sort) {
    switch (sort) {
    case LibrarySort::Name:
        return "SortName";
    case LibrarySort::DateAdded:
        return "DateCreated,SortName";
    case LibrarySort::Year:
        return "ProductionYear,SortName";
    case LibrarySort::Rating:
        return "CommunityRating,SortName";
    case LibrarySort::Artist:
        return "AlbumArtist,Album,SortName";
    case LibrarySort::Album:
        return "Album,ParentIndexNumber,IndexNumber,SortName";
    case LibrarySort::PlayCount:
        return "PlayCount,SortName";
    }
    return "SortName";
}

bool ascendingFirst(LibrarySort sort) {
    return sort == LibrarySort::Name || sort == LibrarySort::Artist || sort == LibrarySort::Album;
}

}  // namespace

std::string librarySortBy(LibrarySort sort) { return sortByFor(sort); }

std::vector<std::string> libraryFilters(LibraryFilter filter) {
    if (filter == LibraryFilter::Unplayed) {
        return {"IsUnplayed"};
    }
    if (filter == LibraryFilter::Favorites) {
        return {"IsFavorite"};
    }
    return {};
}

LibraryChoice nextSortOf(LibraryChoice choice, const std::vector<LibrarySort>& order) {
    if (order.empty()) {
        return choice;
    }
    auto it = std::find(order.begin(), order.end(), choice.sort);
    choice.sort = it == order.end() || it + 1 == order.end() ? order.front() : *(it + 1);
    choice.descending = !ascendingFirst(choice.sort);
    return choice;
}

jellyfin::ItemQuery libraryQuery(const jellyfin::Item& library, const LibraryChoice& choice, int startIndex) {
    jellyfin::ItemQuery query;
    query.parentId = library.id;
    query.includeTypes = typesFor(library.collectionType);
    query.recursive = !query.includeTypes.empty();
    query.sortBy = sortByFor(choice.sort);
    query.descending = choice.descending;
    query.filters = libraryFilters(choice.filter);
    query.startIndex = startIndex;
    query.limit = kPage;
    return query;
}

LibraryChoice nextSort(LibraryChoice choice) {
    return nextSortOf(choice, {LibrarySort::Name, LibrarySort::DateAdded, LibrarySort::Year, LibrarySort::Rating});
}

LibraryFilter nextFilter(LibraryFilter filter) {
    switch (filter) {
    case LibraryFilter::All:
        return LibraryFilter::Unplayed;
    case LibraryFilter::Unplayed:
        return LibraryFilter::Favorites;
    case LibraryFilter::Favorites:
        return LibraryFilter::All;
    }
    return LibraryFilter::All;
}

std::vector<jellyfin::Item> orderLibraries(std::vector<jellyfin::Item> libraries, const std::vector<std::string>& order) {
    std::vector<jellyfin::Item> out;
    for (const std::string& id : order) {
        for (auto it = libraries.begin(); it != libraries.end(); ++it) {
            if (it->id == id) {
                out.push_back(std::move(*it));
                libraries.erase(it);
                break;
            }
        }
    }
    for (jellyfin::Item& library : libraries) {
        out.push_back(std::move(library));
    }
    return out;
}

}  // namespace playfin::app
