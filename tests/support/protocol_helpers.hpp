/*
 * agent-sdk-cpp test support: provider wire-format builders and small tools.
 */
#pragma once

#include <chrono>
#include <cstdint>
#include <map>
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

inline std::string gemini_text_stream(const std::string &text,
                                      const std::string &finish_reason = "STOP",
                                      int prompt_tokens = 10,
                                      int candidates_tokens = 5,
                                      int thoughts_tokens = 0)
{
    std::string body;
    body += sse({{"candidates",
                  {{{"content", {{"role", "model"}, {"parts", {{{"text", text}}}}}},
                    {"index", 0}}}}});
    nlohmann::json usage = {
        {"promptTokenCount", prompt_tokens},
        {"candidatesTokenCount", candidates_tokens},
        {"totalTokenCount", prompt_tokens + candidates_tokens + thoughts_tokens}};
    if (thoughts_tokens > 0)
        usage["thoughtsTokenCount"] = thoughts_tokens;
    body += sse({{"candidates",
                  {{{"content", {{"role", "model"}, {"parts", {{{"text", ""}}}}}},
                    {"finishReason", finish_reason},
                    {"index", 0}}}},
                 {"usageMetadata", std::move(usage)}});
    return body;
}

inline std::string gemini_tool_stream(const std::string &name,
                                      const nlohmann::json &args,
                                      const std::string &id = "",
                                      const std::string &finish_reason = "STOP")
{
    nlohmann::json fc = {{"name", name}, {"args", args}};
    if (!id.empty())
        fc["id"] = id;
    return sse({{"candidates",
                 {{{"content", {{"role", "model"}, {"parts", {{{"functionCall", std::move(fc)}}}}}},
                   {"finishReason", finish_reason},
                   {"index", 0}}}},
                {"usageMetadata",
                 {{"promptTokenCount", 9}, {"candidatesTokenCount", 4}, {"totalTokenCount", 13}}}});
}

inline std::string gemini_thinking_tool_stream(const std::string &thought_text,
                                               const std::string &thought_sig,
                                               const std::string &name,
                                               const nlohmann::json &args,
                                               const std::string &call_id,
                                               const std::string &call_sig)
{
    nlohmann::json thought_part = {
        {"thought", true},
        {"text", thought_text},
        {"thoughtSignature", thought_sig}};
    nlohmann::json fc_part = {
        {"functionCall", {{"name", name}, {"args", args}, {"id", call_id}}},
        {"thoughtSignature", call_sig}};
    return sse({{"candidates",
                 {{{"content", {{"role", "model"}, {"parts", {std::move(thought_part), std::move(fc_part)}}}},
                   {"finishReason", "STOP"},
                   {"index", 0}}}}});
}

inline std::string responses_text_stream(const std::string &text,
                                         const std::string &status = "completed",
                                         int input_tokens = 10,
                                         int output_tokens = 5)
{
    std::string body;
    body += sse({{"type", "response.output_text.delta"},
                 {"output_index", 0},
                 {"delta", text}});
    body += sse({{"type", "response.completed"},
                 {"response",
                  {{"id", "resp_test"},
                   {"status", status},
                   {"usage",
                    {{"input_tokens", input_tokens},
                     {"output_tokens", output_tokens},
                     {"total_tokens", input_tokens + output_tokens}}}}}});
    return body;
}

inline std::string responses_tool_stream(const std::string &name,
                                         const std::string &arguments,
                                         const std::string &call_id = "call_1",
                                         const std::string &item_id = "fc_1",
                                         std::size_t chunk_size = 4)
{
    std::string body;
    body += sse({{"type", "response.output_item.added"},
                 {"output_index", 0},
                 {"item",
                  {{"id", item_id},
                   {"type", "function_call"},
                   {"call_id", call_id},
                   {"name", name},
                   {"arguments", ""}}}});

    for (std::size_t offset = 0; offset < arguments.size(); offset += chunk_size)
    {
        body += sse({{"type", "response.function_call_arguments.delta"},
                     {"output_index", 0},
                     {"item_id", item_id},
                     {"delta", arguments.substr(offset, chunk_size)}});
    }

    body += sse({{"type", "response.function_call_arguments.done"},
                 {"output_index", 0},
                 {"item_id", item_id},
                 {"arguments", arguments}});
    body += sse({{"type", "response.output_item.done"},
                 {"output_index", 0},
                 {"item",
                  {{"id", item_id},
                   {"type", "function_call"},
                   {"call_id", call_id},
                   {"name", name},
                   {"arguments", arguments}}}});
    body += sse({{"type", "response.completed"},
                 {"response",
                  {{"id", "resp_test"},
                   {"status", "completed"},
                   {"usage", {{"input_tokens", 12}, {"output_tokens", 6}, {"total_tokens", 18}}}}}});
    return body;
}

inline std::string cohere_text_stream(const std::string &text,
                                      const std::string &finish_reason = "COMPLETE",
                                      int input_tokens = 10,
                                      int output_tokens = 5)
{
    std::string body;
    body += sse({{"type", "content-delta"},
                 {"index", 0},
                 {"delta", {{"message", {{"content", {{"text", text}}}}}}}});
    body += sse({{"type", "message-end"},
                 {"delta",
                  {{"finish_reason", finish_reason},
                   {"usage",
                    {{"tokens", {{"input_tokens", input_tokens}, {"output_tokens", output_tokens}}}}}}}});
    return body;
}

inline std::string cohere_tool_stream(const std::string &name,
                                      const std::string &arguments,
                                      const std::string &id = "call_1",
                                      const std::string &tool_plan = "",
                                      std::size_t chunk_size = 4)
{
    std::string body;
    if (!tool_plan.empty())
    {
        body += sse({{"type", "tool-plan-delta"},
                     {"delta", {{"message", {{"tool_plan", tool_plan}}}}}});
    }
    body += sse({{"type", "tool-call-start"},
                 {"index", 0},
                 {"delta",
                  {{"message",
                    {{"tool_calls",
                      {{"id", id},
                       {"type", "function"},
                       {"function", {{"name", name}, {"arguments", ""}}}}}}}}}});
    for (std::size_t offset = 0; offset < arguments.size(); offset += chunk_size)
    {
        body += sse({{"type", "tool-call-delta"},
                     {"index", 0},
                     {"delta",
                      {{"message",
                        {{"tool_calls",
                          {{"function", {{"arguments", arguments.substr(offset, chunk_size)}}}}}}}}}});
    }
    body += sse({{"type", "tool-call-end"}, {"index", 0}});
    body += sse({{"type", "message-end"},
                 {"delta",
                  {{"finish_reason", "TOOL_CALL"},
                   {"usage", {{"tokens", {{"input_tokens", 8}, {"output_tokens", 4}}}}}}}});
    return body;
}

inline void append_be32(std::string &out, std::uint32_t value)
{
    out.push_back(static_cast<char>((value >> 24) & 0xFFu));
    out.push_back(static_cast<char>((value >> 16) & 0xFFu));
    out.push_back(static_cast<char>((value >> 8) & 0xFFu));
    out.push_back(static_cast<char>(value & 0xFFu));
}

inline void append_be16(std::string &out, std::uint16_t value)
{
    out.push_back(static_cast<char>((value >> 8) & 0xFFu));
    out.push_back(static_cast<char>(value & 0xFFu));
}

inline std::string encode_aws_event_stream_frame(const std::map<std::string, std::string> &headers,
                                                 const std::string &payload)
{
    std::string encoded_headers;
    for (const auto &entry : headers)
    {
        encoded_headers.push_back(static_cast<char>(entry.first.size() & 0xFFu));
        encoded_headers.append(entry.first);
        encoded_headers.push_back(7); // string header value type
        append_be16(encoded_headers, static_cast<std::uint16_t>(entry.second.size()));
        encoded_headers.append(entry.second);
    }

    const std::uint32_t headers_length = static_cast<std::uint32_t>(encoded_headers.size());
    const std::uint32_t total_length =
        12u + headers_length + static_cast<std::uint32_t>(payload.size()) + 4u;

    std::string frame;
    frame.reserve(total_length);
    append_be32(frame, total_length);
    append_be32(frame, headers_length);
    const std::uint32_t prelude_crc = agent_sdk::detail::crc32(frame.data(), 8);
    append_be32(frame, prelude_crc);
    frame.append(encoded_headers);
    frame.append(payload);
    const std::uint32_t message_crc = agent_sdk::detail::crc32(frame.data(), frame.size());
    append_be32(frame, message_crc);
    return frame;
}

inline std::string bedrock_event_frame(const std::string &event_type,
                                       const nlohmann::json &payload)
{
    return encode_aws_event_stream_frame(
        {{":content-type", "application/json"},
         {":event-type", event_type},
         {":message-type", "event"}},
        payload.dump());
}

inline std::string bedrock_exception_frame(const std::string &exception_type,
                                           const nlohmann::json &payload)
{
    return encode_aws_event_stream_frame(
        {{":content-type", "application/json"},
         {":exception-type", exception_type},
         {":message-type", "exception"}},
        payload.dump());
}

inline std::string bedrock_text_stream(const std::string &text,
                                       const std::string &stop_reason = "end_turn",
                                       int input_tokens = 10,
                                       int output_tokens = 5)
{
    std::string body;
    body += bedrock_event_frame(
        "contentBlockDelta",
        {{"contentBlockIndex", 0}, {"delta", {{"text", text}}}});
    body += bedrock_event_frame("contentBlockStop", {{"contentBlockIndex", 0}});
    body += bedrock_event_frame("messageStop", {{"stopReason", stop_reason}});
    body += bedrock_event_frame(
        "metadata",
        {{"usage",
          {{"inputTokens", input_tokens},
           {"outputTokens", output_tokens},
           {"totalTokens", input_tokens + output_tokens}}}});
    return body;
}

inline std::string bedrock_tool_stream(const std::string &name,
                                       const std::string &partial_json,
                                       const std::string &tool_use_id = "tooluse_1",
                                       std::size_t chunk_size = 5)
{
    std::string body;
    body += bedrock_event_frame(
        "contentBlockStart",
        {{"contentBlockIndex", 0},
         {"start", {{"toolUse", {{"toolUseId", tool_use_id}, {"name", name}}}}}});
    for (std::size_t offset = 0; offset < partial_json.size(); offset += chunk_size)
    {
        body += bedrock_event_frame(
            "contentBlockDelta",
            {{"contentBlockIndex", 0},
             {"delta", {{"toolUse", {{"input", partial_json.substr(offset, chunk_size)}}}}}});
    }
    body += bedrock_event_frame("contentBlockStop", {{"contentBlockIndex", 0}});
    body += bedrock_event_frame("messageStop", {{"stopReason", "tool_use"}});
    body += bedrock_event_frame(
        "metadata",
        {{"usage", {{"inputTokens", 9}, {"outputTokens", 4}, {"totalTokens", 13}}}});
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

inline agent_sdk::Agent make_gemini_agent(
    const std::string &base_url,
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {})
{
    if (options.base_url.empty())
        options = fast_options(base_url + "/v1beta");
    else
        options.base_url = base_url + "/v1beta";

    return agent_sdk::Agent(agent_sdk::LlmProvider::GEMINI,
                            "gemini-2.5-flash",
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            "test-gemini-key");
}

inline agent_sdk::Agent make_responses_agent(
    const std::string &base_url,
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {})
{
    if (options.base_url.empty())
        options = fast_options(base_url + "/v1");
    else
        options.base_url = base_url + "/v1";

    return agent_sdk::Agent(agent_sdk::LlmProvider::OPENAI_RESPONSES,
                            "gpt-5-mini",
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            "test-openai-key");
}

inline agent_sdk::Agent make_azure_agent(
    const std::string &base_url,
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {},
    std::string api_key = "test-azure-key")
{
    if (options.base_url.empty())
        options = fast_options(base_url);
    else
        options.base_url = base_url;

    return agent_sdk::Agent(agent_sdk::LlmProvider::AZURE_OPENAI,
                            "gpt-4o-deployment",
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            std::move(api_key));
}

inline agent_sdk::Agent make_bedrock_agent(
    const std::string &base_url,
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {},
    std::string api_key = "test-bedrock-key")
{
    if (options.base_url.empty())
        options = fast_options(base_url);
    else
        options.base_url = base_url;

    return agent_sdk::Agent(agent_sdk::LlmProvider::BEDROCK,
                            "anthropic.claude-3-5-sonnet-20241022-v2:0",
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            std::move(api_key));
}

inline agent_sdk::Agent make_vertex_agent(
    const std::string &base_url,
    std::string model = "gemini-2.5-flash",
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {})
{
    if (options.base_url.empty())
        options = fast_options(base_url);
    else
        options.base_url = base_url;

    return agent_sdk::Agent(agent_sdk::LlmProvider::VERTEX_AI,
                            std::move(model),
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            "test-vertex-token");
}

inline agent_sdk::Agent make_cohere_agent(
    const std::string &base_url,
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {},
    agent_sdk::AgentOptions options = {})
{
    if (options.base_url.empty())
        options = fast_options(base_url + "/v2");
    else
        options.base_url = base_url + "/v2";

    return agent_sdk::Agent(agent_sdk::LlmProvider::COHERE,
                            "command-a-03-2025",
                            "You are a deterministic test agent.",
                            std::move(tools),
                            std::move(options),
                            "test-cohere-key");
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
