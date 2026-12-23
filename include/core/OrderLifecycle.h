#pragma once
#include <condition_variable>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "ThostFtdcUserApiStruct.h"
#include "core/Clock.h"
namespace sopt {
struct OrderResult {
    bool readyToCancel = false, done = false, ok = false, cancelAttempted = false;
    bool accepted = false, filled = false, canceled = false, cancelVerified = false, residualUnknown = false;
    int tradedVolume = 0;
    std::string reason;
    ctp_sopt::CThostFtdcOrderField order{};
};

// 报单请求成功没有统一的“最终 OnRsp”语义;接受、成交和撤销主要由 OnRtnOrder/OnRtnTrade 驱动。
class OrderLifecycle {
public:
    void start(std::string orderRef, bool fillGoal = false,
               const ctp_sopt::CThostFtdcOrderField& identifiers = ctp_sopt::CThostFtdcOrderField{},
               int expectedVolume = 1);
    const std::string& orderRef() const;
    void insertResponse(ctp_sopt::CThostFtdcInputOrderField* input, ctp_sopt::CThostFtdcRspInfoField* info);
    void insertError(ctp_sopt::CThostFtdcInputOrderField* input, ctp_sopt::CThostFtdcRspInfoField* info);
    void actionResponse(ctp_sopt::CThostFtdcInputOrderActionField* action, ctp_sopt::CThostFtdcRspInfoField* info);
    void actionError(ctp_sopt::CThostFtdcOrderActionField* action, ctp_sopt::CThostFtdcRspInfoField* info);
    void responseError(int request, ctp_sopt::CThostFtdcRspInfoField* info);
    void insertSubmitted(int rc);
    void returnedOrder(ctp_sopt::CThostFtdcOrderField* order);
    void returnedTrade(ctp_sopt::CThostFtdcTradeField* trade);
    OrderResult waitUntilCancelableOrDone(int timeout);
    OrderResult waitForFill(int timeout);
    bool beginCancellation(bool allowWithoutQueueing = false);
    OrderResult current();
    void cancellationSubmitted(int rc);
    OrderResult waitUntilDone(int timeout);
    OrderResult waitUntilDoneAt(Clock::time_point deadline);
private:
    template <std::size_t N> bool matches(const char (&value)[N]) const;
    void fail(const std::string& reason);
    void filled();
    void canceled();
    void verifiedTrade(const ctp_sopt::CThostFtdcTradeField& trade);
    OrderResult snapshot() const;

    std::mutex mutex_;
    std::condition_variable cv_;
    std::string orderRef_;
    bool readyToCancel_ = false, done_ = false, ok_ = false, cancelAttempted_ = false;
    bool cancelResponseKnown_ = false, cancelSubmissionAccepted_ = false, canceledObserved_ = false;
    bool cancelRejected_ = false;
    bool fillGoal_ = false, acceptedObserved_ = false, filledObserved_ = false, residualUnknown_ = true;
    int orderTradedVolume_ = 0, tradeCallbackVolume_ = 0, unidentifiedTradeVolume_ = 0;
    int expectedVolume_ = 1;
    bool orderIdentityVerified_ = false;
    std::set<std::string> tradeIds_;
    std::vector<ctp_sopt::CThostFtdcTradeField> pendingTrades_;
    std::string reason_;
    ctp_sopt::CThostFtdcOrderField order_{};
};
}
