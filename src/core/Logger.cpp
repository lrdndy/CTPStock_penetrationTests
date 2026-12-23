#include "core/Logger.h"
#include "core/Text.h"
#include <iostream>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif
namespace sopt {
Logger::Logger(const std::filesystem::path& path, const Secrets& secret)
    : file_(path, std::ios::binary), secret_(secret) {
    if (!file_) throw std::runtime_error("Cannot create run log.");
}
void Logger::write(const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string line = timestamp() + " " + clean(message, secret_);
    std::cout << line << '\n';
    file_ << line << '\n'; file_.flush();
    if (!file_) throw std::runtime_error("Writing run log failed; test stopped.");
}
std::string getSecret(const std::string& configured, const char* envName, const char* prompt) {
    if (!configured.empty()) return configured;
#ifdef _WIN32
    char* duplicated = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&duplicated, &length, envName) != 0)
        throw std::runtime_error(std::string("Cannot read environment variable: ") + envName);
    std::unique_ptr<char, decltype(&std::free)> environmentBuffer(duplicated, &std::free);
    if (environmentBuffer && *environmentBuffer) return environmentBuffer.get();
#else
    if (const char* value = std::getenv(envName); value && *value) return value;
#endif
    std::cout << prompt << std::flush;
#ifdef _WIN32
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD oldMode = 0;
    if (!GetConsoleMode(input, &oldMode) || !SetConsoleMode(input, oldMode & ~ENABLE_ECHO_INPUT))
        throw std::runtime_error("Set password/auth_code in the INI configuration, set the credential environment variable, or use an interactive console.");
    struct Restore { HANDLE h; DWORD mode; ~Restore() { SetConsoleMode(h, mode); } } restore{input, oldMode};
#else
    termios oldMode{};
    if (tcgetattr(STDIN_FILENO, &oldMode) != 0)
        throw std::runtime_error("Set password/auth_code in the INI configuration, set the credential environment variable, or use an interactive terminal.");
    termios hidden = oldMode;
    hidden.c_lflag &= ~ECHO;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &hidden) != 0) throw std::runtime_error("Cannot disable terminal echo.");
    struct Restore { termios mode; ~Restore() { tcsetattr(STDIN_FILENO, TCSANOW, &mode); } } restore{oldMode};
#endif
    std::string value;
    if (!std::getline(std::cin, value)) throw std::runtime_error("Credential input was cancelled.");
    std::cout << '\n';
    if (value.empty()) throw std::runtime_error("Credential must not be empty.");
    return value;
}
std::string nonInteractiveSecret(const std::string& configured, const char* envName) {
    if (!configured.empty()) return configured;
#ifdef _WIN32
    char* duplicated = nullptr; std::size_t length = 0;
    if (_dupenv_s(&duplicated, &length, envName) != 0)
        throw std::runtime_error(std::string("无法读取凭据环境变量：") + envName);
    std::unique_ptr<char, decltype(&std::free)> environmentBuffer(duplicated, &std::free);
    if (environmentBuffer && *environmentBuffer) return environmentBuffer.get();
#else
    if (const char* environmentValue = std::getenv(envName); environmentValue && *environmentValue)
        return environmentValue;
#endif
    throw std::runtime_error(std::string("缺少凭据，请在本地配置或环境变量 ") + envName + " 中设置；本程序不进行交互输入。");
}
}
