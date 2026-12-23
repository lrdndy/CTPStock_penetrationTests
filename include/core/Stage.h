#pragma once
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include "ThostFtdcUserApiStruct.h"
#include "core/Clock.h"
namespace sopt {
enum class Stage { Connect, Authenticate, Login, Settlement, Account };
enum class RequestIdPolicy { Strict, AllowZero };
const char* stageName(Stage s);

struct Result {
    bool ok = false, hasInfo = false, acceptedZeroRequestId = false;
    std::string reason;
    ctp_sopt::CThostFtdcRspInfoField info{};
    ctp_sopt::CThostFtdcRspUserLoginField login{};
    std::vector<ctp_sopt::CThostFtdcTradingAccountField> accounts;
};

// 一次只允许一个阶段在途;默认要求请求编号和阶段同时匹配。
// 已实测该股票期权行情前置把登录请求 1 的回调编号返回为 0,故仅 MD 登录显式兼容 0。
class State {
public:
    bool begin(Stage stage, int request, int timeout);
    void connected();
    void disconnected(int reason);
    void immediate(int rc);
    template <typename T> void response(Stage stage, T* data, ctp_sopt::CThostFtdcRspInfoField* info,
                                        int request, bool last,
                                        RequestIdPolicy policy = RequestIdPolicy::Strict);
    void error(ctp_sopt::CThostFtdcRspInfoField* info, int request, bool last,
               RequestIdPolicy policy = RequestIdPolicy::Strict);
    Result wait();
private:
    void finish(bool ok, const std::string& reason);
    bool matching(Stage stage, int request, RequestIdPolicy policy = RequestIdPolicy::Strict) const;
    std::mutex mutex_;
    std::condition_variable cv_;
    Stage stage_ = Stage::Connect;
    int request_ = 0;
    bool active_ = false, done_ = false, disconnected_ = false;
    int disconnectReason_ = 0;
    Clock::time_point deadline_{};
    Result result_;
};

// 通用阶段驱动:begin → submit → wait → report。
using LogFn = std::function<void(const std::string&)>;
bool report(const LogFn& log, const char* channel, Stage stage, int id, const Result& r);
template <typename Submit> bool runStage(State& state, const LogFn& log, const char* channel,
                                        Stage stage, int id, int timeout, Submit submit,
                                        Result* captured = nullptr) {
    log(std::string(channel) + " stage=" + stageName(stage) + " START request_id=" + std::to_string(id) +
        " timeout_seconds=" + std::to_string(timeout));
    if (state.begin(stage, id, timeout)) {
        const int rc = submit();
        state.immediate(rc);
        if (stage != Stage::Connect) log(std::string(channel) + " request_id=" + std::to_string(id) +
                                         " immediate_rc=" + std::to_string(rc) + " (submission only)");
    }
    const Result result = state.wait();
    if (captured) *captured = result;
    return report(log, channel, stage, id, result);
}
}
#include "core/Stage.ipp"
