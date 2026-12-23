#include "core/Password.h"
#include <cctype>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif
namespace sopt {
void validateNewPassword(const std::string& newPassword, const std::string& oldPassword) {
    if (newPassword.size() < 8 || newPassword.size() > 40)
        throw std::runtime_error("New password must be 8 to 40 printable ASCII characters.");
    int classes = 0;
    bool lower = false, upper = false, digit = false, other = false;
    for (unsigned char c : newPassword) {
        if (c < 32 || c > 126) throw std::runtime_error("New password must be printable ASCII only.");
        if (std::islower(c)) lower = true;
        else if (std::isupper(c)) upper = true;
        else if (std::isdigit(c)) digit = true;
        else other = true;
    }
    classes = (lower ? 1 : 0) + (upper ? 1 : 0) + (digit ? 1 : 0) + (other ? 1 : 0);
    if (classes < 2) throw std::runtime_error("New password must contain at least two character classes.");
    if (!oldPassword.empty() && newPassword == oldPassword)
        throw std::runtime_error("New password must differ from the old password.");
}
std::string readHiddenPassword(const std::string& prompt) {
    std::cout << prompt << std::flush;
#ifdef _WIN32
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD oldMode = 0;
    if (!GetConsoleMode(input, &oldMode) || !SetConsoleMode(input, oldMode & ~ENABLE_ECHO_INPUT))
        throw std::runtime_error("Password input requires an interactive console.");
    struct Restore { HANDLE h; DWORD mode; ~Restore() { SetConsoleMode(h, mode); } } restore{input, oldMode};
#else
    termios oldMode{};
    if (tcgetattr(STDIN_FILENO, &oldMode) != 0)
        throw std::runtime_error("Password input requires an interactive terminal.");
    termios hidden = oldMode;
    hidden.c_lflag &= ~ECHO;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &hidden) != 0) throw std::runtime_error("Cannot disable terminal echo.");
    struct Restore { termios mode; ~Restore() { tcsetattr(STDIN_FILENO, TCSANOW, &mode); } } restore{oldMode};
#endif
    std::string value;
    if (!std::getline(std::cin, value)) throw std::runtime_error("Password input was cancelled.");
    std::cout << '\n';
    if (value.empty()) throw std::runtime_error("Password must not be empty.");
    return value;
}
}
