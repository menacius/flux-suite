#pragma once

/* Encoding profiles: named sets of an output's picture size, video encoder
 * and audio bitrate. The built-in ones follow what the platforms ask for;
 * the user's own are kept by the interface (ui/encoding-profile-store.h).
 * A profile is copied into an output when chosen. It sets no frame rate:
 * that is the canvas's, and the bitrate follows it (profile_bitrate).
 *
 * Plain C++: the rules of matching and of suggesting a profile for a measured
 * upload speed are tested without the interface. */

#include <string>
#include <vector>

namespace flux::broadcaster::media {

struct EncodingProfile {
    std::string id;
    std::string name;
    std::string platform;     /* "" (any), youtube, twitch, facebook, kick */
    bool recording = false;   /* for recordings and replay buffers, else streams */
    int width = 0, height = 0; /* 0: the source's own size */
    std::string codec = "h264";
    std::string color = "sdr";
    std::string rateControl = "cbr";
    int bitrate = 6000;  /* kbps, cbr and vbr, up to 30 frames a second */
    int highBitrate = 0; /* kbps at 50 or 60 and more; 0: the same */
    int cq = 20;        /* cqp */
    int preset = 5;
    double keyframeSeconds = 2.0;
    int audioBitrate = 160;
};

/* The encoder settings an output has now. */
struct EncodingSettings {
    int width = 0, height = 0;
    std::string codec, color, rateControl;
    int bitrate = 0, cq = 0, preset = 0;
    double keyframeSeconds = 0;
    int audioBitrate = 0;
};

const std::vector<EncodingProfile> &builtin_encoding_profiles();

/* The size a profile gives an output whose source is sourceW x sourceH: a
 * landscape size is turned for a portrait source. */
void profile_size(const EncodingProfile &profile, int sourceW, int sourceH, int &width, int &height);

/* The bitrate the profile gives at the canvas's frame rate. */
int profile_bitrate(const EncodingProfile &profile, int fps);

bool profile_matches(const EncodingProfile &profile, const EncodingSettings &settings, int sourceW, int sourceH,
                     int fps);

/* The platform a stream server belongs to, "" when not one of those known. */
std::string platform_of_server(const std::string &url);

/* The share of the measured upload a broadcast may use. The rest is for the
 * connection's dips, the protocol's overhead and everything else online. */
inline constexpr double kUploadShare = 0.7;

struct ProfileRequest {
    double uploadKbps = 0;
    int canvasWidth = 1920, canvasHeight = 1080, fps = 60;
    /* One entry for every stream that sends at once ("" for an unknown
     * platform): each uploads its own copy. Empty: one unknown stream. */
    std::vector<std::string> platforms;
};

struct ProfileSuggestion {
    int index = -1;     /* into the profiles given */
    int needsFps = 0;   /* fits only with the canvas at this rate; 0: as it is */
};

/* The bandwidth one stream may use, video and audio together. */
double upload_budget_kbps(const ProfileRequest &request);

/* Up to `count` stream profiles that fit, the best picture first, each a
 * different size. Empty when not even the smallest fits. */
std::vector<ProfileSuggestion> suggest_encoding_profiles(const std::vector<EncodingProfile> &profiles,
                                                          const ProfileRequest &request, int count = 3);

} // namespace flux::broadcaster::media
