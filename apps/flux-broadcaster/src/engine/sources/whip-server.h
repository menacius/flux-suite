#pragma once

/* A WHIP server (RFC 9725): WebRTC publishers (OBS, a browser, a phone's
 * camera app) send an SDP offer by HTTP POST to
 *   http://<this computer>:<port>/whip/<name>
 * with "Authorization: Bearer <token>", and then H.264 or HEVC and Opus by
 * RTP over DTLS and ICE (libdatachannel). One server per port is shared by
 * the sources on it, each with its own name; a new publisher takes the place
 * of the one before. The answer has every candidate in it (no trickle ICE),
 * and no outside server is asked for an address: it is for the local
 * network, or for a machine whose address is reachable.
 *
 * No FFmpeg here: libdatachannel's headers come from obs-deps, whose include
 * folder has another FFmpeg's. */

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

struct WhipPacket {
    enum class Kind { H264, Hevc, Opus };
    Kind kind = Kind::H264;
    std::vector<std::uint8_t> data; /* a whole picture (Annex B), or an Opus packet */
    std::uint32_t rtpTime = 0;      /* 90 kHz video, 48 kHz sound */
    double arrival = 0;             /* media clock seconds */
    /* The sender's clock for rtpTime, seconds, from its RTCP reports: the
     * same for picture and sound. Negative until the first report. */
    double senderTime = -1;
};

/* What a source gives the server. The callbacks come from the server's and
 * libdatachannel's threads, and never after remove(). */
struct WhipEndpoint {
    std::string token; /* empty: anyone may publish */
    std::function<void()> connected;
    std::function<void(WhipPacket)> packet;
    std::function<void()> disconnected;
};

class WhipServer {
public:
    /* The server on a port, opened with its first source and closed with the
     * last. Null, with the reason, when the port cannot be opened. */
    static std::shared_ptr<WhipServer> onPort(std::uint16_t port, std::string &error);
    virtual ~WhipServer() = default;

    /* False when another source has the name. */
    virtual bool add(const std::string &name, WhipEndpoint endpoint) = 0;
    virtual void remove(const std::string &name) = 0;
    /* Asks the publisher for a key frame (after a loss). */
    virtual void requestKeyframe(const std::string &name) = 0;
};

/* This computer's IPv4 addresses on its networks, for showing the URL. */
std::vector<std::string> local_addresses();

} // namespace flux::broadcaster::engine
