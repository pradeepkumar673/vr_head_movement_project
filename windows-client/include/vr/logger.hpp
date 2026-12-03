#pragma once
#include <iostream>
#include <mutex>
#include <string>
#include <chrono>
#include <iomanip>

namespace vr {

enum class LogLevel { Info, Warn, Error, Debug };

class Logger {
public:
    static Logger& Instance() {
        static Logger instance;
        return instance;
    }

    void SetVerbose(bool verbose) { verbose_ = verbose; }

    void Log(LogLevel level, const std::string& component, const std::string& msg) {
        if (level == LogLevel::Debug && !verbose_) return;
        std::lock_guard<std::mutex> lock(mu_);
        const char* tag = "INFO";
        switch (level) {
            case LogLevel::Info: tag = "INFO"; break;
            case LogLevel::Warn: tag = "WARN"; break;
            case LogLevel::Error: tag = "ERR "; break;
            case LogLevel::Debug: tag = "DBG "; break;
        }
        auto now = std::chrono::steady_clock::now().time_since_epoch();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
        std::cout << "[" << std::setw(8) << ms << "ms][" << tag << "][" << component << "] " << msg << "\n";
    }

private:
    Logger() = default;
    std::mutex mu_;
    bool verbose_ = false;
};

inline void LogInfo(const std::string& comp, const std::string& msg) { Logger::Instance().Log(LogLevel::Info, comp, msg); }
inline void LogWarn(const std::string& comp, const std::string& msg) { Logger::Instance().Log(LogLevel::Warn, comp, msg); }
inline void LogError(const std::string& comp, const std::string& msg) { Logger::Instance().Log(LogLevel::Error, comp, msg); }
inline void LogDebug(const std::string& comp, const std::string& msg) { Logger::Instance().Log(LogLevel::Debug, comp, msg); }

} // namespace vr
