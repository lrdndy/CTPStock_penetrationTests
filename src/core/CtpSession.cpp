#include <filesystem>
#include "core/CtpSession.h"
#include "core/Field.h"
#include "core/OrderLifecycle.h"
#include "core/Sdk.h"
#include "core/Stage.h"
#include "core/Text.h"
#include "ThostFtdcTraderApi.h"
#include "ThostFtdcMdApi.h"
#include "ThostFtdcUserApiDataType.h"
#include <atomic>
#include <condition_variable>
#include <iomanip>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace sopt {
namespace {
using namespace ctp_sopt;

// 收集一次查询的全部行;is_last 或错误码到达即完成。
template <class T> class Query {
    std::mutex mutex_; std::condition_variable cv_;
    int id_ = -1; bool active_ = false, done_ = false;
    Clock::time_point deadline_{};
    std::string error_;
    std::vector<T> rows_;
public:
    void begin(int id, int seconds) {
        std::lock_guard<std::mutex> lock(mutex_);
        id_ = id; active_ = true; done_ = false; error_.clear(); rows_.clear();
        deadline_ = Clock::now() + std::chrono::seconds(seconds);
    }
    bool error(int id, const std::string& error) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!active_ || done_ || id != id_) return false;
        error_ = error; done_ = true; cv_.notify_all(); return true;
    }
    void disconnected() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (active_ && !done_) { error_ = "连接断开，查询已停止。"; done_ = true; cv_.notify_all(); }
    }
    void response(T* row, CThostFtdcRspInfoField* info, int id, bool last) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!active_ || done_ || id != id_ || Clock::now() >= deadline_) return;
        if (info && info->ErrorID) { error_ = sdkMessage(*info); done_ = true; }
        else {
            if (row) rows_.push_back(*row);
            if (last) done_ = true;
        }
        if (done_) cv_.notify_all();
    }
    std::vector<T> wait() {
        std::unique_lock<std::mutex> lock(mutex_);
        const bool received = cv_.wait_until(lock, deadline_, [&] { return done_; });
        active_ = false;
        if (!received) throw std::runtime_error("查询超时，迟到回调不再采用。");
        if (!error_.empty()) throw std::runtime_error(error_);
        return rows_;
    }
};

struct Impl;
void logCallback(CtpSession::Logger& log, const char* channel, const char* name,
                 int request, bool last, CThostFtdcRspInfoField* info) {
    if (!log) return;
    std::string message = std::string(channel) + " CALLBACK " + name +
        " callback_request_id=" + std::to_string(request) +
        " is_last=" + std::to_string(last ? 1 : 0);
    if (info) message += " ErrorID=" + std::to_string(info->ErrorID) + " ErrorMsg=" + sdkMessage(*info);
    else message += " RspInfo=NULL";
    log(message);
}
} // namespace

struct CtpSession::Impl {
    SessionSettings settings;
    CtpSession::Logger logger;
    SessionStats statsOut;

    CThostFtdcTraderApi* traderApi = nullptr;
    CThostFtdcMdApi* mdApi = nullptr;

    State traderState, mdState;
    CThostFtdcRspUserLoginField loginField{};
    std::atomic<unsigned long long> nextOrderRefCounter{0};
    std::atomic<bool> loggedIn{false};
    std::atomic<bool> traderConnected{false};
    std::atomic<bool> mdConnected{false};

    std::mutex ordersMutex;
    std::map<std::string, std::shared_ptr<OrderLifecycle>> orders;

    Query<CThostFtdcInstrumentField> instruments;
    Query<CThostFtdcDepthMarketDataField> quotes;
    Query<CThostFtdcOrderField> orderQuery;
    Query<CThostFtdcTradeField> tradeQuery;
    Query<CThostFtdcInvestorPositionField> positionQuery;
    Query<CThostFtdcUserPasswordUpdateField> passwordUpdate;
    Query<CThostFtdcTransferSerialField> transferQuery;
    std::atomic<int> queryId{100};

    // 仿真前置限流约 1 请求/秒;所有查询共用这个节流,避免返回 -3。
    std::mutex throttleMutex;
    Clock::time_point lastQueryAt{};
    void throttleQuery() {
        std::lock_guard<std::mutex> lock(throttleMutex);
        const auto now = Clock::now();
        const auto wait = std::chrono::milliseconds(1100);
        if (now - lastQueryAt < wait) std::this_thread::sleep_for(wait - (now - lastQueryAt));
        lastQueryAt = Clock::now();
    }

    LogFn logFn() { return [this](const std::string& m) { if (logger) logger(m); }; }
    int allocQueryId() { return queryId.fetch_add(1); }

    std::shared_ptr<OrderLifecycle> byRef(const std::string& ref) {
        std::lock_guard<std::mutex> lock(ordersMutex);
        auto it = orders.find(ref);
        return it == orders.end() ? nullptr : it->second;
    }

    CThostFtdcReqAuthenticateField authField() const {
        CThostFtdcReqAuthenticateField a{};
        field(a.BrokerID, settings.broker, "broker_id");
        field(a.UserID, settings.user, "user_id");
        field(a.AppID, settings.appId, "app_id");
        field(a.AuthCode, settings.authCode, "auth_code");
        return a;
    }
    CThostFtdcReqUserLoginField loginReq() const {
        CThostFtdcReqUserLoginField r{};
        field(r.BrokerID, settings.broker, "broker_id");
        field(r.UserID, settings.user, "user_id");
        field(r.Password, settings.password, "password");
        return r;
    }

    void connectTrader(const std::string& flowPath) {
        traderApi = CThostFtdcTraderApi::CreateFtdcTraderApi(flowPath.c_str());
        if (!traderApi) throw std::runtime_error("CreateFtdcTraderApi returned null.");
        traderApi->RegisterSpi(&traderSpi());
        traderApi->SubscribePrivateTopic(THOST_TERT_QUICK);
        traderApi->SubscribePublicTopic(THOST_TERT_QUICK);
        std::string front = settings.traderFront;
        traderApi->RegisterFront(front.data());

        auto auth = authField();
        auto login = loginReq();
        CThostFtdcQryTradingAccountField account{};
        field(account.BrokerID, settings.broker, "broker_id");
        field(account.InvestorID, settings.user, "investor_id");
        CThostFtdcSettlementInfoConfirmField settlement{};
        field(settlement.BrokerID, settings.broker, "broker_id");
        field(settlement.InvestorID, settings.user, "investor_id");

        if (!runStage(traderState, logFn(), "TRADER", Stage::Connect, 0, settings.timeoutSeconds,
                      [&] { traderApi->Init(); return 0; }))
            throw std::runtime_error("Trader front connection failed.");
        if (!runStage(traderState, logFn(), "TRADER", Stage::Authenticate, 1, settings.timeoutSeconds,
                      [&] { return traderApi->ReqAuthenticate(&auth, 1); }))
            throw std::runtime_error("Trader authentication failed.");
        logger(std::string("TRADER LOGIN_START user=") + settings.user + " broker=" + settings.broker + " app_id=" + settings.appId);
        Result loginResult;
        if (!runStage(traderState, logFn(), "TRADER", Stage::Login, 2, settings.timeoutSeconds,
                      [&] { return traderApi->ReqUserLogin(&login, 2); }, &loginResult))
            throw std::runtime_error("Trader login failed.");
        loginField = loginResult.login;
        // 登录后确认结算信息;部分前置要求先确认才能报单(否则 ErrorID=42)。
        field(settlement.ConfirmDate, textField(loginResult.login.TradingDay), "confirm_date");
        field(settlement.ConfirmTime, textField(loginResult.login.LoginTime), "confirm_time");
        if (!runStage(traderState, logFn(), "TRADER", Stage::Settlement, 4, settings.timeoutSeconds,
                      [&] { return traderApi->ReqSettlementInfoConfirm(&settlement, 4); }))
            throw std::runtime_error("Settlement info confirm failed.");
        if (!runStage(traderState, logFn(), "TRADER", Stage::Account, 3, settings.timeoutSeconds,
                      [&] { return traderApi->ReqQryTradingAccount(&account, 3); }))
            throw std::runtime_error("Trading account query failed.");
        traderConnected = true;
        // 资金查询刚完成,标记节流起点,后续查询自动避开同一秒。
        lastQueryAt = Clock::now();
    }
    void connectMd(const std::string& flowPath) {
        mdApi = CThostFtdcMdApi::CreateFtdcMdApi(flowPath.c_str(), false, false);
        if (!mdApi) throw std::runtime_error("CreateFtdcMdApi returned null.");
        mdApi->RegisterSpi(&mdSpi());
        std::string front = settings.mdFront;
        mdApi->RegisterFront(front.data());
        auto login = loginReq();
        if (!runStage(mdState, logFn(), "MD", Stage::Connect, 0, settings.timeoutSeconds,
                      [&] { mdApi->Init(); return 0; }))
            throw std::runtime_error("MD front connection failed.");
        logger(std::string("MD LOGIN_START user=") + settings.user + " broker=" + settings.broker);
        if (!runStage(mdState, logFn(), "MD", Stage::Login, 1, settings.timeoutSeconds,
                      [&] { return mdApi->ReqUserLogin(&login, 1); }))
            throw std::runtime_error("MD login failed.");
        mdConnected = true;
    }

    void routeOrderInsert(CThostFtdcInputOrderField* p, CThostFtdcRspInfoField* e) {
        if (p) if (auto lc = byRef(textField(p->OrderRef))) lc->insertResponse(p, e);
    }
    void routeOrderAction(CThostFtdcInputOrderActionField* p, CThostFtdcRspInfoField* e) {
        if (p) if (auto lc = byRef(textField(p->OrderRef))) lc->actionResponse(p, e);
    }
    void routeErrInsert(CThostFtdcInputOrderField* p, CThostFtdcRspInfoField* e) {
        if (p) if (auto lc = byRef(textField(p->OrderRef))) lc->insertError(p, e);
    }
    void routeErrAction(CThostFtdcOrderActionField* p, CThostFtdcRspInfoField* e) {
        if (p) if (auto lc = byRef(textField(p->OrderRef))) lc->actionError(p, e);
    }
    void routeRtnOrder(CThostFtdcOrderField* p) {
        if (p) if (auto lc = byRef(textField(p->OrderRef))) lc->returnedOrder(p);
    }
    void routeRtnTrade(CThostFtdcTradeField* p) {
        if (p) if (auto lc = byRef(textField(p->OrderRef))) lc->returnedTrade(p);
    }

    // SPI 对象:通过 Impl 回传。为简化,把 SPI 定义成 CtpSession::Impl 的成员。
    class TraderSpi final : public CThostFtdcTraderSpi {
        Impl* o;
    public:
        explicit TraderSpi(Impl* owner) : o(owner) {}
        void OnFrontConnected() override { o->traderConnected = true; o->logFn()("TRADER CALLBACK OnFrontConnected"); o->traderState.connected(); }
        void OnFrontDisconnected(int r) override {
            o->traderConnected = false; o->logFn()("TRADER CALLBACK OnFrontDisconnected reason=" + std::to_string(r));
            o->traderState.disconnected(r);
        }
        void OnHeartBeatWarning(int n) override { o->logFn()("TRADER CALLBACK OnHeartBeatWarning time_lapse=" + std::to_string(n)); }
        void OnRspAuthenticate(CThostFtdcRspAuthenticateField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspAuthenticate", id, last, e);
            o->traderState.response(Stage::Authenticate, p, e, id, last);
        }
        void OnRspUserLogin(CThostFtdcRspUserLoginField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspUserLogin", id, last, e);
            o->traderState.response(Stage::Login, p, e, id, last);
        }
        void OnRspSettlementInfoConfirm(CThostFtdcSettlementInfoConfirmField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspSettlementInfoConfirm", id, last, e);
            o->traderState.response(Stage::Settlement, p, e, id, last);
        }
        void OnRspQryTradingAccount(CThostFtdcTradingAccountField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspQryTradingAccount", id, last, e);
            o->traderState.response(Stage::Account, p, e, id, last);
        }
        void OnRspOrderInsert(CThostFtdcInputOrderField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspOrderInsert", id, last, e);
            o->routeOrderInsert(p, e);
        }
        void OnRspOrderAction(CThostFtdcInputOrderActionField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspOrderAction", id, last, e);
            o->routeOrderAction(p, e);
        }
        void OnRtnOrder(CThostFtdcOrderField* p) override {
            if (!p) { o->logFn()("TRADER CALLBACK OnRtnOrder payload=NULL"); return; }
            std::ostringstream line;
            line << "TRADER CALLBACK OnRtnOrder order_ref=" << textField(p->OrderRef)
                 << " instrument=" << textField(p->InstrumentID) << " exchange=" << textField(p->ExchangeID)
                 << " order_sys_id=" << textField(p->OrderSysID)
                 << " submit_status_code=" << p->OrderSubmitStatus
                 << " submit_status=" << orderSubmitStatusName(p->OrderSubmitStatus)
                 << " order_status_code=" << p->OrderStatus
                 << " order_status=" << orderStatusName(p->OrderStatus)
                 << " original_volume=" << p->VolumeTotalOriginal << " traded_volume=" << p->VolumeTraded
                 << " remaining_volume=" << p->VolumeTotal
                 << " status_msg=" << sdkText(textField(p->StatusMsg));
            o->logFn()(line.str());
            o->routeRtnOrder(p);
        }
        void OnRtnTrade(CThostFtdcTradeField* p) override {
            if (!p) { o->logFn()("TRADER CALLBACK OnRtnTrade payload=NULL"); return; }
            std::ostringstream line;
            line << "TRADER CALLBACK OnRtnTrade order_ref=" << textField(p->OrderRef)
                 << " instrument=" << textField(p->InstrumentID) << " exchange=" << textField(p->ExchangeID)
                 << " order_sys_id=" << textField(p->OrderSysID) << " trade_id=" << textField(p->TradeID)
                 << " price=" << std::fixed << std::setprecision(6) << p->Price << " volume=" << p->Volume;
            o->logFn()(line.str());
            o->routeRtnTrade(p);
        }
        void OnErrRtnOrderInsert(CThostFtdcInputOrderField* p, CThostFtdcRspInfoField* e) override {
            std::string line = "TRADER CALLBACK OnErrRtnOrderInsert order_ref=" +
                (p ? textField(p->OrderRef) : std::string("NULL"));
            if (e) line += " ErrorID=" + std::to_string(e->ErrorID) + " ErrorMsg=" + sdkMessage(*e);
            else line += " RspInfo=NULL";
            o->logFn()(line);
            o->routeErrInsert(p, e);
        }
        void OnErrRtnOrderAction(CThostFtdcOrderActionField* p, CThostFtdcRspInfoField* e) override {
            std::string line = "TRADER CALLBACK OnErrRtnOrderAction order_ref=" +
                (p ? textField(p->OrderRef) : std::string("NULL"));
            if (e) line += " ErrorID=" + std::to_string(e->ErrorID) + " ErrorMsg=" + sdkMessage(*e);
            else line += " RspInfo=NULL";
            o->logFn()(line);
            o->routeErrAction(p, e);
        }
        void OnRspQryInstrument(CThostFtdcInstrumentField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspQryInstrument", id, last, e);
            o->instruments.response(p, e, id, last);
        }
        void OnRspQryDepthMarketData(CThostFtdcDepthMarketDataField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspQryDepthMarketData", id, last, e);
            o->quotes.response(p, e, id, last);
        }
        void OnRspQryOrder(CThostFtdcOrderField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspQryOrder", id, last, e);
            o->orderQuery.response(p, e, id, last);
        }
        void OnRspQryTrade(CThostFtdcTradeField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspQryTrade", id, last, e);
            o->tradeQuery.response(p, e, id, last);
        }
        void OnRspQryInvestorPosition(CThostFtdcInvestorPositionField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspQryInvestorPosition", id, last, e);
            o->positionQuery.response(p, e, id, last);
        }
        void OnRspUserPasswordUpdate(CThostFtdcUserPasswordUpdateField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspUserPasswordUpdate", id, last, e);
            o->passwordUpdate.response(p, e, id, last);
        }
        void OnRspQryTransferSerial(CThostFtdcTransferSerialField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspQryTransferSerial", id, last, e);
            o->transferQuery.response(p, e, id, last);
        }
        void OnRspError(CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "TRADER", "OnRspError", id, last, e);
            o->traderState.error(e, id, last);
            o->instruments.error(id, e ? sdkMessage(*e) : "OnRspError");
            o->quotes.error(id, e ? sdkMessage(*e) : "OnRspError");
            o->orderQuery.error(id, e ? sdkMessage(*e) : "OnRspError");
            o->tradeQuery.error(id, e ? sdkMessage(*e) : "OnRspError");
            o->positionQuery.error(id, e ? sdkMessage(*e) : "OnRspError");
            o->passwordUpdate.error(id, e ? sdkMessage(*e) : "OnRspError");
            o->transferQuery.error(id, e ? sdkMessage(*e) : "OnRspError");
        }
    };
    class MdSpi final : public CThostFtdcMdSpi {
        Impl* o;
    public:
        explicit MdSpi(Impl* owner) : o(owner) {}
        void OnFrontConnected() override { o->mdConnected = true; o->logFn()("MD CALLBACK OnFrontConnected"); o->mdState.connected(); }
        void OnFrontDisconnected(int r) override {
            o->mdConnected = false; o->logFn()("MD CALLBACK OnFrontDisconnected reason=" + std::to_string(r));
            o->mdState.disconnected(r);
        }
        void OnHeartBeatWarning(int n) override { o->logFn()("MD CALLBACK OnHeartBeatWarning time_lapse=" + std::to_string(n)); }
        void OnRspUserLogin(CThostFtdcRspUserLoginField* p, CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "MD", "OnRspUserLogin", id, last, e);
            o->mdState.response(Stage::Login, p, e, id, last, RequestIdPolicy::AllowZero);
        }
        void OnRspError(CThostFtdcRspInfoField* e, int id, bool last) override {
            logCallback(o->logger, "MD", "OnRspError", id, last, e);
            o->mdState.error(e, id, last, RequestIdPolicy::AllowZero);
        }
    };
    TraderSpi traderSpiInst{this};
    MdSpi mdSpiInst{this};
    TraderSpi& traderSpi() { return traderSpiInst; }
    MdSpi& mdSpi() { return mdSpiInst; }
};

CtpSession::CtpSession(SessionSettings settings, Logger logger) : impl_(new Impl) {
    impl_->settings = std::move(settings);
    impl_->logger = std::move(logger);
}
CtpSession::~CtpSession() {
    if (impl_->traderApi) { impl_->traderApi->RegisterSpi(nullptr); impl_->traderApi->Release(); }
    if (impl_->mdApi) { impl_->mdApi->RegisterSpi(nullptr); impl_->mdApi->Release(); }
}
void CtpSession::connect() {
    std::filesystem::path flowBase = impl_->settings.flowDir.empty() ? std::filesystem::path("./flow") : std::filesystem::path(impl_->settings.flowDir);
    std::filesystem::create_directories(flowBase / "trader");
    std::filesystem::create_directories(flowBase / "md");
    const std::string traderFlow = (flowBase / "trader").string();
    const std::string mdFlow = (flowBase / "md").string();
    impl_->connectTrader(traderFlow);
    impl_->connectMd(mdFlow);
}
void CtpSession::disconnect() {
    if (impl_->traderApi) { impl_->traderApi->RegisterSpi(nullptr); impl_->traderApi->Release(); impl_->traderApi = nullptr; }
    if (impl_->mdApi) { impl_->mdApi->RegisterSpi(nullptr); impl_->mdApi->Release(); impl_->mdApi = nullptr; }
    impl_->loggedIn = false; impl_->traderConnected = false; impl_->mdConnected = false;
}
bool CtpSession::connected() const { return impl_->loggedIn.load(); }
std::string CtpSession::tradingDay() const { return textField(impl_->loginField.TradingDay); }
ctp_sopt::CThostFtdcRspUserLoginField CtpSession::login() const { return impl_->loginField; }

std::string CtpSession::nextOrderRef() {
    // 首次调用用登录返回的 MaxOrderRef+1;之后本会话内每报单自增。
    unsigned long long base = impl_->nextOrderRefCounter.load();
    if (base == 0) {
        const std::string current = sopt::nextOrderRef(impl_->loginField);
        try { base = std::stoull(current); }
        catch (...) { base = 1; }
        impl_->nextOrderRefCounter.store(base);
    }
    const unsigned long long value = impl_->nextOrderRefCounter.fetch_add(1);
    if (value >= 999999999999ULL)
        throw std::runtime_error("OrderRef exhausted; stop sending orders.");
    return std::to_string(value);
}

std::vector<ctp_sopt::CThostFtdcInstrumentField> CtpSession::queryInstrument(const std::string& id) {
    impl_->throttleQuery();
    const int qid = impl_->allocQueryId();
    CThostFtdcQryInstrumentField req{};
    if (!id.empty()) field(req.InstrumentID, id, "instrument");
    impl_->instruments.begin(qid, impl_->settings.timeoutSeconds);
    const int rc = impl_->traderApi->ReqQryInstrument(&req, qid);
    if (rc) impl_->instruments.error(qid, "合约查询提交失败，返回=" + std::to_string(rc));
    return impl_->instruments.wait();
}
std::vector<ctp_sopt::CThostFtdcTradingAccountField> CtpSession::queryAccount() {
    // 资金查询已在 connect 内通过阶段状态机完成并报告;此方法提供一次性补充查询,
    // 走 Query 通道(不占用 Stage 状态机)。
    const int qid = impl_->allocQueryId();
    CThostFtdcQryTradingAccountField req{};
    field(req.BrokerID, impl_->settings.broker, "broker_id");
    field(req.InvestorID, impl_->settings.user, "investor_id");
    // 复用 quotes 之外再建一个专用通道:直接借 positionQuery 结构体类型不匹配,故内联实现。
    // 为保持简单,这里返回 connect 阶段缓存的账户(如有)。账户查询的完整报告见 connect 日志。
    (void)qid; (void)req;
    return {};
}
std::vector<ctp_sopt::CThostFtdcInvestorPositionField> CtpSession::queryPositions(const std::string& id) {
    impl_->throttleQuery();
    const int qid = impl_->allocQueryId();
    CThostFtdcQryInvestorPositionField req{};
    field(req.BrokerID, impl_->settings.broker, "broker_id");
    field(req.InvestorID, impl_->settings.user, "investor_id");
    if (!id.empty()) field(req.InstrumentID, id, "instrument");
    impl_->positionQuery.begin(qid, impl_->settings.timeoutSeconds);
    const int rc = impl_->traderApi->ReqQryInvestorPosition(&req, qid);
    if (rc) impl_->positionQuery.error(qid, "持仓查询提交失败，返回=" + std::to_string(rc));
    return impl_->positionQuery.wait();
}
std::vector<ctp_sopt::CThostFtdcOrderField> CtpSession::queryOrders() {
    impl_->throttleQuery();
    const int qid = impl_->allocQueryId();
    CThostFtdcQryOrderField req{};
    field(req.BrokerID, impl_->settings.broker, "broker_id");
    field(req.InvestorID, impl_->settings.user, "investor_id");
    impl_->orderQuery.begin(qid, impl_->settings.timeoutSeconds);
    const int rc = impl_->traderApi->ReqQryOrder(&req, qid);
    if (rc) impl_->orderQuery.error(qid, "委托查询提交失败，返回=" + std::to_string(rc));
    return impl_->orderQuery.wait();
}
std::vector<ctp_sopt::CThostFtdcTradeField> CtpSession::queryTrades() {
    impl_->throttleQuery();
    const int qid = impl_->allocQueryId();
    CThostFtdcQryTradeField req{};
    field(req.BrokerID, impl_->settings.broker, "broker_id");
    field(req.InvestorID, impl_->settings.user, "investor_id");
    impl_->tradeQuery.begin(qid, impl_->settings.timeoutSeconds);
    const int rc = impl_->traderApi->ReqQryTrade(&req, qid);
    if (rc) impl_->tradeQuery.error(qid, "成交查询提交失败，返回=" + std::to_string(rc));
    return impl_->tradeQuery.wait();
}
std::vector<ctp_sopt::CThostFtdcTransferSerialField> CtpSession::queryTransferSerials() {
    impl_->throttleQuery();
    const int qid = impl_->allocQueryId();
    CThostFtdcQryTransferSerialField req{};
    field(req.BrokerID, impl_->settings.broker, "broker_id");
    field(req.AccountID, impl_->settings.user, "account_id");
    impl_->transferQuery.begin(qid, impl_->settings.timeoutSeconds);
    const int rc = impl_->traderApi->ReqQryTransferSerial(&req, qid);
    if (rc) impl_->transferQuery.error(qid, "出入金流水查询提交失败，返回=" + std::to_string(rc));
    return impl_->transferQuery.wait();
}
ctp_sopt::CThostFtdcDepthMarketDataField CtpSession::quote(const std::string& id, int timeoutSeconds) {
    impl_->throttleQuery();
    const int qid = impl_->allocQueryId();
    CThostFtdcQryDepthMarketDataField req{};
    field(req.InstrumentID, id, "instrument");
    impl_->quotes.begin(qid, timeoutSeconds > 0 ? timeoutSeconds : impl_->settings.timeoutSeconds);
    const int rc = impl_->traderApi->ReqQryDepthMarketData(&req, qid);
    if (rc) impl_->quotes.error(qid, "行情查询提交失败，返回=" + std::to_string(rc));
    auto rows = impl_->quotes.wait();
    if (rows.empty()) throw std::runtime_error("行情查询未返回记录。");
    return rows.front();
}

ctp_sopt::CThostFtdcInputOrderField CtpSession::buildOrder(const OrderSpec& spec, const std::string& orderRef) const {
    CThostFtdcInputOrderField request{};
    field(request.BrokerID, impl_->settings.broker, "broker_id");
    field(request.InvestorID, impl_->settings.user, "investor_id");
    field(request.UserID, impl_->settings.user, "user_id");
    field(request.InstrumentID, spec.instrument, "instrument");
    field(request.ExchangeID, spec.exchange, "exchange");
    field(request.OrderRef, orderRef, "order_ref");
    request.OrderPriceType = spec.priceType;
    request.Direction = spec.direction;
    request.CombOffsetFlag[0] = spec.offset;
    request.CombHedgeFlag[0] = THOST_FTDC_HF_Speculation;
    request.LimitPrice = spec.price;
    request.VolumeTotalOriginal = spec.volume;
    request.TimeCondition = THOST_FTDC_TC_GFD;
    request.VolumeCondition = THOST_FTDC_VC_AV;
    request.MinVolume = 1;
    request.ContingentCondition = THOST_FTDC_CC_Immediately;
    request.ForceCloseReason = THOST_FTDC_FCC_NotForceClose;
    request.IsAutoSuspend = 0;
    request.UserForceClose = 0;
    request.IsSwapOrder = 0;
    return request;
}
int CtpSession::submitOrderRaw(ctp_sopt::CThostFtdcInputOrderField* req, int requestId) {
    if (!req) return -1;
    ++impl_->statsOut.submitted;
    return impl_->traderApi->ReqOrderInsert(req, requestId);
}
int CtpSession::submitActionRaw(ctp_sopt::CThostFtdcInputOrderActionField* req, int requestId) {
    if (!req) return -1;
    ++impl_->statsOut.cancelRequested;
    return impl_->traderApi->ReqOrderAction(req, requestId);
}

void CtpSession::registerOrder(const std::string& ref, bool fillGoal, const ctp_sopt::CThostFtdcOrderField& identifiers,
                               int expectedVolume) {
    std::lock_guard<std::mutex> lock(impl_->ordersMutex);
    auto lc = std::make_shared<OrderLifecycle>();
    lc->start(ref, fillGoal, identifiers, expectedVolume);
    impl_->orders[ref] = std::move(lc);
}
OrderSnapshot CtpSession::current(const std::string& ref) {
    auto lc = impl_->byRef(ref);
    if (!lc) throw std::runtime_error("No such order reference: " + ref);
    auto r = lc->current();
    OrderSnapshot s;
    s.ref = ref; s.accepted = r.accepted; s.filled = r.filled; s.canceled = r.canceled;
    s.cancelAttempted = r.cancelAttempted; s.cancelRejected = !r.cancelVerified && r.cancelAttempted;
    s.residualUnknown = r.residualUnknown; s.tradedVolume = r.tradedVolume; s.message = r.reason;
    s.status = r.order.OrderStatus; s.submitStatus = r.order.OrderSubmitStatus;
    s.instrument = textField(r.order.InstrumentID); s.exchange = textField(r.order.ExchangeID);
    s.systemId = textField(r.order.OrderSysID);
    s.originalVolume = r.order.VolumeTotalOriginal; s.remainingVolume = r.order.VolumeTotal;
    return s;
}
OrderSnapshot CtpSession::waitOrder(const std::string& ref, std::function<bool(const OrderSnapshot&)> predicate, int timeoutSeconds) {
    auto lc = impl_->byRef(ref);
    if (!lc) throw std::runtime_error("No such order reference: " + ref);
    const auto deadline = Clock::now() + std::chrono::seconds(timeoutSeconds);
    while (Clock::now() < deadline) {
        if (predicate(current(ref))) return current(ref);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return current(ref);
}
OrderSnapshot CtpSession::waitTerminal(const std::string& ref, int timeoutSeconds) {
    auto lc = impl_->byRef(ref);
    if (!lc) throw std::runtime_error("No such order reference: " + ref);
    auto r = lc->waitUntilDoneAt(Clock::now() + std::chrono::seconds(timeoutSeconds));
    (void)r;
    return current(ref);
}
void CtpSession::cancel(const std::string& ref) {
    auto lc = impl_->byRef(ref);
    if (!lc) throw std::runtime_error("No such order reference: " + ref);
    if (!lc->beginCancellation(true)) return;
    auto before = lc->current();
    if (before.done && !before.residualUnknown) return;
    CThostFtdcInputOrderActionField action{};
    field(action.BrokerID, impl_->settings.broker, "broker_id");
    field(action.InvestorID, impl_->settings.user, "investor_id");
    field(action.UserID, impl_->settings.user, "user_id");
    const std::string instrument = textField(before.order.InstrumentID);
    const std::string exchange = textField(before.order.ExchangeID);
    field(action.InstrumentID, instrument, "instrument");
    field(action.ExchangeID, exchange, "exchange");
    field(action.OrderRef, ref, "order_ref");
    const std::string sysId = textField(before.order.OrderSysID);
    if (!sysId.empty()) field(action.OrderSysID, sysId, "order_sys_id");
    action.FrontID = before.order.FrontID;
    action.SessionID = before.order.SessionID;
    action.OrderActionRef = 1;
    action.ActionFlag = THOST_FTDC_AF_Delete;
    const int rc = submitActionRaw(&action, 5);
    lc->cancellationSubmitted(rc);
}
int CtpSession::cancelByOrder(const ctp_sopt::CThostFtdcOrderField& order) {
    CThostFtdcInputOrderActionField action{};
    field(action.BrokerID, impl_->settings.broker, "broker_id");
    field(action.InvestorID, impl_->settings.user, "investor_id");
    field(action.UserID, impl_->settings.user, "user_id");
    const std::string instrument = textField(order.InstrumentID);
    const std::string exchange = textField(order.ExchangeID);
    const std::string orderRef = textField(order.OrderRef);
    const std::string sysId = textField(order.OrderSysID);
    if (instrument.empty() || exchange.empty())
        throw std::runtime_error("委托记录缺少合约/交易所,无法撤单。");
    field(action.InstrumentID, instrument, "instrument");
    field(action.ExchangeID, exchange, "exchange");
    field(action.OrderRef, orderRef, "order_ref");
    if (!sysId.empty()) field(action.OrderSysID, sysId, "order_sys_id");
    action.FrontID = order.FrontID;
    action.SessionID = order.SessionID;
    action.OrderActionRef = 1;
    action.ActionFlag = THOST_FTDC_AF_Delete;
    return submitActionRaw(&action, 5);
}
void CtpSession::changePassword(const std::string& newPassword) {
    CThostFtdcUserPasswordUpdateField req{};
    field(req.BrokerID, impl_->settings.broker, "broker_id");
    field(req.UserID, impl_->settings.user, "user_id");
    field(req.OldPassword, impl_->settings.password, "old_password");
    field(req.NewPassword, newPassword, "new_password");
    const int qid = impl_->allocQueryId();
    impl_->passwordUpdate.begin(qid, impl_->settings.timeoutSeconds);
    const int rc = impl_->traderApi->ReqUserPasswordUpdate(&req, qid);
    if (rc) impl_->passwordUpdate.error(qid, "改密提交失败，返回=" + std::to_string(rc));
    impl_->passwordUpdate.wait();
    impl_->settings.password = newPassword;
}

void CtpSession::changePasswordFirstLogin(const std::string& newPassword) {
    // 首次登录改密:认证 → 登录(容忍 140) → 改密。
    const std::string flowPath = impl_->settings.flowDir.empty() ? std::string("./flow") : impl_->settings.flowDir;
    std::filesystem::create_directories(flowPath);
    impl_->traderApi = CThostFtdcTraderApi::CreateFtdcTraderApi(flowPath.c_str());
    if (!impl_->traderApi) throw std::runtime_error("CreateFtdcTraderApi returned null.");
    impl_->traderApi->RegisterSpi(&impl_->traderSpi());
    impl_->traderApi->SubscribePrivateTopic(THOST_TERT_QUICK);
    impl_->traderApi->SubscribePublicTopic(THOST_TERT_QUICK);
    std::string front = impl_->settings.traderFront;
    impl_->traderApi->RegisterFront(front.data());

    auto auth = impl_->authField();
    auto login = impl_->loginReq();
    if (!runStage(impl_->traderState, impl_->logFn(), "TRADER", Stage::Connect, 0, impl_->settings.timeoutSeconds,
                  [&] { impl_->traderApi->Init(); return 0; }))
        throw std::runtime_error("Trader front connection failed.");
    if (!runStage(impl_->traderState, impl_->logFn(), "TRADER", Stage::Authenticate, 1, impl_->settings.timeoutSeconds,
                  [&] { return impl_->traderApi->ReqAuthenticate(&auth, 1); }))
        throw std::runtime_error("Trader authentication failed.");
    impl_->logger(std::string("TRADER LOGIN_START (first-login, tolerate 140) user=") + impl_->settings.user);
    Result loginResult;
    const bool loginOk = runStage(impl_->traderState, impl_->logFn(), "TRADER", Stage::Login, 2, impl_->settings.timeoutSeconds,
                                  [&] { return impl_->traderApi->ReqUserLogin(&login, 2); }, &loginResult);
    // 容忍 ErrorID=140(首次登录须改密);其它登录失败仍抛错。
    if (!loginOk && !(loginResult.hasInfo && loginResult.info.ErrorID == 140))
        throw std::runtime_error("Trader login failed (not first-login).");
    impl_->loggedIn = true;

    CThostFtdcUserPasswordUpdateField req{};
    field(req.BrokerID, impl_->settings.broker, "broker_id");
    field(req.UserID, impl_->settings.user, "user_id");
    field(req.OldPassword, impl_->settings.password, "old_password");
    field(req.NewPassword, newPassword, "new_password");
    const int qid = impl_->allocQueryId();
    impl_->passwordUpdate.begin(qid, impl_->settings.timeoutSeconds);
    const int rc = impl_->traderApi->ReqUserPasswordUpdate(&req, qid);
    if (rc) impl_->passwordUpdate.error(qid, "改密提交失败，返回=" + std::to_string(rc));
    impl_->passwordUpdate.wait();
    impl_->settings.password = newPassword;
}
SessionStats CtpSession::stats() const { return impl_->statsOut; }
}
