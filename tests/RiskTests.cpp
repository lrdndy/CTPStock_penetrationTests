// 离线风控测试:纯函数边界,不读写 state 文件、不连接柜台。
#include "core/Risk.h"
#include "core/Safety.h"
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
    using namespace sopt;
    // 每日阈值
    auto d = evaluateDailyOrderRisk(10, 9, "20261211");
    check(d.allowed && d.submittedAfter == 10, "daily allow");
    auto d2 = evaluateDailyOrderRisk(10, 10, "20261211");
    check(!d2.allowed && d2.blockedRule == "daily_max_order_count", "daily block");

    // 每秒阈值叠加
    auto r = evaluateOrderRisk(100, 5, 6, 5, "20261211");
    check(r.allowed && r.secondAfter == 6, "per-second allow");
    auto r2 = evaluateOrderRisk(100, 5, 6, 6, "20261211");
    check(!r2.allowed && r2.blockedRule == "per_second_max_order_count", "per-second block");

    // rate-live 参数约束
    check(!throws([&] { validateLiveRateConfig(6, 6, 100); }), "rate-live valid");
    check(throws([&] { validateLiveRateConfig(18, 18, 100); }), "rate-live rejects >10 per-second");
    check(throws([&] { validateLiveRateConfig(6, 7, 100); }), "rate-live max-orders mismatch");
    check(throws([&] { validateLiveRateConfig(6, 6, 6); }), "rate-live daily <= per-second");

    std::cout << (failures == 0 ? "ALL PASS\n" : "FAILURES\n");
    return failures == 0 ? 0 : 1;
}
