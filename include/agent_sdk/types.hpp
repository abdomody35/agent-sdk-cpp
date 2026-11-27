/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"
#include "agent_sdk/detail/json_utils.hpp"

#include "agent_sdk/error.hpp"

namespace agent_sdk
{

/// Supported wire dialects and provider presets.
enum class LlmProvider
{
    OLLAMA = 0,            ///< Ollama native `/api/chat`
    OPENROUTER = 1,        ///< OpenRouter (OpenAI-compatible wire format)
    OPENAI_COMPATIBLE = 2, ///< Any OpenAI-compatible endpoint (Unsloth, vLLM, llama.cpp, ...)
    ANTHROPIC = 3,         ///< Anthropic Messages API
    OPENAI = 4,            ///< Official OpenAI Chat Completions (`/v1/chat/completions`)
    OPENAI_RESPONSES = 5,  ///< OpenAI Responses API (`/v1/responses`)
    GEMINI = 6,            ///< Google Gemini native `generateContent` / `streamGenerateContent`
    AZURE_OPENAI = 7,      ///< Azure OpenAI / Azure AI Foundry Chat Completions
    BEDROCK = 8,           ///< AWS Bedrock Runtime ConverseStream API
    VERTEX_AI = 9,         ///< Google Cloud Vertex AI (Gemini & Claude)
    COHERE = 10,           ///< Cohere v2 Chat API (`/v2/chat`)
    DEEPSEEK = 11,         ///< DeepSeek (OpenAI-compatible)
    GROQ = 12,             ///< Groq (OpenAI-compatible)
    XAI = 13,              ///< xAI Grok (OpenAI-compatible)
    MISTRAL = 14,          ///< Mistral AI (OpenAI-compatible with tool-ID normalization)
    TOGETHER = 15,         ///< Together AI (OpenAI-compatible)
    FIREWORKS = 16,        ///< Fireworks AI (OpenAI-compatible)
    CEREBRAS = 17,         ///< Cerebras (OpenAI-compatible)
    PERPLEXITY = 18,       ///< Perplexity Sonar (OpenAI-compatible)
    NVIDIA = 19,           ///< NVIDIA NIM (OpenAI-compatible)
    SAMBANOVA = 20,        ///< SambaNova Cloud (OpenAI-compatible)
    GITHUB_MODELS = 21,    ///< GitHub Models (OpenAI-compatible)
    MOONSHOT = 22,         ///< Moonshot AI / Kimi (OpenAI-compatible)
    DASHSCOPE = 23,        ///< Alibaba Cloud DashScope / Qwen (OpenAI-compatible)
    LM_STUDIO = 24,        ///< LM Studio local server (OpenAI-compatible)
    LLAMA_CPP = 25,        ///< llama.cpp server (OpenAI-compatible)
    VLLM = 26,             ///< vLLM OpenAI-compatible server
    UNSLOTH = 27,          ///< Unsloth Studio local server (OpenAI-compatible)
    CUSTOM = 28            ///< User-supplied `ProviderAdapter`
};

inline const char *to_string(LlmProvider provider)
{
    switch (provider)
    {
    case LlmProvider::OLLAMA:
        return "ollama";
    case LlmProvider::OPENROUTER:
        return "openrouter";
    case LlmProvider::OPENAI_COMPATIBLE:
        return "openai_compatible";
    case LlmProvider::ANTHROPIC:
        return "anthropic";
    case LlmProvider::OPENAI:
        return "openai";
    case LlmProvider::OPENAI_RESPONSES:
        return "openai_responses";
    case LlmProvider::GEMINI:
        return "gemini";
    case LlmProvider::AZURE_OPENAI:
        return "azure_openai";
    case LlmProvider::BEDROCK:
        return "bedrock";
    case LlmProvider::VERTEX_AI:
        return "vertex_ai";
    case LlmProvider::COHERE:
        return "cohere";
    case LlmProvider::DEEPSEEK:
        return "deepseek";
    case LlmProvider::GROQ:
        return "groq";
    case LlmProvider::XAI:
        return "xai";
    case LlmProvider::MISTRAL:
        return "mistral";
    case LlmProvider::TOGETHER:
        return "together";
    case LlmProvider::FIREWORKS:
        return "fireworks";
    case LlmProvider::CEREBRAS:
        return "cerebras";
    case LlmProvider::PERPLEXITY:
        return "perplexity";
    case LlmProvider::NVIDIA:
        return "nvidia";
    case LlmProvider::SAMBANOVA:
        return "sambanova";
    case LlmProvider::GITHUB_MODELS:
        return "github_models";
    case LlmProvider::MOONSHOT:
        return "moonshot";
    case LlmProvider::DASHSCOPE:
        return "dashscope";
    case LlmProvider::LM_STUDIO:
        return "lm_studio";
    case LlmProvider::LLAMA_CPP:
        return "llama_cpp";
    case LlmProvider::VLLM:
        return "vllm";
    case LlmProvider::UNSLOTH:
        return "unsloth";
    case LlmProvider::CUSTOM:
        return "custom";
    }
    return "unknown";
}

enum class StopReason
{
    Completed,
    TerminalTool,
    StopCondition,
    MaxIterations,
    LoopDetected,
    UsageLimitReached,
    Cancelled,
    Error,
    Suspended
};

inline const char *to_string(StopReason reason)
{
    switch (reason)
    {
    case StopReason::Completed:
        return "completed";
    case StopReason::TerminalTool:
        return "terminal_tool";
    case StopReason::StopCondition:
        return "stop_condition";
    case StopReason::MaxIterations:
        return "max_iterations";
    case StopReason::LoopDetected:
        return "loop_detected";
    case StopReason::UsageLimitReached:
        return "usage_limit_reached";
    case StopReason::Cancelled:
        return "cancelled";
    case StopReason::Error:
        return "error";
    case StopReason::Suspended:
        return "suspended";
    }
    return "unknown";
}

struct Usage
{
    int prompt_tokens = 0;
    int completion_tokens = 0;
    int total_tokens = 0;

    void add(const Usage &other)
    {
        const int other_prompt = detail::clamp_token_count(other.prompt_tokens);
        const int other_completion = detail::clamp_token_count(other.completion_tokens);
        const int other_sum = detail::saturating_add_int(other_prompt, other_completion);
        const int other_total = other.total_tokens > 0 ? other.total_tokens : other_sum;

        prompt_tokens = detail::saturating_add_int(prompt_tokens, other_prompt);
        completion_tokens = detail::saturating_add_int(completion_tokens, other_completion);
        total_tokens = detail::saturating_add_int(total_tokens, other_total);
    }

    nlohmann::json to_json() const
    {
        return {
            {"prompt_tokens", prompt_tokens},
            {"completion_tokens", completion_tokens},
            {"total_tokens", total_tokens}};
    }
};

struct ToolCall
{
    std::string id;
    std::string name;
    std::string arguments; ///< Raw JSON text, exactly as received.
};

struct ToolInvocation
{
    std::string id;
    std::string name;
    nlohmann::json arguments = nlohmann::json::object();
    nlohmann::json result = nlohmann::json::object();
    bool success = true;
    bool terminal = false;
    long long duration_ms = 0;
};

struct AgentResult
{
    std::string text;
    std::string thinking;
    std::vector<ToolInvocation> tool_calls;
    std::optional<Usage> usage;
    StopReason stop_reason = StopReason::Completed;
    int iterations = 0;
    std::string finish_reason;
    std::optional<Error> error;

    bool ok() const
    {
        return !error.has_value() && stop_reason != StopReason::Error;
    }
};

/// Streaming event emitted by `runStream` / `processMessageStream`.
struct StreamChunk
{
    enum Type
    {
        THINKING = 0,
        TOOL_CALL,
        TOOL_RESULT,
        ASSISTANT_MESSAGE,
        ERROR,
        DONE,
        USAGE
    };

    Type type = DONE;
    nlohmann::json data = nlohmann::json::object();
};

} // namespace agent_sdk
