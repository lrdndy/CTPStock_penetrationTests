#pragma once
#include <string>
#include "core/Risk.h"
namespace sopt {
// Win32 MessageBox 证据弹窗;非 Windows 编译为空操作。
void showRiskSettingsDialog(int configuredLimit, int perSecondLimit);
void showRiskTriggerDialog(const DailyOrderRiskDecision& decision, bool selfTest);
}
