#include "runner/TradingRun.h"
#include "core/Field.h"
#include "core/Request.h"
#include "ThostFtdcUserApiDataType.h"
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace sopt {
namespace {
double snapTick(double price, double tick) {
    return std::round(price / tick) * tick;
}
}
void TradingRun::initMeta() {
    auto rows = session.queryInstrument(instrument);
    if (rows.empty()) throw std::runtime_error("合约查询未返回记录：" + instrument);
    if (rows.size() != 1) throw std::runtime_error("合约查询未返回唯一记录：" + instrument);
    meta = rows.front();
    if (textField(meta.InstrumentID) != instrument) throw std::runtime_error("查询返回的合约代码不匹配。");
    if (!meta.IsTrading) throw std::runtime_error("合约不可交易：" + instrument);
    if (!(meta.PriceTick > 0) || !std::isfinite(meta.PriceTick)) throw std::runtime_error("合约最小变动价位无效。");
    if (meta.MinLimitOrderVolume > 1 || meta.MaxLimitOrderVolume < 1) throw std::runtime_error("合约不支持 1 张限价报单。");
}
OrderSpec TradingRun::make(char direction, char offset, double manual, int volume, bool passive) {
    gate.requireNewOrder();
    initMeta();
    OrderSpec spec;
    spec.instrument = instrument;
    spec.exchange = exchange;
    spec.direction = direction;
    spec.offset = offset;
    spec.volume = volume;
    if (manual > 0) {
        skipFreshQuote = true;
        spec.price = snapTick(manual, meta.PriceTick);
        return spec;
    }
    auto q = session.quote(instrument, 10);
    if (!std::isfinite(q.BidPrice1) || !std::isfinite(q.AskPrice1) || q.BidPrice1 <= 0 || q.AskPrice1 <= 0 ||
        q.BidPrice1 >= 1e50 || q.AskPrice1 >= 1e50)
        throw std::runtime_error("行情无有效买一/卖一价。");
    if (q.AskPrice1 < q.BidPrice1) throw std::runtime_error("行情买卖价倒挂。");
    double px;
    if (passive) {
        // 撤单测试:挂远离市价的被动价,保证不成交。
        // 买单用跌停价、卖单用涨停价;无效则偏离 100 个最小变动价位。
        const double tick = meta.PriceTick > 0 ? meta.PriceTick : 0.0001;
        if (direction == THOST_FTDC_D_Buy) {
            const bool validLower = q.LowerLimitPrice > 0 && q.LowerLimitPrice < 1e50;
            px = validLower ? q.LowerLimitPrice : snapTick(q.BidPrice1 - tick * 100, tick);
        } else {
            const bool validUpper = q.UpperLimitPrice > 0 && q.UpperLimitPrice < 1e50;
            px = validUpper ? q.UpperLimitPrice : snapTick(q.AskPrice1 + tick * 100, tick);
        }
    } else {
        px = direction == THOST_FTDC_D_Buy ? q.AskPrice1 : q.BidPrice1;
    }
    px = snapTick(px, meta.PriceTick);
    // 涨跌停带校验
    if (q.UpperLimitPrice > 0 && px > q.UpperLimitPrice) throw std::runtime_error("对手价超出当日涨停价。");
    if (q.LowerLimitPrice > 0 && px < q.LowerLimitPrice) throw std::runtime_error("对手价低于当日跌停价。");
    spec.price = px;
    return spec;
}
std::string TradingRun::send(const OrderSpec& spec, DailyOrderCounter& counter) {
    const std::string orderRef = session.nextOrderRef();
    CThostFtdcInputOrderField request = session.buildOrder(spec, orderRef);
    request.RequestID = 4;
    CThostFtdcOrderField identifiers{};
    field(identifiers.OrderRef, orderRef, "order_ref");
    field(identifiers.InstrumentID, spec.instrument, "instrument");
    field(identifiers.ExchangeID, spec.exchange, "exchange");
    identifiers.FrontID = session.login().FrontID;
    identifiers.SessionID = session.login().SessionID;
    session.registerOrder(orderRef, true, identifiers, spec.volume);
    const auto submitted = counter.submit(session.tradingDay(), [&] {
        return session.submitOrderRaw(&request, 4);
    });
    if (!submitted.risk.allowed)
        throw std::runtime_error("报单被风控拦截：" + submitted.risk.blockedRule);
    log("ORDER_SEND order_ref=" + orderRef + " instrument=" + spec.instrument +
              " exchange=" + spec.exchange + " direction=" + (spec.direction == THOST_FTDC_D_Buy ? "buy" : "sell") +
              " offset=" + (spec.offset == THOST_FTDC_OF_Open ? "open" : "close") +
              " price=" + std::to_string(spec.price) + " immediate_rc=" + std::to_string(submitted.immediateRc));
    return orderRef;
}
std::string orderPlanText(const OrderSpec& spec, const std::string& orderRef) {
    std::ostringstream line;
    line << "strategy=single-shot-limit instrument=" << spec.instrument
         << " exchange=" << spec.exchange
         << " direction=" << (spec.direction == THOST_FTDC_D_Buy ? "buy" : "sell")
         << " offset=" << (spec.offset == THOST_FTDC_OF_Open ? "open" : "close")
         << " limit_price=" << std::fixed << std::setprecision(6) << spec.price
         << " volume=" << spec.volume << " order_ref=" << orderRef;
    return line.str();
}
}
