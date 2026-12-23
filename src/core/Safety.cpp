#include "core/Safety.h"
#include <stdexcept>
namespace sopt {
TradingGate::TradingGate(bool liveRequested, bool enableOrders)
    : liveRequested_(liveRequested), enableOrders_(enableOrders) {}
void TradingGate::setPaused(bool paused) { paused_ = paused; }
bool TradingGate::paused() const { return paused_; }
bool TradingGate::ordersEnabled() const { return liveRequested_ && enableOrders_; }
void TradingGate::requireNewOrder() const {
    if (!liveRequested_) throw std::runtime_error("Live order requires --live.");
    if (!enableOrders_) throw std::runtime_error("Live order requires [safety] enable_orders=true.");
    if (paused_) throw std::runtime_error("Orders are paused; no order sent.");
}
void TradingGate::requireCancel() const {
    if (!liveRequested_ || !enableOrders_)
        throw std::runtime_error("Cancellation requires --live and [safety] enable_orders=true.");
}
void validateLiveRateConfig(int perSecondMax, int maxOrders, int dailyMax) {
    if (perSecondMax < 1 || perSecondMax > 10)
        throw std::runtime_error("Live rate test supports filed per_second_max_order_count from 1 to 10 only; keep the filed threshold unchanged.");
    if (maxOrders != perSecondMax)
        throw std::runtime_error("--max-orders must equal the configured per_second_max_order_count; no automatic budget increase.");
    if (dailyMax <= perSecondMax)
        throw std::runtime_error("Daily limit must leave at least N+1 attempts for this test so daily risk does not mask per-second risk; do not change filed limits for a test.");
}
}
