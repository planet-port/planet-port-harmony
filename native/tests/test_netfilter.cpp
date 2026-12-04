// test_netfilter.cpp — 每网络托管配置四级过滤 host 单测（矩阵与 ArkTS 侧
// entry/src/main/ets/common/tests/routekeys.test.mjs 同源钉死：双侧实现任何
// 一侧语义漂移都会红）
#include <gtest/gtest.h>
#include "runtime/NetFilter.h"

using namespace pp::netfilter;

// 四级过滤：managed → global → default → 逐条停用（契约与 iOS 参照实现一致）
TEST(NetFilter, AllowManagedOffClearsEverything)
{
    Policy p;
    p.allowManaged = false;
    EXPECT_TRUE(effectiveAddresses(p, {"10.0.0.5/24"}).empty());
    EXPECT_TRUE(effectiveRoutes(p, {"10.0.0.0/24", "8.8.8.0/24 via 10.0.0.1"}).empty());
}

TEST(NetFilter, AllowGlobalOffFiltersGlobalSpaceOnly)
{
    Policy p;
    EXPECT_EQ(effectiveAddresses(p, {"10.0.0.5/24", "8.8.8.8/32"}),
        (std::vector<std::string>{"10.0.0.5/24"}));
    EXPECT_EQ(effectiveRoutes(p, {"10.0.0.0/24", "8.8.8.0/24 via 10.0.0.1"}),
        (std::vector<std::string>{"10.0.0.0/24"}));
}

TEST(NetFilter, AllowGlobalOnKeepsGlobal)
{
    Policy p;
    p.allowGlobal = true;
    EXPECT_EQ(effectiveAddresses(p, {"8.8.8.8/32"}), (std::vector<std::string>{"8.8.8.8/32"}));
    EXPECT_EQ(effectiveRoutes(p, {"8.8.8.0/24 via 10.0.0.1"}),
        (std::vector<std::string>{"8.8.8.0/24 via 10.0.0.1"}));
}

TEST(NetFilter, NonGlobalClasses)
{
    for (const char *c : {"100.64.0.1/10", "127.0.0.1/8", "169.254.1.1/16", "224.0.0.1/4",
             "fd00::1/8", "fe80::1/10", "::1/128", "ff02::1/8"}) {
        EXPECT_FALSE(isGlobal(c)) << c;
    }
    EXPECT_TRUE(isGlobal("1.1.1.1/32"));
    EXPECT_TRUE(isGlobal("172.32.0.1/12"));
    EXPECT_TRUE(isGlobal("2001:db8::1/64"));
}

TEST(NetFilter, AllowDefaultOffFiltersOnlyDefault)
{
    Policy p;
    EXPECT_EQ(effectiveRoutes(p, {"0.0.0.0/0", "::/0 via fd00::1",
                                  "10.0.0.0/24", "172.16.1.0/24 via 10.0.0.1"}),
        (std::vector<std::string>{"10.0.0.0/24", "172.16.1.0/24 via 10.0.0.1"}));
    EXPECT_EQ(effectiveAddresses(p, {"10.0.0.5/24"}), (std::vector<std::string>{"10.0.0.5/24"}));
}

TEST(NetFilter, DisabledMatchesViaAndNormalization)
{
    Policy p;
    p.disabled = {{"172.16.1.0/24", "10.0.0.1", true}, {"10.9.0.0/16", "", false}};
    EXPECT_EQ(effectiveRoutes(p,
                  {"172.16.1.0/24 via 10.0.0.1",  // 命中：via 全等
                      "172.16.1.0/24",            // 直连，不命中
                      "10.9.3.4/16",              // 规范化后命中
                      "10.0.0.0/24"}),
        (std::vector<std::string>{"172.16.1.0/24", "10.0.0.0/24"}));
}

TEST(NetFilter, ControllerChangedKeyReenables)
{
    Policy p;
    p.disabled = {{"10.0.0.0/24", "10.0.0.99", true}};
    EXPECT_EQ(effectiveRoutes(p, {"10.0.0.0/24 via 10.0.0.1"}),
        (std::vector<std::string>{"10.0.0.0/24 via 10.0.0.1"}));
}

TEST(NetFilter, IsOwnSubnet)
{
    const std::vector<std::string> addrs{"10.0.0.5/24", "fd00::abcd:1/64"};
    EXPECT_TRUE(isOwnSubnet("10.0.0.0/24", addrs));
    EXPECT_TRUE(isOwnSubnet("10.0.0.7/24 via 10.0.0.1", addrs));
    EXPECT_TRUE(isOwnSubnet("fd00:0:0:0::/64", addrs));
    EXPECT_FALSE(isOwnSubnet("10.0.1.0/24", addrs));
    EXPECT_FALSE(isOwnSubnet("172.16.0.0/24", addrs));
}

TEST(NetFilter, IsDefaultVariants)
{
    EXPECT_TRUE(isDefaultRouteKey("0.0.0.0/0"));
    EXPECT_TRUE(isDefaultRouteKey("::/0 via fd00::1"));
    EXPECT_FALSE(isDefaultRouteKey("0.0.0.0/1"));
}
