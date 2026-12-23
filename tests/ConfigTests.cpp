// 离线配置测试:验证 INI 合并、类型解析与 BrokerID/前置白名单。
#include "core/Config.h"
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>

static int failures = 0;
static void check(bool ok, const char* name) {
    if (ok) std::cout << "PASS " << name << "\n";
    else { std::cout << "FAIL " << name << "\n"; ++failures; }
}
static bool throws(const std::function<void()>& f) {
    try { f(); return false; } catch (const std::exception&) { return true; }
}

int main() {
    const char* path = "config_tests_tmp.ini";
    {
        std::ofstream out(path, std::ios::binary);
        out << "[network]\n"
            << "environment=simulation\n"
            << "broker_id=1000\n"
            << "user_id=887120202987\n"
            << "investor_id=887120202987\n"
            << "trader_front=tcp://101.226.254.157:32205\n"
            << "md_front=tcp://101.226.254.157:32213\n"
            << "[auth]\n"
            << "app_id=client_test_1.0.0\n"
            << "password=pw\n"
            << "auth_code=ac\n"
            << "[runtime]\n"
            << "timeout_seconds=45\n"
            << "[safety]\n"
            << "enable_orders=false\n"
            << "[risk]\n"
            << "daily_max_order_count=100\n"
            << "per_second_max_order_count=6\n";
    }

    sopt::Config c;
    c.load(path);
    check(c.get("network", "environment") == "simulation", "environment");
    check(c.getInt("runtime", "timeout_seconds", 0) == 45, "timeout int");
    check(c.getInt("risk", "daily_max_order_count", 0) == 100, "daily int");
    check(c.getBool("safety", "enable_orders", true) == false, "bool false");
    check(c.broker() == "1000" && c.user() == "887120202987", "broker/user");
    check(c.investor() == "887120202987", "investor");
    check(c.credentials().password == "pw" && c.credentials().authCode == "ac", "credentials");
    bool validOk = true;
    try { c.validateSimulation(); } catch (...) { validOk = false; }
    check(validOk, "validateSimulation eval fronts ok");

    // 白名单:错误 broker 应拒绝
    {
        std::ofstream out(path, std::ios::binary);
        out << "[network]\nbroker_id=9999\nuser_id=1\ntrader_front=tcp://101.226.254.157:32205\nmd_front=tcp://101.226.254.157:32213\n"
            << "[auth]\napp_id=x\n";
    }
    sopt::Config bad;
    bad.load(path);
    check(throws([&] { bad.validateSimulation(); }), "validateSimulation rejects broker 9999");

    // 重复键应拒绝
    {
        std::ofstream out(path, std::ios::binary);
        out << "[network]\nbroker_id=1\nbroker_id=2\n";
    }
    sopt::Config dup;
    check(throws([&] { dup.load(path); }), "duplicate key rejected");

    std::remove(path);
    std::cout << (failures == 0 ? "ALL PASS\n" : "FAILURES\n");
    return failures == 0 ? 0 : 1;
}
