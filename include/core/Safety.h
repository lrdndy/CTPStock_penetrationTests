#pragma once
#include <atomic>
#include <string>
namespace sopt {
// 实发门槛:--live 且配置 enable_orders=true 且未暂停。
class TradingGate {
public:
    TradingGate(bool liveRequested, bool enableOrders);
    void setPaused(bool paused);
    bool paused() const;
    bool ordersEnabled() const;
    void requireNewOrder() const;
    void requireCancel() const;
private:
    bool liveRequested_;
    bool enableOrders_;
    std::atomic<bool> paused_{false};
};
// rate-live 参数约束(从旧 main.cpp 搬移):每秒 1..10、--max-orders 等于它、每日留 N+1 余量。
void validateLiveRateConfig(int perSecondMax, int maxOrders, int dailyMax);
}
