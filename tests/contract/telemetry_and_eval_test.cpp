#include "doctest.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk::telemetry;
using namespace agent_sdk::eval;
using namespace agent_sdk_test;

namespace
{

class BlockingAuditHook : public AgentHook
{
public:
    ToolDecision before_tool(const std::string &,
                             const ToolCall &call,
                             nlohmann::json &args) override
    {
        if (call.name == "calc" && args.value("x", 0) == 999)
            return ToolDecision::block("blocked 999");
        return ToolDecision::proceed();
    }
};

} // namespace

TEST_SUITE("telemetry and eval contract")
{
    TEST_CASE("Agent::Builder::tracer emits OTLP GenAI spans over HTTP, propagates traceparent, and handles blocked tools and errors")
    {
        ScenarioServer server;
        std::mutex otlp_mutex;
        std::vector<nlohmann::json> otlp_batches;
        std::atomic<int> llm_calls{0};

        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            if (req.target == "/v1/traces")
            {
                std::lock_guard<std::mutex> lock(otlp_mutex);
                otlp_batches.push_back(nlohmann::json::parse(req.body));
                conn.write(http_response(200, R"({"partialSuccess":{}})", "application/json"));
                return;
            }
            if (req.target == "/fail/v1/chat/completions")
            {
                conn.write(http_response(500, R"({"error":{"message":"upstream down"}})", "application/json"));
                return;
            }

            CHECK(req.header("traceparent").rfind("00-", 0) == 0);
            const int n = llm_calls.fetch_add(1);
            if (n == 0)
            {
                conn.write(http_response(200, openai_tool_stream("calc", R"({"x":21})")));
            }
            else if (n == 1)
            {
                conn.write(http_response(200, openai_text_stream("Result is 42.")));
            }
            else if (n == 2)
            {
                conn.write(http_response(200, openai_tool_stream("calc", R"({"x":999})")));
            }
            else
            {
                conn.write(http_response(200, openai_text_stream("Calc 999 was blocked.")));
            }
        });
        server.start();

        auto calc = makeTool(
            "calc",
            "Double x",
            make_schema({{"x", {{"type", "integer"}}}}, {"x"}),
            [](const nlohmann::json &args)
            {
                return nlohmann::json{{"y", args.value("x", 0) * 2}};
            });

        OtlpHttpExporterOptions otlp_opts;
        otlp_opts.endpoint = server.base_url() + "/v1/traces";
        otlp_opts.headers["x-otlp-token"] = "otel-collector-secret";
        otlp_opts.async_export = true;
        otlp_opts.max_batch_size = 16;
        otlp_opts.export_interval = std::chrono::milliseconds(50);

        auto in_mem = std::make_shared<InMemorySpanExporter>();
        auto otlp_exp = std::make_shared<OtlpHttpSpanExporter>(otlp_opts);

        class MultiExporter : public SpanExporter
        {
        public:
            MultiExporter(std::shared_ptr<SpanExporter> a, std::shared_ptr<SpanExporter> b)
                : a_(std::move(a)), b_(std::move(b))
            {
            }
            void export_spans(const std::vector<SpanData> &spans,
                              const nlohmann::json &payload) override
            {
                a_->export_spans(spans, payload);
                b_->export_spans(spans, payload);
            }
            bool flush(std::chrono::milliseconds timeout) override
            {
                return a_->flush(timeout) && b_->flush(timeout);
            }
            void shutdown() override
            {
                a_->shutdown();
                b_->shutdown();
            }

        private:
            std::shared_ptr<SpanExporter> a_;
            std::shared_ptr<SpanExporter> b_;
        };

        TracerOptions t_opts;
        t_opts.service_name = "contract-agent";
        t_opts.service_version = "1.0.0";
        t_opts.capture_prompts_and_outputs = false; // privacy-by-default

        auto tracer = std::make_shared<Tracer>(
            std::make_shared<MultiExporter>(in_mem, otlp_exp), t_opts);

        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("test-otel-model")
                          .systemPrompt("Sys.")
                          .tools({calc})
                          .options(fast_options(server.base_url() + "/v1"))
                          .apiKey("sk-agent-key-secret")
                          .tracer(tracer)
                          .build();

        const AgentResult ok_res = agent.run("u1", "Compute double of 21");
        REQUIRE(ok_res.ok());
        CHECK(ok_res.text == "Result is 42.");
        REQUIRE(tracer->flush(std::chrono::milliseconds(3000)));

        // Verify span hierarchy: 1 invoke_agent root + 2 chat spans + 1 execute_tool span
        const auto spans = in_mem->spans();
        REQUIRE(spans.size() == 4);

        const SpanData *root = nullptr;
        int chat_count = 0;
        int tool_count = 0;
        for (const auto &s : spans)
        {
            if (s.name == "invoke_agent")
                root = &s;
            else if (s.name.rfind("chat ", 0) == 0)
                ++chat_count;
            else if (s.name == "execute_tool calc")
                ++tool_count;
        }
        REQUIRE(root != nullptr);
        CHECK(chat_count == 2);
        CHECK(tool_count == 1);
        CHECK(root->status == SpanStatusCode::Ok);
        for (const auto &s : spans)
        {
            if (&s != root)
            {
                CHECK(s.trace_id == root->trace_id);
                CHECK(s.parent_span_id == root->span_id);
            }
            // Privacy-by-default: raw prompt must NOT be captured
            for (const auto &attr : s.attributes)
            {
                CHECK(attr.key != "gen_ai.prompt");
                CHECK(attr.key != "gen_ai.completion");
            }
        }

        // Verify OTLP JSON arrived on collector HTTP endpoint
        {
            std::lock_guard<std::mutex> lock(otlp_mutex);
            REQUIRE(otlp_batches.size() >= 1);
            CHECK(otlp_batches[0].contains("resourceSpans"));
        }

        // Test blocked tool + server error closes all spans cleanly with Error status
        in_mem->clear();
        agent.addHook(std::make_shared<BlockingAuditHook>());
        const AgentResult blocked_res = agent.run("u1", "Trigger block on 999");
        CHECK(blocked_res.ok());
        REQUIRE(tracer->flush(std::chrono::milliseconds(3000)));
        bool saw_error_tool = false;
        for (const auto &s : in_mem->spans())
        {
            if (s.name == "execute_tool calc" && s.status == SpanStatusCode::Error)
                saw_error_tool = true;
        }
        CHECK(saw_error_tool);

        in_mem->clear();
        Agent fail_agent = Agent::Builder()
                               .provider(LlmProvider::OPENAI_COMPATIBLE)
                               .model("test-otel-model")
                               .options(fast_options(server.base_url() + "/fail/v1"))
                               .tracer(tracer)
                               .build();
        const AgentResult fail_res = fail_agent.run("u1", "Fail now");
        CHECK_FALSE(fail_res.ok());
        REQUIRE(tracer->flush(std::chrono::milliseconds(3000)));

        bool saw_error_root = false;
        bool saw_error_chat = false;
        for (const auto &s : in_mem->spans())
        {
            if (s.name == "invoke_agent" && s.status == SpanStatusCode::Error)
                saw_error_root = true;
            if (s.name.rfind("chat ", 0) == 0 && s.status == SpanStatusCode::Error)
                saw_error_chat = true;
        }
        CHECK(saw_error_root);
        CHECK(saw_error_chat);

        tracer->shutdown();
    }

    TEST_CASE("capture_prompts_and_outputs captures payloads while redacting sensitive JSON keys")
    {
        ScenarioServer server;
        std::atomic<int> turn_num{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = turn_num.fetch_add(1);
            if (n == 0)
            {
                conn.write(http_response(
                    200,
                    openai_tool_stream("login_tool", R"({"user":"alice","password":"pw-secret-42"})")));
            }
            else
            {
                conn.write(http_response(200, openai_text_stream("Logged in ok.")));
            }
        });
        server.start();

        auto login_tool = makeTool(
            "login_tool",
            "Login tool",
            make_schema({{"user", {{"type", "string"}}}, {"password", {{"type", "string"}}}},
                        {"user", "password"}),
            [](const nlohmann::json &)
            {
                return nlohmann::json{{"ok", true}, {"access_token", "tok-secret-888"}};
            });

        auto in_mem = std::make_shared<InMemorySpanExporter>();
        TracerOptions opts;
        opts.capture_prompts_and_outputs = true;
        auto tracer = std::make_shared<Tracer>(in_mem, opts);

        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("test-capture-model")
                          .tools({login_tool})
                          .options(fast_options(server.base_url() + "/v1"))
                          .tracer(tracer)
                          .build();

        const AgentResult r = agent.run("u1", "Sign in alice");
        REQUIRE(r.ok());
        const auto spans = in_mem->spans();
        bool saw_prompt = false;
        bool saw_tool_attrs = false;
        for (const auto &s : spans)
        {
            for (const auto &attr : s.attributes)
            {
                if (attr.key == "gen_ai.prompt")
                {
                    CHECK(attr.value.string_value == "Sign in alice");
                    saw_prompt = true;
                }
                if (attr.key == "gen_ai.tool.arguments")
                {
                    CHECK(attr.value.string_value.find("alice") != std::string::npos);
                    CHECK(attr.value.string_value.find("pw-secret-42") == std::string::npos);
                    CHECK(attr.value.string_value.find("[REDACTED]") != std::string::npos);
                    saw_tool_attrs = true;
                }
                if (attr.key == "gen_ai.tool.result")
                {
                    CHECK(attr.value.string_value.find("tok-secret-888") == std::string::npos);
                    CHECK(attr.value.string_value.find("[REDACTED]") != std::string::npos);
                }
            }
        }
        CHECK(saw_prompt);
        CHECK(saw_tool_attrs);
    }

    TEST_CASE("EvalSuite runs end-to-end against Agent with ToolTrajectoryMetric and make_llm_judge_metric")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const nlohmann::json body = nlohmann::json::parse(req.body);
            const std::string last_user = detail::message_content_text(body["messages"].back());
            if (last_user.find("objective LLM evaluator") != std::string::npos)
            {
                conn.write(http_response(
                    200, openai_text_stream(R"({"score":0.95,"reason":"accurate"})")));
                return;
            }
            if (body["messages"].back()["role"] == "tool")
            {
                conn.write(http_response(200, openai_text_stream("42 is the answer.")));
                return;
            }
            conn.write(http_response(200, openai_tool_stream("double_it", R"({"n":21})")));
        });
        server.start();

        auto double_it = makeTool(
            "double_it",
            "Double integer",
            make_schema({{"n", {{"type", "integer"}}}}, {"n"}),
            [](const nlohmann::json &args) { return nlohmann::json{{"v", args["n"].get<int>() * 2}}; });

        AgentOptions opts = fast_options(server.base_url() + "/v1");
        Agent subject(LlmProvider::OPENAI_COMPATIBLE, "model-a", "Be helpful.", {double_it}, opts, "k");
        auto judge = std::make_shared<Agent>(
            LlmProvider::OPENAI_COMPATIBLE, "judge-model", "Judge.", std::vector<std::shared_ptr<Tool>>{}, opts, "k");

        EvalSuite suite("agent_contract_eval");
        suite.add_metric(std::make_shared<ContainsMetric>(std::vector<std::string>{"42"}));
        suite.add_metric(std::make_shared<ToolTrajectoryMetric>(ToolMatchMode::ExactOrder));
        suite.add_metric(make_llm_judge_metric(judge, "judge", 0.8));

        EvalCase c;
        c.id = "double_21";
        c.user_id = "eval_user";
        c.prompt = "What is 21 * 2?";
        c.expected_output = "42";
        c.expected_tools = {"double_it"};
        suite.add_case(c);

        const EvalReport report = suite.run(subject);
        CHECK(report.total_cases == 1);
        CHECK(report.passed_cases == 1);
        REQUIRE(report.cases.size() == 1);
        CHECK(report.cases[0].passed);
        CHECK(report.mean_metric_scores.at("judge") == doctest::Approx(0.95));
    }
}
