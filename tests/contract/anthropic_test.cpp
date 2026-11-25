#include "doctest.h"

#include <atomic>
#include <string>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("anthropic contract")
{
    TEST_CASE("system prompt is hoisted and headers are correct")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, anthropic_text_stream("claude hello")));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "claude hello");
        CHECK(result.finish_reason == "end_turn");

        const auto request = server.request(0);
        CHECK(request.target == "/v1/messages");
        CHECK(request.header("x-api-key") == "test-anthropic-key");
        CHECK(request.header("anthropic-version") == "2023-06-01");

        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["model"] == "claude-test");
        CHECK(body["stream"] == true);
        CHECK(body["max_tokens"] == 4096);
        CHECK(body["system"] == "You are a deterministic test agent.");
        CHECK(body["messages"].is_array());
        CHECK(body["messages"][0]["role"] == "user");
        CHECK_FALSE(body.contains("tools"));
    }

    TEST_CASE("tool schemas are converted to input_schema")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, anthropic_text_stream("ok")));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url(), {echo_tool()});
        agent.run("user", "hi");

        const auto body = nlohmann::json::parse(server.request(0).body);
        REQUIRE(body["tools"].is_array());
        CHECK(body["tools"][0]["name"] == "echo");
        CHECK(body["tools"][0]["input_schema"]["type"] == "object");
    }

    TEST_CASE("streamed tool input becomes an executed tool call")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               if (index == 0)
                               {
                                   connection.write(http_response(
                                       200,
                                       anthropic_tool_stream("echo", R"({"text":"ping"})")));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               const auto &messages = body["messages"];
                               REQUIRE(messages.is_array());
                               const auto &last = messages.back();
                               CHECK(last["role"] == "user");

                               bool saw_tool_result = false;
                               for (const auto &block : last["content"])
                               {
                                   if (block.value("type", std::string{}) == "tool_result")
                                   {
                                       saw_tool_result = true;
                                       CHECK(block["tool_use_id"] == "toolu_1");
                                       CHECK(block["content"].get<std::string>().find("ping") !=
                                             std::string::npos);
                                   }
                               }
                               CHECK(saw_tool_result);

                               bool saw_tool_use = false;
                               for (const auto &message : messages)
                               {
                                   if (message.value("role", std::string{}) != "assistant")
                                       continue;
                                   for (const auto &block : message["content"])
                                   {
                                       if (block.value("type", std::string{}) == "tool_use")
                                       {
                                           saw_tool_use = true;
                                           CHECK(block["id"] == "toolu_1");
                                           CHECK(block["input"]["text"] == "ping");
                                       }
                                   }
                               }
                               CHECK(saw_tool_use);

                               connection.write(http_response(
                                   200, anthropic_text_stream("done")));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "echo");

        CHECK(result.ok());
        CHECK(result.text == "done");
        CHECK(result.iterations == 2);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].result["echo"] == "ping");
    }

    TEST_CASE("usage counts input and output tokens")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, anthropic_text_stream("x", 21, 9)));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->prompt_tokens == 21);
        CHECK(result.usage->completion_tokens == 9);
        CHECK(result.usage->total_tokens == 30);
    }

    TEST_CASE("error events surface as typed errors")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   anthropic_event(
                                       "error",
                                       {{"type", "error"},
                                        {"error", {{"type", "overloaded_error"}, {"message", "overloaded"}}}})));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::InvalidResponse);
        CHECK(result.error->message == "overloaded");
    }

    TEST_CASE("terminal tool stops after one request")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   anthropic_tool_stream(
                                       "write_file", R"({"path":"a.txt","content":"x"})")));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url(), {terminal_write_tool()});
        const AgentResult result = agent.run("user", "write");
        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::TerminalTool);
        CHECK(server.request_count() == 1);
    }
}
