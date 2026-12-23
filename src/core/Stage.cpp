#include "core/Stage.h"
#include "core/Field.h"
#include "core/Sdk.h"
#include <iomanip>
#include <sstream>
namespace sopt {
const char* stageName(Stage s) {
    switch (s) {
    case Stage::Connect: return "connect"; case Stage::Authenticate: return "authenticate";
    case Stage::Login: return "login"; case Stage::Settlement: return "settlement-confirm";
    case Stage::Account: return "query-account";
    }
    return "unknown";
}
bool State::begin(Stage stage, int request, int timeout) {
    std::lock_guard<std::mutex> lock(mutex_);
    stage_ = stage; request_ = request; active_ = true; done_ = false; result_ = {};
    deadline_ = Clock::now() + std::chrono::seconds(timeout);
    if (disconnected_) finish(false, "disconnected reason=" + std::to_string(disconnectReason_));
    return !done_;
}
void State::connected() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (matching(Stage::Connect, 0) && !disconnected_) finish(true, "front connected");
}
void State::disconnected(int reason) {
    std::lock_guard<std::mutex> lock(mutex_);
    disconnected_ = true; disconnectReason_ = reason;
    if (active_) finish(false, "disconnected reason=" + std::to_string(reason) + "; no application retry");
}
void State::immediate(int rc) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (rc != 0 && active_) finish(false, "request submission rejected; immediate_rc=" + std::to_string(rc));
}
void State::error(ctp_sopt::CThostFtdcRspInfoField* info, int request, bool last,
                  RequestIdPolicy policy) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!matching(stage_, request, policy)) return;
    result_.acceptedZeroRequestId = result_.acceptedZeroRequestId ||
        (policy == RequestIdPolicy::AllowZero && request == 0 && request_ != 0);
    if (info && info->ErrorID != 0) {
        result_.info = *info; result_.hasInfo = true; finish(false, "OnRspError");
    } else if (last) finish(false, "OnRspError without a nonzero error code; no valid business response");
}
Result State::wait() {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!cv_.wait_until(lock, deadline_, [this] { return done_; }))
        finish(false, "stage timeout; late replies ignored; no application retry");
    active_ = false;
    return result_;
}
bool report(const LogFn& log, const char* channel, Stage stage, int id, const Result& r) {
    std::string message = std::string(channel) + " stage=" + stageName(stage) + " request_id=" + std::to_string(id) +
        " status=" + (r.ok ? "PASS" : "FAIL") + " " + r.reason;
    if (r.acceptedZeroRequestId)
        message += "; callback_request_id=0 accepted for MD compatibility";
    if (r.hasInfo) message += " ErrorID=" + std::to_string(r.info.ErrorID) + " ErrorMsg=" + sdkMessage(r.info);
    log(message);
    if (r.ok && stage == Stage::Login) {
        log(std::string(channel) + " LOGIN_OK user=" + textField(r.login.UserID) +
            " broker=" + textField(r.login.BrokerID) + " trading_day=" + textField(r.login.TradingDay) +
            " login_time=" + textField(r.login.LoginTime) + " front_id=" + std::to_string(r.login.FrontID) +
            " session_id=" + std::to_string(r.login.SessionID));
    }
    if (r.ok && stage == Stage::Account) {
        log("TRADER account_query_rows=" + std::to_string(r.accounts.size()) +
            (r.accounts.empty() ? "; query completed empty (not proof of an available trading account)" : ""));
        for (const auto& a : r.accounts) {
            std::ostringstream line;
            line << "TRADER account=" << textField(a.AccountID) << " currency=" << textField(a.CurrencyID)
                 << " balance=" << std::fixed << std::setprecision(2) << a.Balance << " available=" << a.Available;
            log(line.str());
        }
    }
    return r.ok;
}
}
