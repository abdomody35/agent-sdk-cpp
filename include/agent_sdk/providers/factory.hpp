/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <memory>
#include <stdexcept>
#include <string>

#include "agent_sdk/providers/anthropic.hpp"
#include "agent_sdk/providers/ollama.hpp"
#include "agent_sdk/providers/openai_compatible.hpp"

namespace agent_sdk
{
namespace detail
{

inline std::string default_base_url(LlmProvider provider)
{
    switch (provider)
    {
    case LlmProvider::OLLAMA:
        return "http://localhost:11434";
    case LlmProvider::OPENROUTER:
        return "https://openrouter.ai/api/v1";
    case LlmProvider::OPENAI_COMPATIBLE:
        return {};
    case LlmProvider::ANTHROPIC:
        return "https://api.anthropic.com";
    }
    return {};
}

inline std::unique_ptr<ProviderAdapter> make_provider(LlmProvider provider,
                                                      std::string model,
                                                      std::string api_key,
                                                      std::string base_url)
{
    if (base_url.empty())
        base_url = default_base_url(provider);

    switch (provider)
    {
    case LlmProvider::OLLAMA:
        return std::make_unique<OllamaAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case LlmProvider::OPENROUTER:
    case LlmProvider::OPENAI_COMPATIBLE:
        if (base_url.empty())
        {
            throw std::invalid_argument(
                "OPENAI_COMPATIBLE requires a base_url (for example "
                "'http://127.0.0.1:8888/v1')");
        }
        return std::make_unique<OpenAiCompatibleAdapter>(
            provider, std::move(model), std::move(api_key), std::move(base_url));

    case LlmProvider::ANTHROPIC:
        return std::make_unique<AnthropicAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));
    }

    throw std::invalid_argument("unsupported LLM provider");
}

} // namespace detail
} // namespace agent_sdk
