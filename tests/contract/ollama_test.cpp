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
                                       CHECK(message.value("tool_name", std::string{}) == "echo");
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

    TEST_CASE("scalar tool arguments never execute the tool")
    {
        for (const nlohmann::json &scalar : {nlohmann::json(42), nlohmann::json(true)})
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            std::atomic<int> executions{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200, ollama_tool_stream("echo", scalar),
                                           "application/x-ndjson"));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, ollama_text_stream("ok"), "application/x-ndjson"));
                               });
            server.start();

            auto tool = makeTool("echo", "Echo", make_schema({}),
                                 [&](const nlohmann::json &args)
                                 {
                                     executions.fetch_add(1);
                                     return args;
                                 });
            auto agent = make_ollama_agent(server.base_url(), {tool});
            std::vector<StreamChunk> chunks;
            const AgentResult result = agent.runStream(
                "user", "go", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

            CHECK(result.ok());
            CHECK(executions.load() == 0);
            REQUIRE(result.tool_calls.size() == 1);
            CHECK_FALSE(result.tool_calls[0].success);
            CHECK(has_error_before_done(chunks));
        }
    }

    TEST_CASE("truncated 200 stream without done=true fails with InvalidResponse")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   ollama_line({{"role", "assistant"}, {"content", "partial"}}, false),
                                   "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::InvalidResponse);
        CHECK(has_error_before_done(chunks));
    }

    TEST_CASE("null wire fields and non-object lines do not throw InternalError")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body = "[1,2,3]\n";
                               body += nlohmann::json{
                                           {"error", nullptr},
                                           {"done", nullptr},
                                           {"message", {{"role", "assistant"}, {"content", "ok"}}}}
                                           .dump() +
                                       "\n";
                               body += nlohmann::json{
                                           {"done", true},
                                           {"done_reason", nullptr},
                                           {"prompt_eval_count", nullptr},
                                           {"eval_count", 3}}
                                           .dump() +
                                       "\n";
                               connection.write(http_response(200, body, "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "ok");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->completion_tokens == 3);
    }

    TEST_CASE("extra_body options merge with model settings")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, ollama_text_stream("ok"), "application/x-ndjson"));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.model.temperature = 0.25;
        options.model.max_tokens = 256;
        options.extra_body["options"] = {{"num_ctx", 8192}};

        auto agent = make_ollama_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());

        const auto body = nlohmann::json::parse(server.request(0).body);
        REQUIRE(body["options"].is_object());
        CHECK(body["options"]["temperature"] == doctest::Approx(0.25));
        CHECK(body["options"]["num_predict"] == 256);
        CHECK(body["options"]["num_ctx"] == 8192);
    }

    TEST_CASE("setHistory string tool arguments serialize as objects on Ollama wire")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, ollama_text_stream("ok"), "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url(), {echo_tool()});
        agent.setHistory(
            "user",
            nlohmann::json::array({
                {{"role", "user"}, {"content", "hi"}},
                {{"role", "assistant"},
                 {"content", nullptr},
                 {"tool_calls",
                  {{{"id", "call_1"},
                    {"type", "function"},
                    {"function", {{"name", "echo"}, {"arguments", R"({"text":"hist"})"}}}}}}},
                {{"role", "tool"}, {"tool_call_id", "call_1"}, {"content", "hist"}},
            }));

        const AgentResult result = agent.run("user", "next");
        CHECK(result.ok());

        const auto body = nlohmann::json::parse(server.request(0).body);
        const auto &args = body["messages"][1]["tool_calls"][0]["function"]["arguments"];
        CHECK(args.is_object());
        CHECK(args["text"] == "hist");
    }

    TEST_CASE("error stream does not flush buffered think prefix")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body;
                               body += ollama_line({{"role", "assistant"}, {"content", "<thi"}}, false);
                               body += nlohmann::json{{"error", "stream failed"}}.dump() + "\n";
                               connection.write(http_response(200, body, "application/x-ndjson"));
                           });
        server.start();

        auto agent = make_ollama_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK_FALSE(result.ok());
        CHECK(result.text.empty());
        CHECK(count_chunks(chunks, StreamChunk::ASSISTANT_MESSAGE) == 0);
        CHECK(has_error_before_done(chunks));
    }
}
