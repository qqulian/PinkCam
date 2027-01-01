#include "NetworkReceiver.h"
#include <cstring>
#pragma comment(lib, "ws2_32.lib")

namespace pinkcam {

static constexpr uint32_t kMaxControlBody = 64 * 1024;

NetworkReceiver::NetworkReceiver(uint16_t controlPort, uint16_t videoPort, uint16_t maskPort)
    : controlPort_(controlPort), videoPort_(videoPort), maskPort_(maskPort) {}

NetworkReceiver::~NetworkReceiver() { Stop(); }

static SOCKET MakeUdpSocket(uint16_t port) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    // Keyframe приходит пачкой пакетов; стандартных 64 КБ на неё не хватает.
    int receiveBuffer = 4 * 1024 * 1024;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&receiveBuffer), sizeof(receiveBuffer));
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
    SOCKET client = controlClientSock_.exchange(INVALID_SOCKET);
    if (client != INVALID_SOCKET) closesocket(client);
    if (videoSock_ != INVALID_SOCKET) closesocket(videoSock_);
    if (maskSock_ != INVALID_SOCKET) closesocket(maskSock_);
    if (controlThread_.joinable()) controlThread_.join();
    if (videoThread_.joinable()) videoThread_.join();
    if (maskThread_.joinable()) maskThread_.join();
    WSACleanup();
}

static bool RecvExact(SOCKET s, void* dst, int size) {
    return recv(s, static_cast<char*>(dst), size, MSG_WAITALL) == size;
}

void NetworkReceiver::ControlLoop() {
    while (running_) {
        SOCKET client = accept(controlListenSock_, nullptr, nullptr);
        if (client == INVALID_SOCKET) return;
        controlClientSock_ = client;
        if (running_) ServeControlClient(client);
        // Stop() мог уже забрать и закрыть сокет — закрываем только если он ещё наш.
        if (controlClientSock_.exchange(INVALID_SOCKET) != INVALID_SOCKET) closesocket(client);
    }
}

void NetworkReceiver::ServeControlClient(SOCKET client) {
    // Приветствие: телефон продолжает нумерацию с последнего применённого seq.
    const std::string hello = "{\"seq\":" + std::to_string(lastSeq_) + "}";
    const uint32_t helloLen = static_cast<uint32_t>(hello.size());
    std::string frame(reinterpret_cast<const char*>(&helloLen), sizeof(helloLen));
    frame += hello;
    if (send(client, frame.data(), static_cast<int>(frame.size()), 0) != static_cast<int>(frame.size())) return;

    while (running_) {
        uint32_t bodyLen = 0;
        if (!RecvExact(client, &bodyLen, sizeof(bodyLen))) return;
        if (bodyLen == 0 || bodyLen > kMaxControlBody) return; // поток рассинхронизирован
        std::string body(bodyLen, '\0');
        if (!RecvExact(client, body.data(), static_cast<int>(bodyLen))) return;
        auto state = ParseControlJson(body);
        if (state.seq < lastSeq_) continue;
        lastSeq_ = state.seq;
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
        if (hdr.payloadLen != static_cast<uint32_t>(n) - sizeof(hdr) || hdr.fragIndex >= hdr.fragCount ||
            hdr.codec != (isMask ? 1 : 0)) continue;

        auto& frame = pending[hdr.frameId];
        if (frame.fragments.size() != hdr.fragCount) { // новый кадр либо остаток прошлой сессии с тем же id
            frame = PendingFrame{};
            frame.fragments.resize(hdr.fragCount);
        }
        auto& fragment = frame.fragments[hdr.fragIndex];
        if (!fragment.empty()) continue; // дубликат UDP-пакета
        fragment.assign(buf.begin() + sizeof(hdr), buf.begin() + n);
        frame.received++;
        frame.keyframe = hdr.keyframe != 0;

        if (frame.received == hdr.fragCount) {
            std::vector<uint8_t> full;
            for (auto& f : frame.fragments) full.insert(full.end(), f.begin(), f.end());
            if (isMask) { if (onMask_) onMask_(full); }
            else { if (onVideo_) onVideo_(full, frame.keyframe); }
            pending.erase(hdr.frameId);
        }

        // Чистим незавершённые кадры далеко от текущего: старые и оставшиеся от
        // прошлой сессии (после переподключения frameId начинается с нуля).
        for (auto it = pending.begin(); it != pending.end();) {
            int32_t age = static_cast<int32_t>(hdr.frameId - it->first);
            if (age > 30 || age < -30) it = pending.erase(it); else ++it;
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
