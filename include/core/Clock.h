#pragma once
#include <chrono>
namespace sopt {
// 超时用单调时钟,避免系统校时影响等待时间。
using Clock = std::chrono::steady_clock;
}
