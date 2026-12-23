#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "ThostFtdcUserApiStruct.h"
namespace sopt {
struct SessionSettings {
    std::string broker, user, password, appId, authCode;
    std::string traderFront, mdFront, flowDir;
    std::string userProductInfo = "CPPPT1.0";
    int timeoutSeconds = 30;
};

struct OrderSpec {
    std::string instrument, exchange;
    char direction = THOST_FTDC_D_Buy;
    char offset = THOST_FTDC_OF_Open;   // 股票期权:开仓/平仓
    char priceType = THOST_FTDC_OPT_LimitPrice;
    double price = 0;
    int volume = 1;
};

struct OrderSnapshot {
    std::string ref, instrument, exchange, systemId;
    char submitStatus = THOST_FTDC_OSS_InsertSubmitted;
    char status = THOST_FTDC_OST_Unknown;
    int originalVolume = 0, tradedVolume = 0, remainingVolume = 0;
    int errorId = 0;
    bool accepted = false, terminal = false, filled = false, canceled = false,
         cancelAttempted = false, cancelRejected = false, residualUnknown = false;
    std::string message;
};

struct SessionStats {
    std::uint64_t submitted = 0, cancelRequested = 0, rejected = 0, trades = 0, disconnects = 0;
};

// 股票期权 CTP 3.7.5 SDK 同步适配层(pimpl)。只做连接/查询/报单/撤单/改密,
// 跨进程每日/每秒风控计数由 runner 用 DailyOrderCounter 在外层包裹。
class CtpSession {
public:
    using Logger = std::function<void(const std::string&)>;
    explicit CtpSession(SessionSettings settings, Logger logger = {});
    ~CtpSession();
    CtpSession(const CtpSession&) = delete;
    CtpSession& operator=(const CtpSession&) = delete;

    // 交易端 connect+auth+login+account(+行情登录);失败抛出异常。
    void connect();
    void disconnect();
    bool connected() const;
    std::string tradingDay() const;

    std::vector<ctp_sopt::CThostFtdcInstrumentField> queryInstrument(const std::string& id = "");
    std::vector<ctp_sopt::CThostFtdcTradingAccountField> queryAccount();
    std::vector<ctp_sopt::CThostFtdcInvestorPositionField> queryPositions(const std::string& id = "");
    std::vector<ctp_sopt::CThostFtdcOrderField> queryOrders();
    std::vector<ctp_sopt::CThostFtdcTradeField> queryTrades();
    std::vector<ctp_sopt::CThostFtdcTransferSerialField> queryTransferSerials();
    // 一次性 ReqQryDepthMarketData,等待新鲜行情;超时抛异常。
    ctp_sopt::CThostFtdcDepthMarketDataField quote(const std::string& id, int timeoutSeconds = 0);

    ctp_sopt::CThostFtdcRspUserLoginField login() const;
    // 会话级递增 OrderRef(登录后从 MaxOrderRef+1 起),保证同一登录内每笔报单唯一。
    std::string nextOrderRef();
    ctp_sopt::CThostFtdcInputOrderField buildOrder(const OrderSpec&, const std::string& orderRef) const;
    // 不经过风控计数的原始报单通道(由 runner 在 DailyOrderCounter.submit 内调用)。
    int submitOrderRaw(ctp_sopt::CThostFtdcInputOrderField* req, int requestId);
    int submitActionRaw(ctp_sopt::CThostFtdcInputOrderActionField* req, int requestId);
    // 注册一张报单的生命周期,后续回报按 ref 关联。
    void registerOrder(const std::string& ref, bool fillGoal, const ctp_sopt::CThostFtdcOrderField& identifiers,
                       int expectedVolume = 1);

    OrderSnapshot current(const std::string& ref);
    OrderSnapshot waitOrder(const std::string& ref, std::function<bool(const OrderSnapshot&)> predicate, int timeoutSeconds = 0);
    OrderSnapshot waitTerminal(const std::string& ref, int timeoutSeconds = 0);
    void cancel(const std::string& ref);
    // 按柜台返回的委托记录撤单(用于清理在途挂单)。
    int cancelByOrder(const ctp_sopt::CThostFtdcOrderField& order);

    // 认证后登录旧密码(容忍 140),再用 ReqUserPasswordUpdate 改密。
    void changePassword(const std::string& newPassword);
    // 首次登录改密:认证→登录(容忍 ErrorID=140 首次须改密)→ReqUserPasswordUpdate。
    void changePasswordFirstLogin(const std::string& newPassword);
    SessionStats stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
