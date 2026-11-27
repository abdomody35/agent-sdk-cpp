#include "doctest.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("openai-compatible contract")
{
    TEST_CASE("normal assistant answer makes one request and completes")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, openai_text_stream("hello world")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        const AgentResult result = agent.run("user", "say hello");

        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::Completed);
        CHECK(result.text == "hello world");
        CHECK(result.iterations == 1);
        CHECK(server.request_count() == 1);

        const auto request = server.request(0);
        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["model"] == "test-model");
        CHECK(body["stream"] == true);
        CHECK_FALSE(body.contains("tools"));
        CHECK(request.header("authorization") == "Bearer test-key");
    }

    TEST_CASE("one tool call then answer makes two requests")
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
                                       openai_tool_stream(
                                           "echo", R"({"text":"ping"})", "call_echo")));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               REQUIRE(body["messages"].is_array());
                               bool saw_tool_result = false;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool")
                                   {
                                       saw_tool_result = true;
                                       CHECK(message["tool_call_id"] == "call_echo");
                                       CHECK(message["content"].get<std::string>().find("ping") !=
                                             std::string::npos);
                                   }
                               }
                               CHECK(saw_tool_result);
                               connection.write(http_response(
                                   200, openai_text_stream("done")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {echo_tool()});
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "echo ping",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::Completed);
        CHECK(result.text == "done");
        CHECK(result.iterations == 2);
        CHECK(server.request_count() == 2);
        CHECK(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].name == "echo");
        CHECK(result.tool_calls[0].success);
        CHECK(result.tool_calls[0].result["echo"] == "ping");
        CHECK(has_chunk(chunks, StreamChunk::TOOL_CALL));
        CHECK(has_chunk(chunks, StreamChunk::TOOL_RESULT));
        CHECK(has_single_terminal_done(chunks));
    }

    TEST_CASE("successful terminal tool ends the turn after exactly one request")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               calls.fetch_add(1);
                               connection.write(http_response(
                                   200,
                                   openai_tool_stream(
                                       "write_file",
                                       R"({"path":"out.txt","content":"result"})",
                                       "call_write")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {terminal_write_tool()});
        const AgentResult result = agent.run("user", "write it");

        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::TerminalTool);
        CHECK(result.iterations == 1);
        CHECK(server.request_count() == 1);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].terminal);
    }

    TEST_CASE("failed terminal tool is not terminal and the model can recover")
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
                                       openai_tool_stream(
                                           "write_file", R"({"path":"out.txt"})", "call_write")));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               bool saw_error_result = false;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool" &&
                                       message["content"].get<std::string>().find("disk full") !=
                                           std::string::npos)
                                   {
                                       saw_error_result = true;
                                   }
                               }
                               CHECK(saw_error_result);
                               connection.write(http_response(
                                   200, openai_text_stream("recovered")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {failing_terminal_tool()});
        const AgentResult result = agent.run("user", "write it");

        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::Completed);
        CHECK(result.iterations == 2);
        CHECK(server.request_count() == 2);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK_FALSE(result.tool_calls[0].terminal);
        CHECK(result.text == "recovered");
    }

    TEST_CASE("malformed tool arguments never execute the tool")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        std::atomic<int> executions{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               if (index == 0)
                               {
                                   connection.write(http_response(
                                       200,
                                       openai_tool_stream("echo", "{not json", "call_bad")));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               bool saw_structured_error = false;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool")
                                   {
                                       const auto content =
                                           message["content"].get<std::string>();
                                       if (content.find("invalid arguments") != std::string::npos)
                                           saw_structured_error = true;
                                   }
                               }
                               CHECK(saw_structured_error);
                               connection.write(http_response(
                                   200, openai_text_stream("fixed")));
                           });
        server.start();

        auto counting_tool = makeTool(
            "echo", "Echo",
            make_schema({{"text", {{"type", "string"}}}}),
            [&](const nlohmann::json &arguments)
            {
                executions.fetch_add(1);
                return arguments;
            });

        auto agent = make_openai_agent(server.base_url(), {counting_tool});
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "call it",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK(result.ok());
        CHECK(executions.load() == 0);
        CHECK(result.iterations == 2);
        CHECK(has_chunk(chunks, StreamChunk::ERROR));
        CHECK(has_single_terminal_done(chunks));
    }

    TEST_CASE("empty tool list omits the tools field")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, openai_text_stream("ok")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        agent.run("user", "hi");

        const auto body = nlohmann::json::parse(server.request(0).body);
        CHECK_FALSE(body.contains("tools"));
    }

    TEST_CASE("extra body and headers are merged into the request")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, openai_text_stream("ok")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.extra_body["enable_thinking"] = false;
        options.extra_body["session_id"] = "session-42";
        options.extra_headers["X-Test"] = "present";

        auto agent = make_openai_agent(server.base_url(), {}, options);
        agent.run("user", "hi");

        const auto request = server.request(0);
        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["enable_thinking"] == false);
        CHECK(body["session_id"] == "session-42");
        CHECK(request.header("x-test") == "present");
    }

    TEST_CASE("401 is a typed auth error and is never retried")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               calls.fetch_add(1);
                               connection.write(http_response(
                                   401, R"({"error":{"message":"bad key"}})",
                                   "application/json"));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 5;
        auto agent = make_openai_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::AuthError);
        CHECK(result.error->http_status == 401);
        CHECK(calls.load() == 1);
    }

    TEST_CASE("429 is retried with bounded backoff")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               if (index < 2)
                               {
                                   connection.write(http_response(
                                       429, R"({"error":{"message":"slow down"}})",
                                       "application/json"));
                                   return;
                               }
                               connection.write(http_response(
                                   200, openai_text_stream("recovered")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 3;
        auto agent = make_openai_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "recovered");
        CHECK(calls.load() == 3);
    }

    TEST_CASE("2xx statuses other than 200 are accepted")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   201, openai_text_stream("created")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "created");
    }

    TEST_CASE("token usage is parsed and aggregated")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   openai_text_stream(
                                       "hi",
                                       "stop",
                                       {{"prompt_tokens", 7},
                                        {"completion_tokens", 3},
                                        {"total_tokens", 10}})));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        REQUIRE(result.usage.has_value());
        CHECK(result.usage->prompt_tokens == 7);
        CHECK(result.usage->completion_tokens == 3);
        CHECK(result.usage->total_tokens == 10);
        CHECK(has_chunk(chunks, StreamChunk::USAGE));
    }

    TEST_CASE("multiple tool calls in one message are all executed")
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
                                       openai_multi_tool_stream(
                                           {{"echo", R"({"text":"one"})"},
                                            {"echo", R"({"text":"two"})"}})));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               int tool_messages = 0;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool")
                                       ++tool_messages;
                               }
                               CHECK(tool_messages == 2);
                               connection.write(http_response(
                                   200, openai_text_stream("both done")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "echo twice");

        CHECK(result.ok());
        CHECK(result.tool_calls.size() == 2);
        CHECK(result.tool_calls[0].result["echo"] == "one");
        CHECK(result.tool_calls[1].result["echo"] == "two");
        CHECK(result.iterations == 2);
    }

    TEST_CASE("max iterations produces a typed error and a DONE event")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   openai_tool_stream(
                                       "echo", R"({"text":"again"})", "call_loop")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.max_iterations = 3;
        options.loop_detection.enabled = false;
        auto agent = make_openai_agent(server.base_url(), {echo_tool()}, options);

        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "loop",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::MaxIterations);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::MaxIterationsReached);
        CHECK(server.request_count() == 3);
        CHECK(has_error_before_done(chunks));
    }

    TEST_CASE("repeated identical tool calls are detected before max iterations")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   openai_tool_stream(
                                       "echo", R"({"text":"same"})", "call_same")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.max_iterations = 10;
        options.loop_detection.max_repeats = 2;
        auto agent = make_openai_agent(server.base_url(), {echo_tool()}, options);

        const AgentResult result = agent.run("user", "loop");

        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::LoopDetected);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::LoopDetected);
        CHECK_FALSE(result.error->tool_signature.empty());
        CHECK(server.request_count() == 2);
    }

    TEST_CASE("cancellation stops the run cleanly")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, openai_text_stream("too late")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        auto cancel = std::make_shared<std::atomic<bool>>(true);
        RunOptions options;
        options.cancel_flag = cancel;

        const AgentResult result = agent.run("user", "hi", options);

        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::Cancelled);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::Cancelled);
        CHECK(server.request_count() == 0);
    }

    TEST_CASE("truncated 200 stream without finish_reason fails with InvalidResponse")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string body = sse(
                                   {{"choices", {{{"index", 0},
                                                  {"delta", {{"content", "partial"}}},
                                                  {"finish_reason", nullptr}}}}});
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::InvalidResponse);
        CHECK(has_error_before_done(chunks));
    }

    TEST_CASE("empty id on follow-up tool deltas preserves original tool call id")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               if (index == 0)
                               {
                                   std::string body;
                                   body += sse({{"choices", {{{"index", 0},
                                                              {"delta",
                                                               {{"tool_calls",
                                                                 {{{"index", 0},
                                                                   {"id", "call_real"},
                                                                   {"type", "function"},
                                                                   {"function", {{"name", "echo"}, {"arguments", "{\"te"}}}}}}}},
                                                              {"finish_reason", nullptr}}}}});
                                   body += sse({{"choices", {{{"index", 0},
                                                              {"delta",
                                                               {{"tool_calls",
                                                                 {{{"index", 0},
                                                                   {"id", ""},
                                                                   {"function", {{"arguments", "xt\":\"ok\"}"}}}}}}}},
                                                              {"finish_reason", "tool_calls"}}}}});
                                   body += sse_done();
                                   connection.write(http_response(200, body));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               bool matched_id = false;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool" &&
                                       message.value("tool_call_id", std::string{}) == "call_real")
                                   {
                                       matched_id = true;
                                   }
                               }
                               CHECK(matched_id);
                               connection.write(http_response(200, openai_text_stream("done")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        REQUIRE(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].id == "call_real");
        CHECK(result.tool_calls[0].result["echo"] == "ok");
    }

    TEST_CASE("finish_reason error does not overwrite specific stream error")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   std::string body;
                                   body += sse({{"error", {{"message", "rate limit"}, {"code", 429}}}});
                                   body += sse({{"choices", {{{"index", 0},
                                                              {"delta", nlohmann::json::object()},
                                                              {"finish_reason", "error"}}}}});
                                   body += sse_done();
                                   connection.write(http_response(200, body));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 1;
        auto agent = make_openai_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "ok");
        CHECK(calls.load() == 2);
    }

    TEST_CASE("null wire fields and non-object chunks do not throw InternalError")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body;
                               body += "data: [1,2,3]\n\n";
                               body += sse({{"id", nullptr},
                                            {"error", nullptr},
                                            {"usage", {{"prompt_tokens", 5},
                                                       {"completion_tokens", nullptr},
                                                       {"total_tokens", nullptr}}},
                                            {"choices", {{{"index", nullptr},
                                                          {"delta", {{"content", "safe"}}},
                                                          {"finish_reason", "stop"}}}}});
                               body += sse_done();
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "safe");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->prompt_tokens == 5);
        CHECK(result.usage->completion_tokens == 0);
        CHECK(result.usage->total_tokens == 5);
    }

    TEST_CASE("tool_choice formats named tools as OpenAI function objects and normalizes any")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   openai_tool_stream(
                                       "write_file",
                                       R"({"path":"out.txt","content":"forced"})",
                                       "call_write")));
                           });
        server.start();

        {
            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.model.tool_choice = "write_file";
            auto agent = make_openai_agent(server.base_url(), {terminal_write_tool()}, options);
            const AgentResult result = agent.run("user", "write it");
            CHECK(result.ok());
            CHECK(result.stop_reason == StopReason::TerminalTool);

            const auto body = nlohmann::json::parse(server.request(0).body);
            CHECK(body["tool_choice"] ==
                  nlohmann::json{{"type", "function"}, {"function", {{"name", "write_file"}}}});
        }

        {
            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.model.tool_choice = "any";
            auto agent = make_openai_agent(server.base_url(), {terminal_write_tool()}, options);
            CHECK(agent.run("user", "write it").ok());
            const auto body = nlohmann::json::parse(server.request(1).body);
            CHECK(body["tool_choice"] == "required");
        }

        {
            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.model.tool_choice = "auto";
            auto agent = make_openai_agent(server.base_url(), {terminal_write_tool()}, options);
            CHECK(agent.run("user", "write it").ok());
            CHECK(nlohmann::json::parse(server.request(2).body)["tool_choice"] == "auto");
        }

        {
            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.model.tool_choice = "none";
            auto agent = make_openai_agent(server.base_url(), {terminal_write_tool()}, options);
            CHECK(agent.run("user", "write it").ok());
            CHECK(nlohmann::json::parse(server.request(3).body)["tool_choice"] == "none");
        }
    }
}
