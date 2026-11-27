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

    TEST_CASE("unclosed tool_use block without content_block_stop finalizes safely")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body;
                               body += anthropic_event(
                                   "content_block_start",
                                   {{"type", "content_block_start"},
                                    {"index", 0},
                                    {"content_block",
                                     {{"type", "tool_use"},
                                      {"id", "toolu_open"},
                                      {"name", "write_file"},
                                      {"input", nlohmann::json::object()}}}});
                               body += anthropic_event(
                                   "content_block_delta",
                                   {{"type", "content_block_delta"},
                                    {"index", 0},
                                    {"delta",
                                     {{"type", "input_json_delta"},
                                      {"partial_json", R"({"path":"a.txt","content":"x"})"}}}});
                               body += anthropic_event(
                                   "message_delta",
                                   {{"type", "message_delta"},
                                    {"delta", {{"stop_reason", "tool_use"}}}});
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url(), {terminal_write_tool()});
        const AgentResult result = agent.run("user", "write");
        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::TerminalTool);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].id == "toolu_open");
        CHECK(result.tool_calls[0].terminal);
    }

    TEST_CASE("malformed and non-object tool arguments never execute the tool")
    {
        for (const std::string &bad_payload : {std::string("{not json"), std::string("[1,2]")})
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            std::atomic<int> executions{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200, anthropic_tool_stream("echo", bad_payload)));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, anthropic_text_stream("recovered")));
                               });
            server.start();

            auto tool = makeTool("echo", "Echo", make_schema({}),
                                 [&](const nlohmann::json &args)
                                 {
                                     executions.fetch_add(1);
                                     return args;
                                 });
            auto agent = make_anthropic_agent(server.base_url(), {tool});
            std::vector<StreamChunk> chunks;
            const AgentResult result = agent.runStream(
                "user", "go", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

            CHECK(result.ok());
            CHECK(executions.load() == 0);
            REQUIRE(result.tool_calls.size() == 1);
            CHECK_FALSE(result.tool_calls[0].success);
            CHECK(has_error_before_done(chunks));
        }

        // Non-object base input on content_block_start must also be rejected.
        ScenarioServer server;
        std::atomic<int> calls{0};
        std::atomic<int> executions{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   std::string body;
                                   body += anthropic_event(
                                       "content_block_start",
                                       {{"type", "content_block_start"},
                                        {"index", 0},
                                        {"content_block",
                                         {{"type", "tool_use"},
                                          {"id", "toolu_bad"},
                                          {"name", "echo"},
                                          {"input", nlohmann::json::array({1, 2})}}}});
                                   body += anthropic_event(
                                       "content_block_stop",
                                       {{"type", "content_block_stop"}, {"index", 0}});
                                   body += anthropic_event(
                                       "message_delta",
                                       {{"type", "message_delta"},
                                        {"delta", {{"stop_reason", "tool_use"}}}});
                                   connection.write(http_response(200, body));
                                   return;
                               }
                               connection.write(http_response(200, anthropic_text_stream("ok")));
                           });
        server.start();

        auto tool = makeTool("echo", "Echo", make_schema({}),
                             [&](const nlohmann::json &args)
                             {
                                 executions.fetch_add(1);
                                 return args;
                             });
        auto agent = make_anthropic_agent(server.base_url(), {tool});
        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        CHECK(executions.load() == 0);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK_FALSE(result.tool_calls[0].success);
    }

    TEST_CASE("truncated 200 stream without stop_reason fails with InvalidResponse")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body = anthropic_event(
                                   "content_block_delta",
                                   {{"type", "content_block_delta"},
                                    {"index", 0},
                                    {"delta", {{"type", "text_delta"}, {"text", "partial"}}}});
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::InvalidResponse);
        CHECK(has_error_before_done(chunks));
    }

    TEST_CASE("null wire fields and non-object payloads do not throw InternalError")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body;
                               body += "data: [1,2]\n\n";
                               body += anthropic_event(
                                   "message_start",
                                   {{"type", "message_start"},
                                    {"message",
                                     {{"id", nullptr},
                                      {"model", nullptr},
                                      {"usage", {{"input_tokens", nullptr}}}}}});
                               body += anthropic_event(
                                   "content_block_start",
                                   {{"type", "content_block_start"},
                                    {"index", nullptr},
                                    {"content_block", {{"type", "text"}, {"text", "initial "}}}});
                               body += anthropic_event(
                                   "content_block_delta",
                                   {{"type", "content_block_delta"},
                                    {"index", nullptr},
                                    {"delta", {{"type", "text_delta"}, {"text", "rest"}}}});
                               body += anthropic_event(
                                   "message_delta",
                                   {{"type", "message_delta"},
                                    {"delta", {{"stop_reason", "end_turn"}}},
                                    {"usage", {{"output_tokens", 4}}}});
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "initial rest");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->completion_tokens == 4);
    }

    TEST_CASE("missing tool ids generate unique fallback IDs")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   std::string body;
                                   body += anthropic_event(
                                       "content_block_start",
                                       {{"type", "content_block_start"},
                                        {"index", 0},
                                        {"content_block",
                                         {{"type", "tool_use"},
                                          {"name", "echo"},
                                          {"input", {{"text", "a"}}}}}});
                                   body += anthropic_event(
                                       "content_block_start",
                                       {{"type", "content_block_start"},
                                        {"index", 1},
                                        {"content_block",
                                         {{"type", "tool_use"},
                                          {"name", "echo"},
                                          {"input", {{"text", "b"}}}}}});
                                   body += anthropic_event(
                                       "message_delta",
                                       {{"type", "message_delta"},
                                        {"delta", {{"stop_reason", "tool_use"}}}});
                                   connection.write(http_response(200, body));
                                   return;
                               }
                               connection.write(http_response(200, anthropic_text_stream("done")));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "go");

        CHECK(result.ok());
        REQUIRE(result.tool_calls.size() == 2);
        CHECK(result.tool_calls[0].id != result.tool_calls[1].id);
        CHECK(result.tool_calls[0].id == "tool_call_0");
        CHECK(result.tool_calls[1].id == "tool_call_1");
    }

    TEST_CASE("extended thinking replays signed and redacted blocks across tool calls")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   std::string body;
                                   body += anthropic_event(
                                       "content_block_start",
                                       {{"type", "content_block_start"},
                                        {"index", 0},
                                        {"content_block", {{"type", "thinking"}, {"thinking", ""}}}});
                                   body += anthropic_event(
                                       "content_block_delta",
                                       {{"type", "content_block_delta"},
                                        {"index", 0},
                                        {"delta", {{"type", "thinking_delta"}, {"thinking", "step 1"}}}});
                                   body += anthropic_event(
                                       "content_block_delta",
                                       {{"type", "content_block_delta"},
                                        {"index", 0},
                                        {"delta", {{"type", "signature_delta"}, {"signature", "sig_abc"}}}});
                                   body += anthropic_event(
                                       "content_block_stop",
                                       {{"type", "content_block_stop"}, {"index", 0}});
                                   body += anthropic_event(
                                       "content_block_start",
                                       {{"type", "content_block_start"},
                                        {"index", 1},
                                        {"content_block", {{"type", "redacted_thinking"}, {"data", "enc_blob"}}}});
                                   body += anthropic_event(
                                       "content_block_stop",
                                       {{"type", "content_block_stop"}, {"index", 1}});
                                   body += anthropic_event(
                                       "content_block_start",
                                       {{"type", "content_block_start"},
                                        {"index", 2},
                                        {"content_block",
                                         {{"type", "tool_use"},
                                          {"id", "toolu_think"},
                                          {"name", "echo"},
                                          {"input", {{"text", "ping"}}}}}});
                                   body += anthropic_event(
                                       "content_block_stop",
                                       {{"type", "content_block_stop"}, {"index", 2}});
                                   body += anthropic_event(
                                       "message_delta",
                                       {{"type", "message_delta"},
                                        {"delta", {{"stop_reason", "tool_use"}}}});
                                   connection.write(http_response(200, body));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               REQUIRE(body["messages"].size() == 3);
                               const auto &assistant = body["messages"][1];
                               REQUIRE(assistant["role"] == "assistant");
                               REQUIRE(assistant["content"].size() == 3);
                               CHECK(assistant["content"][0]["type"] == "thinking");
                               CHECK(assistant["content"][0]["thinking"] == "step 1");
                               CHECK(assistant["content"][0]["signature"] == "sig_abc");
                               CHECK(assistant["content"][1]["type"] == "redacted_thinking");
                               CHECK(assistant["content"][1]["data"] == "enc_blob");
                               CHECK(assistant["content"][2]["type"] == "tool_use");

                               connection.write(http_response(200, anthropic_text_stream("done")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.model.enable_thinking = true;
        auto agent = make_anthropic_agent(server.base_url(), {echo_tool()}, options);
        const AgentResult result = agent.run("user", "go");

        CHECK(result.ok());
        CHECK(result.thinking == "step 1");
        CHECK(result.text == "done");
        CHECK(calls.load() == 2);
    }

    TEST_CASE("empty user message is not dropped")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, anthropic_text_stream("ok")));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url());
        const AgentResult result = agent.run("user", "");
        CHECK(result.ok());

        const auto body = nlohmann::json::parse(server.request(0).body);
        REQUIRE(body["messages"].is_array());
        REQUIRE(body["messages"].size() == 1);
        CHECK(body["messages"][0]["role"] == "user");
    }

    TEST_CASE("extra_body max_tokens override clamps thinking budget_tokens")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, anthropic_text_stream("ok")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.model.enable_thinking = true;
        options.extra_body["max_tokens"] = 1500;
        auto agent = make_anthropic_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());

        const auto body = nlohmann::json::parse(server.request(0).body);
        CHECK(body["max_tokens"] == 1500);
        CHECK(body["thinking"]["budget_tokens"].get<int>() < 1500);
    }

    TEST_CASE("whitespace partial_json does not mask invalid base input")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        std::atomic<int> executions{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   std::string body;
                                   body += anthropic_event(
                                       "content_block_start",
                                       {{"type", "content_block_start"},
                                        {"index", 0},
                                        {"content_block",
                                         {{"type", "tool_use"},
                                          {"id", "toolu_ws"},
                                          {"name", "echo"},
                                          {"input", nlohmann::json::array({1, 2})}}}});
                                   body += anthropic_event(
                                       "content_block_delta",
                                       {{"type", "content_block_delta"},
                                        {"index", 0},
                                        {"delta",
                                         {{"type", "input_json_delta"}, {"partial_json", "   "}}}});
                                   body += anthropic_event(
                                       "content_block_stop",
                                       {{"type", "content_block_stop"}, {"index", 0}});
                                   body += anthropic_event(
                                       "message_delta",
                                       {{"type", "message_delta"},
                                        {"delta", {{"stop_reason", "tool_use"}}}});
                                   connection.write(http_response(200, body));
                                   return;
                               }
                               connection.write(http_response(200, anthropic_text_stream("ok")));
                           });
        server.start();

        auto tool = makeTool("echo", "Echo", make_schema({}),
                             [&](const nlohmann::json &args)
                             {
                                 executions.fetch_add(1);
                                 return args;
                             });
        auto agent = make_anthropic_agent(server.base_url(), {tool});
        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        CHECK(executions.load() == 0);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK_FALSE(result.tool_calls[0].success);
    }

    TEST_CASE("extra_body thinking type override omits budget_tokens unless explicit")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, anthropic_text_stream("ok")));
                           });
        server.start();

        {
            AgentOptions options = fast_options(server.base_url());
            options.model.enable_thinking = true;
            auto agent = make_anthropic_agent(server.base_url(), {}, options);

            RunOptions run;
            run.extra_body["thinking"] = {{"type", "disabled"}};
            const AgentResult result = agent.run("user", "hi", run);
            CHECK(result.ok());

            const auto body = nlohmann::json::parse(server.request(0).body);
            CHECK(body["thinking"] == nlohmann::json{{"type", "disabled"}});
        }

        {
            AgentOptions options = fast_options(server.base_url());
            options.model.enable_thinking = true;
            options.extra_body["thinking"] = {{"type", "adaptive"}};
            auto agent = make_anthropic_agent(server.base_url(), {}, options);

            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());

            const auto body = nlohmann::json::parse(server.request(1).body);
            CHECK(body["thinking"] == nlohmann::json{{"type", "adaptive"}});
        }

        {
            AgentOptions options = fast_options(server.base_url());
            options.model.enable_thinking = true;
            options.extra_body["thinking"] = {{"type", "enabled"}, {"budget_tokens", 2048}};
            auto agent = make_anthropic_agent(server.base_url(), {}, options);

            RunOptions run;
            run.extra_body["thinking"] = {{"type", "disabled"}};
            const AgentResult result = agent.run("user", "hi", run);
            CHECK(result.ok());

            const auto body = nlohmann::json::parse(server.request(2).body);
            CHECK(body["thinking"] == nlohmann::json{{"type", "disabled"}});
        }

        {
            AgentOptions options = fast_options(server.base_url());
            options.model.enable_thinking = true;
            auto agent = make_anthropic_agent(server.base_url(), {}, options);

            RunOptions run;
            run.extra_body["thinking"] = {{"type", "adaptive"}, {"budget_tokens", 1234}};
            const AgentResult result = agent.run("user", "hi", run);
            CHECK(result.ok());

            const auto body = nlohmann::json::parse(server.request(3).body);
            CHECK(body["thinking"] ==
                  nlohmann::json{{"type", "adaptive"}, {"budget_tokens", 1234}});
        }
    }

    TEST_CASE("message_start usage sums input_tokens and prompt cache tokens")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body;
                               body += anthropic_event(
                                   "message_start",
                                   {{"type", "message_start"},
                                    {"message",
                                     {{"id", "msg_cache"},
                                      {"model", "claude-sonnet-4-5"},
                                      {"usage",
                                       {{"input_tokens", 10},
                                        {"cache_creation_input_tokens", 5},
                                        {"cache_read_input_tokens", 20}}}}}});
                               body += anthropic_event(
                                   "content_block_start",
                                   {{"type", "content_block_start"},
                                    {"index", 0},
                                    {"content_block", {{"type", "text"}, {"text", "cached"}}}});
                               body += anthropic_event(
                                   "message_delta",
                                   {{"type", "message_delta"},
                                    {"delta", {{"stop_reason", "end_turn"}}},
                                    {"usage", {{"output_tokens", 6}}}});
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_anthropic_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "cached");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->prompt_tokens == 35);
        CHECK(result.usage->completion_tokens == 6);
        CHECK(result.usage->total_tokens == 41);
    }
}
