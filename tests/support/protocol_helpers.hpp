/*
 * agent-sdk-cpp test support: provider wire-format builders and small tools.
 */
#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "scenario_server.hpp"

namespace agent_sdk_test
{

inline std::string sse(const nlohmann::json &payload)
{
    return "data: " + payload.dump() + "\n\n";
}

inline std::string sse_done()
{
    return "data: [DONE]\n\n";
}

inline std::string openai_text_stream(const std::string &text,
                                      const std::string &finish_reason = "stop",
                                      const nlohmann::json &usage = nullptr)
{
    std::string body;
    body += sse({{"id", "chatcmpl-test"},
                 {"object", "chat.completion.chunk"},
                 {"choices", {{{"index", 0},
                               {"delta", {{"role", "assistant"}}},
                               {"finish_reason", nullptr}}}}});
    body += sse({{"id", "chatcmpl-test"},
                 {"object", "chat.completion.chunk"},
                 {"choices", {{{"index", 0},
                               {"delta", {{"content", text}}},
                               {"finish_reason", nullptr}}}}});
    body += sse({{"id", "chatcmpl-test"},
                 {"object", "chat.completion.chunk"},
                 {"choices", {{{"index", 0},
                               {"delta", nlohmann::json::object()},
                               {"finish_reason", finish_reason}}}}});
    if (!usage.is_null())
    {
        body += sse({{"id", "chatcmpl-test"},
                     {"object", "chat.completion.chunk"},
                     {"choices", nlohmann::json::array()},
                     {"usage", usage}});
    }
    body += sse_done();
    return body;
}

inline std::string openai_tool_stream(const std::string &name,
                                      const std::string &arguments,
                                      const std::string &id = "call_1",
                                      const std::string &finish_reason = "tool_calls",
                                      std::size_t argument_chunk_size = 4)
{
    std::string body;
    body += sse({{"id", "chatcmpl-test"},
                 {"object", "chat.completion.chunk"},
                 {"choices", {{{"index", 0},
                               {"delta",
                                {{"tool_calls",
                                  {{{"index", 0},
                                    {"id", id},
                                    {"type", "function"},
                                    {"function", {{"name", name}, {"arguments", ""}}}}}}}},
                               {"finish_reason", nullptr}}}}});

    for (std::size_t offset = 0; offset < arguments.size(); offset += argument_chunk_size)
    {
        const std::string part = arguments.substr(offset, argument_chunk_size);
        body += sse({{"id", "chatcmpl-test"},
                     {"object", "chat.completion.chunk"},
                     {"choices", {{{"index", 0},
                                   {"delta",
                                    {{"tool_calls",
                                      {{{"index", 0},
                                        {"function", {{"arguments", part}}}}}}}},
                                   {"finish_reason", nullptr}}}}});
    }

    body += sse({{"id", "chatcmpl-test"},
                 {"object", "chat.completion.chunk"},
                 {"choices", {{{"index", 0},
                               {"delta", nlohmann::json::object()},
                               {"finish_reason", finish_reason}}}}});
    body += sse_done();
    return body;
}

inline std::string openai_multi_tool_stream(
    const std::vector<std::pair<std::string, std::string>> &calls,
    const std::string &finish_reason = "tool_calls")
{
    std::string body;
    nlohmann::json deltas = nlohmann::json::array();
    for (std::size_t index = 0; index < calls.size(); ++index)
    {
        deltas.push_back({{"index", index},
                          {"id", "call_" + std::to_string(index + 1)},
                          {"type", "function"},
                          {"function", {{"name", calls[index].first}, {"arguments", ""}}}});
    }
    body += sse({{"choices", {{{"index", 0}, {"delta", {{"tool_calls", deltas}}}, {"finish_reason", nullptr}}}}});

    for (std::size_t index = 0; index < calls.size(); ++index)
    {
        body += sse({{"choices", {{{"index", 0},
                                   {"delta",
                                    {{"tool_calls",
                                      {{{"index", index},
                                        {"function", {{"arguments", calls[index].second}}}}}}}},
                                   {"finish_reason", nullptr}}}}});
    }

    body += sse({{"choices", {{{"index", 0}, {"delta", nlohmann::json::object()}, {"finish_reason", finish_reason}}}}});
    body += sse_done();
    return body;
}

inline std::string ollama_line(const nlohmann::json &message, bool done = false)
{
    nlohmann::json line = {
        {"model", "test-model"},
        {"message", message},
        {"done", done}};
    return line.dump() + "\n";
}

inline std::string ollama_text_stream(const std::string &text,
                                      int prompt_tokens = 10,
                                      int completion_tokens = 5)
{
    std::string body;
    body += ollama_line({{"role", "assistant"}, {"content", text}}, false);
    nlohmann::json final_line = {
        {"model", "test-model"},
        {"message", {{"role", "assistant"}, {"content", ""}}},
        {"done", true},
        {"done_reason", "stop"},
        {"prompt_eval_count", prompt_tokens},
        {"eval_count", completion_tokens}};
    body += final_line.dump() + "\n";
    return body;
}

inline std::string ollama_tool_stream(const std::string &name,
                                      const nlohmann::json &arguments,
                                      const std::string &id = "ollama_call_1")
{
    nlohmann::json message = {
        {"role", "assistant"},
        {"content", ""},
        {"tool_calls",
         {{{"id", id},
           {"function", {{"name", name}, {"arguments", arguments}}}}}}};
    std::string body;
    body += ollama_line(message, false);
    nlohmann::json final_line = {
        {"model", "test-model"},
        {"message", {{"role", "assistant"}, {"content", ""}}},
        {"done", true},
        {"done_reason", "stop"},
        {"prompt_eval_count", 7},
        {"eval_count", 3}};
    body += final_line.dump() + "\n";
    return body;
}

inline std::string anthropic_event(const std::string &type, const nlohmann::json &payload)
{
    return "event: " + type + "\ndata: " + payload.dump() + "\n\n";
}

inline std::string anthropic_text_stream(const std::string &text,
                                         int input_tokens = 10,
                                         int output_tokens = 5)
{
    std::string body;
    body += anthropic_event(
        "message_start",
        {{"type", "message_start"},
         {"message",
          {{"id", "msg_test"},
           {"type", "message"},
           {"role", "assistant"},
           {"model", "claude-test"},
           {"usage", {{"input_tokens", input_tokens}, {"output_tokens", 0}}}}}});
    body += anthropic_event(
        "content_block_start",
        {{"type", "content_block_start"},
         {"index", 0},
         {"content_block", {{"type", "text"}, {"text", ""}}}});
    body += anthropic_event(
        "content_block_delta",
        {{"type", "content_block_delta"},
         {"index", 0},
         {"delta", {{"type", "text_delta"}, {"text", text}}}});
    body += anthropic_event(
        "content_block_stop",
        {{"type", "content_block_stop"}, {"index", 0}});
    body += anthropic_event(
        "message_delta",
        {{"type", "message_delta"},
         {"delta", {{"stop_reason", "end_turn"}}},
         {"usage", {{"output_tokens", output_tokens}}}});
    body += anthropic_event("message_stop", {{"type", "message_stop"}});
    return body;
}

inline std::string anthropic_tool_stream(const std::string &name,
                                         const std::string &arguments,
                                         const std::string &id = "toolu_1",
                                         std::size_t chunk_size = 5)
{
    std::string body;
    body += anthropic_event(
        "message_start",
        {{"type", "message_start"},
         {"message",
          {{"id", "msg_test"},
           {"type", "message"},
           {"role", "assistant"},
           {"model", "claude-test"},
           {"usage", {{"input_tokens", 11}, {"output_tokens", 0}}}}}});
    body += anthropic_event(
        "content_block_start",
        {{"type", "content_block_start"},
         {"index", 0},
         {"content_block",
          {{"type", "tool_use"}, {"id", id}, {"name", name}, {"input", nlohmann::json::object()}}}});

    for (std::size_t offset = 0; offset < arguments.size(); offset += chunk_size)
    {
        body += anthropic_event(
            "content_block_delta",
            {{"type", "content_block_delta"},
             {"index", 0},
             {"delta",
              {{"type", "input_json_delta"},
               {"partial_json", arguments.substr(offset, chunk_size)}}}});
    }

    body += anthropic_event(
        "content_block_stop",
        {{"type", "content_block_stop"}, {"index", 0}});
    body += anthropic_event(
        "message_delta",
        {{"type", "message_delta"},
         {"delta", {{"stop_reason", "tool_use"}}},
         {"usage", {{"output_tokens", 7}}}});
    body += anthropic_event("message_stop", {{"type", "message_stop"}});
    return body;
}

inline std::shared_ptr<agent_sdk::Tool> echo_tool(bool terminal = false)
{
    return agent_sdk::makeTool(
        "echo",
        "Echo the supplied text",
        agent_sdk::make_schema({{"text", {{"type", "string"}}}}),
        [](const nlohmann::json &arguments)
        {
            return nlohmann::json{
                {"ok", true},
                {"echo", arguments.value("text", std::string{})}};
        },
        terminal);
}

inline std::shared_ptr<agent_sdk::Tool> terminal_write_tool()
{
    return agent_sdk::makeTool(
        "write_file",
        "Write the final artifact",
        agent_sdk::make_schema(
            {{"path", {{"type", "string"}}},
             {"content", {{"type", "string"}}}},
            {"path", "content"}),
        [](const nlohmann::json &arguments)
        {
            return nlohmann::json{
                {"ok", true},
                {"path", arguments.value("path", std::string{})},
                {"bytes", arguments.value("content", std::string{}).size()}};
        },
        true);
}

inline std::shared_ptr<agent_sdk::Tool> failing_terminal_tool()
{
    return agent_sdk::makeTool(
        "write_file",
        "A terminal tool that reports failure",
        agent_sdk::make_schema({{"path", {{"type", "string"}}}}),
        [](const nlohmann::json &)
        {
            return nlohmann::json{{"ok", false}, {"error", "disk full"}};
        },
        true);
}

inline agent_sdk::AgentOptions fast_options(const std::string &base_url)
{
    agent_sdk::AgentOptions options;
    options.base_url = base_url;
    options.http.connect_timeout = std::chrono::milliseconds(1000);
    options.http.read_timeout = std::chrono::milliseconds(3000);
    options.http.write_timeout = std::chrono::milliseconds(1000);
    options.retry.initial_backoff = std::chrono::milliseconds(1);
    options.retry.max_backoff = std::chrono::milliseconds(5);
    return options;
}

inline agent_sdk::Agent make_openai_agent(
    const std::string &base_url,
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {},
    std::string api_key = "test-key")
{
    if (options.base_url.empty())
        options = fast_options(base_url + "/v1");
    else
        options.base_url = base_url + "/v1";

    return agent_sdk::Agent(agent_sdk::LlmProvider::OPENAI_COMPATIBLE,
                            "test-model",
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            std::move(api_key));
}

inline agent_sdk::Agent make_ollama_agent(
    const std::string &base_url,
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {})
{
    if (options.base_url.empty())
        options = fast_options(base_url);
    else
        options.base_url = base_url;

    return agent_sdk::Agent(agent_sdk::LlmProvider::OLLAMA,
                            "test-model",
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            "");
}

inline agent_sdk::Agent make_anthropic_agent(
    const std::string &base_url,
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {})
{
    if (options.base_url.empty())
        options = fast_options(base_url);
    else
        options.base_url = base_url;

    return agent_sdk::Agent(agent_sdk::LlmProvider::ANTHROPIC,
                            "claude-test",
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            "test-anthropic-key");
}

inline std::vector<agent_sdk::StreamChunk> collect_stream(agent_sdk::Agent &agent,
                                                          const std::string &message,
                                                          agent_sdk::RunOptions options = {})
{
    std::vector<agent_sdk::StreamChunk> chunks;
    agent.runStream("user", message,
                    [&](const agent_sdk::StreamChunk &chunk) { chunks.push_back(chunk); },
                    std::move(options));
    return chunks;
}

inline bool has_chunk(const std::vector<agent_sdk::StreamChunk> &chunks,
                      agent_sdk::StreamChunk::Type type)
{
    for (const auto &chunk : chunks)
    {
        if (chunk.type == type)
            return true;
    }
    return false;
}

inline std::size_t count_chunks(const std::vector<agent_sdk::StreamChunk> &chunks,
                                agent_sdk::StreamChunk::Type type)
{
    std::size_t count = 0;
    for (const auto &chunk : chunks)
    {
        if (chunk.type == type)
            ++count;
    }
    return count;
}

inline bool has_single_terminal_done(const std::vector<agent_sdk::StreamChunk> &chunks)
{
    return !chunks.empty() &&
           count_chunks(chunks, agent_sdk::StreamChunk::DONE) == 1 &&
           chunks.back().type == agent_sdk::StreamChunk::DONE;
}

inline bool has_error_before_done(const std::vector<agent_sdk::StreamChunk> &chunks)
{
    return has_single_terminal_done(chunks) &&
           has_chunk(chunks, agent_sdk::StreamChunk::ERROR);
}

inline std::string chunk_text(const std::vector<agent_sdk::StreamChunk> &chunks,
                              agent_sdk::StreamChunk::Type type)
{
    std::string result;
    for (const auto &chunk : chunks)
    {
        if (chunk.type == type)
            result += chunk.data.value("content", std::string{});
    }
    return result;
}

} // namespace agent_sdk_test
