#include "core/RiskDialog.h"
#ifdef _WIN32
#include <windows.h>
#include <string>
#endif
namespace sopt {
void showRiskSettingsDialog(int configuredLimit, int perSecondLimit) {
#ifdef _WIN32
    const std::wstring text = L"风控设置（每日／每秒最大报单量）\n\n"
        L"报备阈值／每日最大报单量：" + std::to_wstring(configuredLimit) + L" 笔\n"
        L"配置项：daily_max_order_count\n"
        L"报备阈值／每秒最大报单量：" + std::to_wstring(perSecondLimit) + L" 笔／秒\n"
        L"配置项：per_second_max_order_count\n"
        L"统计口径：每次 ReqOrderInsert 调用计 1 笔\n"
        L"统计周期：每日按交易日；每秒按最近连续 1000 毫秒\n"
        L"计数范围：当前账号及本项目目录";
    MessageBoxW(nullptr, text.c_str(), L"CTPStockConnectivity 风控设置",
                MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
#else
    (void)configuredLimit; (void)perSecondLimit;
#endif
}
void showRiskTriggerDialog(const DailyOrderRiskDecision& decision, bool selfTest) {
#ifdef _WIN32
    const bool second = decision.blockedRule == "per_second_max_order_count";
    const std::wstring text = std::wstring(second ? L"风控触发：已达到每秒最大报单量\n\n"
                                                   : L"风控触发：已达到每日最大报单量\n\n") +
        L"每日报备阈值：" + std::to_wstring(decision.configuredLimit) + L" 笔\n"
        L"当日已计数：" + std::to_wstring(decision.submittedBefore) + L" 笔\n"
        L"每秒报备阈值：" + std::to_wstring(decision.perSecondLimit) + L" 笔／秒\n"
        L"最近连续 1000 毫秒已计数：" + std::to_wstring(decision.secondBefore) + L" 笔\n"
        + (selfTest ? L"自测窗口峰值：" : L"当日观察到的每秒峰值：") + std::to_wstring(decision.peakPerSecond) + L" 笔／秒\n"
        L"本次报单：已在本地拦截，未发送至柜台\n"
        L"离线注入自测：" + std::wstring(selfTest ? L"是（未发送真实报单）" : L"否（使用真实报单计数）");
    MessageBoxW(nullptr, text.c_str(), L"CTPStockConnectivity 风控触发",
                MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
#else
    (void)decision; (void)selfTest;
#endif
}
}
