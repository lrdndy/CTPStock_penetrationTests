#pragma once
#include <ctime>
#include <string>
#include "core/Secrets.h"
namespace sopt {
std::string trim(std::string s);
std::tm localTime(std::time_t t);
std::string timestamp(bool filename = false);
std::string clean(std::string s, const Secrets& secret);
bool validTradingDay(const std::string& value);
std::string localCalendarDay();
}
