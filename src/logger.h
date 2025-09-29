#ifndef LOGGER_H
#define LOGGER_H

#include <string>
#include <mutex>

namespace logger {
    void info(const std::string& msg);
    void error(const std::string& msg);
}

#endif