#pragma once

#include <nlohmann/json.hpp>

namespace jellyfin {

const std::string_view apiUserViews = "/Users/{}/Views";
const std::string_view apiUserLibrary = "/Users/{}/Items?{}";
const std::string_view apiUserList = "/Playlists/{}/Items?{}";
const std::string_view apiUserItem = "/Users/{}/Items/{}";
const std::string_view apiItemSpecial = "/Users/{}/Items/{}/SpecialFeatures";
const std::string_view apiUserResume = "/Users/{}/Items/Resume?{}";
const std::string_view apiUserLatest = "/Users/{}/Items/Latest?{}";
const std::string_view apiShowNextUp = "/Shows/NextUp?{}";
const std::string_view apiShowSeanon = "/Shows/{}/Seasons?{}";
const std::string_view apiShowEpisodes = "/Shows/{}/Episodes?{}";
const std::string_view apiSimilar = "/Items/{}/Similar?{}";
const std::string_view apiLiveChannels = "/LiveTv/Channels?{}";
const std::string_view apiProgramRecommend = "/LiveTv/Programs/Recommended?{}";
// Media segments (intro/credits/recap/...) published by a server side provider,
// e.g. the Intro Skipper plugin. Jellyfin 10.10+ only.
const std::string_view apiMediaSegments = "/MediaSegments/{}";
const std::string_view apiGenres = "/Genres?{}";
const std::string_view apiArtists = "/Artists?{}";
const std::string_view apiMovieRecommend = "/Movies/Recommendations?{}";
const std::string_view apiPlayedItems = "/Users/{}/PlayedItems/{}";
const std::string_view apiFavoriteItems = "/Users/{}/FavoriteItems/{}";
const std::string_view apiUserData = "/Users/{}/Items/{}/UserData";
#ifdef USE_WEBP
const std::string_view apiUserImage = "/Users/{}/Images/Primary?format=Webp&{}";
const std::string_view apiPrimaryImage = "/Items/{}/Images/Primary?format=Webp&{}";
const std::string_view apiThumbImage = "/Items/{}/Images/Thumb?format=Webp&{}";
const std::string_view apiLogoImage = "/Items/{}/Images/Logo?format=Webp&{}";
const std::string_view apiBackdropImage = "/Items/{}/Images/Backdrop/{}?format=Webp&{}";
#else
const std::string_view apiUserImage = "/Users/{}/Images/Primary?format=Png&{}";
const std::string_view apiPrimaryImage = "/Items/{}/Images/Primary?format=Png&{}";
const std::string_view apiThumbImage = "/Items/{}/Images/Thumb?format=Png&{}";
const std::string_view apiLogoImage = "/Items/{}/Images/Logo?format=Png&{}";
const std::string_view apiBackdropImage = "/Items/{}/Images/Backdrop/{}?format=Png&{}";
#endif

// danmu plugin
const std::string_view apiDanmuku = "/api/danmu/{}/raw";

const std::string_view apiDownload = "/Items/{}/Download?{}";
const std::string_view apiPlayback = "/Items/{}/PlaybackInfo";
const std::string_view apiStream = "/Videos/{}/stream?{}";
const std::string_view apiAudio = "/Audio/{}/stream?{}";
const std::string_view apiPlayStart = "/Sessions/Playing";
const std::string_view apiPlayStop = "/Sessions/Playing/Stopped";
const std::string_view apiPlaying = "/Sessions/Playing/Progress";

const std::string imageTypePrimary = "Primary";
const std::string imageTypeLogo = "Logo";
const std::string imageTypeThumb = "Thumb";
const std::string imageTypeBackdrop = "Backdrop";

const std::string mediaTypeFolder = "Folder";
const std::string mediaTypeSeries = "Series";
const std::string mediaTypeSeason = "Season";
const std::string mediaTypeEpisode = "Episode";
const std::string mediaTypeMovie = "Movie";
const std::string mediaTypeBoxSet = "BoxSet";
const std::string mediaTypeGenre = "Genre";
const std::string mediaTypeAudio = "Audio";
const std::string mediaTypeVideo = "Video";
const std::string mediaTypePhoto = "Photo";
const std::string mediaTypeBook = "Book";
const std::string mediaTypePhotoAlbum = "PhotoAlbum";
const std::string mediaTypeMusicAlbum = "MusicAlbum";
const std::string mediaTypeMusicVideo = "MusicVideo";
const std::string mediaTypeMusicArtist = "MusicArtist";
const std::string mediaTypePlaylist = "Playlist";
const std::string mediaTypeProgram = "Program";
const std::string mediaTypeTvChannel = "TvChannel";

// MediaSegmentType values, kept as strings on purpose: the names differ between
// Jellyfin versions (10.10 uses Outro, later releases Credits), and an unknown
// type reported by a newer server must not break playback.
const std::string segTypeIntro = "Intro";
const std::string segTypeCredits = "Credits";
// Jellyfin 10.10 named this "Outro", later releases renamed it to "Credits"
const std::string segTypeRecap = "Recap";
const std::string segTypePreview = "Preview";
const std::string segTypeCommercial = "Commercial";
const std::string segTypeOutro = "Outro";

const std::string streamTypeVideo = "Video";
const std::string streamTypeAudio = "Audio";
const std::string streamTypeSubtitle = "Subtitle";

const std::string methodDirectPlay = "Directplay";
const std::string methodDirectStream = "DirectStream";
const std::string methodTranscode = "Transcode";

// The position, in ticks, where playback stopped. 1 tick = 10000 ms
const uint64_t PLAYTICKS = 10000000;

struct UserDataResult {
    bool IsFavorite = false;
    int PlayCount = 0;
    int UnplayedItemCount = 0;
    int64_t PlaybackPositionTicks = 0;
    float PlayedPercentage = 0;
    bool Played = false;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    UserDataResult, IsFavorite, PlayCount, UnplayedItemCount, PlaybackPositionTicks, PlayedPercentage, Played);

struct MediaChapter {
    std::string Name;
    uint64_t StartPositionTicks = 0;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MediaChapter, Name, StartPositionTicks);

// A skippable part of a media item. EndTicks is 0 for segments that run to the end
// of the item (an outro), see MediaSegments / MediaSegmentDto in the Jellyfin API.
struct MediaSegment {
    std::string Id;
    std::string ItemId;
    std::string Type;
    uint64_t StartTicks = 0;
    uint64_t EndTicks = 0;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MediaSegment, Id, ItemId, Type, StartTicks, EndTicks);

struct Genres {
    std::string Id;
    std::string Name;
    std::map<std::string, std::string> ImageTags;
    int ChildCount;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Genres, Id, Name, ImageTags, ChildCount);

struct Item {
    std::string Id;
    std::string Name;
    std::string Type;
    std::map<std::string, std::string> ImageTags;
    long ProductionYear = 0;
    uint64_t RunTimeTicks = 0;
    UserDataResult UserData;
    std::vector<MediaChapter> Chapters;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    Item, Id, Name, Type, ImageTags, ProductionYear, RunTimeTicks, UserData, Chapters);

struct Collection : public Item {
    bool IsFolder;
    std::string CollectionType;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Collection, Id, Name, Type, ImageTags, IsFolder, CollectionType);

struct MediaPeople {
    std::string Id;
    std::string Name;
    std::string PrimaryImageTag;
    std::string Role;
    std::string Type;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MediaPeople, Id, Name, PrimaryImageTag, Role, Type);

struct Studio {
    std::string Id;
    std::string Name;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Studio, Id, Name);

struct Attachment {
    std::string Codec;
    std::string Name;
    long Index = 0;
    std::string DeliveryUrl;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Attachment, Codec, Name, Index, DeliveryUrl);

struct Stream {
    std::string Codec;
    std::string DisplayTitle;
    std::string Language;
    std::string Type;
    std::string HeightRange;
    std::string VideoRange;
    long Index = 0;
    long Height = 0;
    long Channels = 0;
    bool IsDefault = false;
    bool IsExternal = false;
    std::string DeliveryUrl;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Stream, Codec, DisplayTitle, Language, Type, HeightRange, VideoRange,
    Index, Height, Channels, IsDefault, IsExternal, DeliveryUrl);

struct Source {
    std::string Id;
    std::string Name;
    std::string Path;
    std::string Container;
    std::string LiveStreamId;
    int DefaultAudioStreamIndex;
    int DefaultSubtitleStreamIndex;
    bool SupportsDirectPlay;
    bool SupportsDirectStream;
    bool SupportsTranscoding;
    bool IsRemote;
    bool IsInfiniteStream;
    std::string ETag;
    std::string DirectStreamUrl;
    std::string TranscodingUrl;
    std::vector<Stream> MediaStreams;
    std::vector<Attachment> MediaAttachments;
    int64_t Bitrate;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Source, Id, Name, Path, Container, LiveStreamId,
    DefaultAudioStreamIndex, DefaultSubtitleStreamIndex, SupportsDirectPlay, SupportsDirectStream, SupportsTranscoding,
    IsRemote, IsInfiniteStream, ETag, DirectStreamUrl, TranscodingUrl, MediaStreams, MediaAttachments, Bitrate);

struct Detail : public Item {
    std::string OriginalTitle;
    std::string Overview;
    std::string OfficialRating;
    std::string PremiereDate;
    std::string EndDate;
    std::string Status;
    float CommunityRating = 0.0f;
    long RecursiveItemCount = 0;
    std::vector<std::string> BackdropImageTags;
    std::vector<std::string> Genres;
    std::vector<std::string> Taglines;
    std::vector<std::string> Tags;
    std::vector<MediaPeople> People;
    std::vector<Source> MediaSources;
    std::vector<Studio> Studios;
    std::map<std::string, std::string> ProviderIds;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Detail, Id, Name, Type, ImageTags, ProductionYear, OriginalTitle,
    Overview, OfficialRating, PremiereDate, EndDate, Status, CommunityRating, RecursiveItemCount, BackdropImageTags,
    Genres, Taglines, Tags, People, MediaSources, Studios, ProviderIds, UserData);

struct Season : public Item {
    long IndexNumber = 0;
    nlohmann::json SeriesId;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Season, Id, Name, Type, ImageTags, SeriesId, IndexNumber);

struct PeopleItem {
    std::string Id;
    std::string Name;
    std::string Overview;
    std::vector<std::string> ProductionLocations;
    std::map<std::string, std::string> ImageTags;
    int MovieCount;
    int SeriesCount;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PeopleItem, Id, Name, Overview, ProductionLocations, ImageTags)

struct PlaybackResult {
    std::vector<Source> MediaSources;
    std::string PlaySessionId;
    std::string ErrorCode;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PlaybackResult, MediaSources, PlaySessionId, ErrorCode);

struct Episode : public Season {
    int ParentIndexNumber = 0;
    std::string Overview;
    std::string ParentThumbImageTag;
    std::string ParentThumbItemId;
    std::string SeriesName;
    std::string SeriesPrimaryImageTag;
    std::string ParentBackdropItemId;
    std::vector<std::string> ParentBackdropImageTags;
    std::vector<Source> MediaSources;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Episode, Id, Name, Type, ImageTags, ProductionYear, UserData, Chapters,
    RunTimeTicks, IndexNumber, ParentIndexNumber, Overview, ParentThumbImageTag, ParentThumbItemId, SeriesId,
    SeriesName, SeriesPrimaryImageTag, ParentBackdropItemId, ParentBackdropImageTags, MediaSources);

struct Recommend {
    std::string BaselineItemName;
    std::string CategoryId;
    std::string RecommendationType;
    std::vector<Episode> Items;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Recommend, BaselineItemName, CategoryId, RecommendationType, Items);

using Recommends = std::vector<Recommend>;

struct Album : public Item {
    std::string AlbumArtist;
    long RecursiveItemCount = 0;
    std::vector<std::string> Genres;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    Album, Id, Name, Type, ImageTags, ProductionYear, AlbumArtist, RunTimeTicks, RecursiveItemCount, Genres);

struct Track : public Item {
    long IndexNumber = 0;
    long ParentIndexNumber = 0;
    float CommunityRating = 0.0f;
    std::string Album;
    std::string AlbumId;
    std::string AlbumPrimaryImageTag;
    std::vector<std::string> Artists;
    std::string SeriesName;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Track, Id, Name, Type, IndexNumber, ParentIndexNumber, RunTimeTicks,
    ProductionYear, Chapters, CommunityRating, SeriesName, Album, AlbumId, AlbumPrimaryImageTag, Artists, UserData);

struct Program {
    std::string Name;
    uint64_t RunTimeTicks = 0;
    std::string StartDate;
    std::string EndDate;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Program, Name, RunTimeTicks, StartDate, EndDate);

struct ProgramInfo : public Program {
    std::string ChannelId;
    std::string ChannelName;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ProgramInfo, Name, ChannelId, ChannelName, RunTimeTicks, StartDate, EndDate);

struct Channel : public Item {
    std::string ChannelType;
    Program CurrentProgram;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Channel, Id, Name, Type, ImageTags, ChannelType, CurrentProgram);

struct Session {
    std::string Id;
    std::string UserId;
    std::string UserName;
    std::string Client;
    std::string LastActivityDate;
    std::string DeviceName;
    std::string DeviceId;
    std::string ApplicationVersion;
    std::string RemoteEndPoint;
    std::string UserPrimaryImageTag;
    Episode NowPlayingItem;
    bool IsActive;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Session, Id, UserId, UserName, Client, LastActivityDate, DeviceName,
    DeviceId, ApplicationVersion, RemoteEndPoint, UserPrimaryImageTag, NowPlayingItem, IsActive);

}  // namespace jellyfin
