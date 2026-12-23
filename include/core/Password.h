#pragma once
#include <memory>
#include <string>
namespace sopt {
void validateNewPassword(const std::string& newPassword, const std::string& oldPassword);
std::string readHiddenPassword(const std::string& prompt);
}
