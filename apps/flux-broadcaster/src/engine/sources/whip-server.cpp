/* Before windows.h, which would bring the old winsock.h. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "whip-server.h"

#include "../media/media-clock.h"

#include <rtc/rtc.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <random>
#include <thread>

namespace flux::broadcaster::engine {

namespace {

constexpr std::size_t kMaxRequest = 256 * 1024;
constexpr auto kGatheringLimit = std::chrono::seconds(3);

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

std::string trim(const std::string &text)
{
    const auto from = text.find_first_not_of(" \t\r\n");
    return from == std::string::npos ? std::string() : text.substr(from, text.find_last_not_of(" \t\r\n") - from + 1);
}

/* Takes as long whatever the difference, so that timing tells nothing. */
bool same_secret(const std::string &a, const std::string &b)
{
    unsigned difference = unsigned(a.size() ^ b.size());
    for (std::size_t i = 0; i < a.size(); ++i)
        difference |= unsigned(static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b.empty() ? 0 : b[i % b.size()]));
    return difference == 0;
}

std::string random_id()
{
    std::random_device random;
    char text[33];
    std::snprintf(text, sizeof text, "%08x%08x%08x%08x", random(), random(), random(), random());
    return text;
}

/* Counts RTP packets that did not arrive: the picture is damaged until the
 * next key frame, so one is asked for. */
class LossWatch final : public rtc::MediaHandler {
public:
    explicit LossWatch(std::function<void()> lost) : m_lost(std::move(lost)) {}
    void incoming(rtc::message_vector &messages, const rtc::message_callback &) override
    {
        for (const auto &message : messages) {
            if (message->type == rtc::Message::Control || message->size() < 12)
                continue;
            const auto *bytes = reinterpret_cast<const std::uint8_t *>(message->data());
            if ((bytes[1] & 0x7f) >= 72 && (bytes[1] & 0x7f) <= 76) /* RTCP */
                continue;
            const auto sequence = std::uint16_t(bytes[2] << 8 | bytes[3]);
            const auto step = std::int16_t(std::uint16_t(sequence - m_last));
            if (m_any && step > 1)
                m_lost();
            if (!m_any || step > 0)
                m_last = sequence;
            m_any = true;
        }
    }

private:
    std::function<void()> m_lost;
    std::uint16_t m_last = 0;
    bool m_any = false;
};

/* The endpoint's callbacks, and a door that closes on them. */
struct Door {
    std::mutex mutex;
    bool open = true;
    WhipEndpoint endpoint;

    template <typename Call> void pass(Call call)
    {
        std::lock_guard lock(mutex);
        if (open)
            call(endpoint);
    }
};

struct Session {
    std::string id;
    std::shared_ptr<rtc::PeerConnection> peer;
    std::shared_ptr<rtc::Track> video, audio;
    std::atomic<bool> connected{false};
    std::atomic<bool> over{false};
    std::atomic<double> keyframeAsked{0};

    void askKeyframe()
    {
        const double now = media::now_seconds();
        if (!video || now - keyframeAsked.load() < 0.5)
            return;
        keyframeAsked = now;
        try {
            video->requestKeyframe();
        } catch (const std::exception &) {
            /* not open yet */
        }
    }
};

double sender_time(const std::weak_ptr<rtc::RtcpReceivingSession> &reports, std::uint32_t rtpTime, double clock)
{
    const auto receiving = reports.lock();
    if (!receiving)
        return -1;
    const auto sync = receiving->getSyncTimestamps();
    if (sync.ntpTimestamp == 0)
        return -1;
    const double seconds = double(sync.ntpTimestamp >> 32) + double(sync.ntpTimestamp & 0xffffffffu) / 4294967296.0;
    return seconds + double(std::int32_t(rtpTime - std::uint32_t(sync.rtpTimestamp))) / clock;
}

class Server final : public WhipServer {
public:
    Server(SOCKET listener, std::uint16_t port) : m_listener(listener), m_port(port)
    {
        m_thread = std::thread([this] { run(); });
    }
    ~Server() override
    {
        m_stopping = true;
        closesocket(m_listener);
        if (m_thread.joinable())
            m_thread.join();
    }

    bool add(const std::string &name, WhipEndpoint endpoint) override
    {
        std::lock_guard lock(m_mutex);
        if (m_sources.count(name))
            return false;
        auto &source = m_sources[name];
        source.door = std::make_shared<Door>();
        source.door->endpoint = std::move(endpoint);
        return true;
    }

    void remove(const std::string &name) override
    {
        Source source;
        {
            std::lock_guard lock(m_mutex);
            const auto found = m_sources.find(name);
            if (found == m_sources.end())
                return;
            source = std::move(found->second);
            m_sources.erase(found);
        }
        {
            std::lock_guard lock(source.door->mutex);
            source.door->open = false;
        }
        end(source.session);
    }

    void requestKeyframe(const std::string &name) override
    {
        std::shared_ptr<Session> session;
        {
            std::lock_guard lock(m_mutex);
            if (const auto found = m_sources.find(name); found != m_sources.end())
                session = found->second.session;
        }
        if (session)
            session->askKeyframe();
    }

private:
    struct Source {
        std::shared_ptr<Door> door;
        std::shared_ptr<Session> session;
    };
    struct Request {
        std::string method, path, body;
        std::map<std::string, std::string> headers;
    };

    static void end(const std::shared_ptr<Session> &session)
    {
        if (!session || !session->peer)
            return;
        session->peer->resetCallbacks();
        session->peer->close();
    }

    void run()
    {
        SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster WHIP server");
        while (!m_stopping) {
            fd_set set;
            FD_ZERO(&set);
            FD_SET(m_listener, &set);
            timeval wait{0, 250'000};
            const int ready = select(0, &set, nullptr, nullptr, &wait);
            if (m_stopping)
                break;
            reap();
            if (ready == SOCKET_ERROR) {
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }
            if (ready == 0)
                continue;
            const SOCKET client = accept(m_listener, nullptr, nullptr);
            if (client == INVALID_SOCKET)
                continue;
            serve(client);
            shutdown(client, SD_BOTH);
            closesocket(client);
        }
    }

    /* Publishers that went away. */
    void reap()
    {
        std::vector<Source> gone;
        {
            std::lock_guard lock(m_mutex);
            for (auto &[name, source] : m_sources)
                if (source.session && source.session->over) {
                    gone.push_back(source);
                    source.session.reset();
                }
        }
        for (const Source &source : gone) {
            end(source.session);
            source.door->pass([](WhipEndpoint &e) { e.disconnected(); });
        }
    }

    static bool receive(SOCKET client, Request &request)
    {
        /* Requests come one after another: a slow one must not hold the rest. */
        const DWORD timeout = 2000;
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout), sizeof timeout);
        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&timeout), sizeof timeout);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        std::string data;
        std::size_t headerEnd = std::string::npos, length = 0;
        char buffer[8192];
        while (data.size() < kMaxRequest && std::chrono::steady_clock::now() < deadline) {
            if (headerEnd != std::string::npos && data.size() >= headerEnd + 4 + length)
                break;
            const int got = recv(client, buffer, sizeof buffer, 0);
            if (got <= 0)
                return false;
            data.append(buffer, std::size_t(got));
            if (headerEnd != std::string::npos || (headerEnd = data.find("\r\n\r\n")) == std::string::npos)
                continue;
            std::size_t at = data.find("\r\n");
            const std::string first = data.substr(0, at);
            const std::size_t space = first.find(' '), second = first.find(' ', space + 1);
            if (space == std::string::npos || second == std::string::npos)
                return false;
            request.method = first.substr(0, space);
            request.path = first.substr(space + 1, second - space - 1);
            while (at < headerEnd) {
                const std::size_t next = data.find("\r\n", at + 2);
                const std::string line = data.substr(at + 2, next - at - 2);
                if (const std::size_t colon = line.find(':'); colon != std::string::npos)
                    request.headers[lower(line.substr(0, colon))] = trim(line.substr(colon + 1));
                at = next;
            }
            length = std::size_t(std::strtoull(request.headers["content-length"].c_str(), nullptr, 10));
            if (length > kMaxRequest)
                return false;
            if (lower(request.headers["expect"]) == "100-continue")
                send(client, "HTTP/1.1 100 Continue\r\n\r\n", 25, 0);
        }
        if (headerEnd == std::string::npos || data.size() < headerEnd + 4 + length)
            return false;
        request.body = data.substr(headerEnd + 4, length);
        return true;
    }

    static void reply(SOCKET client, const char *status, const std::string &headers = {}, const std::string &body = {})
    {
        const std::string text = std::string("HTTP/1.1 ") + status +
                                 "\r\nAccess-Control-Allow-Origin: *\r\nAccess-Control-Expose-Headers: Location\r\n"
                                 "Connection: close\r\n" +
                                 headers + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
        std::size_t sent = 0;
        while (sent < text.size()) {
            const int n = send(client, text.data() + sent, int(text.size() - sent), 0);
            if (n <= 0)
                return;
            sent += std::size_t(n);
        }
    }

    void serve(SOCKET client)
    {
        Request request;
        if (!receive(client, request))
            return reply(client, "400 Bad Request");
        if (const std::size_t query = request.path.find('?'); query != std::string::npos)
            request.path.resize(query);
        if (request.method == "OPTIONS")
            return reply(client, "204 No Content",
                         "Access-Control-Allow-Methods: POST, DELETE, OPTIONS\r\n"
                         "Access-Control-Allow-Headers: Authorization, Content-Type\r\nAccept-Post: application/sdp\r\n");
        if (!request.path.starts_with("/whip/"))
            return reply(client, "404 Not Found");
        std::string name = request.path.substr(6), sessionId;
        if (const std::size_t slash = name.find('/'); slash != std::string::npos) {
            sessionId = name.substr(slash + 1);
            name.resize(slash);
        }
        std::shared_ptr<Door> door;
        {
            std::lock_guard lock(m_mutex);
            if (const auto found = m_sources.find(name); found != m_sources.end())
                door = found->second.door;
        }
        if (!door)
            return reply(client, "404 Not Found");
        if (!door->endpoint.token.empty()) {
            const std::string authorization = request.headers["authorization"];
            const std::string given = lower(authorization.substr(0, 7)) == "bearer " ? trim(authorization.substr(7)) : "";
            if (!same_secret(given, door->endpoint.token))
                return reply(client, "401 Unauthorized", "WWW-Authenticate: Bearer\r\n");
        }

        if (request.method == "DELETE") {
            std::lock_guard lock(m_mutex);
            const auto found = m_sources.find(name);
            if (found == m_sources.end() || !found->second.session || found->second.session->id != sessionId)
                return reply(client, "404 Not Found");
            found->second.session->over = true; /* reap() closes it */
            return reply(client, "200 OK");
        }
        if (request.method != "POST" || !sessionId.empty())
            return reply(client, "405 Method Not Allowed", "Allow: POST, DELETE, OPTIONS\r\n");
        if (!lower(request.headers["content-type"]).starts_with("application/sdp"))
            return reply(client, "415 Unsupported Media Type");

        std::string answer;
        std::shared_ptr<Session> session;
        try {
            session = publish(request.body, door, answer);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "[whip] offer refused: %s\n", e.what());
            return reply(client, "400 Bad Request", "Content-Type: text/plain\r\n", e.what());
        }
        std::shared_ptr<Session> before;
        bool kept = false;
        {
            std::lock_guard lock(m_mutex);
            const auto found = m_sources.find(name);
            if (found != m_sources.end() && found->second.door == door) {
                before = std::exchange(found->second.session, session);
                kept = true;
            }
        }
        end(before);
        if (!kept) {
            end(session);
            return reply(client, "404 Not Found");
        }
        reply(client, "201 Created",
              "Content-Type: application/sdp\r\nLocation: /whip/" + name + "/" + session->id + "\r\n", answer);
    }

    /* Keeps one codec of a media line. Returns its name, empty if none fits. */
    static std::string keep_codec(rtc::Description::Media &media, bool video)
    {
        int best = -1, bestRank = 0;
        std::string bestFormat;
        for (const int type : media.payloadTypes()) {
            const auto *map = media.rtpMap(type);
            if (!map)
                continue;
            const std::string format = lower(map->format);
            int rank = 0;
            if (!video) {
                rank = format == "opus" ? 1 : 0;
            } else if (format == "h264") {
                /* Fragmented pictures (packetization mode 1), and of those the
                 * best profile. */
                rank = 2;
                for (const std::string &fmtp : map->fmtps) {
                    const std::string f = lower(fmtp);
                    if (f.find("packetization-mode=1") != std::string::npos)
                        rank += 4;
                    if (f.find("profile-level-id=64") != std::string::npos)
                        rank += 1;
                }
            } else if (format == "h265") {
                rank = 1;
            }
            if (rank > bestRank) {
                best = type;
                bestRank = rank;
                bestFormat = format;
            }
        }
        if (best < 0)
            return {};
        for (const int type : media.payloadTypes())
            if (type != best)
                media.removeRtpMap(type);
        return bestFormat;
    }

    static std::shared_ptr<Session> publish(const std::string &sdp, const std::shared_ptr<Door> &door, std::string &answer)
    {
        rtc::Description offer(sdp, rtc::Description::Type::Offer);
        rtc::Configuration configuration;
        configuration.disableAutoNegotiation = true;
        auto session = std::make_shared<Session>();
        session->id = random_id();
        session->peer = std::make_shared<rtc::PeerConnection>(configuration);
        const std::weak_ptr<Session> weak = session;

        for (int i = 0; i < offer.mediaCount(); ++i) {
            const auto entry = offer.media(i);
            const auto *offered = std::get_if<rtc::Description::Media *>(&entry);
            if (!offered)
                continue;
            const bool video = (*offered)->type() == "video";
            if ((!video && (*offered)->type() != "audio") || (video ? session->video : session->audio))
                continue;
            rtc::Description::Media media = (*offered)->reciprocate();
            const std::string codec = keep_codec(media, video);
            if (codec.empty())
                throw std::runtime_error(video ? "the offer has no H.264 or HEVC video" : "the offer has no Opus sound");
            media.setDirection(rtc::Description::Direction::RecvOnly);
            auto track = session->peer->addTrack(media);
            auto reports = std::make_shared<rtc::RtcpReceivingSession>();
            std::shared_ptr<rtc::MediaHandler> first;
            if (!video)
                first = std::make_shared<rtc::RtpDepacketizer>(48000); /* OpusRtpDepacketizer is not exported */
            else if (codec == "h265")
                first = std::make_shared<rtc::H265RtpDepacketizer>();
            else
                first = std::make_shared<rtc::H264RtpDepacketizer>();
            if (video)
                first->addToChain(std::make_shared<LossWatch>([weak] {
                    if (const auto s = weak.lock())
                        s->askKeyframe();
                }));
            first->addToChain(reports);
            track->setMediaHandler(first);
            const WhipPacket::Kind kind = !video             ? WhipPacket::Kind::Opus
                                          : codec == "h265" ? WhipPacket::Kind::Hevc
                                                            : WhipPacket::Kind::H264;
            track->onFrame([door, kind, reportsWeak = std::weak_ptr(reports)](rtc::binary data, rtc::FrameInfo info) {
                if (data.empty())
                    return;
                WhipPacket packet;
                packet.kind = kind;
                packet.arrival = media::now_seconds();
                packet.rtpTime = info.timestamp;
                packet.senderTime = sender_time(reportsWeak, info.timestamp, kind == WhipPacket::Kind::Opus ? 48000.0 : 90000.0);
                const auto *bytes = reinterpret_cast<const std::uint8_t *>(data.data());
                packet.data.assign(bytes, bytes + data.size());
                door->pass([&](WhipEndpoint &e) { e.packet(std::move(packet)); });
            });
            if (video) {
                track->onOpen([weak] {
                    if (const auto s = weak.lock())
                        s->askKeyframe();
                });
                session->video = track;
            } else {
                session->audio = track;
            }
        }
        if (!session->video && !session->audio)
            throw std::runtime_error("the offer has no video and no sound");

        session->peer->onStateChange([weak, door](rtc::PeerConnection::State state) {
            const auto s = weak.lock();
            if (!s)
                return;
            if (state == rtc::PeerConnection::State::Connected) {
                s->connected = true;
                door->pass([](WhipEndpoint &e) { e.connected(); });
            } else if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Closed) {
                s->over = true;
            }
        });
        session->peer->setRemoteDescription(offer);
        session->peer->setLocalDescription(rtc::Description::Type::Answer);
        const auto deadline = std::chrono::steady_clock::now() + kGatheringLimit;
        while (session->peer->gatheringState() != rtc::PeerConnection::GatheringState::Complete &&
               std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const auto local = session->peer->localDescription();
        if (!local)
            throw std::runtime_error("no answer could be made");
        answer = std::string(*local);
        return session;
    }

    SOCKET m_listener;
    std::uint16_t m_port;
    std::atomic<bool> m_stopping{false};
    std::thread m_thread;
    std::mutex m_mutex;
    std::map<std::string, Source> m_sources;
};

} // namespace

std::shared_ptr<WhipServer> WhipServer::onPort(std::uint16_t port, std::string &error)
{
    static std::mutex mutex;
    static std::map<std::uint16_t, std::weak_ptr<WhipServer>> servers;
    std::lock_guard lock(mutex);
    if (auto running = servers[port].lock())
        return running;
    static const bool started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    if (!started) {
        error = "Windows sockets are not available";
        return nullptr;
    }
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const BOOL exclusive = TRUE;
    setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&exclusive), sizeof exclusive);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port);
    if (bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof address) != 0 || listen(listener, 8) != 0) {
        error = "Port " + std::to_string(port) + " is not free (" + std::to_string(WSAGetLastError()) + ")";
        closesocket(listener);
        return nullptr;
    }
    auto server = std::make_shared<Server>(listener, port);
    servers[port] = server;
    return server;
}

std::vector<std::string> local_addresses()
{
    std::vector<std::string> list;
    ULONG size = 32 * 1024;
    std::vector<std::uint8_t> buffer(size);
    auto *adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
    ULONG result = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, adapters, &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
        result = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, adapters, &size);
    }
    if (result != NO_ERROR)
        return list;
    for (const auto *adapter = adapters; adapter; adapter = adapter->Next) {
        /* Networks with a way out: not the virtual switches of other programs. */
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
            !adapter->FirstGatewayAddress)
            continue;
        for (const auto *unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next) {
            char text[INET_ADDRSTRLEN] = {};
            const auto *v4 = reinterpret_cast<const sockaddr_in *>(unicast->Address.lpSockaddr);
            if (inet_ntop(AF_INET, &v4->sin_addr, text, sizeof text))
                list.emplace_back(text);
        }
    }
    return list;
}

} // namespace flux::broadcaster::engine
