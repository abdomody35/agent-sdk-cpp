#include "doctest.h"

#include <atomic>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("cohere contract")
{
    TEST_CASE("uses /v2/chat, Bearer auth, p/stop_sequences/tool_choice, and thinking")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body;
                               body += sse({{"type", "content-delta"},
                                            {"delta", {{"message", {{"content", {{"thinking", "hmm"}}}}}}}});
                               body += sse({{"type", "content-delta"},
                                            {"delta", {{"message", {{"content", {{"text", "cohere ok"}}}}}}}});
                               body += sse({{"type", "message-end"},
                                            {"delta",
                                             {{"finish_reason", "COMPLETE"},
                                              {"usage",
                                               {{"billed_units",
                                                 {{"input_tokens", 11}, {"output_tokens", 4}}}}}}}});
                               connection.write(http_response(200, body));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.model.temperature = 0.1;
        options.model.top_p = 0.85;
        options.model.max_tokens = 300;
        options.model.stop = {"STOP"};
        options.model.tool_choice = "required";
        options.model.enable_thinking = true;

        auto agent = make_cohere_agent(server.base_url(), {echo_tool()}, options);
        const AgentResult result = agent.run("user", "hello");

        CHECK(result.ok());
        CHECK(result.thinking == "hmm");
        CHECK(result.text == "cohere ok");
        CHECK(result.finish_reason == "COMPLETE");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->prompt_tokens == 11);
        CHECK(result.usage->completion_tokens == 4);
        CHECK(result.usage->total_tokens == 15);

        const auto request = server.request(0);
        CHECK(request.target == "/v2/chat");
        CHECK(request.header("authorization") == "Bearer test-cohere-key");

        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["model"] == "command-a-03-2025");
        CHECK(body["p"] == doctest::Approx(0.85));
        CHECK(body["stop_sequences"][0] == "STOP");
        CHECK(body["tool_choice"] == "REQUIRED");
        CHECK(body["thinking"]["type"] == "enabled");
    }

    TEST_CASE("tool plan replay, streamed tool calls, and terminal tool work")
    {
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200,
                                           cohere_tool_stream(
                                               "echo", R"({"text":"ping"})", "coh_1",
                                               "I will call echo.")));
                                       return;
                                   }

                                   const auto body = nlohmann::json::parse(request.body);
                                   CHECK(body["messages"][2]["tool_plan"] == "I will call echo.");
                                   CHECK_FALSE(body["messages"][2].contains("thinking_blocks"));
                                   CHECK(body["messages"][3]["role"] == "tool");
                                   CHECK(body["messages"][3]["tool_call_id"] == "coh_1");

                                   connection.write(http_response(
                                       200, cohere_text_stream("done")));
                               });
            server.start();

            auto agent = make_cohere_agent(server.base_url(), {echo_tool()});
            const AgentResult result = agent.run("user", "go");
            CHECK(result.ok());
            CHECK(result.thinking == "I will call echo.");
            CHECK(result.text == "done");
            CHECK(calls.load() == 2);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200,
                                       cohere_tool_stream(
                                           "write_file", R"({"path":"c.txt","content":"abc"})")));
                               });
            server.start();

            auto agent = make_cohere_agent(server.base_url(), {terminal_write_tool()});
            const AgentResult result = agent.run("user", "write");
            CHECK(result.ok());
            CHECK(result.stop_reason == StopReason::TerminalTool);
            CHECK(server.request_count() == 1);
        }
    }

    TEST_CASE("malformed tool args, error events, and truncated streams are handled safely")
    {
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            std::atomic<int> executions{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200, cohere_tool_stream("echo", "{bad")));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, cohere_text_stream("recovered")));
                               });
            server.start();

            auto tool = makeTool("echo", "Echo", make_schema({}),
                                 [&](const nlohmann::json &args)
                                 {
                                     executions.fetch_add(1);
                                     return args;
                                 });
            auto agent = make_cohere_agent(server.base_url(), {tool});
            const AgentResult result = agent.run("user", "go");
            CHECK(result.ok());
            CHECK(executions.load() == 0);
            REQUIRE(result.tool_calls.size() == 1);
            CHECK_FALSE(result.tool_calls[0].success);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200,
                                       sse({{"type", "content-delta"},
                                            {"delta",
                                             {{"message", {{"content", {{"text", "cut"}}}}}}}})));
                               });
            server.start();

            auto agent = make_cohere_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK_FALSE(result.ok());
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::InvalidResponse);
        }
    }

    TEST_CASE("replays content.thinking and avoids text/null content alongside tool_calls")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   std::string body;
                                   body += sse({{"type", "content-delta"},
                                                {"delta",
                                                 {{"message", {{"content", {{"thinking", "cohere thought"}}}}}}}});
                                   body += sse({{"type", "content-delta"},
                                                {"delta",
                                                 {{"message", {{"content", {{"text", "calling echo"}}}}}}}});
                                   body += sse({{"type", "tool-call-start"},
                                                {"index", 0},
                                                {"delta",
                                                 {{"message",
                                                   {{"tool_calls",
                                                     {{"id", "coh_t1"},
                                                      {"type", "function"},
                                                      {"function",
                                                       {{"name", "echo"},
                                                        {"arguments", R"({"text":"hi"})"}}}}}}}}}});
                                   body += sse({{"type", "tool-call-end"}, {"index", 0}});
                                   body += sse({{"type", "message-end"},
                                                {"delta", {{"finish_reason", "TOOL_CALL"}}}});
                                   connection.write(http_response(200, body));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               const auto &assistant = body["messages"][2];
                               CHECK(assistant["tool_plan"] == "calling echo");
                               REQUIRE(assistant.contains("content"));
                               REQUIRE(assistant["content"].is_array());
                               REQUIRE(assistant["content"].size() == 1);
                               CHECK(assistant["content"][0]["type"] == "thinking");
                               CHECK(assistant["content"][0]["thinking"] == "cohere thought");

                               connection.write(http_response(
                                   200, cohere_text_stream("done")));
                           });
        server.start();

        auto agent = make_cohere_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        CHECK(result.thinking == "cohere thought");
        CHECK(result.text == "calling echodone");
        CHECK(calls.load() == 2);
    }

    TEST_CASE("tool_choice omits auto and tools-absent REQUIRED while sending NONE")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, cohere_text_stream("ok")));
                           });
        server.start();

        {
            AgentOptions options = fast_options(server.base_url());
            options.model.tool_choice = "auto";
            auto agent = make_cohere_agent(server.base_url(), {echo_tool()}, options);
            CHECK(agent.run("user", "hi").ok());
            const auto body = nlohmann::json::parse(server.request(0).body);
            CHECK_FALSE(body.contains("tool_choice"));
        }

        {
            AgentOptions options = fast_options(server.base_url());
            options.model.tool_choice = "required";
            auto agent = make_cohere_agent(server.base_url(), {}, options);
            CHECK(agent.run("user", "hi").ok());
            const auto body = nlohmann::json::parse(server.request(1).body);
            CHECK_FALSE(body.contains("tool_choice"));
        }

        {
            AgentOptions options = fast_options(server.base_url());
            options.model.tool_choice = "none";
            auto agent = make_cohere_agent(server.base_url(), {echo_tool()}, options);
            CHECK(agent.run("user", "hi").ok());
            const auto body = nlohmann::json::parse(server.request(2).body);
            CHECK(body["tool_choice"] == "NONE");
        }
    }
}
