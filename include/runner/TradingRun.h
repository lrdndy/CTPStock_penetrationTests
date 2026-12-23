#pragma once
#include <functional>
#include <string>
#include "ThostFtdcUserApiStruct.h"
#include "core/CtpSession.h"
#include "core/Risk.h"
#include "core/Safety.h"
namespace sopt {
// 对手价下单:无 --price 时买=Ask1、卖=Bid1;显式 --price 跳过行情带校验。
struct TradingRun {
    CtpSession& session;
    TradingGate& gate;
    std::function<void(const std::string&)> log;
    std::string instrument, exchange;
    ctp_sopt::CThostFtdcInstrumentField meta{};
    bool skipFreshQuote = false;   // 显式 --price
    double manualPrice = 0;

    void initMeta();
    // 计算报单价格并返回规格。
    // passive=true(撤单测试):买挂买一价减一档、卖挂卖一价加一档,避免瞬间成交。
    // passive=false(fill 目标):对手价(买=Ask1、卖=Bid1)。
    OrderSpec make(char direction, char offset, double manual = 0, int volume = 1, bool passive = false);
    // 用 DailyOrderCounter 包裹发送。
    std::string send(const OrderSpec& spec, DailyOrderCounter& counter);
};
// 报单字段快照转文本(用于日志)。
std::string orderPlanText(const OrderSpec& spec, const std::string& orderRef);
}
