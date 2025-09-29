#include "logger.h"
#include <iostream>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <ctime>

namespace logger {

    static std::mutex log_mtx;

    std::string timestamp() {
        using namespace std::chrono;
        auto now = system_clock::now();
        auto in_time_t = system_clock::to_time_t(now);
        auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;

        std::tm buf;
    #if defined(_WIN32)
        localtime_s(&buf, &in_time_t);
    #else
        localtime_r(&in_time_t, &buf);
    #endif

        std::stringstream ss;
        ss << std::put_time(&buf, "%Y-%m-%d %H:%M:%S")
           << '.' << std::setfill('0') << std::setw(3) << ms.count();
        return ss.str();
    }

    void info(const std::string& msg) {
        std::lock_guard<std::mutex> lk(log_mtx);
        std::cout << "[" << timestamp() << "] [INFO] " << msg << std::endl;
    }

    void error(const std::string& msg) {
        std::lock_guard<std::mutex> lk(log_mtx);
        std::cerr << "[" << timestamp() << "] [ERROR] " << msg << std::endl;
    }
}
