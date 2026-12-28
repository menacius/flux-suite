#include "encoding-profiles.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <tuple>

namespace flux::broadcaster::media {

namespace {

EncodingProfile stream(const char *id, const char *name, const char *platform, int width, int height,
                       int bitrate, int highBitrate, int audio = 160, const char *codec = "h264")
{
    EncodingProfile p;
    p.id = id;
    p.name = name;
    p.platform = platform;
    p.width = width;
    p.height = height;
    p.codec = codec;
    p.bitrate = bitrate;
    p.highBitrate = highBitrate;
    p.audioBitrate = audio;
    return p;
}

EncodingProfile record(const char *id, const char *name, const char *codec, int cq, int preset, int audio)
{
    EncodingProfile p;
    p.id = id;
    p.name = name;
    p.recording = true;
    p.codec = codec;
    p.rateControl = "cqp";
    p.cq = cq;
    p.preset = preset;
    p.audioBitrate = audio;
    return p;
}

/* How many streams of a platform may carry, video only. */
int platform_cap_kbps(const std::string &platform)
{
    if (platform == "twitch" || platform == "facebook")
        return 6000;
    if (platform == "kick")
        return 8000;
    return 1000000;
}

} // namespace

const std::vector<EncodingProfile> &builtin_encoding_profiles()
{
    /* YouTube: within the ranges of its "Choose live encoder settings" page.
     * Twitch, Kick and Facebook: the usual limits of their ingests. */
    static const std::vector<EncodingProfile> profiles = {
        stream("youtube-2160p-hevc", "YouTube 4K · HEVC", "youtube", 3840, 2160, 30000, 35000, 128, "hevc"),
        stream("youtube-1440p", "YouTube 1440p", "youtube", 2560, 1440, 15000, 24000, 128),
        stream("youtube-1080p", "YouTube 1080p", "youtube", 1920, 1080, 10000, 12000, 128),
        stream("youtube-720p", "YouTube 720p", "youtube", 1280, 720, 4000, 6000, 128),
        stream("twitch-1080p", "Twitch 1080p", "twitch", 1920, 1080, 4500, 6000),
        stream("twitch-720p", "Twitch 720p", "twitch", 1280, 720, 3000, 4500),
        stream("facebook-1080p", "Facebook 1080p", "facebook", 1920, 1080, 6000, 0, 128),
        stream("kick-1080p", "Kick 1080p", "kick", 1920, 1080, 6000, 8000),
        stream("vertical-1080p", "Vertical 1080×1920", "", 1080, 1920, 6000, 8000, 128),
        stream("1080p", "1080p", "", 1920, 1080, 4500, 6000),
        stream("720p", "720p", "", 1280, 720, 3000, 4500),
        stream("480p", "480p", "", 854, 480, 1500, 2000, 128),
        stream("360p", "360p", "", 640, 360, 800, 1200, 96),
        record("record-high", "Recording: high quality", "h264", 18, 5, 192),
        record("record-small", "Recording: smaller files (HEVC)", "hevc", 23, 5, 160),
        record("record-master", "Recording: near lossless", "hevc", 14, 6, 320),
        record("record-av1", "Recording: smallest files (AV1)", "av1", 28, 5, 160),
    };
    return profiles;
}

void profile_size(const EncodingProfile &profile, int sourceW, int sourceH, int &width, int &height)
{
    width = profile.width;
    height = profile.height;
    if (sourceH > sourceW && width > height)
        std::swap(width, height);
}

int profile_bitrate(const EncodingProfile &p, int fps)
{
    return fps > 45 && p.highBitrate > 0 ? p.highBitrate : p.bitrate;
}

bool profile_matches(const EncodingProfile &p, const EncodingSettings &s, int sourceW, int sourceH, int fps)
{
    int width = 0, height = 0;
    profile_size(p, sourceW, sourceH, width, height);
    if (width != s.width || height != s.height || p.codec != s.codec || p.color != s.color ||
        p.rateControl != s.rateControl || p.preset != s.preset || p.audioBitrate != s.audioBitrate ||
        std::fabs(p.keyframeSeconds - s.keyframeSeconds) > 0.01)
        return false;
    return p.rateControl == "cqp" ? p.cq == s.cq : profile_bitrate(p, fps) == s.bitrate;
}

std::string platform_of_server(const std::string &url)
{
    /* The host alone: a path or a key must not decide it. */
    const auto scheme = url.find("://");
    std::string host = scheme == std::string::npos ? url : url.substr(scheme + 3);
    host = host.substr(0, host.find_first_of("/?#"));
    if (const auto user = host.rfind('@'); user != std::string::npos)
        host = host.substr(user + 1);
    host = host.substr(0, host.find(':'));
    std::transform(host.begin(), host.end(), host.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    const auto in = [&host](const char *domain) {
        const std::string d = domain;
        return host == d || (host.size() > d.size() && host.compare(host.size() - d.size() - 1, std::string::npos, "." + d) == 0);
    };
    if (in("youtube.com"))
        return "youtube";
    if (in("twitch.tv") || in("live-video.net"))
        return "twitch";
    if (in("facebook.com") || in("fbcdn.net"))
        return "facebook";
    /* Kick's ingest is on Amazon IVS, under a name of its own. */
    if (in("kick.com") || host.find("fa723fc1b171") != std::string::npos)
        return "kick";
    return {};
}

double upload_budget_kbps(const ProfileRequest &request)
{
    const auto streams = std::max<std::size_t>(1, request.platforms.size());
    return std::max(0.0, request.uploadKbps) * kUploadShare / double(streams);
}

std::vector<ProfileSuggestion> suggest_encoding_profiles(const std::vector<EncodingProfile> &profiles,
                                                          const ProfileRequest &request, int count)
{
    const double budget = upload_budget_kbps(request);
    const bool portrait = request.canvasHeight > request.canvasWidth;
    const int canvasLong = std::max(request.canvasWidth, request.canvasHeight);
    const int canvasShort = std::min(request.canvasWidth, request.canvasHeight);
    const int rate = request.fps > 45 ? 60 : 30;

    int cap = 1000000;
    bool youtubeOnly = !request.platforms.empty();
    std::string platform = request.platforms.empty() ? std::string() : request.platforms.front();
    for (const std::string &p : request.platforms) {
        cap = std::min(cap, platform_cap_kbps(p));
        youtubeOnly = youtubeOnly && p == "youtube";
        if (p != platform)
            platform.clear();
    }

    struct Candidate {
        int index, pixels, shortSide, bitrate;
        bool own;
    };
    const auto collect = [&](int fps, bool anySize) {
        std::vector<Candidate> found;
        for (std::size_t i = 0; i < profiles.size(); ++i) {
            const EncodingProfile &p = profiles[i];
            if (p.recording || p.rateControl == "cqp" || p.color != "sdr")
                continue;
            /* HEVC and AV1 only where the platform surely takes them. */
            if (p.codec != "h264" && !youtubeOnly)
                continue;
            if (!p.platform.empty() && p.platform != platform)
                continue;
            if (p.height > p.width && !portrait)
                continue;
            const int bitrate = profile_bitrate(p, fps);
            if (bitrate > cap || bitrate + p.audioBitrate > budget)
                continue;
            const int longSide = p.width > 0 ? std::max(p.width, p.height) : canvasLong;
            const int shortSide = p.width > 0 ? std::min(p.width, p.height) : canvasShort;
            /* Nothing larger than the canvas draws. */
            if (!anySize && (longSide > canvasLong || shortSide > canvasShort))
                continue;
            found.push_back({int(i), longSide * shortSide, shortSide, bitrate, !p.platform.empty()});
        }
        return found;
    };

    std::vector<Candidate> found = collect(rate, false);
    int needsFps = 0;
    if (found.empty() && rate == 60) {
        found = collect(30, false);
        needsFps = 30;
    }
    if (found.empty()) { /* a canvas smaller than every profile */
        found = collect(rate, true);
        needsFps = 0;
    }
    std::stable_sort(found.begin(), found.end(), [](const Candidate &a, const Candidate &b) {
        return std::tie(a.pixels, a.own, a.bitrate) > std::tie(b.pixels, b.own, b.bitrate);
    });

    std::vector<ProfileSuggestion> result;
    std::set<int> sizes;
    for (const Candidate &c : found) {
        if (int(result.size()) >= count)
            break;
        if (sizes.insert(c.shortSide).second)
            result.push_back({c.index, needsFps});
    }
    return result;
}

} // namespace flux::broadcaster::media
