#include "LocalAddress.h"
#include <algorithm>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

namespace {

bool IsPrivate(uint32_t ip) { // 10/8, 172.16/12, 192.168/16
    return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8;
}

} // namespace

std::vector<LocalAddress> GetLocalAddresses() {
    const ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG size = 16 * 1024;
    std::vector<unsigned char> buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; attempt++) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != NO_ERROR) return {};

    struct Candidate { int rank; ULONG metric; LocalAddress address; };
    std::vector<Candidate> found;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            const auto* addr = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            const uint32_t ip = ntohl(addr->sin_addr.s_addr);
            if ((ip >> 16) == 0xA9FE) continue; // 169.254/16 — сеть не настроена
            wchar_t text[INET_ADDRSTRLEN] = L"";
            InetNtopW(AF_INET, &addr->sin_addr, text, INET_ADDRSTRLEN);
            const int rank = (IsPrivate(ip) ? 0 : 2) + (a->FirstGatewayAddress ? 0 : 1);
            found.push_back({rank, a->Ipv4Metric, {text, a->FriendlyName}});
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Candidate& x, const Candidate& y) {
        return x.rank != y.rank ? x.rank < y.rank : x.metric < y.metric;
    });
    std::vector<LocalAddress> addresses;
    for (auto& c : found) addresses.push_back(std::move(c.address));
    return addresses;
}
