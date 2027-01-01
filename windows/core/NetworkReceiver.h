#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include <winsock2.h>
#include "ControlState.h"

namespace pinkcam {

#pragma pack(push, 1)
struct PacketHeader {
    uint32_t frameId;
    uint16_t fragIndex;
    uint16_t fragCount;
    uint32_t payloadLen;
    uint8_t codec;     // 0 = H264, 1 = mask RLE
    uint8_t keyframe;
};
#pragma pack(pop)
static_assert(sizeof(PacketHeader) == 14, "PacketHeader должен совпадать с docs/PROTOCOL.md");

using OnVideoFrame = std::function<void(const std::vector<uint8_t>& nalData, bool keyframe)>;
using OnMaskFrame = std::function<void(const std::vector<uint8_t>& rleData)>;
using OnControl = std::function<void(const ControlState& state)>;

/**
 * Слушает TCP control-канал и два UDP-потока (видео + маска), собирает
 * фрагменты в кадры по frameId, см. docs/PROTOCOL.md. Один экземпляр на
 * одно подключение телефона; переподключение создаёт новый экземпляр.
 */
class NetworkReceiver {
public:
    NetworkReceiver(uint16_t controlPort, uint16_t videoPort, uint16_t maskPort);
    ~NetworkReceiver();

    void Start(OnVideoFrame onVideo, OnMaskFrame onMask, OnControl onControl);
    void Stop();
    void RequestKeyframe();

private:
    void ControlLoop();
    void ServeControlClient(SOCKET client);
    void VideoLoop();
    void MaskLoop();
    void ReassembleAndDispatch(SOCKET sock, bool isMask);

    uint16_t controlPort_, videoPort_, maskPort_;
    SOCKET controlListenSock_ = INVALID_SOCKET;
    std::atomic<SOCKET> controlClientSock_ = INVALID_SOCKET;
    SOCKET videoSock_ = INVALID_SOCKET;
    SOCKET maskSock_ = INVALID_SOCKET;
    std::thread controlThread_, videoThread_, maskThread_;
    std::atomic<bool> running_{false};
    uint64_t lastSeq_ = 0; // последний применённый seq, только из controlThread_

    struct PendingFrame {
        std::vector<std::vector<uint8_t>> fragments;
        int received = 0;
        bool keyframe = false;
    };
    std::map<uint32_t, PendingFrame> pendingVideo_;
    std::map<uint32_t, PendingFrame> pendingMask_;

    OnVideoFrame onVideo_;
    OnMaskFrame onMask_;
    OnControl onControl_;
};

} // namespace pinkcam
