#include "core/OrderLifecycle.h"
#include "core/Field.h"
#include "core/Text.h"
#include "ThostFtdcUserApiDataType.h"
#include <algorithm>
namespace sopt {
template <std::size_t N> bool OrderLifecycle::matches(const char (&value)[N]) const {
    return trim(textField(value)) == orderRef_;
}
void OrderLifecycle::fail(const std::string& reason) {
    if (done_) return;
    done_ = true; ok_ = false; reason_ = reason; cv_.notify_all();
}
void OrderLifecycle::filled() {
    filledObserved_ = true; acceptedObserved_ = true; residualUnknown_ = false;
    done_ = true; ok_ = fillGoal_;
    reason_ = fillGoal_ ? "one-lot order filled; fill goal verified"
                       : "order fully traded before cancellation; financial effect occurred and cancel was not verified";
    cv_.notify_all();
}
void OrderLifecycle::canceled() {
    if (!cancelAttempted_) {
        done_ = true; ok_ = false;
        reason_ = "order canceled before this program submitted cancellation";
    } else if (cancelResponseKnown_) {
        done_ = true; ok_ = !fillGoal_ && cancelSubmissionAccepted_ && !cancelRejected_;
        reason_ = fillGoal_ ? "fill goal not reached; remaining quantity canceled"
                  : cancelSubmissionAccepted_ && !cancelRejected_ ? "order accepted and remaining quantity canceled"
                  : "order canceled but this program's cancellation submission was rejected";
    }
    cv_.notify_all();
}
void OrderLifecycle::verifiedTrade(const ctp_sopt::CThostFtdcTradeField& trade) {
    if (!orderIdentityVerified_ || trim(textField(trade.OrderSysID)).empty() ||
        trim(textField(order_.OrderSysID)) != trim(textField(trade.OrderSysID)) ||
        trim(textField(order_.ExchangeID)) != trim(textField(trade.ExchangeID))) return;
    const std::string tradeId = trim(textField(trade.TradeID));
    if (tradeId.empty()) unidentifiedTradeVolume_ = std::max(unidentifiedTradeVolume_, trade.Volume);
    else if (tradeIds_.insert(textField(trade.ExchangeID) + ":" + tradeId).second)
        tradeCallbackVolume_ += trade.Volume;
    if (std::max(tradeCallbackVolume_, unidentifiedTradeVolume_) >= expectedVolume_) filled();
}
OrderResult OrderLifecycle::snapshot() const {
    OrderResult result;
    result.readyToCancel = readyToCancel_; result.done = done_; result.ok = ok_;
    result.cancelAttempted = cancelAttempted_;
    result.tradedVolume = std::max({orderTradedVolume_, tradeCallbackVolume_, unidentifiedTradeVolume_});
    result.accepted = acceptedObserved_; result.filled = filledObserved_;
    result.canceled = canceledObserved_; result.residualUnknown = residualUnknown_;
    result.cancelVerified = canceledObserved_ && cancelAttempted_ && cancelResponseKnown_ &&
                            cancelSubmissionAccepted_ && !cancelRejected_;
    result.reason = reason_; result.order = order_;
    return result;
}
void OrderLifecycle::start(std::string orderRef, bool fillGoal, const ctp_sopt::CThostFtdcOrderField& identifiers,
                           int expectedVolume) {
    std::lock_guard<std::mutex> lock(mutex_);
    orderRef_ = std::move(orderRef);
    readyToCancel_ = done_ = ok_ = cancelAttempted_ = false;
    cancelResponseKnown_ = cancelSubmissionAccepted_ = canceledObserved_ = false;
    cancelRejected_ = false;
    fillGoal_ = fillGoal;
    expectedVolume_ = expectedVolume > 0 ? expectedVolume : 1;
    acceptedObserved_ = filledObserved_ = false; residualUnknown_ = true;
    orderTradedVolume_ = tradeCallbackVolume_ = unidentifiedTradeVolume_ = 0; tradeIds_.clear();
    orderIdentityVerified_ = false; pendingTrades_.clear();
    reason_.clear(); order_ = identifiers;
}
const std::string& OrderLifecycle::orderRef() const { return orderRef_; }
void OrderLifecycle::insertResponse(ctp_sopt::CThostFtdcInputOrderField* input, ctp_sopt::CThostFtdcRspInfoField* info) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (input && !matches(input->OrderRef)) return;
    if (info && info->ErrorID != 0 && !acceptedObserved_) {
        residualUnknown_ = false;
        fail("OnRspOrderInsert rejected the order");
    }
}
void OrderLifecycle::insertError(ctp_sopt::CThostFtdcInputOrderField* input, ctp_sopt::CThostFtdcRspInfoField* info) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (input && !matches(input->OrderRef)) return;
    if (acceptedObserved_) return;
    residualUnknown_ = !info || info->ErrorID == 0;
    fail(info && info->ErrorID != 0 ? "OnErrRtnOrderInsert rejected the order"
                                    : "OnErrRtnOrderInsert without a nonzero error code");
}
void OrderLifecycle::actionResponse(ctp_sopt::CThostFtdcInputOrderActionField* action, ctp_sopt::CThostFtdcRspInfoField* info) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (action && !matches(action->OrderRef)) return;
    if (info && info->ErrorID != 0) {
        cancelRejected_ = true;
        fail("OnRspOrderAction rejected cancellation");
        if (canceledObserved_ && !filledObserved_) canceled();
    }
}
void OrderLifecycle::actionError(ctp_sopt::CThostFtdcOrderActionField* action, ctp_sopt::CThostFtdcRspInfoField* info) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (action && !matches(action->OrderRef)) return;
    cancelRejected_ = true;
    fail(info && info->ErrorID != 0 ? "OnErrRtnOrderAction rejected cancellation"
                                    : "OnErrRtnOrderAction without a nonzero error code");
    if (canceledObserved_ && !filledObserved_) canceled();
}
void OrderLifecycle::responseError(int request, ctp_sopt::CThostFtdcRspInfoField* info) {
    if (request != 4 && request != 5) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (info && info->ErrorID != 0) {
        if (request == 5) cancelRejected_ = true;
        fail("OnRspError for order request");
        if (request == 5 && canceledObserved_ && !filledObserved_) canceled();
    }
}
void OrderLifecycle::insertSubmitted(int rc) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (rc != 0 && !acceptedObserved_) {
        residualUnknown_ = false;
        fail("order submission rejected; immediate_rc=" + std::to_string(rc));
    }
}
void OrderLifecycle::returnedOrder(ctp_sopt::CThostFtdcOrderField* order) {
    if (!order) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!matches(order->OrderRef)) return;
    if (order_.FrontID != 0 && order_.FrontID != order->FrontID) return;
    if (order_.SessionID != 0 && order_.SessionID != order->SessionID) return;
    if (!textField(order_.InstrumentID).empty() && !textField(order->InstrumentID).empty() &&
        textField(order_.InstrumentID) != textField(order->InstrumentID)) return;
    if (!textField(order_.ExchangeID).empty() && !textField(order->ExchangeID).empty() &&
        textField(order_.ExchangeID) != textField(order->ExchangeID)) return;
    if (orderIdentityVerified_ && !trim(textField(order->OrderSysID)).empty() &&
        trim(textField(order_.OrderSysID)) != trim(textField(order->OrderSysID))) return;
    const auto identifiers = order_;
    order_ = *order;
    if (order_.FrontID == 0) order_.FrontID = identifiers.FrontID;
    if (order_.SessionID == 0) order_.SessionID = identifiers.SessionID;
    if (textField(order_.InstrumentID).empty()) std::memcpy(order_.InstrumentID, identifiers.InstrumentID, sizeof(order_.InstrumentID));
    if (textField(order_.ExchangeID).empty()) std::memcpy(order_.ExchangeID, identifiers.ExchangeID, sizeof(order_.ExchangeID));
    if (textField(order_.OrderSysID).empty()) std::memcpy(order_.OrderSysID, identifiers.OrderSysID, sizeof(order_.OrderSysID));
    if (!trim(textField(order->OrderSysID)).empty() && !trim(textField(order->ExchangeID)).empty()) {
        orderIdentityVerified_ = true;
        for (const auto& trade : pendingTrades_) verifiedTrade(trade);
        pendingTrades_.clear();
    }
    orderTradedVolume_ = std::max(orderTradedVolume_, order->VolumeTraded);
    if (order->OrderStatus == THOST_FTDC_OST_AllTraded || orderTradedVolume_ >= expectedVolume_) {
        orderTradedVolume_ = std::max(orderTradedVolume_, expectedVolume_);
        filled();
        return;
    }
    if (filledObserved_) return;
    if (order->OrderSubmitStatus == THOST_FTDC_OSS_InsertRejected) {
        residualUnknown_ = false;
        fail("order insert rejected by counter");
    } else if (order->OrderStatus == THOST_FTDC_OST_Canceled) {
        canceledObserved_ = true;
        residualUnknown_ = false;
        canceled();
    } else if (order->OrderStatus == THOST_FTDC_OST_PartTradedNotQueueing ||
               order->OrderStatus == THOST_FTDC_OST_NoTradeNotQueueing) {
        residualUnknown_ = false;
        fail("order is no longer queued and was not canceled by this program");
    } else if (order->OrderStatus == THOST_FTDC_OST_PartTradedQueueing ||
               order->OrderStatus == THOST_FTDC_OST_NoTradeQueueing) {
        if (done_ || canceledObserved_) return;
        acceptedObserved_ = true; readyToCancel_ = true;
        cv_.notify_all();
    }
}
void OrderLifecycle::returnedTrade(ctp_sopt::CThostFtdcTradeField* trade) {
    if (!trade) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!matches(trade->OrderRef) || trade->Volume <= 0) return;
    if (!textField(order_.InstrumentID).empty() && !textField(trade->InstrumentID).empty() &&
        textField(order_.InstrumentID) != textField(trade->InstrumentID)) return;
    if (!textField(order_.ExchangeID).empty() && !textField(trade->ExchangeID).empty() &&
        textField(order_.ExchangeID) != textField(trade->ExchangeID)) return;
    if (trim(textField(trade->OrderSysID)).empty() || trim(textField(trade->ExchangeID)).empty()) return;
    if (!orderIdentityVerified_) {
        if (pendingTrades_.size() < 64) pendingTrades_.push_back(*trade);
        return;
    }
    verifiedTrade(*trade);
}
OrderResult OrderLifecycle::waitUntilCancelableOrDone(int timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!cv_.wait_for(lock, std::chrono::seconds(timeout), [this] { return readyToCancel_ || done_; }))
        fail("order status timeout before a cancelable or terminal callback");
    return snapshot();
}
OrderResult OrderLifecycle::waitForFill(int timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait_for(lock, std::chrono::seconds(timeout), [this] { return done_; });
    return snapshot();
}
bool OrderLifecycle::beginCancellation(bool allowWithoutQueueing) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (cancelAttempted_ || (!readyToCancel_ && !allowWithoutQueueing)) return false;
    if (done_ && !(allowWithoutQueueing && residualUnknown_)) return false;
    done_ = false;
    cancelAttempted_ = true;
    return true;
}
OrderResult OrderLifecycle::current() {
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot();
}
void OrderLifecycle::cancellationSubmitted(int rc) {
    std::lock_guard<std::mutex> lock(mutex_);
    cancelResponseKnown_ = true;
    cancelSubmissionAccepted_ = rc == 0;
    if (rc != 0) {
        cancelRejected_ = true;
        fail("cancellation submission rejected; immediate_rc=" + std::to_string(rc));
    } else if (canceledObserved_ && !filledObserved_) {
        canceled();
    }
}
OrderResult OrderLifecycle::waitUntilDone(int timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!cv_.wait_for(lock, std::chrono::seconds(timeout), [this] { return done_; }))
        fail("cancellation result timeout; residual order state UNKNOWN; check the counter immediately");
    return snapshot();
}
OrderResult OrderLifecycle::waitUntilDoneAt(Clock::time_point deadline) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!cv_.wait_until(lock, deadline, [this] { return done_; }))
        fail("cancellation result timeout; residual order state UNKNOWN; check the counter immediately");
    return snapshot();
}
}
