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

TEST_SUITE("gemini contract")
{
    TEST_CASE("systemInstruction, headers, endpoint, and generationConfig are formatted properly")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, gemini_text_stream("gemini hello")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.model.temperature = 0.25;
        options.model.top_p = 0.9;
        options.model.max_tokens = 512;
        options.model.stop = {"END"};
        options.model.tool_choice = "required";
        options.model.enable_thinking = true;

        auto agent = make_gemini_agent(server.base_url(), {echo_tool()}, options);
        const AgentResult result = agent.run("user", "say hi");

        CHECK(result.ok());
        CHECK(result.text == "gemini hello");
        CHECK(result.finish_reason == "STOP");

        const auto request = server.request(0);
        CHECK(request.target == "/v1beta/models/gemini-2.5-flash:streamGenerateContent?alt=sse");
        CHECK(request.header("x-goog-api-key") == "test-gemini-key");

        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["systemInstruction"]["parts"][0]["text"] ==
              "You are a deterministic test agent.");
        CHECK(body["contents"][0]["role"] == "user");
        CHECK(body["contents"][0]["parts"][0]["text"] == "say hi");
        REQUIRE(body["tools"].is_array());
        CHECK(body["tools"][0]["functionDeclarations"][0]["name"] == "echo");
        CHECK(body["toolConfig"]["functionCallingConfig"]["mode"] == "ANY");
        CHECK(body["generationConfig"]["temperature"] == doctest::Approx(0.25));
        CHECK(body["generationConfig"]["topP"] == doctest::Approx(0.9));
        CHECK(body["generationConfig"]["maxOutputTokens"] == 512);
        CHECK(body["generationConfig"]["stopSequences"][0] == "END");
        CHECK(body["generationConfig"]["thinkingConfig"]["includeThoughts"] == true);
    }

    TEST_CASE("multi-turn functionCall and functionResponse resolve tool names cleanly")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       200,
                                       gemini_tool_stream("echo", {{"text", "ping"}}, "gem_1")));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               REQUIRE(body["contents"].size() == 3);
                               CHECK(body["contents"][1]["role"] == "model");
                               CHECK(body["contents"][1]["parts"][0]["functionCall"]["name"] == "echo");
                               CHECK(body["contents"][2]["role"] == "user");
                               const auto &fr =
                                   body["contents"][2]["parts"][0]["functionResponse"];
                               CHECK(fr["name"] == "echo");
                               CHECK(fr["id"] == "gem_1");
                               CHECK(fr["response"]["echo"] == "ping");

                               connection.write(http_response(
                                   200, gemini_text_stream("done")));
                           });
        server.start();

        auto agent = make_gemini_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "echo ping");

        CHECK(result.ok());
        CHECK(result.text == "done");
        CHECK(result.iterations == 2);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].result["echo"] == "ping");
    }

    TEST_CASE("thought parts and thoughtSignature are preserved across tool turns")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       200,
                                       gemini_thinking_tool_stream(
                                           "thinking step", "sig_thought_1",
                                           "echo", {{"text", "hi"}}, "gem_sig_1", "sig_call_1")));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               REQUIRE(body["contents"].size() == 3);
                               const auto &model_parts = body["contents"][1]["parts"];
                               REQUIRE(model_parts.size() == 2);
                               CHECK(model_parts[0]["thought"] == true);
                               CHECK(model_parts[0]["text"] == "thinking step");
                               CHECK(model_parts[0]["thoughtSignature"] == "sig_thought_1");
                               CHECK(model_parts[1]["functionCall"]["name"] == "echo");
                               CHECK(model_parts[1]["thoughtSignature"] == "sig_call_1");

                               connection.write(http_response(
                                   200, gemini_text_stream("final")));
                           });
        server.start();

        auto agent = make_gemini_agent(server.base_url(), {echo_tool()});
        const AgentResult result = agent.run("user", "go");

        CHECK(result.ok());
        CHECK(result.thinking == "thinking step");
        CHECK(result.text == "final");
        CHECK(calls.load() == 2);
    }

    TEST_CASE("terminal tool stops after one request and failed terminal recovers")
    {
        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200,
                                       gemini_tool_stream(
                                           "write_file",
                                           {{"path", "out.txt"}, {"content", "hello"}})));
                               });
            server.start();

            auto agent = make_gemini_agent(server.base_url(), {terminal_write_tool()});
            const AgentResult result = agent.run("user", "write");
            CHECK(result.ok());
            CHECK(result.stop_reason == StopReason::TerminalTool);
            CHECK(server.request_count() == 1);
        }

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200,
                                           gemini_tool_stream("write_file", {{"path", "out.txt"}})));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, gemini_text_stream("recovered")));
                               });
            server.start();

            auto agent = make_gemini_agent(server.base_url(), {failing_terminal_tool()});
            const AgentResult result = agent.run("user", "write");
            CHECK(result.ok());
            CHECK(result.stop_reason == StopReason::Completed);
            CHECK(result.text == "recovered");
            CHECK(server.request_count() == 2);
        }
    }

    TEST_CASE("usageMetadata including thoughtsTokenCount is aggregated")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, gemini_text_stream("ok", "STOP", 12, 5, 8)));
                           });
        server.start();

        auto agent = make_gemini_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->prompt_tokens == 12);
        CHECK(result.usage->completion_tokens == 13);
        CHECK(result.usage->total_tokens == 25);
    }

    TEST_CASE("malformed and non-object functionCall args never execute tool")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        std::atomic<int> executions{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       200,
                                       gemini_tool_stream("echo", nlohmann::json::array({1, 2}))));
                                   return;
                               }
                               connection.write(http_response(
                                   200, gemini_text_stream("recovered")));
                           });
        server.start();

        auto tool = makeTool("echo", "Echo", make_schema({}),
                             [&](const nlohmann::json &args)
                             {
                                 executions.fetch_add(1);
                                 return args;
                             });
        auto agent = make_gemini_agent(server.base_url(), {tool});
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "go", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK(result.ok());
        CHECK(executions.load() == 0);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK_FALSE(result.tool_calls[0].success);
        CHECK(has_error_before_done(chunks));
    }

    TEST_CASE("truncated stream, promptFeedback blockReason, and 429 retries behave properly")
    {
        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   const std::string body = sse({{"candidates",
                                                                  {{{"content",
                                                                     {{"role", "model"},
                                                                      {"parts", {{{"text", "half"}}}}}},
                                                                    {"index", 0}}}}});
                                   connection.write(http_response(200, body));
                               });
            server.start();

            auto agent = make_gemini_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK_FALSE(result.ok());
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::InvalidResponse);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200, sse({{"promptFeedback", {{"blockReason", "SAFETY"}}}})));
                               });
            server.start();

            auto agent = make_gemini_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK_FALSE(result.ok());
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::InvalidResponse);
            CHECK(result.error->detail == "SAFETY");
        }

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200,
                                           sse({{"error",
                                                 {{"code", 429},
                                                  {"status", "RESOURCE_EXHAUSTED"},
                                                  {"message", "quota exceeded"}}}})));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, gemini_text_stream("ok")));
                               });
            server.start();

            AgentOptions options = fast_options(server.base_url());
            options.retry.max_retries = 1;
            auto agent = make_gemini_agent(server.base_url(), {}, options);
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(result.text == "ok");
            CHECK(calls.load() == 2);
        }
    }

    TEST_CASE("null wire fields and non-object chunks do not throw InternalError")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body;
                               body += "data: [1,2,3]\n\n";
                               body += sse({{"error", nullptr},
                                            {"usageMetadata",
                                             {{"promptTokenCount", nullptr},
                                              {"candidatesTokenCount", 4},
                                              {"totalTokenCount", nullptr}}},
                                            {"candidates",
                                             {{{"content",
                                                {{"role", nullptr},
                                                 {"parts",
                                                  {{{"text", "safe"}},
                                                   {{"thought", nullptr}, {"text", nullptr}}}}}},
                                               {"finishReason", "STOP"}}}}});
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_gemini_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "safe");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->completion_tokens == 4);
    }

    TEST_CASE("multi-chunk thoughts, text thoughtSignature, and synthetic call IDs round-trip cleanly")
    {
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                               {
                                   const int idx = calls.fetch_add(1);
                                   if (idx == 0)
                                   {
                                       std::string body;
                                       body += sse({{"candidates",
                                                     {{{"content",
                                                        {{"role", "model"},
                                                         {"parts", {{{"thought", true}, {"text", "part A "}}}}}},
                                                       {"index", 0}}}}});
                                       body += sse({{"candidates",
                                                     {{{"content",
                                                        {{"role", "model"},
                                                         {"parts", {{{"thought", true}, {"text", "part B"}}}}}},
                                                       {"index", 0}}}}});
                                       body += sse({{"candidates",
                                                     {{{"content",
                                                        {{"role", "model"},
                                                         {"parts",
                                                          {{{"thought", true}, {"text", ""}, {"thoughtSignature", "sig_multi"}},
                                                           {{"functionCall", {{"name", "echo"}, {"args", {{"text", "x"}}}}}}}}}},
                                                       {"finishReason", "STOP"},
                                                       {"index", 0}}}}});
                                       connection.write(http_response(200, body));
                                       return;
                                   }

                                   const auto body = nlohmann::json::parse(request.body);
                                   REQUIRE(body["contents"].size() == 3);
                                   const auto &model_parts = body["contents"][1]["parts"];
                                   REQUIRE(model_parts.size() == 2);
                                   CHECK(model_parts[0]["thought"] == true);
                                   CHECK(model_parts[0]["text"] == "part A part B");
                                   CHECK(model_parts[0]["thoughtSignature"] == "sig_multi");
                                   CHECK_FALSE(model_parts[1]["functionCall"].contains("id"));
                                   CHECK_FALSE(body["contents"][2]["parts"][0]["functionResponse"].contains("id"));

                                   connection.write(http_response(
                                       200, gemini_text_stream("done")));
                               });
            server.start();

            auto agent = make_gemini_agent(server.base_url(), {echo_tool()});
            const AgentResult result = agent.run("user", "go");
            CHECK(result.ok());
            CHECK(result.thinking == "part A part B");
            CHECK(calls.load() == 2);
        }

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       const std::string body = sse({{"candidates",
                                                                      {{{"content",
                                                                         {{"role", "model"},
                                                                          {"parts", {{{"text", "first reply"}, {"thoughtSignature", "sig_text_1"}}}}}},
                                                                        {"finishReason", "STOP"},
                                                                        {"index", 0}}}}});
                                       connection.write(http_response(200, body));
                                       return;
                                   }

                                   const auto body = nlohmann::json::parse(request.body);
                                   REQUIRE(body["contents"].size() == 3);
                                   CHECK(body["contents"][1]["parts"][0]["text"] == "first reply");
                                   CHECK(body["contents"][1]["parts"][0]["thoughtSignature"] == "sig_text_1");
                                   connection.write(http_response(
                                       200, gemini_text_stream("second reply")));
                               });
            server.start();

            auto agent = make_gemini_agent(server.base_url());
            CHECK(agent.run("user", "turn 1").ok());
            const AgentResult second = agent.run("user", "turn 2");
            CHECK(second.ok());
            CHECK(second.text == "second reply");
        }
    }

    TEST_CASE("omits empty OBJECT parameters on zero-argument functionDeclarations")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, gemini_text_stream("ok")));
                           });
        server.start();

        auto zero_arg = makeTool(
            "get_time", "Get current time", make_schema({}),
            [](const nlohmann::json &) { return nlohmann::json{{"utc", "now"}}; });
        auto agent = make_gemini_agent(server.base_url(), {zero_arg, echo_tool()});
        CHECK(agent.run("user", "hi").ok());

        const auto body = nlohmann::json::parse(server.request(0).body);
        const auto &decls = body["tools"][0]["functionDeclarations"];
        REQUIRE(decls.size() == 2);
        const nlohmann::json *zero_decl = nullptr;
        const nlohmann::json *echo_decl = nullptr;
        for (const auto &decl : decls)
        {
            const std::string name = decl.value("name", std::string{});
            if (name == "get_time")
                zero_decl = &decl;
            else if (name == "echo")
                echo_decl = &decl;
        }
        REQUIRE(zero_decl != nullptr);
        CHECK_FALSE(zero_decl->contains("parameters"));
        REQUIRE(echo_decl != nullptr);
        REQUIRE(echo_decl->contains("parameters"));
        CHECK((*echo_decl)["parameters"]["properties"].contains("text"));
    }
}
