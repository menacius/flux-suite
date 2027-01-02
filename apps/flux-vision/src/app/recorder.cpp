#include "recorder.h"

#include <QFile>

#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace flux::vision {

using Microsoft::WRL::ComPtr;

bool Recorder::start(const QString &device, const QString &file)
{
    if (running())
        return false;
    m_stop = false;
    m_failed = false;
    m_level = 0;
    m_late = 0;
    m_seconds = 0;
    m_thread = std::thread([this, device, file] { run(device, file); });
    return true;
}

double Recorder::stop()
{
    if (!running())
        return 0;
    m_stop = true;
    m_thread.join();
    m_level = 0;
    return m_seconds;
}

void Recorder::run(QString id, QString path)
{
    SetThreadDescription(GetCurrentThread(), L"Flux Vision microphone");
    const auto began = std::chrono::steady_clock::now();
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    const auto record = [&]() -> bool {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))))
            return false;
        if (id.isEmpty() || FAILED(devices->GetDevice(reinterpret_cast<const wchar_t *>(id.utf16()), &device)))
            if (FAILED(devices->GetDefaultAudioEndpoint(eCapture, eConsole, &device)))
                return false;
        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client)))
            return false;
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 48000, 48000 * 4, 4, 16, 0};
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                      AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 2000000, 0,
                                      &format, nullptr)) ||
            FAILED(client->GetService(IID_PPV_ARGS(&capture))))
            return false;
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        const auto header = [&](quint32 bytes) {
            const auto four = [&](quint32 v) { file.write(reinterpret_cast<const char *>(&v), 4); };
            file.write("RIFF");
            four(36 + bytes);
            file.write("WAVEfmt ");
            four(16);
            file.write(reinterpret_cast<const char *>(&format), 16);
            file.write("data");
            four(bytes);
        };
        header(0);
        if (FAILED(client->Start()))
            return false;
        qint64 frames = 0;
        std::vector<char> silence;
        bool good = true;
        while (good) {
            const bool last = m_stop;
            UINT32 waiting = 0;
            while (good && SUCCEEDED(capture->GetNextPacketSize(&waiting)) && waiting > 0) {
                BYTE *data = nullptr;
                UINT32 count = 0;
                DWORD flags = 0;
                if (FAILED(capture->GetBuffer(&data, &count, &flags, nullptr, nullptr))) {
                    good = false;
                    break;
                }
                if (!frames)
                    m_late = std::max(0.0, std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() - count / 48000.0);
                const qint64 bytes = qint64(count) * 4;
                int highest = 0;
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    silence.assign(std::size_t(bytes), 0);
                    good = file.write(silence.data(), bytes) == bytes;
                } else {
                    good = file.write(reinterpret_cast<const char *>(data), bytes) == bytes;
                    for (UINT32 i = 0; i < count * 2; ++i)
                        highest = std::max(highest, std::abs(int(reinterpret_cast<const qint16 *>(data)[i])));
                }
                m_level = std::max(highest / 32768.0f, m_level * 0.85f);
                frames += count;
                capture->ReleaseBuffer(count);
            }
            if (last)
                break;
            Sleep(8);
        }
        client->Stop();
        file.seek(0);
        header(quint32(std::min<qint64>(frames * 4, 0xffffff00)));
        m_seconds = double(frames) / 48000;
        return frames > 0;
    };
    m_failed = !record();
    if (com)
        CoUninitialize();
}

} // namespace flux::vision
