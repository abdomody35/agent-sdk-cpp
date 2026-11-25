#include "doctest.h"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"

using namespace agent_sdk;

namespace
{

class InspectableTool : public Tool
{
public:
    std::string getName() const override { return "inspect"; }
    std::string getDescription() const override { return "Inspect"; }
    nlohmann::json getSchema() const override
    {
        return {{"type", "function"},
                {"function", {{"name", "inspect"}, {"description", "Inspect"}, {"parameters", nlohmann::json::object()}}}};
    }
    nlohmann::json execute(const nlohmann::json &) override { return {{"ok", true}}; }
};

class MarkerHook : public AgentHook
{
public:
    int before_agent_calls = 0;
    int after_agent_calls = 0;

    void before_agent(const std::string &, std::vector<nlohmann::json> &) override { ++before_agent_calls; }
    void after_agent(const std::string &, const AgentResult &) override { ++after_agent_calls; }
};

} // namespace

TEST_SUITE("public API")
{
    TEST_CASE("version macros and accessors agree")
    {
        CHECK(std::string(kVersion) == AGENT_SDK_VERSION_STRING);
        CHECK(std::string(version_string()) == std::string(kVersion));
        CHECK(AGENT_SDK_VERSION_MAJOR == 1);
    }

    TEST_CASE("legacy configuration JSON is accepted")
    {
        nlohmann::json config = {
            {"provider", "OPENAI-COMPATIBLE"},
            {"model", "test-model"},
            {"system_prompt", "be terse"},
            {"api_key", "declared-key"},
            {"base_url", "http://127.0.0.1:9/v1"},
            {"max_iterations", 4},
            {"read_timeout_ms", 250},
            {"max_history_messages", 12},
            {"temperature", 0.2},
            {"max_tokens", 64},
            {"enable_thinking", false},
            {"extra_body", {{"seed", 7}}},
            {"extra_headers", {{"X-Custom", "yes"}}},
        };

        Agent agent(config, {});
        CHECK(agent.provider() == LlmProvider::OPENAI_COMPATIBLE);
        CHECK(agent.options().max_iterations == 4);
        CHECK(agent.options().http.read_timeout == std::chrono::milliseconds(250));
        CHECK(agent.options().history.max_messages == 12);
        CHECK(agent.options().model.temperature == doctest::Approx(0.2));
        CHECK(agent.options().model.max_tokens == 64);
        CHECK(agent.options().model.enable_thinking == false);
        CHECK(agent.options().extra_body.at("seed") == 7);
        CHECK(agent.options().extra_headers.at("X-Custom") == "yes");
    }

    TEST_CASE("config validation reports actionable errors")
    {
        CHECK_THROWS_AS(Agent(nlohmann::json::array(), {}), std::invalid_argument);
        CHECK_THROWS_AS(Agent(nlohmann::json{{"provider", "OLLAMA"}}, {}), std::invalid_argument);
        CHECK_THROWS_WITH_AS(
            Agent(nlohmann::json{{"provider", "nope"}, {"model", "m"}}, {}),
            "unknown provider 'nope'", std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"}, {"extra_body", 5}}, {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"extra_headers", {{"X", 5}}}},
                  {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", 5}}, {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"max_iterations", "many"}},
                  {}),
            std::invalid_argument);
    }

    TEST_CASE("constructor validation rejects unusable agents")
    {
        AgentOptions options;
        options.base_url = "http://127.0.0.1:9/v1";
        CHECK_THROWS_AS(
            Agent(LlmProvider::OPENAI_COMPATIBLE, "", "sys", {}, options, "k"),
            std::invalid_argument);

        options = AgentOptions{};
        CHECK_THROWS_AS(
            Agent(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {}, options, "k"),
            std::invalid_argument);

        AgentOptions bad_iterations;
        bad_iterations.max_iterations = 0;
        bad_iterations.base_url = "http://127.0.0.1:9/v1";
        CHECK_THROWS_AS(
            Agent(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {}, bad_iterations, "k"),
            std::invalid_argument);

        AgentOptions small_thinking_budget;
        small_thinking_budget.model.max_tokens = 1024;
        small_thinking_budget.model.enable_thinking = true;
        CHECK_THROWS_AS(
            Agent(LlmProvider::ANTHROPIC, "m", "sys", {}, small_thinking_budget, "k"),
            std::invalid_argument);
    }

    TEST_CASE("builder sets options and defaults are explicit")
    {
        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OLLAMA)
                          .model("llama3")
                          .systemPrompt("sys")
                          .baseUrl("http://127.0.0.1:9")
                          .maxIterations(2)
                          .build();

        CHECK(agent.provider() == LlmProvider::OLLAMA);
        CHECK(agent.options().max_iterations == 2);
        CHECK(agent.options().base_url == "http://127.0.0.1:9");
    }

    TEST_CASE("tool registry rejects null, empty, and duplicate tools")
    {
        ToolRegistry registry;
        CHECK_THROWS_AS(registry.add(nullptr), std::invalid_argument);
        CHECK_THROWS_AS(registry.add(makeTool("", "d", {}, [](const nlohmann::json &) { return nlohmann::json(); })),
                        std::invalid_argument);

        registry.add(makeTool("a", "d", {}, [](const nlohmann::json &) { return nlohmann::json(); }));
        CHECK_THROWS_AS(registry.add(makeTool("a", "d", {}, [](const nlohmann::json &) { return nlohmann::json(); })),
                        std::invalid_argument);
        CHECK(registry.size() == 1);
        CHECK(registry.contains("a"));
        CHECK(registry.find("missing") == nullptr);
    }

    TEST_CASE("function tools generate wire schemas and terminal semantics")
    {
        auto tool = makeTool("write", "Write a file",
                             make_schema({{"path", {{"type", "string"}}}}, {"path"}),
                             [](const nlohmann::json &) { return nlohmann::json{{"ok", true}}; },
                             true);

        const auto schema = tool->getSchema();
        CHECK(schema["type"] == "function");
        CHECK(schema["function"]["name"] == "write");
        CHECK(schema["function"]["parameters"]["required"][0] == "path");
        CHECK(tool->isTerminal());
        CHECK(tool->isTerminalResult(nlohmann::json{{"ok", true}}));
        CHECK_FALSE(tool->isTerminalResult(nlohmann::json{{"ok", false}}));
        CHECK_FALSE(tool->isTerminalResult(nlohmann::json{{"error", "boom"}}));
        CHECK(tool->isTerminalResult(nlohmann::json{{"error", ""}}));
        CHECK(tool->isTerminalResult(nlohmann::json("plain")));
    }

    TEST_CASE("non-terminal tools never report terminal results")
    {
        auto tool = makeTool("read", "Read",
                             make_schema({}),
                             [](const nlohmann::json &) { return nlohmann::json{{"ok", true}}; });
        CHECK_FALSE(tool->isTerminal());
        CHECK_FALSE(tool->isTerminalResult(nlohmann::json{{"ok", true}}));
    }

    TEST_CASE("custom tool subclasses are supported")
    {
        std::vector<std::shared_ptr<Tool>> tools = {std::make_shared<InspectableTool>()};
        AgentOptions options;
        options.base_url = "http://127.0.0.1:9/v1";
        Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", tools, options, "k");
        CHECK(agent.options().base_url == "http://127.0.0.1:9/v1");
    }

    TEST_CASE("history can be replaced, read, and cleared")
    {
        Agent agent(LlmProvider::OLLAMA, "m", "sys", {});
        CHECK(agent.getHistory("u").is_array());
        CHECK(agent.getHistory("u").empty());

        nlohmann::json messages = nlohmann::json::array(
            {{{"role", "user"}, {"content", "hello"}},
             {{"role", "assistant"}, {"content", "hi"}}});
        agent.setHistory("u", messages);
        CHECK(agent.getHistory("u").size() == 2);
        CHECK(agent.getHistory("u")[0]["content"] == "hello");

        agent.clearHistory("u");
        CHECK(agent.getHistory("u").empty());

        agent.setHistory("u", messages);
        agent.clearAllHistories();
        CHECK(agent.getHistory("u").empty());

        CHECK_THROWS_AS(agent.setHistory("u", nlohmann::json::object()), std::invalid_argument);
        CHECK_THROWS_AS(agent.setHistory("u", nlohmann::json::array({5})), std::invalid_argument);
    }

    TEST_CASE("hooks can be registered and null hooks are rejected")
    {
        Agent agent(LlmProvider::OLLAMA, "m", "sys", {});
        auto hook = std::make_shared<MarkerHook>();
        agent.addHook(hook);
        CHECK_THROWS_AS(agent.addHook(nullptr), std::invalid_argument);
        CHECK(hook->before_agent_calls == 0);
    }

    TEST_CASE("agent is move-only and leaves a valid moved-from shell")
    {
        AgentOptions options;
        options.base_url = "http://127.0.0.1:9/v1";
        Agent first(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {}, options, "k");
        Agent second = std::move(first);
        CHECK(second.provider() == LlmProvider::OPENAI_COMPATIBLE);

        Agent third(LlmProvider::OLLAMA, "m", "sys", {});
        third = std::move(second);
        CHECK(third.provider() == LlmProvider::OPENAI_COMPATIBLE);
    }

    TEST_CASE("stop conditions helpers behave predictably")
    {
        StopContext context;
        context.tool_calls.push_back(ToolInvocation{});
        context.tool_calls.back().name = "echo";
        context.tool_calls.back().terminal = true;
        context.tool_calls.back().success = true;
        context.usage = Usage{1, 2, 3};

        CHECK(stop_conditions::has_terminal_tool_success()(context));
        CHECK(stop_conditions::has_tool_call("echo")(context));
        CHECK_FALSE(stop_conditions::has_tool_call("other")(context));
        CHECK(stop_conditions::max_total_tokens(3)(context));
        CHECK_FALSE(stop_conditions::max_total_tokens(4)(context));
    }

    TEST_CASE("error codes and stop reasons stringify stably")
    {
        CHECK(std::string(to_string(ErrorCode::RateLimited)) == "rate_limited");
        CHECK(std::string(to_string(StopReason::TerminalTool)) == "terminal_tool");
        Error error;
        CHECK_FALSE(error.ok());
        error.code = ErrorCode::None;
        CHECK(error.ok());
    }

    TEST_CASE("stream chunk enum values are stable for ABI consumers")
    {
        CHECK(static_cast<int>(StreamChunk::THINKING) == 0);
        CHECK(static_cast<int>(StreamChunk::TOOL_CALL) == 1);
        CHECK(static_cast<int>(StreamChunk::TOOL_RESULT) == 2);
        CHECK(static_cast<int>(StreamChunk::ASSISTANT_MESSAGE) == 3);
        CHECK(static_cast<int>(StreamChunk::ERROR) == 4);
        CHECK(static_cast<int>(StreamChunk::DONE) == 5);
        CHECK(static_cast<int>(StreamChunk::USAGE) == 6);
    }
}
