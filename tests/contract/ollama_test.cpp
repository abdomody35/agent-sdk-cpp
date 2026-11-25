#include "doctest.h"

#include <atomic>
#include <string>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("ollama contract")
{
    TEST_CASE("normal answer uses the native chat endpoint")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, ollama_text_stream("local hello"),
                                   "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "local hello");
        CHECK(result.iterations == 1);
        CHECK(result.finish_reason == "stop");

        const auto request = server.request(0);
        CHECK(request.target == "/api/chat");
        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["model"] == "test-model");
        CHECK(body["stream"] == true);
        CHECK_FALSE(body.contains("tools"));
        CHECK(request.header("authorization").empty());
    }

    TEST_CASE("usage is parsed from eval counters")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, ollama_text_stream("x", 8, 4),
                                   "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->prompt_tokens == 8);
        CHECK(result.usage->completion_tokens == 4);
        CHECK(result.usage->total_tokens == 12);
    }

    TEST_CASE("tool calls are executed and results are sent back as objects")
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
                                       ollama_tool_stream("echo", {{"text", "ping"}}),
                                       "application/x-ndjson"));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               const auto &messages = body["messages"];
                               REQUIRE(messages.is_array());

                               bool saw_assistant_tool_call = false;
                               bool saw_tool_result = false;
                               for (const auto &message : messages)
                               {
                                   const std::string role = message.value("role", std::string{});
                                   if (role == "assistant" && message.contains("tool_calls"))
                                   {
                                       saw_assistant_tool_call = true;
                                       // Ollama wire format expects an object, not a string.
                                       CHECK(message["tool_calls"][0]["function"]["arguments"].is_object());
                                   }
                                   if (role == "tool")
                                   {
                                       saw_tool_result = true;
                                       CHECK(message["content"].get<std::string>().find("ping") !=
                                             std::string::npos);
                                   }
                               }
                               CHECK(saw_assistant_tool_call);
                               CHECK(saw_tool_result);

                               connection.write(http_response(
                                   200, ollama_text_stream("done"), "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "echo");

        CHECK(result.ok());
        CHECK(result.text == "done");
        CHECK(result.iterations == 2);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].result["echo"] == "ping");
    }

    TEST_CASE("terminal tool stops the loop")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   ollama_tool_stream("write_file",
                                                      {{"path", "a.txt"}, {"content", "abc"}}),
                                   "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url(), {terminal_write_tool()});
        const AgentResult result = agent.run("user", "write");
        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::TerminalTool);
        CHECK(server.request_count() == 1);
    }

    TEST_CASE("thinking tags are separated from visible content")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   ollama_line({{"role", "assistant"},
                                                {"content", "A \x3Cthink>B\x3C/think>C"}},
                                               false) +
                                       ollama_text_stream(""),
                                   "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK(result.text == "A C");
        CHECK(result.thinking == "B");
        CHECK(chunk_text(chunks, StreamChunk::THINKING) == "B");
        CHECK(chunk_text(chunks, StreamChunk::ASSISTANT_MESSAGE) == "A C");
    }

    TEST_CASE("malformed lines are skipped without breaking the stream")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   std::string("this is not json\n") +
                                       ollama_text_stream("survived"),
                                   "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "survived");
    }

    TEST_CASE("provider error payloads surface as typed errors")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   nlohmann::json{{"error", "model not found"}}.dump() + "\n",
                                   "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::InvalidResponse);
        CHECK(result.error->message == "model not found");
    }
}
