#pragma once
#include <string>
#include <vector>

struct LocalAddress {
    std::wstring ip;
    std::wstring adapter;
};

/**
 * IPv4-адреса этого компьютера. Первым идёт наиболее вероятный адрес для
 * телефона: домашняя сеть с выходом в интернет, затем остальные (VPN и т.п.).
 */
std::vector<LocalAddress> GetLocalAddresses();
