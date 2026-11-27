#include "doctest.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

namespace
{

class CustomDemoAdapter : public ProviderAdapter
{
public:
    LlmProvider kind() const override { return LlmProvider::CUSTOM; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &,
                                  const AgentOptions &options,
                                  const RunOptions &) const override
    {
        ProviderRequest req;
        req.url = options.base_url + "/custom";
        req.headers["Content-Type"] = "application/json";
        req.headers["X-Custom-Auth"] = "magic";
        req.body = {{"custom_messages", messages}};
        return req;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override
    {
        return std::make_unique<detail::OpenAiStreamDecoder>(callbacks);
    }
};

class NullDecoderAdapter : public ProviderAdapter
{
public:
    LlmProvider kind() const override { return LlmProvider::CUSTOM; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &,
                                  const nlohmann::json &,
                                  const AgentOptions &options,
                                  const RunOptions &) const override
    {
        ProviderRequest req;
        req.url = options.base_url + "/null";
        return req;
    }

    std::unique_ptr<StreamDecoder> create_decoder(const StreamCallbacks &) const override
    {
        return nullptr;
    }
};

class InMemoryTransport : public HttpTransport
{
public:
    explicit InMemoryTransport(std::string stream_body)
        : stream_body_(std::move(stream_body))
    {
    }

    HttpResponse send(const HttpRequest &, const HttpOptions &) override
    {
        HttpResponse resp;
        resp.transport_ok = true;
        resp.status = 200;
        resp.body = stream_body_;
        return resp;
    }

    bool stream(const HttpRequest &request,
                const HttpOptions &,
                const std::function<bool(const char *, std::size_t)> &on_data,
                HttpResponse &out) override
    {
        last_url_ = request.url;
        last_body_ = request.body;
        out.transport_ok = true;
        out.status = 200;
        if (!stream_body_.empty())
            on_data(stream_body_.data(), stream_body_.size());
        return true;
    }

    const std::string &last_url() const { return last_url_; }
    const std::string &last_body() const { return last_body_; }

private:
    std::string stream_body_;
    std::string last_url_;
    std::string last_body_;
};

} // namespace

TEST_SUITE("provider presets and custom adapters")
{
    TEST_CASE("all OpenAI-compatible presets have distinct defaults and run cleanly")
    {
        struct PresetExpectation
        {
            LlmProvider provider;
            const char *expected_url;
            bool expect_include_usage;
        };

        const std::vector<PresetExpectation> presets = {
            {LlmProvider::OPENAI, "https://api.openai.com/v1", true},
            {LlmProvider::OPENROUTER, "https://openrouter.ai/api/v1", true},
            {LlmProvider::DEEPSEEK, "https://api.deepseek.com/v1", true},
            {LlmProvider::GROQ, "https://api.groq.com/openai/v1", true},
            {LlmProvider::XAI, "https://api.x.ai/v1", true},
            {LlmProvider::MISTRAL, "https://api.mistral.ai/v1", false},
            {LlmProvider::TOGETHER, "https://api.together.ai/v1", true},
            {LlmProvider::FIREWORKS, "https://api.fireworks.ai/inference/v1", true},
            {LlmProvider::CEREBRAS, "https://api.cerebras.ai/v1", true},
            {LlmProvider::PERPLEXITY, "https://api.perplexity.ai", true},
            {LlmProvider::NVIDIA, "https://integrate.api.nvidia.com/v1", true},
            {LlmProvider::SAMBANOVA, "https://api.sambanova.ai/v1", true},
            {LlmProvider::GITHUB_MODELS, "https://models.github.ai/inference", true},
            {LlmProvider::MOONSHOT, "https://api.moonshot.ai/v1", true},
            {LlmProvider::DASHSCOPE, "https://dashscope-intl.aliyuncs.com/compatible-mode/v1", true},
            {LlmProvider::LM_STUDIO, "http://localhost:1234/v1", false},
            {LlmProvider::LLAMA_CPP, "http://localhost:8080/v1", false},
            {LlmProvider::VLLM, "http://localhost:8000/v1", false},
            {LlmProvider::UNSLOTH, "http://localhost:8888/v1", true},
        };

        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, openai_text_stream("preset ok")));
                           });
        server.start();

        for (std::size_t i = 0; i < presets.size(); ++i)
        {
            const auto &preset = presets[i];
            CHECK(detail::default_base_url(preset.provider) == preset.expected_url);

            AgentOptions options = fast_options(server.base_url() + "/v1");
            Agent agent(preset.provider, "model-x", "sys", {}, options, "k");
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(result.text == "preset ok");

            const auto body = nlohmann::json::parse(server.request(i).body);
            if (preset.expect_include_usage)
            {
                REQUIRE(body.contains("stream_options"));
                CHECK(body["stream_options"]["include_usage"] == true);
            }
            else
            {
                CHECK_FALSE(body.contains("stream_options"));
            }
        }
    }

    TEST_CASE("OpenRouter reasoning_details fallback is decoded without duplicating reasoning")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body;
                               body += sse({{"choices",
                                             {{{"index", 0},
                                               {"delta",
                                                {{"reasoning_details",
                                                  {{{"type", "reasoning.text"}, {"text", "step A"}},
                                                   {{"type", "reasoning.summary"}, {"summary", " step B"}}}}}},
                                               {"finish_reason", nullptr}}}}});
                               body += sse({{"choices",
                                             {{{"index", 0},
                                               {"delta", {{"content", "final"}}},
                                               {"finish_reason", "stop"}}}}});
                               body += sse_done();
                               connection.write(http_response(200, body));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        Agent agent(LlmProvider::OPENROUTER, "openrouter/model", "sys", {}, options, "k");
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.thinking == "step A step B");
        CHECK(result.text == "final");
    }

    TEST_CASE("Mistral normalizes invalid tool call IDs consistently while keeping valid 9-char IDs")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   std::string body;
                                   body += sse({{"choices",
                                                 {{{"index", 0},
                                                   {"delta",
                                                    {{"tool_calls",
                                                      {{{"index", 0},
                                                        {"id", "call_very_long_invalid_id"},
                                                        {"type", "function"},
                                                        {"function",
                                                         {{"name", "echo"},
                                                          {"arguments", R"({"text":"one"})"}}}},
                                                       {{"index", 1},
                                                        {"id", "AbCd12345"},
                                                        {"type", "function"},
                                                        {"function",
                                                         {{"name", "echo"},
                                                          {"arguments", R"({"text":"two"})"}}}}}}}},
                                                   {"finish_reason", "tool_calls"}}}}});
                                   body += sse_done();
                                   connection.write(http_response(200, body));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               const auto &assistant = body["messages"][2];
                               REQUIRE(assistant["tool_calls"].size() == 2);
                               const std::string norm0 = assistant["tool_calls"][0]["id"].get<std::string>();
                               const std::string norm1 = assistant["tool_calls"][1]["id"].get<std::string>();
                               CHECK(detail::is_valid_mistral_tool_id(norm0));
                               CHECK(norm1 == "AbCd12345");
                               CHECK(norm0 != norm1);
                               CHECK(body["messages"][3]["tool_call_id"] == norm0);
                               CHECK(body["messages"][4]["tool_call_id"] == "AbCd12345");

                               connection.write(http_response(
                                   200, openai_text_stream("mistral done")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.model.tool_choice = "required";
        Agent agent(LlmProvider::MISTRAL, "mistral-large-latest", "sys", {echo_tool()}, options, "k");
        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        CHECK(result.text == "mistral done");
        CHECK(calls.load() == 2);

        const auto req0_body = nlohmann::json::parse(server.request(0).body);
        CHECK(req0_body["tool_choice"] == "any");
        CHECK_FALSE(req0_body.contains("stream_options"));
    }

    TEST_CASE("custom ProviderAdapter works via constructor and Builder::adapter")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               CHECK(request.target == "/custom");
                               CHECK(request.header("x-custom-auth") == "magic");
                               connection.write(http_response(
                                   200, openai_text_stream("from custom")));
                           });
        server.start();

        {
            AgentOptions options = fast_options(server.base_url());
            Agent agent(std::make_unique<CustomDemoAdapter>(), "sys", {}, options);
            CHECK(agent.provider() == LlmProvider::CUSTOM);
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(result.text == "from custom");
        }

        {
            AgentOptions options = fast_options(server.base_url());
            Agent agent = Agent::Builder()
                              .adapter(std::make_unique<CustomDemoAdapter>())
                              .systemPrompt("sys")
                              .options(options)
                              .build();
            CHECK(agent.provider() == LlmProvider::CUSTOM);
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(result.text == "from custom");
        }
    }

    TEST_CASE("custom HttpTransport works cleanly via Builder::transport without sockets")
    {
        auto transport = std::make_unique<InMemoryTransport>(openai_text_stream("in-memory ok"));
        InMemoryTransport *transport_ptr = transport.get();

        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI)
                          .model("gpt-4o")
                          .systemPrompt("sys")
                          .apiKey("sk-test-key")
                          .transport(std::move(transport))
                          .build();

        const AgentResult result = agent.run("user", "hello");
        CHECK(result.ok());
        CHECK(result.text == "in-memory ok");
        CHECK(transport_ptr->last_url() == "https://api.openai.com/v1/chat/completions");
    }

    TEST_CASE("null StreamDecoder from custom adapter fails cleanly with InternalError and single DONE")
    {
        Agent agent = Agent::Builder()
                          .adapter(std::make_unique<NullDecoderAdapter>())
                          .transport(std::make_unique<InMemoryTransport>(""))
                          .baseUrl("https://example.invalid")
                          .systemPrompt("sys")
                          .build();

        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hello", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::Error);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::InternalError);
        CHECK(has_error_before_done(chunks));
    }
}
