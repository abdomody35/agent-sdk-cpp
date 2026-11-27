#include "doctest.h"

#include <chrono>
#include <limits>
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
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"max_history_messages", -1}},
                  {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"max_history_messages", "ten"}},
                  {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"max_iterations", 1e30}},
                  {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"max_iterations", 2.5}},
                  {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"max_iterations", 4294967297LL}},
                  {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"max_tool_calls", 4294967296LL}},
                  {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"read_timeout_ms", 2.5}},
                  {}),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(nlohmann::json{{"provider", "OLLAMA"}, {"model", "m"},
                                 {"read_timeout_ms", 1e30}},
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

        AgentOptions bad = options;
        bad = AgentOptions{};
        bad.http.connect_timeout = std::chrono::milliseconds(0);
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.http.read_timeout = std::chrono::milliseconds(0);
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.http.write_timeout = std::chrono::milliseconds(-5);
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.retry.max_retries = -1;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.retry.initial_backoff = std::chrono::milliseconds(-1);
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.retry.max_backoff = std::chrono::milliseconds(-1);
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.retry.initial_backoff = std::chrono::milliseconds(500);
        bad.retry.max_backoff = std::chrono::milliseconds(100);
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        for (const double multiplier : {0.0, -1.0,
                                        std::numeric_limits<double>::quiet_NaN(),
                                        std::numeric_limits<double>::infinity()})
        {
            bad = AgentOptions{};
            bad.retry.backoff_multiplier = multiplier;
            CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);
        }

        bad = AgentOptions{};
        bad.usage_limits.max_total_tokens = 0;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.usage_limits.max_tool_calls = -1;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.model.max_tokens = 0;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        for (const double bad_float : {std::numeric_limits<double>::quiet_NaN(),
                                       std::numeric_limits<double>::infinity(),
                                       -std::numeric_limits<double>::infinity()})
        {
            bad = AgentOptions{};
            bad.model.temperature = bad_float;
            CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

            bad = AgentOptions{};
            bad.model.top_p = bad_float;
            CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);
        }

        const auto over_max_ms =
            std::chrono::milliseconds(static_cast<long long>(std::numeric_limits<int>::max()) + 1);

        bad = AgentOptions{};
        bad.http.connect_timeout = over_max_ms;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.http.read_timeout = over_max_ms;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.http.write_timeout = over_max_ms;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.retry.max_backoff = over_max_ms;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        bad = AgentOptions{};
        bad.retry.initial_backoff = over_max_ms;
        bad.retry.max_backoff = over_max_ms;
        CHECK_THROWS_AS(Agent(LlmProvider::OLLAMA, "m", "sys", {}, bad), std::invalid_argument);

        for (const char *key : {"connect_timeout_ms", "read_timeout_ms", "write_timeout_ms",
                                "retry_max_backoff_ms"})
        {
            nlohmann::json cfg = {
                {"provider", "ollama"},
                {"model", "m"},
                {key, 2147483648LL}};
            CHECK_THROWS_AS(Agent(cfg, {}), std::invalid_argument);
        }

        nlohmann::json bad_initial_cfg = {
            {"provider", "ollama"},
            {"model", "m"},
            {"retry_initial_backoff_ms", 2147483648LL},
            {"retry_max_backoff_ms", 2147483648LL}};
        CHECK_THROWS_AS(Agent(bad_initial_cfg, {}), std::invalid_argument);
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
        CHECK_FALSE(tool->isTerminalResult(nlohmann::json{{"error", true}}));
        CHECK(tool->isTerminalResult(nlohmann::json{{"error", false}}));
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

    TEST_CASE("error codes, stop reasons, and log levels stringify stably")
    {
        CHECK(std::string(to_string(ErrorCode::RateLimited)) == "rate_limited");
        CHECK(std::string(to_string(StopReason::TerminalTool)) == "terminal_tool");
        CHECK(std::string(to_string(LogLevel::Trace)) == "TRACE");
        CHECK(std::string(to_string(LogLevel::Debug)) == "DEBUG");
        CHECK(std::string(to_string(LogLevel::Info)) == "INFO");
        CHECK(std::string(to_string(LogLevel::Warning)) == "WARNING");
        CHECK(std::string(to_string(LogLevel::Error)) == "ERROR");
        CHECK(std::string(to_string(LogLevel::Critical)) == "CRITICAL");
        CHECK(std::string(to_string(LogLevel::Off)) == "OFF");
        Error error;
        CHECK_FALSE(error.ok());
        error.code = ErrorCode::None;
        CHECK(error.ok());
    }

    TEST_CASE("Usage::add computes missing total_tokens per operand")
    {
        Usage total{10, 5, 15};
        total.add(Usage{4, 6, 0});
        CHECK(total.prompt_tokens == 14);
        CHECK(total.completion_tokens == 11);
        CHECK(total.total_tokens == 25);

        Usage clamped{10, 5, 15};
        clamped.add(Usage{10, 20, -500});
        CHECK(clamped.prompt_tokens == 20);
        CHECK(clamped.completion_tokens == 25);
        CHECK(clamped.total_tokens == 45);

        Usage negative{0, 0, 0};
        negative.add(Usage{-5, -7, -9});
        CHECK(negative.prompt_tokens == 0);
        CHECK(negative.completion_tokens == 0);
        CHECK(negative.total_tokens == 0);

        Usage saturated{std::numeric_limits<int>::max() - 10, 0, std::numeric_limits<int>::max() - 5};
        saturated.add(Usage{50, 0, 100});
        CHECK(saturated.prompt_tokens == std::numeric_limits<int>::max());
        CHECK(saturated.total_tokens == std::numeric_limits<int>::max());
    }

    TEST_CASE("detail timeout splitting and token parsing clamp bounds safely")
    {
        const auto neg = detail::split_timeout_ms(std::chrono::milliseconds(-5));
        CHECK(neg.first == 0);
        CHECK(neg.second == 0);

        const auto clamped = detail::split_timeout_ms(std::chrono::milliseconds(5000000000LL));
        CHECK(clamped.first == 2147483);
        CHECK(clamped.second == 647000);

        const nlohmann::json obj = {
            {"neg", -500},
            {"huge_u", 5000000000ULL},
            {"huge_s", 5000000000LL}};
        CHECK(detail::json_token_count_or(obj, "neg", 9) == 0);
        CHECK(detail::json_token_count_or(obj, "huge_u", 0) == std::numeric_limits<int>::max());
        CHECK(detail::json_token_count_or(obj, "huge_s", 0) == std::numeric_limits<int>::max());
        CHECK(detail::json_token_count_or(obj, "missing", 7) == 7);
        CHECK(detail::json_token_count_or(obj, "missing", -3) == 0);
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

    TEST_CASE("to_string(LlmProvider) and parse_provider cover all providers and aliases")
    {
        const std::vector<std::pair<LlmProvider, const char *>> expected = {
            {LlmProvider::OLLAMA, "ollama"},
            {LlmProvider::OPENROUTER, "openrouter"},
            {LlmProvider::OPENAI_COMPATIBLE, "openai_compatible"},
            {LlmProvider::ANTHROPIC, "anthropic"},
            {LlmProvider::OPENAI, "openai"},
            {LlmProvider::OPENAI_RESPONSES, "openai_responses"},
            {LlmProvider::GEMINI, "gemini"},
            {LlmProvider::AZURE_OPENAI, "azure_openai"},
            {LlmProvider::BEDROCK, "bedrock"},
            {LlmProvider::VERTEX_AI, "vertex_ai"},
            {LlmProvider::COHERE, "cohere"},
            {LlmProvider::DEEPSEEK, "deepseek"},
            {LlmProvider::GROQ, "groq"},
            {LlmProvider::XAI, "xai"},
            {LlmProvider::MISTRAL, "mistral"},
            {LlmProvider::TOGETHER, "together"},
            {LlmProvider::FIREWORKS, "fireworks"},
            {LlmProvider::CEREBRAS, "cerebras"},
            {LlmProvider::PERPLEXITY, "perplexity"},
            {LlmProvider::NVIDIA, "nvidia"},
            {LlmProvider::SAMBANOVA, "sambanova"},
            {LlmProvider::GITHUB_MODELS, "github_models"},
            {LlmProvider::MOONSHOT, "moonshot"},
            {LlmProvider::DASHSCOPE, "dashscope"},
            {LlmProvider::LM_STUDIO, "lm_studio"},
            {LlmProvider::LLAMA_CPP, "llama_cpp"},
            {LlmProvider::VLLM, "vllm"},
            {LlmProvider::UNSLOTH, "unsloth"},
            {LlmProvider::CUSTOM, "custom"},
        };

        for (const auto &entry : expected)
        {
            CHECK(std::string(to_string(entry.first)) == entry.second);
            if (entry.first != LlmProvider::CUSTOM)
                CHECK(detail::parse_provider(entry.second) == entry.first);
        }

        CHECK(detail::parse_provider("claude") == LlmProvider::ANTHROPIC);
        CHECK(detail::parse_provider("responses") == LlmProvider::OPENAI_RESPONSES);
        CHECK(detail::parse_provider("google-gemini") == LlmProvider::GEMINI);
        CHECK(detail::parse_provider("azure") == LlmProvider::AZURE_OPENAI);
        CHECK(detail::parse_provider("aws.bedrock") == LlmProvider::BEDROCK);
        CHECK(detail::parse_provider("google vertex") == LlmProvider::VERTEX_AI);
        CHECK(detail::parse_provider("grok") == LlmProvider::XAI);
        CHECK(detail::parse_provider("kimi") == LlmProvider::MOONSHOT);
        CHECK(detail::parse_provider("qwen") == LlmProvider::DASHSCOPE);
        CHECK(detail::parse_provider("lmstudio") == LlmProvider::LM_STUDIO);
        CHECK(detail::parse_provider("llamacpp") == LlmProvider::LLAMA_CPP);
        CHECK(detail::parse_provider("unsloth_studio") == LlmProvider::UNSLOTH);

        CHECK_THROWS_AS(detail::parse_provider("custom"), std::invalid_argument);
    }

    TEST_CASE("cloud options JSON parsing and provider validation checks")
    {
        nlohmann::json bedrock_cfg = {
            {"provider", "bedrock"},
            {"model", "anthropic.claude-3-5-sonnet-20241022-v2:0"},
            {"aws_region", "eu-central-1"},
            {"aws_access_key_id", "AKIAEXAMPLE"},
            {"aws_secret_access_key", "secret-val"},
            {"aws_session_token", "sess-val"}};
        Agent bedrock(bedrock_cfg, {});
        CHECK(bedrock.provider() == LlmProvider::BEDROCK);
        CHECK(bedrock.options().cloud.aws_region == "eu-central-1");
        CHECK(bedrock.options().cloud.aws_access_key_id == "AKIAEXAMPLE");
        CHECK(bedrock.options().cloud.aws_session_token == "sess-val");

        nlohmann::json vertex_cfg = {
            {"provider", "vertex_ai"},
            {"model", "gemini-2.5-flash"},
            {"gcp_project", "proj-123"},
            {"gcp_location", "europe-west4"}};
        Agent vertex(vertex_cfg, {});
        CHECK(vertex.provider() == LlmProvider::VERTEX_AI);
        CHECK(vertex.options().cloud.gcp_project == "proj-123");
        CHECK(vertex.options().cloud.gcp_location == "europe-west4");

        nlohmann::json azure_cfg = {
            {"provider", "azure_openai"},
            {"model", "gpt-4o"},
            {"base_url", "https://res.openai.azure.com"},
            {"azure_api_version", "2024-10-21"}};
        Agent azure(azure_cfg, {});
        CHECK(azure.options().cloud.azure_api_version == "2024-10-21");

        CHECK_THROWS_AS(Agent(LlmProvider::CUSTOM, "m", "sys", {}), std::invalid_argument);
        CHECK_THROWS_AS(Agent(std::unique_ptr<ProviderAdapter>{}, "sys", {}), std::invalid_argument);
        CHECK_THROWS_AS(Agent(LlmProvider::AZURE_OPENAI, "m", "sys", {}), std::invalid_argument);
        CHECK_THROWS_AS(Agent(LlmProvider::VERTEX_AI, "gemini-2.5-flash", "sys", {}), std::invalid_argument);

        AgentOptions partial_aws;
        partial_aws.cloud.aws_access_key_id = "only-key-id";
        CHECK_THROWS_AS(
            Agent(LlmProvider::BEDROCK, "m", "sys", {}, partial_aws),
            std::invalid_argument);

        AgentOptions small_vertex_claude;
        small_vertex_claude.cloud.gcp_project = "proj";
        small_vertex_claude.model.max_tokens = 1024;
        small_vertex_claude.model.enable_thinking = true;
        CHECK_THROWS_AS(
            Agent(LlmProvider::VERTEX_AI, "claude-sonnet-4-5", "sys", {}, small_vertex_claude),
            std::invalid_argument);
        CHECK_THROWS_AS(
            Agent(LlmProvider::VERTEX_AI, "models/claude-sonnet-4-5", "sys", {}, small_vertex_claude),
            std::invalid_argument);

        AgentOptions small_bedrock_claude;
        small_bedrock_claude.model.max_tokens = 1024;
        small_bedrock_claude.model.enable_thinking = true;
        CHECK_THROWS_AS(
            Agent(LlmProvider::BEDROCK, "anthropic.claude-3-5-sonnet-20241022-v2:0", "sys", {},
                  small_bedrock_claude),
            std::invalid_argument);

        AgentOptions failing_opts;
        failing_opts.model.max_tokens = 0;
        failing_opts.cloud.aws_secret_access_key = "early-registered-aws-secret-value";
        CHECK_THROWS_AS(
            Agent(LlmProvider::BEDROCK, "m", "sys", {}, failing_opts, "early-registered-api-key"),
            std::invalid_argument);
        const std::string scrubbed = detail::redact_secrets(
            "key=early-registered-api-key sec=early-registered-aws-secret-value");
        CHECK(scrubbed.find("early-registered-api-key") == std::string::npos);
        CHECK(scrubbed.find("early-registered-aws-secret-value") == std::string::npos);
    }
}
