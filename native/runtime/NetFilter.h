#pragma once
// NetFilter.h — 每网络托管配置过滤（纯函数）。四级优先级：
// allowManaged → allowGlobal → allowDefault → routesDisabled，
// 语义对齐官方 ZeroTier per-network 设置。数据面（applyAggregated）与
// 热重配比对共用，UI 侧 ArkTS RouteKeys 为同口径镜像（双侧测试钉死）。
#include <arpa/inet.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace pp::netfilter {

struct DisabledRoute {
    std::string target; // 规范化 CIDR：地址回写、主机位归零、前缀裸数字
    std::string via;    // 网关地址；hasVia=false 时空
    bool hasVia = false;
    bool operator==(const DisabledRoute &o) const
    {
        return target == o.target && hasVia == o.hasVia && (!hasVia || via == o.via);
    }
};

struct Policy {
    bool allowManaged = true;
    bool allowGlobal = false;
    bool allowDefault = false;
    std::vector<DisabledRoute> disabled;
};

inline std::string ipOnly(const std::string &cidr)
{
    const auto p = cidr.find('/');
    return p == std::string::npos ? cidr : cidr.substr(0, p);
}

inline int prefixOf(const std::string &cidr, int dflt)
{
    const auto p = cidr.find('/');
    if (p == std::string::npos)
        return dflt;
    try {
        return std::stoi(cidr.substr(p + 1));
    } catch (...) {
        return dflt;
    }
}

inline bool parseV4(const std::string &s, uint32_t &out)
{
    unsigned a, b, c, d;
    char tail;
    if (sscanf(s.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4)
        return false;
    if (a > 255 || b > 255 || c > 255 || d > 255)
        return false;
    out = (a << 24) | (b << 16) | (c << 8) | d;
    return true;
}

inline std::string networkCIDR4(const std::string &cidr)
{
    uint32_t ip;
    if (!parseV4(ipOnly(cidr), ip))
        return cidr;
    const int prefix = std::max(0, std::min(prefixOf(cidr, 32), 32));
    const uint32_t mask = prefix == 0 ? 0u : (0xffffffffu << (32 - prefix));
    const uint32_t n = ip & mask;
    char buf[32];
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u/%d", (n >> 24) & 0xff, (n >> 16) & 0xff,
        (n >> 8) & 0xff, n & 0xff, prefix);
    return buf;
}

inline std::string networkCIDR6(const std::string &cidr)
{
    const int prefix = std::max(0, std::min(prefixOf(cidr, 128), 128));
    in6_addr addr {};
    if (inet_pton(AF_INET6, ipOnly(cidr).c_str(), &addr) != 1)
        return cidr;
    auto bytes = reinterpret_cast<uint8_t *>(&addr);
    for (int bit = prefix; bit < 128; ++bit)
        bytes[bit / 8] &= static_cast<uint8_t>(~(1u << (7 - bit % 8)));
    char buf[INET6_ADDRSTRLEN];
    inet_ntop(AF_INET6, &addr, buf, sizeof(buf));
    return std::string(buf) + "/" + std::to_string(prefix);
}

inline std::string normalizeTarget(const std::string &cidr)
{
    return ipOnly(cidr).find('.') != std::string::npos ? networkCIDR4(cidr) : networkCIDR6(cidr);
}

// v4 非公网：私网 10/8、172.16/12、192.168/16，CGNAT 100.64/10，
// 环回 127/8，链路本地 169.254/16，组播/保留 224/4 及以上，未指定 0/8
inline bool isGlobalV4(uint32_t ip)
{
    const uint32_t p = (ip >> 24) & 0xff, q = (ip >> 16) & 0xff;
    if (p == 0 || p == 10 || p == 127 || p >= 224)
        return false;
    if (p == 172 && q >= 16 && q <= 31)
        return false;
    if (p == 192 && q == 168)
        return false;
    if (p == 169 && q == 254)
        return false;
    if (p == 100 && q >= 64 && q <= 127)
        return false;
    return true;
}

// v6 非公网：ULA fc00::/7、链路本地 fe80::/10、组播 ff00::/8、:: 与 ::1
inline bool isGlobalV6(const uint8_t *b)
{
    if ((b[0] & 0xfe) == 0xfc)
        return false;
    if (b[0] == 0xfe && (b[1] & 0xc0) == 0x80)
        return false;
    if (b[0] == 0xff)
        return false;
    for (int i = 0; i < 15; ++i)
        if (b[i] != 0)
            return true;
    return false;
}

// 解析失败按非公网处理（保守：不接管无法判定的串）
inline bool isGlobal(const std::string &cidr)
{
    const std::string ip = ipOnly(cidr);
    if (ip.find('.') != std::string::npos) {
        uint32_t v4;
        return parseV4(ip, v4) && isGlobalV4(v4);
    }
    in6_addr addr {};
    if (inet_pton(AF_INET6, ip.c_str(), &addr) != 1)
        return false;
    return isGlobalV6(reinterpret_cast<const uint8_t *>(&addr));
}

// 路由契约形态为 "target via gateway"（无网关时裸 target）——分隔符取 " via "，
// 与壳侧 ExtRuntime.routeInfo 同口径；按首个空格切分会把 via 关键字带进网关串
inline void splitRoute(const std::string &route, std::string &target, std::string &via,
    bool &hasVia)
{
    const auto sp = route.find(" via ");
    if (sp == std::string::npos) {
        target = normalizeTarget(route);
        via.clear();
        hasVia = false;
        return;
    }
    target = normalizeTarget(route.substr(0, sp));
    via = route.substr(sp + 5);
    hasVia = !via.empty();
}

inline DisabledRoute disabledKey(const std::string &route)
{
    DisabledRoute d;
    splitRoute(route, d.target, d.via, d.hasVia);
    return d;
}

inline bool isDisabled(const std::string &route, const std::vector<DisabledRoute> &list)
{
    const DisabledRoute key = disabledKey(route);
    for (const auto &d : list)
        if (d == key)
            return true;
    return false;
}

inline bool isDefaultRouteKey(const std::string &route)
{
    std::string t, v;
    bool hv;
    splitRoute(route, t, v, hv);
    return t == "0.0.0.0/0" || t == "::/0";
}

inline bool isOwnSubnet(const std::string &route, const std::vector<std::string> &addrs)
{
    std::string t, v;
    bool hv;
    splitRoute(route, t, v, hv);
    for (const auto &a : addrs) {
        const std::string n =
            ipOnly(a).find('.') != std::string::npos ? networkCIDR4(a) : networkCIDR6(a);
        if (n == t)
            return true;
    }
    return false;
}

inline std::vector<std::string> effectiveAddresses(const Policy &p,
    const std::vector<std::string> &addrs)
{
    if (!p.allowManaged)
        return {};
    if (p.allowGlobal)
        return addrs;
    std::vector<std::string> out;
    for (const auto &a : addrs)
        if (!isGlobal(a))
            out.push_back(a);
    return out;
}

inline std::vector<std::string> effectiveRoutes(const Policy &p,
    const std::vector<std::string> &routes)
{
    if (!p.allowManaged)
        return {};
    std::vector<std::string> out;
    for (const auto &r : routes) {
        if (!p.allowGlobal && isGlobal(r))
            continue;
        if (!p.allowDefault && isDefaultRouteKey(r))
            continue;
        if (isDisabled(r, p.disabled))
            continue;
        out.push_back(r);
    }
    return out;
}

} // namespace pp::netfilter
