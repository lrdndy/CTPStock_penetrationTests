#include "runner/LongVol.h"
#include "core/Field.h"
#include "core/Request.h"
#include "core/Risk.h"
#include "core/Text.h"
#include "ThostFtdcUserApiDataType.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <thread>
namespace sopt {
namespace long_vol {
namespace {
struct Leg {
    std::string label, instrument, source;
    ctp_sopt::CThostFtdcInstrumentField contract{};
    double price = 0;
};
std::string number(double value) {
    std::ostringstream out; out << std::fixed << std::setprecision(8) << value; return out.str();
}
bool positivePrice(double p) { return std::isfinite(p) && p > 0 && p < 100000000.0; }
void validateContracts(const Settings& s) {
    if (s.call.empty()) throw std::runtime_error("缺少认购合约，请在命令中指定 --call 认购代码。");
    if (s.put.empty()) throw std::runtime_error("缺少认沽合约，请在命令中指定 --put 认沽代码。");
    for (const auto& id : {s.call, s.put})
        if (id.size() != 8 || id.find_first_not_of("0123456789") != std::string::npos)
            throw std::runtime_error("请输入 8 位股票期权合约代码，不能填写 ETF 代码。");
    if (s.call == s.put) throw std::runtime_error("认购和认沽不能使用同一个合约代码。");
}
void validatePrice(const Leg& leg) {
    const double tick = leg.contract.PriceTick;
    if (!positivePrice(leg.price) || !positivePrice(tick))
        throw std::runtime_error(leg.label + "价格或最小变动价位无效。");
    const double nearest = std::round(leg.price / tick) * tick;
    if (std::abs(nearest - leg.price) > std::max(tick * 0.000001, 1e-12))
        throw std::runtime_error(leg.label + "价格不是合约最小变动价位的整数倍。");
}
void validatePair(const std::array<Leg, 2>& legs, const std::string& exchange, const std::string& day) {
    if (!validTradingDay(day)) throw std::runtime_error("登录返回的交易日无效。");
    if (legs[0].instrument.empty() || legs[0].instrument == legs[1].instrument)
        throw std::runtime_error("认购与认沽必须是两个不同的期权合约代码。");
    for (std::size_t i = 0; i < legs.size(); ++i) {
        const auto& c = legs[i].contract;
        if (textField(c.InstrumentID) != legs[i].instrument || textField(c.ExchangeID) != exchange)
            throw std::runtime_error("查询返回的合约代码或交易所不匹配。");
        if (c.OptionsType != (i == 0 ? THOST_FTDC_CP_CallOptions : THOST_FTDC_CP_PutOptions))
            throw std::runtime_error(legs[i].label + "合约的认购／认沽类型不正确。");
        if (!c.IsTrading || !validTradingDay(textField(c.ExpireDate)) || textField(c.ExpireDate) < day ||
            c.MinLimitOrderVolume > 1 || c.MaxLimitOrderVolume < 1 || c.MinBuyVolume > 1 ||
            !positivePrice(c.PriceTick) || !positivePrice(c.StrikePrice) || c.VolumeMultiple <= 0)
            throw std::runtime_error(legs[i].label + "合约不可交易、已到期，或不支持本测试的 1 张限价买入。");
    }
    const auto& a = legs[0].contract; const auto& b = legs[1].contract;
    if (textField(a.UnderlyingInstrID).empty() || textField(a.UnderlyingInstrID) != textField(b.UnderlyingInstrID) ||
        textField(a.ExpireDate) != textField(b.ExpireDate) || a.StrikePrice != b.StrikePrice ||
        a.VolumeMultiple != b.VolumeMultiple || a.UnderlyingMultiple != b.UnderlyingMultiple)
        throw std::runtime_error("买入跨式要求两腿标的、到期日、行权价及合约单位一致。");
}
} // namespace

double decimalPrice(const std::string& raw) {
    if (raw.empty() || raw.find_first_not_of("0123456789.") != std::string::npos ||
        std::count(raw.begin(), raw.end(), '.') > 1)
        throw std::runtime_error("价格格式错误：请输入大于 0 的十进制数字，不能包含字母。");
    std::size_t used = 0; double value = 0;
    try { value = std::stod(raw, &used); }
    catch (...) { throw std::runtime_error("价格格式错误：无法转换为有效数字。"); }
    if (used != raw.size() || !positivePrice(value))
        throw std::runtime_error("价格格式错误：价格须大于 0 且小于 100000000。");
    return value;
}

int run(const Settings& s, const Config& c, const Secrets& secret, CtpSession& session, const std::function<void(const std::string&)>& log) {
    validateContracts(s);
    const std::string day = session.tradingDay();
    std::array<Leg, 2> legs;
    legs[0].label = "认购腿"; legs[0].instrument = s.call;
    legs[1].label = "认沽腿"; legs[1].instrument = s.put;
    // 合约查询 + 配对
    for (auto& leg : legs) {
        auto rows = session.queryInstrument(leg.instrument);
        if (rows.size() != 1) throw std::runtime_error(leg.label + "合约精确查询未返回唯一记录。");
        leg.contract = rows.front();
    }
    validatePair(legs, s.exchange, day);
    log("做多波动率策略：合约配对验证通过，标的=" + textField(legs[0].contract.UnderlyingInstrID) +
              " 到期日=" + textField(legs[0].contract.ExpireDate) + " 行权价=" + number(legs[0].contract.StrikePrice));
    // 价格解析:手动优先,否则对手价(买=Ask1)
    double manualPrices[2] = {s.callPrice, s.putPrice};
    for (std::size_t i = 0; i < 2; ++i) {
        if (manualPrices[i] > 0) {
            legs[i].price = manualPrices[i];
            legs[i].source = "命令行指定限价";
        } else {
            auto q = session.quote(legs[i].instrument, 10);
            if (!positivePrice(q.AskPrice1) || q.AskVolume1 < 1)
                throw std::runtime_error(legs[i].label + "无法自动报价：无有效卖一价、无卖盘数量。 请在命令中指定买入限价后重新运行。");
            if ((positivePrice(q.UpperLimitPrice) && q.AskPrice1 > q.UpperLimitPrice) ||
                (positivePrice(q.LowerLimitPrice) && q.AskPrice1 < q.LowerLimitPrice))
                throw std::runtime_error(legs[i].label + "行情卖一价超出当日涨跌停。");
            legs[i].price = q.AskPrice1;
            legs[i].source = "行情卖一价（限价报单）";
            log("做多波动率策略：" + legs[i].label + "行情卖一=" + number(legs[i].price) + " 行情时间=" + textField(q.UpdateTime));
        }
        validatePrice(legs[i]);
    }
    log("做多波动率策略：两腿各买入开仓 1 张；顺序发送，中间间隔约 1.1 秒；不保证同时成交。");
    for (const auto& leg : legs)
        log("做多波动率策略：" + leg.label + " 合约=" + leg.instrument + " 买入开仓 数量=1 限价=" +
                  number(leg.price) + " 来源=" + leg.source);
    if (!s.send) {
        log("做多波动率策略：演练完成，未报单；成交结果=未测试 mode=DRY_RUN");
        return true;
    }
    // 实发:风控检查每日剩余≥2
    DailyOrderCounter counter(dailyOrderStatePath(c.broker(), c.user()), c.dailyMaxOrderCount(),
                              c.perSecondMaxOrderCount(), c.broker(), c.user());
    const auto before = counter.check(day);
    if (!before.allowed || static_cast<long long>(before.configuredLimit) - before.submittedBefore < 2)
        throw std::runtime_error("风控不允许启动：每日剩余额度须至少 2 笔，且当前每秒额度未用完。");
    std::array<std::string, 2> refs;
    for (std::size_t i = 0; i < 2; ++i) {
        if (i) std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        OrderSpec spec;
        spec.instrument = legs[i].instrument;
        spec.exchange = s.exchange;
        spec.direction = THOST_FTDC_D_Buy;
        spec.offset = THOST_FTDC_OF_Open;
        spec.price = legs[i].price;
        spec.volume = 1;
        const std::string ref = session.nextOrderRef();
        CThostFtdcInputOrderField request = session.buildOrder(spec, ref);
        request.RequestID = 4;
        CThostFtdcOrderField identifiers{};
        field(identifiers.OrderRef, ref, "order_ref");
        field(identifiers.InstrumentID, legs[i].instrument, "instrument");
        field(identifiers.ExchangeID, s.exchange, "exchange");
        identifiers.FrontID = session.login().FrontID;
        identifiers.SessionID = session.login().SessionID;
        session.registerOrder(ref, true, identifiers);
        log("做多波动率策略：准备提交" + legs[i].label + " order_ref=" + ref);
        const auto result = counter.submit(day, [&] {
            return session.submitOrderRaw(&request, 4);
        });
        if (!result.risk.allowed) throw std::runtime_error("报单被风控拦截：" + result.risk.blockedRule);
        refs[i] = ref;
        log("做多波动率策略：" + legs[i].label + "提交返回=" + std::to_string(result.immediateRc) +
                  "（仅表示提交，不代表成交） 每日已计数=" + std::to_string(result.risk.submittedAfter) +
                  " 最近一秒已计数=" + std::to_string(result.risk.secondAfter));
        if (!result.stateFinalized || result.immediateRc != 0)
            throw std::runtime_error("报单返回失败或计数落盘失败，停止后续报单并核对已发委托。");
    }
    // 等待成交
    log("做多波动率策略：等待两腿成交，最长 " + std::to_string(s.fillWait) + " 秒；未成交部分随后申请撤单。");
    std::this_thread::sleep_for(std::chrono::seconds(s.fillWait));
    int filled = 0, unknown = 0;
    for (std::size_t i = 0; i < 2; ++i) {
        auto snap = session.current(refs[i]);
        if (!snap.filled && !snap.canceled) {
            try { session.cancel(refs[i]); } catch (...) {}
        }
        snap = session.waitTerminal(refs[i], s.timeout);
        if (snap.filled) ++filled;
        if (snap.residualUnknown) ++unknown;
        log("做多波动率策略：" + legs[i].label + " 合约=" + legs[i].instrument + " order_ref=" + refs[i] +
                  " 已成交=" + std::to_string(snap.tradedVolume) + " 已撤单=" + (snap.canceled ? "是" : "否") +
                  " 委托状态待核对=" + (snap.residualUnknown ? "是" : "否"));
    }
    if (filled == 1) log("目前仅确认一条腿成交，组合未完整确认；请在交易终端核对持仓和另一腿状态。程序不自动反向平仓。");
    if (unknown) log("存在状态不明委托，请立即在交易终端核对并处理残单。");
    const bool success = filled == 2 && unknown == 0;
    log(std::string(success ? "测试通过：认购与认沽各成交 1 张。" : "测试未通过：尚未完整确认两腿成交或执行异常。") +
              " LONG_VOL_RESULT status=" + (success ? "PASS" : "FAIL") + " sent=2" +
              " filled_legs=" + std::to_string(filled) + " unknown_orders=" + std::to_string(unknown));
    return success;
}
}
}
