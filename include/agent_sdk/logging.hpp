/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <atomic>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

#include "agent_sdk/detail/redaction.hpp"

namespace agent_sdk
{

enum class LogLevel
{
    Trace = 0,
    Debug,
    Info,
    Warning,
    Error,
    Critical,
    Off
};

using LogCallback = std::function<void(LogLevel, const std::string &)>;

inline const char *to_string(LogLevel level)
{
    switch (level)
    {
    case LogLevel::Trace:
        return "TRACE";
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warning:
        return "WARNING";
    case LogLevel::Error:
        return "ERROR";
    case LogLevel::Critical:
        return "CRITICAL";
    case LogLevel::Off:
        return "OFF";
    }
    return "UNKNOWN";
}

namespace detail
{

inline const char *log_level_name(LogLevel level)
{
    return agent_sdk::to_string(level);
}

inline void stderr_logger(LogLevel level, const std::string &message)
{
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    std::cerr << "[" << log_level_name(level) << "] " << message << '\n';
}

inline LogCallback make_default_logger()
{
#ifdef AGENT_SDK_ENABLE_LOGGING
    return &stderr_logger;
#else
    return LogCallback{};
#endif
}

inline std::atomic<int> &log_level_slot()
{
    static std::atomic<int> level{static_cast<int>(LogLevel::Info)};
    return level;
}

inline std::mutex &logger_mutex()
{
    static std::mutex mutex;
    return mutex;
}

inline LogCallback &logger_slot()
{
    static LogCallback callback = make_default_logger();
    return callback;
}

inline void format_arguments(std::ostringstream &out, const char *format)
{
    if (format != nullptr)
        out << format;
}

template <typename T, typename... Rest>
void format_arguments(std::ostringstream &out, const char *format, T &&value, Rest &&...rest)
{
    while (*format != '\0')
    {
        if (format[0] == '{' && format[1] == '}')
        {
            out << std::forward<T>(value);
            format_arguments(out, format + 2, std::forward<Rest>(rest)...);
            return;
        }
        out << *format++;
    }
}

} // namespace detail

inline void set_log_level(LogLevel level)
{
    detail::log_level_slot().store(static_cast<int>(level));
}

inline LogLevel get_log_level()
{
    return static_cast<LogLevel>(detail::log_level_slot().load());
}

/// Install a log sink. Pass an empty callback to silence logging.
inline void set_logger(LogCallback callback)
{
    std::lock_guard<std::mutex> lock(detail::logger_mutex());
    detail::logger_slot() = std::move(callback);
}

inline void log_message(LogLevel level, const std::string &message)
{
    if (level == LogLevel::Off)
        return;
    if (static_cast<int>(level) < detail::log_level_slot().load())
        return;

    LogCallback callback;
    {
        std::lock_guard<std::mutex> lock(detail::logger_mutex());
        callback = detail::logger_slot();
    }
    if (!callback)
        return;

    callback(level, detail::redact_secrets(message));
}

template <typename... Args>
inline void logf(LogLevel level, const char *format, Args &&...args)
{
    if (level == LogLevel::Off)
        return;
    if (static_cast<int>(level) < detail::log_level_slot().load())
        return;

    std::ostringstream out;
    detail::format_arguments(out, format, std::forward<Args>(args)...);
    log_message(level, out.str());
}

} // namespace agent_sdk
