/*
 * Terminal tools, typed results, hooks, and cancellation.
 *
 * A terminal tool is one whose successful execution completes the agent turn
 * without another round trip to the model. This example exposes a `write_file`
 * tool as terminal, plus a hook that audits every tool call, and shows how to
 * read the structured AgentResult (including partial failures).
 *
 * Run against a local OpenAI-compatible server:
 *   AGENT_SDK_BASE_URL=http://127.0.0.1:8888/v1 ./terminal_tool
 */

#include "agent_sdk/agent_sdk.hpp"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

using namespace agent_sdk;

namespace
{

class AuditHook : public AgentHook
{
public:
    ToolDecision before_tool(const std::string &user_id, const ToolCall &call,
                             nlohmann::json &) override
    {
        std::cout << "[hook] " << user_id << " is calling " << call.name << '\n';
        return ToolDecision::proceed();
    }

    void after_tool(const std::string &, const ToolInvocation &invocation) override
    {
        std::cout << "[hook] " << invocation.name << " finished in "
                  << invocation.duration_ms << "ms (success="
                  << (invocation.success ? "true" : "false") << ")\n";
    }
};

std::shared_ptr<Tool> make_write_tool()
{
    return makeTool(
        "write_file",
        "Write a text file to disk. This completes the task.",
        make_schema(
            {{"path", {{"type", "string"}, {"description", "Target path"}}},
             {"content", {{"type", "string"}, {"description", "File contents"}}}},
            {"path", "content"}),
        [](const nlohmann::json &arguments)
        {
            // A real tool would write here; keep the example side-effect free.
            return nlohmann::json{
                {"ok", true},
                {"path", arguments.value("path", std::string{})},
                {"bytes", arguments.value("content", std::string{}).size()}};
        },
        /*terminal=*/true);
}

} // namespace

int main()
{
    const char *env_base_url = std::getenv("AGENT_SDK_BASE_URL");
    AgentOptions options;
    options.base_url =
        (env_base_url && *env_base_url) ? env_base_url : "http://127.0.0.1:8888/v1";

    Agent agent(LlmProvider::OPENAI_COMPATIBLE,
                "unsloth/Qwen3-8B",
                "You are a concise assistant. Use write_file to finish tasks.",
                {make_write_tool()},
                options,
                "");
    agent.addHook(std::make_shared<AuditHook>());

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    RunOptions run_options;
    run_options.cancel_flag = cancel;

    const AgentResult result = agent.runStream(
        "user-1", "Write 'hello' into greeting.txt",
        [](const StreamChunk &chunk)
        {
            switch (chunk.type)
            {
            case StreamChunk::THINKING:
                std::cout << "[thinking] " << chunk.data.value("content", std::string{}) << '\n';
                break;
            case StreamChunk::ASSISTANT_MESSAGE:
                std::cout << chunk.data.value("content", std::string{});
                break;
            case StreamChunk::TOOL_CALL:
                std::cout << "\n[tool] " << chunk.data.value("tool_name", std::string{}) << '\n';
                break;
            case StreamChunk::ERROR:
                std::cout << "\n[error] " << chunk.data.value("message", std::string{}) << '\n';
                break;
            default:
                break;
            }
        },
        run_options);

    std::cout << "\nstop_reason=" << to_string(result.stop_reason)
              << " iterations=" << result.iterations << '\n';

    if (!result.ok())
    {
        std::cerr << "run failed: " << result.error->message
                  << " (" << to_string(result.error->code) << ")\n";
        return 1;
    }

    return 0;
}
