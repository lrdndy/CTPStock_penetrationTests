#include "core/Stage.h"
#include "core/Field.h"
#include "core/Sdk.h"
#include <mutex>
#include <type_traits>
namespace sopt {
inline void State::finish(bool ok, const std::string& reason) {
    result_.ok = ok; result_.reason = reason; done_ = true; cv_.notify_all();
}
inline bool State::matching(Stage stage, int request, RequestIdPolicy policy) const {
    const bool requestMatches = request_ == request ||
        (policy == RequestIdPolicy::AllowZero && request == 0);
    return active_ && !done_ && stage_ == stage && requestMatches && Clock::now() < deadline_;
}
template <typename T> void State::response(Stage stage, T* data, ctp_sopt::CThostFtdcRspInfoField* info,
                                           int request, bool last, RequestIdPolicy policy) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!matching(stage, request, policy)) return;
    result_.acceptedZeroRequestId = result_.acceptedZeroRequestId ||
        (policy == RequestIdPolicy::AllowZero && request == 0 && request_ != 0);
    if (info && info->ErrorID != 0) {
        result_.info = *info; result_.hasInfo = true; finish(false, "asynchronous API error"); return;
    }
    if constexpr (std::is_same_v<T, ctp_sopt::CThostFtdcRspUserLoginField>) {
        if (data) result_.login = *data;
    } else if constexpr (std::is_same_v<T, ctp_sopt::CThostFtdcTradingAccountField>) {
        if (data) result_.accounts.push_back(*data);
    }
    if (!last) return;
    if (!data && stage != Stage::Account && stage != Stage::Settlement) finish(false, "final response has no required payload");
    else finish(true, "final response received");
}
}
