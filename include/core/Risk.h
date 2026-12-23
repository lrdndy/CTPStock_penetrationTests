#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include "core/Clock.h"
#include "core/Config.h"
namespace sopt {
struct DailyOrderRiskDecision {
    bool allowed = false;
    int configuredLimit = 0;
    int submittedBefore = 0, submittedAfter = 0;
    std::string tradingDay;
    int perSecondLimit = 0, secondBefore = 0, secondAfter = 0, peakPerSecond = 0;
    std::string blockedRule;
};
struct OrderSubmission {
    DailyOrderRiskDecision risk;
    int immediateRc = 0;
    bool stateFinalized = true;
};

DailyOrderRiskDecision evaluateDailyOrderRisk(int configuredLimit, int submittedBefore,
                                              const std::string& tradingDay);
DailyOrderRiskDecision evaluateOrderRisk(int dailyLimit, int dailyCount, int secondLimit,
                                         int secondCount, const std::string& tradingDay);
std::filesystem::path dailyOrderStatePath(const std::string& broker, const std::string& user);

// 跨进程每日+滚动每秒报单计数;state 文件格式与旧版逐字段兼容。
class DailyOrderCounter {
public:
    DailyOrderCounter(std::filesystem::path path, int configuredLimit, int perSecondLimit,
                      const std::string& broker, const std::string& user);
    ~DailyOrderCounter();
    DailyOrderCounter(const DailyOrderCounter&) = delete;
    DailyOrderCounter& operator=(const DailyOrderCounter&) = delete;

    DailyOrderRiskDecision reserve(const std::string& tradingDay);
    DailyOrderRiskDecision reserveAt(const std::string& tradingDay, std::uint64_t nowMs);
    DailyOrderRiskDecision check(const std::string& tradingDay);
    OrderSubmission submit(const std::string& tradingDay, const std::function<int()>& send,
                           Clock::time_point deadline = Clock::time_point::max());
private:
    struct Impl;
    Impl* impl_;
};
}
