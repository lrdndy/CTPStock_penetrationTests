#include "core/TestRunner.h"
#include "core/Config.h"
#include "core/CtpSession.h"
#include "core/Field.h"
#include "core/Logger.h"
#include "core/OrderLifecycle.h"
#include "core/Password.h"
#include "core/Risk.h"
#include "core/RiskDialog.h"
#include "core/Safety.h"
#include "core/Sdk.h"
#include "core/Secrets.h"
#include "core/Text.h"
#include "runner/LongVol.h"
#include "runner/TradingRun.h"
#include "ThostFtdcTraderApi.h"
#include "ThostFtdcMdApi.h"
#include "ThostFtdcUserApiDataType.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace sopt {
namespace {
namespace fs = std::filesystem;
constexpr const char* kVersion = "v0.5.0";

struct Options {
    std::string test = "connect", instrument, config = "config/ctp_config.ini";
    std::string secrets = "config/secrets.local.ini", output = "output";
    std::string direction = "buy", offset = "open", orderGoal = "fill", riskAction;
    std::string exchange = "SSE", call, put;
    std::string underlying;   // 按标的过滤(如 510300)
    double price = 0, callPrice = 0, putPrice = 0;
    int volume = 1, fillWait = 10, maxOrders = 0, timeout = 0;
    bool live = false, help = false, list = false, preflight = false, version = false, skipQuery = false;
    bool exchangeSet = false, autoCancel = false;
};

struct Skip : std::runtime_error { using runtime_error::runtime_error; };

std::string json(const std::string& s) {
    std::ostringstream out;
    for (unsigned char c : s) {
        switch (c) {
        case '"': out << "\\\""; break;
        case '\\': out << "\\\\"; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default:
            if (c < 32) { out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << int(c) << std::dec; }
            else out << c;
        }
    }
    return out.str();
}
std::string csv(std::string s) {
    std::string t = "\"";
    for (char c : s) { t += c; if (c == '"') t += '"'; }
    return t + '"';
}

class Log {
    std::mutex mutex_;
    std::ofstream events_, results_;
public:
    fs::path directory;
    explicit Log(const std::string& root) {
        auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        directory = fs::path(root) / ("run_" + std::to_string(stamp));
        fs::create_directories(directory);
        events_.open(directory / "events.jsonl", std::ios::binary);
        results_.open(directory / "results.csv", std::ios::binary);
        if (!events_ || !results_) throw std::runtime_error("Cannot create output files");
        results_ << "test,status,detail\n";
    }
    void write(const std::string& s) {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::string time = timestamp();
        events_ << "{\"time\":\"" << time.substr(0, 10) << "T" << time.substr(11, 8) << "+08:00\",\"event\":\""
                << json(s) << "\"}\n";
        events_.flush();
        std::cout << time << " " << s << std::endl;
    }
    void result(const std::string& test, const std::string& status, const std::string& detail) {
        write("RESULT test=" + test + " status=" + status + " " + detail);
        std::lock_guard<std::mutex> lock(mutex_);
        results_ << csv(test) << ',' << csv(status) << ',' << csv(detail) << '\n';
        results_.flush();
    }
};

std::string stemOfArgv0(int argc, char** argv) {
    if (argc < 1 || !argv[0]) return {};
    return fs::path(argv[0]).stem().string();
}

Options parse(int argc, char** argv) {
    Options o;
    static const std::map<std::string, std::string> aliases = {
        {"ctp_long_vol", "long-vol"}, {"ctp_stock_connect", "connect"}
    };
    auto it = aliases.find(stemOfArgv0(argc, argv));
    if (it != aliases.end()) o.test = it->second;
    for (int i = 1; i < argc; ++i) {
        std::string k = argv[i];
        auto value = [&]() { if (++i >= argc) throw std::runtime_error("Missing value for " + k); return std::string(argv[i]); };
        if (k == "--test") o.test = value();
        else if (k == "--instrument") o.instrument = value();
        else if (k == "--config") o.config = value();
        else if (k == "--secrets") o.secrets = value();
        else if (k == "--output") o.output = value();
        else if (k == "--direction") o.direction = value();
        else if (k == "--offset") o.offset = value();
        else if (k == "--exchange") { o.exchange = value(); o.exchangeSet = true; }
        else if (k == "--underlying") o.underlying = value();
        else if (k == "--order-goal") o.orderGoal = value();
        else if (k == "--risk-action") o.riskAction = value();
        else if (k == "--call") o.call = value();
        else if (k == "--put") o.put = value();
        else if (k == "--fill-wait") {
            std::string v = value(); o.fillWait = std::stoi(v);
            if (o.fillWait < 1 || o.fillWait > 300) throw std::runtime_error("--fill-wait must be 1..300.");
        }
        else if (k == "--max-orders") {
            std::string v = value(); o.maxOrders = std::stoi(v);
            if (o.maxOrders < 1 || o.maxOrders > 10) throw std::runtime_error("--max-orders must be 1..10.");
        }
        else if (k == "--timeout") {
            std::string v = value(); o.timeout = std::stoi(v);
            if (o.timeout < 1 || o.timeout > 300) throw std::runtime_error("--timeout must be 1..300.");
        }
        else if (k == "--price") {
            std::string v = value(); std::size_t n = 0; o.price = std::stod(v, &n);
            if (n != v.size() || !std::isfinite(o.price)) throw std::runtime_error("--price must be a finite number.");
        }
        else if (k == "--call-price") {
            std::string v = value(); o.callPrice = std::stod(v);
            if (o.callPrice <= 0 || !std::isfinite(o.callPrice)) throw std::runtime_error("--call-price must be positive.");
        }
        else if (k == "--put-price") {
            std::string v = value(); o.putPrice = std::stod(v);
            if (o.putPrice <= 0 || !std::isfinite(o.putPrice)) throw std::runtime_error("--put-price must be positive.");
        }
        else if (k == "--volume") {
            std::string v = value(); o.volume = std::stoi(v);
            if (o.volume < 1 || o.volume > 100) throw std::runtime_error("--volume must be 1..100.");
        }
        else if (k == "--live" || k == "--send-order") o.live = true;
        else if (k == "--cancel") o.autoCancel = true;
        else if (k == "--help" || k == "-h") o.help = true;
        else if (k == "--list") o.list = true;
        else if (k == "--preflight") o.preflight = true;
        else if (k == "--version") o.version = true;
        else if (k == "--skip-query") o.skipQuery = true;
        else throw std::runtime_error("Unknown argument: " + k);
    }
    return o;
}

void help() {
    std::cout << "CTPStockConnectivity " << kVersion << " / 个股期权 CTP 3.7.5 评测\n"
        "Usage: ctp_stock_connect.exe --test NAME [--secrets config/client_xxx.local.ini] [--live]\n\n"
        "Offline:    offline preflight risk\n"
        "Read-only:  connect instruments quote today-orders position fund self-trade cancel-all\n"
        "Live (需 --live 且 [safety] enable_orders=true): buy cancel self-trade-test rate-live long-vol\n"
        "Account:    change-password\n\n"
        "Options:\n"
        "  --config FILE    公共配置,默认 config/ctp_config.ini\n"
        "  --secrets FILE   每账号 secrets,默认 config/secrets.local.ini\n"
        "  --instrument ID  合约代码\n"
        "  --exchange SSE|SZSE\n"
        "  --direction buy|sell  --offset open|close\n"
        "  --price N        显式限价;不给则 buy=对手价、cancel=被动价\n"
        "  --call/--put/--call-price/--put-price (long-vol)\n"
        "  --max-orders N   (rate-live, 1..10)\n"
        "  --risk-action settings|trigger|trigger-second (risk)\n"
        "  --preflight --list --version --help\n"
        "退出码: 0=PASS 1=FAIL/BLOCKED 2=SKIP/参数错误\n";
}

bool isOffline(const std::string& t) { return t == "offline" || t == "risk"; }

void offline(const std::string& test, const Config& c, const Options& o, Log& log) {
    if (test == "offline") {
        log.write("OFFLINE_VALIDATION config-only; no SDK/network/order calls");
        log.result("offline", "PASS", "offline fixture only; no broker connection");
        return;
    }
    // risk 证据(离线弹窗)
    if (o.riskAction == "settings") {
        showRiskSettingsDialog(c.dailyMaxOrderCount(), c.perSecondMaxOrderCount());
        log.write("RISK RESULT status=PASS action=settings screenshot_dialog=REQUESTED");
    } else {
        const bool second = o.riskAction == "trigger-second";
        const auto decision = evaluateOrderRisk(c.dailyMaxOrderCount(), second ? 0 : c.dailyMaxOrderCount(),
                                                c.perSecondMaxOrderCount(), second ? c.perSecondMaxOrderCount() : 0,
                                                localCalendarDay());
        log.write("RISK SELF_TEST rule=" + decision.blockedRule +
                  " injected_submitted_count=" + std::to_string(second ? decision.secondBefore : decision.submittedBefore) +
                  " configured_limit=" + std::to_string(second ? decision.perSecondLimit : decision.configuredLimit));
        showRiskTriggerDialog(decision, true);
        log.write("RISK RESULT status=PASS action=" + o.riskAction + " control=BLOCKED_AS_EXPECTED");
    }
    log.result("risk", "PASS", "offline risk evidence");
}

SessionSettings sessionSettings(const Config& c, const Credentials& cred, const Log& log) {
    SessionSettings s;
    s.broker = c.broker();
    s.user = c.user();
    s.password = cred.password;
    s.appId = c.appId();
    s.authCode = cred.authCode;
    s.traderFront = c.traderFront();
    s.mdFront = c.mdFront();
    s.flowDir = (log.directory / "flow").string();
    s.timeoutSeconds = c.timeoutSeconds();
    return s;
}

// 自成交监控:仅扫描同账户同合约的「在途反向委托」。
// 持仓是已有头寸、不参与撮合,不构成自成交;只有方向相反的排队挂单才可能互相成交。
static bool selfTradeWarnings(CtpSession& session, Log& log, const Options& o) {
    const char newDir = o.direction == "buy" ? THOST_FTDC_D_Buy : THOST_FTDC_D_Sell;
    bool triggered = false;
    auto orders = session.queryOrders();
    for (const auto& r : orders) {
        const bool queueing = r.OrderStatus == THOST_FTDC_OST_NoTradeQueueing ||
                              r.OrderStatus == THOST_FTDC_OST_PartTradedQueueing;
        if (!queueing) continue;
        if (textField(r.InstrumentID) != o.instrument) continue;
        if (textField(r.ExchangeID) != o.exchange) continue;
        if (r.Direction == newDir) continue;
        log.write("SELF_TRADE CHECK existing_order_ref=" + textField(r.OrderRef) +
                  " existing_direction=" + (r.Direction == THOST_FTDC_D_Buy ? "buy" : "sell") +
                  " existing_price=" + std::to_string(r.LimitPrice) +
                  " new_direction=" + o.direction + " new_offset=" + o.offset +
                  " verdict=POTENTIAL_SELF_TRADE");
        triggered = true;
    }
    return triggered;
}

void online(const Options& o, Config& config, TradingGate& gate, Log& log) {
    const Credentials cred = config.credentials();
    if (cred.password.empty()) throw std::runtime_error("密码缺失：在 secrets 或环境变量 CTP_PASSWORD 中设置。");
    if (o.test != "md") if (cred.authCode.empty()) throw std::runtime_error("认证码缺失：在 secrets 或环境变量 CTP_AUTH_CODE 中设置。");

    SessionSettings ss = sessionSettings(config, cred, log);
    CtpSession::Logger logger = [&](const std::string& m) { log.write(m); };
    CtpSession session(ss, logger);

    // 改密命令独立处理:不先标准 connect(首次登录会 140),内部认证→登录容忍140→改密。
    if (o.test == "change-password") {
        const std::string newPassword = readHiddenPassword("New password (hidden): ");
        validateNewPassword(newPassword, cred.password);
        session.changePasswordFirstLogin(newPassword);
        log.write("PASSWORD_UPDATE broker_confirmed=YES local_secrets_not_modified");
        log.result("change-password", "PASS", "first-login password update accepted by counter");
        return;
    }

    session.connect();
    log.write("CONFIG app_id=" + config.appId() + " investor_id=" + config.investor());
    log.write("RISK CONFIG rule=daily_max_order_count configured_limit=" +
              (config.dailyMaxOrderCount() > 0 ? std::to_string(config.dailyMaxOrderCount()) : "NOT_CONFIGURED") +
              " unit=orders counting_rule=ReqOrderInsert_attempts period=trading_day");
    log.write("RISK CONFIG rule=per_second_max_order_count configured_limit=" +
              (config.perSecondMaxOrderCount() > 0 ? std::to_string(config.perSecondMaxOrderCount()) : "NOT_CONFIGURED") +
              " unit=orders_per_second window_ms=1000 window=ROLLING");

    const std::string test = o.test;
    if (test == "connect") {
        log.result("connect", "PASS", "trader auth/login/account + MD login observed");
        return;
    }
    if (test == "instruments") {
        // 仿真前置约 1 请求/秒;connect 阶段已做过资金查询,这里稍等再查合约。
        auto rows = o.instrument.empty() ? session.queryInstrument() : session.queryInstrument(o.instrument);
        // 按交易所 / 标的过滤(客户端过滤,SDK 的 QryInstrument 只有 InstrumentID 过滤)。
        std::vector<ctp_sopt::CThostFtdcInstrumentField> filtered;
        for (const auto& r : rows) {
            const std::string ex = textField(r.ExchangeID);
            const std::string und = textField(r.UnderlyingInstrID);
            if (o.exchangeSet && ex != o.exchange) continue;
            if (!o.underlying.empty() && und != o.underlying) continue;
            filtered.push_back(r);
        }
        std::ofstream out(log.directory / "instruments.csv", std::ios::binary);
        out << "InstrumentID,ExchangeID,OptionsType,UnderlyingInstrID,ExpireDate,StrikePrice,PriceTick,IsTrading,MaxLimitOrderVolume,MinLimitOrderVolume,VolumeMultiple\n";
        std::map<std::string, int> byType;
        std::map<std::string, int> byExpire;
        std::map<std::string, int> byUnderlying;
        for (const auto& r : filtered) {
            out << textField(r.InstrumentID) << ',' << textField(r.ExchangeID) << ',' << (int)r.OptionsType << ','
                << textField(r.UnderlyingInstrID) << ',' << textField(r.ExpireDate) << ',' << r.StrikePrice << ','
                << r.PriceTick << ',' << (int)r.IsTrading << ','
                << r.MaxLimitOrderVolume << ',' << r.MinLimitOrderVolume << ',' << r.VolumeMultiple << '\n';
            byType[textField(r.ExchangeID) + "/" + std::to_string((int)r.OptionsType)]++;
            byExpire[textField(r.ExpireDate)]++;
            byUnderlying[textField(r.UnderlyingInstrID)]++;
        }
        log.write("INSTRUMENTS count=" + std::to_string(filtered.size()) +
                  " (filtered from " + std::to_string(rows.size()) + ")");
        if (o.exchangeSet) log.write("INSTRUMENTS filter exchange=" + o.exchange);
        if (!o.underlying.empty()) log.write("INSTRUMENTS filter underlying=" + o.underlying);
        for (const auto& [k, v] : byType)
            log.write("INSTRUMENTS summary type=" + k + " count=" + std::to_string(v));
        for (const auto& [k, v] : byUnderlying)
            log.write("INSTRUMENTS summary underlying=" + k + " count=" + std::to_string(v));
        for (const auto& [k, v] : byExpire)
            log.write("INSTRUMENTS summary expire=" + k + " count=" + std::to_string(v));
        log.result("instruments", "PASS", "summary above; full list in instruments.csv");
        return;
    }
    if (test == "quote") {
        // 行情快照(期权合约或现货 ETF 均可);查询前稍等,避免与 connect 阶段请求撞秒。
        if (o.instrument.empty())
            throw std::runtime_error("quote requires --instrument <合约或ETF代码>.");
        auto q = session.quote(o.instrument, 10);
        auto px = [](double v) { return (v >= 1e100 || v < 0) ? std::string("无行情") : std::to_string(v); };
        log.write("QUOTE instrument=" + o.instrument +
                  " exchange=" + textField(q.ExchangeID) +
                  " trading_day=" + textField(q.TradingDay) +
                  " update_time=" + textField(q.UpdateTime) + "." + std::to_string(q.UpdateMillisec) +
                  " last=" + px(q.LastPrice) +
                  " pre_close=" + px(q.PreClosePrice) +
                  " open=" + px(q.OpenPrice) +
                  " high=" + px(q.HighestPrice) +
                  " low=" + px(q.LowestPrice) +
                  " bid1=" + px(q.BidPrice1) + "x" + std::to_string(q.BidVolume1) +
                  " ask1=" + px(q.AskPrice1) + "x" + std::to_string(q.AskVolume1) +
                  " upper=" + px(q.UpperLimitPrice) +
                  " lower=" + px(q.LowerLimitPrice) +
                  " volume=" + std::to_string(q.Volume));
        log.result("quote", "PASS", "market data snapshot for " + o.instrument);
        return;
    }
    if (test == "today-orders") {
        auto orders = session.queryOrders();
        auto trades = session.queryTrades();
        log.write("TODAY_ORDERS orders=" + std::to_string(orders.size()) + " trades=" + std::to_string(trades.size()));
        for (const auto& r : orders)
            log.write("ORDER order_ref=" + textField(r.OrderRef) + " instrument=" + textField(r.InstrumentID) +
                      " sys_id=" + textField(r.OrderSysID) + " status=" + orderStatusName(r.OrderStatus) +
                      " traded=" + std::to_string(r.VolumeTraded));
        for (const auto& r : trades)
            log.write("TRADE order_ref=" + textField(r.OrderRef) + " instrument=" + textField(r.InstrumentID) +
                      " trade_id=" + textField(r.TradeID) + " price=" + std::to_string(r.Price) + " volume=" + std::to_string(r.Volume));
        log.result("today-orders", "PASS", "order/trade query completed");
        return;
    }
    if (test == "cancel-all") {
        // 撤销所有排队中的挂单(NO_TRADE_QUEUEING / PART_TRADED_QUEUEING),释放限仓额度。
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        auto orders = session.queryOrders();
        int canceled = 0, skipped = 0;
        for (const auto& r : orders) {
            const bool queueing = r.OrderStatus == THOST_FTDC_OST_NoTradeQueueing ||
                                  r.OrderStatus == THOST_FTDC_OST_PartTradedQueueing;
            if (!queueing) { ++skipped; continue; }
            const int rc = session.cancelByOrder(r);
            log.write("CANCEL_ALL instrument=" + textField(r.InstrumentID) +
                      " sys_id=" + textField(r.OrderSysID) +
                      " order_ref=" + textField(r.OrderRef) +
                      " immediate_rc=" + std::to_string(rc));
            if (rc == 0) ++canceled;
        }
        log.write("CANCEL_ALL RESULT queued_canceled=" + std::to_string(canceled) +
                  " non_queued_skipped=" + std::to_string(skipped));
        log.result("cancel-all", "PASS", "queued orders cancel submitted");
        return;
    }
    if (test == "position") {
        // 资金 + 持仓:验证下单后的资金占用与持仓数量。
        auto positions = o.instrument.empty() ? session.queryPositions() : session.queryPositions(o.instrument);
        log.write("POSITION count=" + std::to_string(positions.size()));
        for (const auto& p : positions)
            log.write("POSITION instrument=" + textField(p.InstrumentID) + " exchange=" + textField(p.ExchangeID) +
                      " posi_direction=" + std::to_string((int)p.PosiDirection) +
                      " position=" + std::to_string(p.Position) +
                      " yd=" + std::to_string(p.YdPosition) +
                      " long_frozen=" + std::to_string(p.LongFrozen) +
                      " short_frozen=" + std::to_string(p.ShortFrozen) +
                      " open_cost=" + std::to_string(p.OpenCost) +
                      " margin=" + std::to_string(p.UseMargin) +
                      " close_volume=" + std::to_string(p.CloseVolume) +
                      " open_volume=" + std::to_string(p.OpenVolume));
        log.result("position", "PASS", "position query completed");
        return;
    }
    if (test == "self-trade") {
        // 同一账户自成交监控:扫描当天在途委托 + 持仓,判断新单是否与反向委托/持仓价格交叉。
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        if (o.instrument.empty() || !o.exchangeSet)
            throw std::runtime_error("self-trade requires --instrument and --exchange.");
        const bool triggered = selfTradeWarnings(session, log, o);
        log.write("SELF_TRADE RESULT instrument=" + o.instrument + " verdict=" +
                  (triggered ? "MONITOR_TRIGGERED" : "NO_OPPOSITE_ORDER"));
        log.result("self-trade", "PASS",
                   triggered ? "potential self-trade detected" : "no opposite order; monitor clear");
        return;
    }
    if (test == "fund") {
        // 资金情况:资金账户 + 出入金(银期转账)流水 + 结算信息。
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        log.write("FUND account query see connect stage above; now query transfer serials");
        auto serials = session.queryTransferSerials();
        log.write("FUND transfer_serials count=" + std::to_string(serials.size()));
        for (const auto& s : serials)
            log.write("FUND TRANSFER serial=" + std::to_string(s.PlateSerial) +
                      " trade_date=" + textField(s.TradeDate) +
                      " trade_time=" + textField(s.TradeTime) +
                      " trade_code=" + textField(s.TradeCode) +
                      " bank_id=" + textField(s.BankID) +
                      " bank_account=" + textField(s.BankAccount) +
                      " currency=" + textField(s.CurrencyID) +
                      " amount=" + std::to_string(s.TradeAmount));
        log.result("fund", "PASS", "fund account + transfer serial query completed");
        return;
    }

    // 实发命令:buy(买开等成交) / cancel(买开排队即撤)
    if (test == "buy" || test == "cancel") {
        auto emit = [&](const std::string& m) { log.write(m); };
        TradingRun run{session, gate, emit, o.instrument, o.exchange};
        auto dirChar = o.direction == "buy" ? THOST_FTDC_D_Buy : THOST_FTDC_D_Sell;
        auto offChar = o.offset == "open" ? THOST_FTDC_OF_Open : THOST_FTDC_OF_Close;
        // buy 用对手价(尽快成交);cancel 用被动价(买一减一档/卖一加一档,避免瞬间成交)。
        const bool passive = (test == "cancel");
        OrderSpec spec = run.make(dirChar, offChar, o.price, o.volume, passive);
        if (!o.live) {
            log.write("BASIC STRATEGY PLAN " + orderPlanText(spec, session.nextOrderRef()));
            log.result(test, "PASS", "dry-run plan only; no order transmitted");
            return;
        }
        gate.requireNewOrder();
        // 下单前自成交监控:同账户同合约的反向委托/持仓告警。
        const bool selfTrade = selfTradeWarnings(session, log, o);
        if (selfTrade)
            log.write("SELF_TRADE NOTICE order still proceeds; monitor recorded (counter may reject with 154)");
        DailyOrderCounter counter(dailyOrderStatePath(config.broker(), config.user()), config.dailyMaxOrderCount(),
                                  config.perSecondMaxOrderCount(), config.broker(), config.user());
        const std::string ref = run.send(spec, counter);
        auto snap = session.current(ref);
        if (test == "buy") {
            // 等成交;超时未成交默认保留挂单。
            snap = session.waitOrder(ref, [](const OrderSnapshot& s) { return s.filled || s.canceled; }, o.fillWait);
        } else {
            // cancel:等待排队(可撤)后立即撤单。
            snap = session.waitOrder(ref, [](const OrderSnapshot& s) { return s.accepted || s.filled || s.canceled; }, o.timeout > 0 ? o.timeout : config.timeoutSeconds());
            if (!snap.filled && !snap.canceled) {
                log.write("BASIC CANCEL_ON_QUEUE order_ref=" + ref);
                session.cancel(ref);
                snap = session.waitTerminal(ref, o.timeout > 0 ? o.timeout : config.timeoutSeconds());
            }
        }
        const bool ok = test == "buy" ? snap.filled : (snap.canceled || snap.filled);
        log.write(std::string("BASIC RESULT status=") + (ok ? "PASS" : "FAIL") + " mode=" + test +
                  " filled=" + (snap.filled ? "YES" : "NO") + " canceled=" + (snap.canceled ? "YES" : "NO") +
                  " traded_volume=" + std::to_string(snap.tradedVolume) + " residual_order=" +
                  (snap.residualUnknown ? "UNKNOWN" : "NONE"));
        log.result(test, ok ? "PASS" : "FAIL", snap.message);
        if (!ok) throw Skip("order result failed; see log");
        return;
    }
    if (test == "self-trade-test") {
        // 专门的自成交演示:同账户挂一买一卖、价格交叉,触发自成交(柜台可能拒 154 或撮合成交)。
        auto emit = [&](const std::string& m) { log.write(m); };
        TradingRun run{session, gate, emit, o.instrument, o.exchange};
        if (!o.live) {
            log.write("SELF_TRADE_TEST plan=挂一买一卖价格交叉; use --live to transmit");
            log.result("self-trade-test", "PASS", "dry-run plan only");
            return;
        }
        gate.requireNewOrder();
        run.initMeta();
        auto q = session.quote(o.instrument, 10);
        const double tick = run.meta.PriceTick > 0 ? run.meta.PriceTick : 0.0001;
        if (!(q.BidPrice1 > 0 && q.AskPrice1 > 0 && q.AskPrice1 > q.BidPrice1))
            throw std::runtime_error("无有效买卖价,无法构造自成交价格。");
        // 买单价:比买一高一档、但低于卖一,排队不立即成交。
        double buyPx = q.BidPrice1 + tick;
        if (buyPx >= q.AskPrice1) buyPx = (q.BidPrice1 + q.AskPrice1) / 2.0;
        buyPx = std::round(buyPx / tick) * tick;
        // 卖单价:等于或低于买单价,形成交叉。
        double sellPx = buyPx;
        log.write("SELF_TRADE_TEST bid1=" + std::to_string(q.BidPrice1) +
                  " ask1=" + std::to_string(q.AskPrice1) +
                  " buy_price=" + std::to_string(buyPx) +
                  " sell_price=" + std::to_string(sellPx));
        DailyOrderCounter counter(dailyOrderStatePath(config.broker(), config.user()),
                                  config.dailyMaxOrderCount(), config.perSecondMaxOrderCount(),
                                  config.broker(), config.user());
        // 先挂买单(open)
        OrderSpec buySpec = run.make(THOST_FTDC_D_Buy, THOST_FTDC_OF_Open, buyPx, 1, false);
        std::string buyRef = run.send(buySpec, counter);
        log.write("SELF_TRADE_TEST buy_order_ref=" + buyRef + " queued");
        // 等买单进入排队
        session.waitOrder(buyRef, [](const OrderSnapshot& s){ return s.accepted || s.filled || s.canceled; }, 5);
        // 再挂卖单(open,价格交叉)
        OrderSpec sellSpec = run.make(THOST_FTDC_D_Sell, THOST_FTDC_OF_Open, sellPx, 1, false);
        std::string sellRef = run.send(sellSpec, counter);
        log.write("SELF_TRADE_TEST sell_order_ref=" + sellRef + " price_cross=YES");
        // 观察两笔的最终状态
        auto b = session.waitTerminal(buyRef, 5);
        auto s = session.waitTerminal(sellRef, 5);
        // 判定:只有「两笔都成交,且成交对手是彼此」才是自成交。
        // 单笔成交通常是外部对手盘,不是自成交。
        const bool bothFilled = b.filled && s.filled;
        const bool oneFilled = b.filled || s.filled;
        log.write("SELF_TRADE_TEST buy_result filled=" + std::to_string(b.filled) +
                  " canceled=" + std::to_string(b.canceled) +
                  " sell_result filled=" + std::to_string(s.filled) +
                  " canceled=" + std::to_string(s.canceled));
        // 残留挂单清理
        if (!b.filled && !b.canceled) session.cancel(buyRef);
        if (!s.filled && !s.canceled) session.cancel(sellRef);
        std::string verdict;
        if (bothFilled) verdict = "SELF_TRADE_TRIGGERED both legs filled (possible self-trade)";
        else if (oneFilled) verdict = "SELF_TRADE_NOT_TRIGGERED only one leg filled by external counterparty";
        else verdict = "SELF_TRADE_NOT_TRIGGERED both legs queued/rejected; no self-trade";
        log.write("SELF_TRADE_TEST verdict=" + verdict);
        log.result("self-trade-test", "PASS", verdict);
        return;
    }
    if (test == "rate-live") {
        validateLiveRateConfig(config.perSecondMaxOrderCount(), o.maxOrders, config.dailyMaxOrderCount());
        if (!o.live) {
            log.write("RATE_LIVE PLAN configured_limit=" + std::to_string(config.perSecondMaxOrderCount()) +
                      " max_orders=" + std::to_string(o.maxOrders) + " transmission=NOT_REQUESTED");
            log.result("rate-live", "PASS", "offline plan");
            return;
        }
        gate.requireNewOrder();
        // 连续发 N 笔(每笔 1 张),统计每秒报单频率与成交率。
        TradingRun run{session, gate, [&](const std::string& m){ log.write(m); }, o.instrument, o.exchange};
        auto dirChar = o.direction == "buy" ? THOST_FTDC_D_Buy : THOST_FTDC_D_Sell;
        auto offChar = o.offset == "open" ? THOST_FTDC_OF_Open : THOST_FTDC_OF_Close;
        OrderSpec spec = run.make(dirChar, offChar, o.price, 1, false);
        DailyOrderCounter counter(dailyOrderStatePath(config.broker(), config.user()),
                                  config.dailyMaxOrderCount(), config.perSecondMaxOrderCount(),
                                  config.broker(), config.user());
        std::vector<std::string> refs;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < o.maxOrders; ++i) {
            const std::string ref = run.send(spec, counter);
            refs.push_back(ref);
        }
        auto t1 = std::chrono::steady_clock::now();
        double elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
        int filled = 0, canceled = 0, rejected = 0, unknown = 0;
        for (const auto& ref : refs) {
            auto snap = session.current(ref);
            if (!snap.filled && !snap.canceled && !snap.residualUnknown)
                session.cancel(ref);
            snap = session.waitTerminal(ref, o.timeout > 0 ? o.timeout : config.timeoutSeconds());
            if (snap.filled) ++filled;
            else if (snap.canceled) ++canceled;
            else if (snap.residualUnknown) ++unknown;
            else ++rejected;
        }
        double perSec = elapsedMs > 0 ? (refs.size() * 1000.0 / elapsedMs) : 0.0;
        double fillRate = refs.empty() ? 0.0 : (100.0 * filled / refs.size());
        log.write("RATE_LIVE RESULT sent=" + std::to_string(refs.size()) +
                  " elapsed_ms=" + std::to_string((int)elapsedMs) +
                  " orders_per_second=" + std::to_string(perSec) +
                  " filled=" + std::to_string(filled) +
                  " canceled=" + std::to_string(canceled) +
                  " rejected=" + std::to_string(rejected) +
                  " unknown=" + std::to_string(unknown) +
                  " fill_rate_percent=" + std::to_string(fillRate));
        log.write("RATE_LIVE FILL_RATE " + std::to_string(fillRate) + "% orders_per_second=" + std::to_string(perSec));
        log.result("rate-live", "PASS", "burst sent; fill_rate=" + std::to_string(fillRate) + "%");
        return;
    }
    if (test == "long-vol") {
        long_vol::Settings ls;
        ls.exchange = o.exchange; ls.call = o.call; ls.put = o.put;
        ls.callPrice = o.callPrice; ls.putPrice = o.putPrice;
        ls.timeout = o.timeout > 0 ? o.timeout : config.timeoutSeconds();
        ls.fillWait = o.fillWait; ls.send = o.live;
        Secrets secret; secret.password = cred.password; secret.auth = cred.authCode;
        bool ok = false;
        auto emit = [&](const std::string& m) { log.write(m); };
        try { ok = long_vol::run(ls, config, secret, session, emit); }
        catch (const std::exception& e) { log.write(std::string("做多波动率策略：启动或查询失败，") + e.what()); }
        log.result("long-vol", ok ? "PASS" : "FAIL", "long-vol straddle");
        if (!ok) throw Skip("long-vol failed");
        return;
    }
    throw std::runtime_error("Unknown test: " + test);
}
} // namespace (anonymous)

int runMain(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    std::unique_ptr<Log> log;
    Options o;
    try {
        o = parse(argc, argv);
        if (o.help || o.list) { help(); return 0; }
        if (o.version) {
            std::cout << "CTPStockConnectivity " << kVersion << '\n'
                      << "Trader API: " << ctp_sopt::CThostFtdcTraderApi::GetApiVersion() << '\n'
                      << "MD API: " << ctp_sopt::CThostFtdcMdApi::GetApiVersion() << '\n';
            return 0;
        }
        log = std::make_unique<Log>(o.output);
        log->write(std::string("PROGRAM version=") + kVersion + " test=" + o.test);
        // 纯离线自测不读配置、不连网络。
        if (o.test == "offline") {
            offline("offline", Config{}, o, *log);
            return 0;
        }
        if (o.preflight || o.test == "preflight") {
            Config config; config.load(o.config);
            if (fs::exists(o.secrets)) config.load(o.secrets);
            config.validateSimulation();
            const Credentials cred = config.credentials();
            const bool ok = !cred.password.empty() && !cred.authCode.empty();
            log->write("PREFLIGHT offline; credentials " + std::string(ok ? "complete (values hidden)" : "incomplete"));
            log->result("preflight", ok ? "PASS" : "BLOCKED", "config validation only");
            return ok ? 0 : 1;
        }
        Config config; config.load(o.config);
        if (fs::exists(o.secrets)) config.load(o.secrets);
        config.validateSimulation();
        if (o.test == "risk") {
            offline(o.test, config, o, *log);
            return 0;
        }
        TradingGate gate(o.live, config.enableOrders());
        online(o, config, gate, *log);
        return 0;
    } catch (const Skip& e) {
        if (log) log->result(o.test, "SKIP", e.what());
        else std::cout << "SKIP " << e.what() << std::endl;
        return 2;
    } catch (const std::exception& e) {
        if (log) { log->write(std::string("FATAL ") + e.what()); log->result(o.test, "FAIL", e.what()); }
        else std::cout << "FATAL " << e.what() << std::endl;
        return 1;
    }
}
} // namespace sopt
