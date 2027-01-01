#include "NetworkReceiver.h"
#include <cstring>
#pragma comment(lib, "ws2_32.lib")

namespace pinkcam {

NetworkReceiver::NetworkReceiver(uint16_t controlPort, uint16_t videoPort, uint16_t maskPort)
    : controlPort_(controlPort), videoPort_(videoPort), maskPort_(maskPort) {}

NetworkReceiver::~NetworkReceiver() { Stop(); }

static SOCKET MakeUdpSocket(uint16_t port) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    return s;
}

void NetworkReceiver::Start(OnVideoFrame onVideo, OnMaskFrame onMask, OnControl onControl) {
    onVideo_ = std::move(onVideo);
    onMask_ = std::move(onMask);
    onControl_ = std::move(onControl);
    running_ = true;

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    videoSock_ = MakeUdpSocket(videoPort_);
    maskSock_ = MakeUdpSocket(maskPort_);

    controlListenSock_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(controlPort_);
    bind(controlListenSock_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    listen(controlListenSock_, 1);

    controlThread_ = std::thread([this] { ControlLoop(); });
    videoThread_ = std::thread([this] { VideoLoop(); });
    maskThread_ = std::thread([this] { MaskLoop(); });
}

void NetworkReceiver::Stop() {
    running_ = false;
    if (controlListenSock_ != INVALID_SOCKET) closesocket(controlListenSock_);
    if (controlClientSock_ != INVALID_SOCKET) closesocket(controlClientSock_);
    if (videoSock_ != INVALID_SOCKET) closesocket(videoSock_);
    if (maskSock_ != INVALID_SOCKET) closesocket(maskSock_);
    if (controlThread_.joinable()) controlThread_.join();
    if (videoThread_.joinable()) videoThread_.join();
    if (maskThread_.joinable()) maskThread_.join();
    WSACleanup();
}

void NetworkReceiver::ControlLoop() {
    sockaddr_in clientAddr{};
    int len = sizeof(clientAddr);
    controlClientSock_ = accept(controlListenSock_, reinterpret_cast<sockaddr*>(&clientAddr), &len);
    if (controlClientSock_ == INVALID_SOCKET) return;

    while (running_) {
        uint32_t bodyLen = 0;
        int n = recv(controlClientSock_, reinterpret_cast<char*>(&bodyLen), sizeof(bodyLen), MSG_WAITALL);
        if (n <= 0) break;
        std::vector<char> body(bodyLen);
        n = recv(controlClientSock_, body.data(), static_cast<int>(bodyLen), MSG_WAITALL);
        if (n <= 0) break;
        auto state = ParseControlJson(std::string(body.begin(), body.end()));
        if (onControl_) onControl_(state);
    }
}

void NetworkReceiver::VideoLoop() { ReassembleAndDispatch(videoSock_, false); }
void NetworkReceiver::MaskLoop() { ReassembleAndDispatch(maskSock_, true); }

void NetworkReceiver::ReassembleAndDispatch(SOCKET sock, bool isMask) {
    std::vector<uint8_t> buf(2048);
    auto& pending = isMask ? pendingMask_ : pendingVideo_;

    while (running_) {
        sockaddr_in from{};
        int fromLen = sizeof(from);
        int n = recvfrom(sock, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()), 0,
                          reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= static_cast<int>(sizeof(PacketHeader))) continue;

        PacketHeader hdr;
        memcpy(&hdr, buf.data(), sizeof(hdr));
        auto& frame = pending[hdr.frameId];
        if (frame.fragments.empty()) frame.fragments.resize(hdr.fragCount);
        frame.fragments[hdr.fragIndex].assign(buf.begin() + sizeof(hdr), buf.begin() + n);
        frame.received++;
        frame.keyframe = hdr.keyframe != 0;

        if (frame.received == hdr.fragCount) {
            std::vector<uint8_t> full;
            for (auto& f : frame.fragments) full.insert(full.end(), f.begin(), f.end());
            if (isMask) { if (onMask_) onMask_(full); }
            else { if (onVideo_) onVideo_(full, frame.keyframe); }
            pending.erase(hdr.frameId);
        }

        // Чистим зависшие незавершённые кадры старше текущего — см. docs/PROTOCOL.md
        for (auto it = pending.begin(); it != pending.end();) {
            if (it->first + 30 < hdr.frameId) it = pending.erase(it); else ++it;
        }
    }
}

void NetworkReceiver::RequestKeyframe() {
    // Отправляется как control-пакет {"requestKeyframe": true} следующим
    // вызовом sendControl на стороне Android при обнаружении обрыва seq —
    // здесь оставлена точка расширения для явного запроса с ПК через тот же
    // TCP-сокет controlClientSock_.
}

} // namespace pinkcam
