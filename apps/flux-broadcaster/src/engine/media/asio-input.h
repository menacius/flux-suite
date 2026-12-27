#pragma once

/* ASIO recording devices. An ASIO driver is a COM object in this process
 * that calls back with one buffer per channel; it can be open once, so one
 * AsioDevice (asio-input.cpp) is shared by the inputs that take channels
 * from it. The interface is declared here in our own words: Steinberg's SDK
 * is not used. */

#include "audio-input.h"

#include <memory>
#include <string>
#include <vector>

namespace flux::broadcaster::media {

/* Ids start with this, then the driver's class id. */
inline constexpr const char *kAsioPrefix = "asio:";

/* The installed ASIO drivers (64-bit), from the registry: none is opened. */
std::vector<AudioDevice> list_asio_devices();

class AsioDevice;

class AsioInput final : public AudioInput {
public:
    /* channels: "1-2" (a pair: left and right) or "3" (one channel, on both
     * sides). */
    AsioInput(const std::string &deviceId, const std::string &channels);
    ~AsioInput() override;
    std::string status() const override;

    int left() const { return m_left; }
    int right() const { return m_right; }
    /* The device's callback. */
    void deliver(const float *samples, std::uint32_t frames, double time) { push(samples, frames, time); }
    void silence() { reset(); }

private:
    int m_left = 0, m_right = 1; /* from 0 */
    std::shared_ptr<AsioDevice> m_device;
};

} // namespace flux::broadcaster::media
