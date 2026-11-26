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

TEST_SUITE("openai-responses contract")
{
    TEST_CASE("uses /v1/responses, instructions, flat tools, and max_output_tokens")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, responses_text_stream("responses hello")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.model.max_tokens = 1024;
        options.model.temperature = 0.3;
        options.model.tool_choice = "required";
        options.model.enable_thinking = true;

        auto agent = make_responses_agent(server.base_url(), {echo_tool()}, options);
        const AgentResult result = agent.run("user", "hello");

        CHECK(result.ok());
        CHECK(result.text == "responses hello");
        CHECK(result.finish_reason == "completed");

        const auto request = server.request(0);
        CHECK(request.target == "/v1/responses");
        CHECK(request.header("authorization") == "Bearer test-openai-key");

        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["model"] == "gpt-5-mini");
        CHECK(body["stream"] == true);
        CHECK(body["instructions"] == "You are a deterministic test agent.");
        CHECK(body["max_output_tokens"] == 1024);
        CHECK(body["tool_choice"] == "required");
        CHECK(body["reasoning"]["summary"] == "auto");
        CHECK(body["include"] == nlohmann::json::array({"reasoning.encrypted_content"}));
        REQUIRE(body["tools"].is_array());
        CHECK(body["tools"][0]["type"] == "function");
        CHECK(body["tools"][0]["name"] == "echo");
        CHECK(body["input"][0]["role"] == "user");
        CHECK(body["input"][0]["content"] == "hello");
    }

    TEST_CASE("reasoning summary and encrypted reasoning item replay across tool calls")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   std::string body;
                                   body += sse({{"type", "response.reasoning_summary_text.delta"},
                                                {"output_index", 0},
                                                {"delta", "think summary"}});
                                   body += sse({{"type", "response.output_item.done"},
                                                {"output_index", 0},
                                                {"item",
                                                 {{"id", "rs_1"},
                                                  {"type", "reasoning"},
                                                  {"encrypted_content", "enc_reasoning_blob"},
                                                  {"summary", {{{"type", "summary_text"}, {"text", "think summary"}}}}}}});
                                   body += sse({{"type", "response.output_item.added"},
                                                {"output_index", 1},
                                                {"item",
                                                 {{"id", "fc_1"},
                                                  {"type", "function_call"},
                                                  {"call_id", "call_resp_1"},
                                                  {"name", "echo"},
                                                  {"arguments", ""}}}});
                                   body += sse({{"type", "response.function_call_arguments.delta"},
                                                {"output_index", 1},
                                                {"item_id", "fc_1"},
                                                {"delta", R"({"text":"ok"})"}});
                                   body += sse({{"type", "response.completed"},
                                                {"response",
                                                 {{"id", "resp_1"},
                                                  {"status", "completed"},
                                                  {"usage",
                                                   {{"input_tokens", 10},
                                                    {"output_tokens", 5},
                                                    {"total_tokens", 15}}}}}});
                                   connection.write(http_response(200, body));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               REQUIRE(body["input"].is_array());
                               bool saw_reasoning = false;
                               bool saw_call = false;
                               bool saw_output = false;
                               for (const auto &item : body["input"])
                               {
                                   const std::string t = item.value("type", std::string{});
                                   if (t == "reasoning")
                                   {
                                       saw_reasoning = true;
                                       CHECK(item["encrypted_content"] == "enc_reasoning_blob");
                                   }
                                   else if (t == "function_call")
                                   {
                                       saw_call = true;
                                       CHECK(item["id"] == "fc_1");
                                       CHECK(item["call_id"] == "call_resp_1");
                                       CHECK(item["name"] == "echo");
                                   }
                                   else if (t == "function_call_output")
                                   {
                                       saw_output = true;
                                       CHECK(item["call_id"] == "call_resp_1");
                                       CHECK(item["output"].get<std::string>().find("ok") !=
                                             std::string::npos);
                                   }
                               }
                               CHECK(saw_reasoning);
                               CHECK(saw_call);
                               CHECK(saw_output);

                               connection.write(http_response(
                                   200, responses_text_stream("done")));
                           });
        server.start();

        auto agent = make_responses_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        CHECK(result.thinking == "think summary");
        CHECK(result.text == "done");
        CHECK(result.iterations == 2);
    }

    TEST_CASE("terminal tool stops after one request and incomplete response preserves reason")
    {
        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200,
                                       responses_tool_stream(
                                           "write_file",
                                           R"({"path":"a.txt","content":"abc"})")));
                               });
            server.start();

            auto agent = make_responses_agent(server.base_url(), {terminal_write_tool()});
            const AgentResult result = agent.run("user", "write");
            CHECK(result.ok());
            CHECK(result.stop_reason == StopReason::TerminalTool);
            CHECK(server.request_count() == 1);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   std::string body;
                                   body += sse({{"type", "response.output_text.delta"},
                                                {"delta", "partial"}});
                                   body += sse({{"type", "response.incomplete"},
                                                {"response",
                                                 {{"status", "incomplete"},
                                                  {"incomplete_details",
                                                   {{"reason", "max_output_tokens"}}},
                                                  {"usage",
                                                   {{"input_tokens", 5},
                                                    {"output_tokens", 8},
                                                    {"total_tokens", 13}}}}}});
                                   connection.write(http_response(200, body));
                               });
            server.start();

            auto agent = make_responses_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(result.text == "partial");
            CHECK(result.finish_reason == "max_output_tokens");
            REQUIRE(result.usage.has_value());
            CHECK(result.usage->total_tokens == 13);
        }
    }

    TEST_CASE("rate limit retry, malformed args, truncated stream, and null wire fields")
    {
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200,
                                           sse({{"type", "response.failed"},
                                                {"response",
                                                 {{"error",
                                                   {{"code", "rate_limit_exceeded"},
                                                    {"message", "slow down"}}}}}})));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, responses_text_stream("recovered")));
                               });
            server.start();

            AgentOptions options = fast_options(server.base_url());
            options.retry.max_retries = 1;
            auto agent = make_responses_agent(server.base_url(), {}, options);
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(result.text == "recovered");
            CHECK(calls.load() == 2);
        }

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            std::atomic<int> executions{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200, responses_tool_stream("echo", "{bad json")));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, responses_text_stream("ok")));
                               });
            server.start();

            auto tool = makeTool("echo", "Echo", make_schema({}),
                                 [&](const nlohmann::json &args)
                                 {
                                     executions.fetch_add(1);
                                     return args;
                                 });
            auto agent = make_responses_agent(server.base_url(), {tool});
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
                                       sse({{"type", "response.output_text.delta"}, {"delta", "cut"}})));
                               });
            server.start();

            auto agent = make_responses_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK_FALSE(result.ok());
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::InvalidResponse);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   std::string body;
                                   body += "data: [1,2]\n\n";
                                   body += sse({{"type", "response.output_text.delta"},
                                                {"output_index", nullptr},
                                                {"delta", "ok"}});
                                   body += sse({{"type", "response.completed"},
                                                {"response",
                                                 {{"status", nullptr},
                                                  {"usage",
                                                   {{"input_tokens", nullptr},
                                                    {"output_tokens", 3},
                                                    {"total_tokens", nullptr}}}}}});
                                   connection.write(http_response(200, body));
                               });
            server.start();

            auto agent = make_responses_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(result.text == "ok");
            REQUIRE(result.usage.has_value());
            CHECK(result.usage->completion_tokens == 3);
        }
    }

    TEST_CASE("skips orphaned reasoning items, preserves message item IDs, and separates tools without output_index")
    {
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       std::string body;
                                       body += sse({{"type", "response.reasoning_summary_text.delta"},
                                                    {"output_index", 0},
                                                    {"delta", "incomplete thought"}});
                                       body += sse({{"type", "response.output_item.done"},
                                                    {"output_index", 0},
                                                    {"item",
                                                     {{"id", "rs_orphan"},
                                                      {"type", "reasoning"},
                                                      {"summary", {{{"type", "summary_text"}, {"text", "incomplete thought"}}}}}}});
                                       body += sse({{"type", "response.incomplete"},
                                                    {"response",
                                                     {{"status", "incomplete"},
                                                      {"incomplete_details", {{"reason", "max_output_tokens"}}}}}});
                                       connection.write(http_response(200, body));
                                       return;
                                   }

                                   const auto body = nlohmann::json::parse(request.body);
                                   for (const auto &item : body["input"])
                                   {
                                       CHECK(item.value("type", std::string{}) != "reasoning");
                                   }
                                   connection.write(http_response(
                                       200, responses_text_stream("recovered")));
                               });
            server.start();

            auto agent = make_responses_agent(server.base_url());
            CHECK(agent.run("user", "turn 1").ok());
            const AgentResult second = agent.run("user", "turn 2");
            CHECK(second.ok());
            CHECK(second.text == "recovered");
        }

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       std::string body;
                                       body += sse({{"type", "response.output_item.done"},
                                                    {"output_index", 0},
                                                    {"item",
                                                     {{"id", "rs_pair"},
                                                      {"type", "reasoning"},
                                                      {"encrypted_content", "enc"}}}});
                                       body += sse({{"type", "response.output_item.added"},
                                                    {"output_index", 1},
                                                    {"item", {{"id", "msg_pair"}, {"type", "message"}}}});
                                       body += sse({{"type", "response.output_text.delta"},
                                                    {"output_index", 1},
                                                    {"delta", "paired text"}});
                                       body += sse({{"type", "response.output_item.done"},
                                                    {"output_index", 1},
                                                    {"item", {{"id", "msg_pair"}, {"type", "message"}}}});
                                       body += sse({{"type", "response.completed"},
                                                    {"response", {{"status", "completed"}}}});
                                       connection.write(http_response(200, body));
                                       return;
                                   }

                                   const auto body = nlohmann::json::parse(request.body);
                                   REQUIRE(body["input"].size() >= 3);
                                   CHECK(body["input"][1]["type"] == "reasoning");
                                   CHECK(body["input"][2]["type"] == "message");
                                   CHECK(body["input"][2]["id"] == "msg_pair");
                                   CHECK(body["input"][2]["content"][0]["text"] == "paired text");
                                   connection.write(http_response(
                                       200, responses_text_stream("ok")));
                               });
            server.start();

            auto agent = make_responses_agent(server.base_url());
            CHECK(agent.run("user", "1").ok());
            CHECK(agent.run("user", "2").ok());
        }

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       std::string body;
                                       body += sse({{"type", "response.output_item.added"},
                                                    {"item",
                                                     {{"id", "fc_a"},
                                                      {"type", "function_call"},
                                                      {"call_id", "c_a"},
                                                      {"name", "echo"}}}});
                                       body += sse({{"type", "response.function_call_arguments.delta"},
                                                    {"item_id", "fc_a"},
                                                    {"delta", R"({"text":"a"})"}});
                                       body += sse({{"type", "response.output_item.added"},
                                                    {"item",
                                                     {{"id", "fc_b"},
                                                      {"type", "function_call"},
                                                      {"call_id", "c_b"},
                                                      {"name", "echo"}}}});
                                       body += sse({{"type", "response.function_call_arguments.delta"},
                                                    {"item_id", "fc_b"},
                                                    {"delta", R"({"text":"b"})"}});
                                       body += sse({{"type", "response.completed"},
                                                    {"response", {{"status", "completed"}}}});
                                       connection.write(http_response(200, body));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, responses_text_stream("both")));
                               });
            server.start();

            auto agent = make_responses_agent(server.base_url(), {echo_tool()});
            const AgentResult result = agent.run("user", "two tools");
            CHECK(result.ok());
            REQUIRE(result.tool_calls.size() == 2);
            CHECK(result.tool_calls[0].id == "c_a");
            CHECK(result.tool_calls[0].result["echo"] == "a");
            CHECK(result.tool_calls[1].id == "c_b");
            CHECK(result.tool_calls[1].result["echo"] == "b");
        }
    }
}
