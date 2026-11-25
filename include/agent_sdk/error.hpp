/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <string>

namespace agent_sdk
{

enum class ErrorCode
{
    None = 0,
    AuthError,
    RateLimited,
    HttpError,
    ServerError,
    Timeout,
    NetworkError,
    InvalidResponse,
    InvalidToolArguments,
    UnknownTool,
    ToolExecutionError,
    MaxIterationsReached,
    LoopDetected,
    UsageLimitReached,
    Cancelled,
    InvalidConfig,
    InternalError
};

inline const char *to_string(ErrorCode code)
{
    switch (code)
    {
    case ErrorCode::None:
        return "none";
    case ErrorCode::AuthError:
        return "auth_error";
    case ErrorCode::RateLimited:
        return "rate_limited";
    case ErrorCode::HttpError:
        return "http_error";
    case ErrorCode::ServerError:
        return "server_error";
    case ErrorCode::Timeout:
        return "timeout";
    case ErrorCode::NetworkError:
        return "network_error";
    case ErrorCode::InvalidResponse:
        return "invalid_response";
    case ErrorCode::InvalidToolArguments:
        return "invalid_tool_arguments";
    case ErrorCode::UnknownTool:
        return "unknown_tool";
    case ErrorCode::ToolExecutionError:
        return "tool_execution_error";
    case ErrorCode::MaxIterationsReached:
        return "max_iterations_reached";
    case ErrorCode::LoopDetected:
        return "loop_detected";
    case ErrorCode::UsageLimitReached:
        return "usage_limit_reached";
    case ErrorCode::Cancelled:
        return "cancelled";
    case ErrorCode::InvalidConfig:
        return "invalid_config";
    case ErrorCode::InternalError:
        return "internal_error";
    }
    return "unknown";
}

/// Structured, transport-independent failure information.
struct Error
{
    ErrorCode code = ErrorCode::InternalError;
    std::string message;
    std::string detail;
    int http_status = 0;
    std::string tool_signature;
    bool retryable = false;

    bool ok() const { return code == ErrorCode::None; }
};

} // namespace agent_sdk
