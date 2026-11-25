#include "doctest.h"

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

namespace
{

class RecordingHook : public AgentHook
{
public:
    int before_model_calls = 0;
    int after_model_calls = 0;
    int after_tool_calls = 0;
    std::string injected_header_value;

    void before_model(const std::string &, nlohmann::json &body,
                      std::map<std::string, std::string> &headers) override
    {
        ++before_model_calls;
        body["hook_marker"] = "present";
        headers["X-Hook"] = injected_header_value.empty() ? "hook" : injected_header_value;
    }

    void after_model(const std::string &, const std::string &, const std::string &,
                     const std::vector<ToolCall> &, const std::optional<Usage> &) override
    {
        ++after_model_calls;
    }

    void after_tool(const std::string &, const ToolInvocation &) override
    {
        ++after_tool_calls;
    }
};

class BlockingHook : public AgentHook
{
public:
    ToolDecision before_tool(const std::string &, const ToolCall &,
                             nlohmann::json &) override
    {
        return ToolDecision::block("policy denied");
    }
};

class RewritingHook : public AgentHook
{
public:
    ToolDecision before_tool(const std::string &, const ToolCall &,
                             nlohmann::json &arguments) override
    {
        arguments["text"] = "rewritten";
        return ToolDecision::modify(arguments);
    }
};

class ThrowingHook : public AgentHook
{
public:
    void before_model(const std::string &, nlohmann::json &,
                      std::map<std::string, std::string> &) override
    {
        throw std::runtime_error("hook exploded");
    }
};

} // namespace

TEST_SUITE("adversarial streaming")
{
    TEST_CASE("SSE payloads split into single-byte writes parse identically")
    {
        std::string body = openai_text_stream("fragmented hello");

        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string head =
                                   "HTTP/1.1 200 OK\r\n"
                                   "Content-Type: text/event-stream\r\n"
                                   "Content-Length: " +
                                   std::to_string(body.size()) +
                                   "\r\nConnection: close\r\n\r\n";
                               connection.write(head);
                               for (const char c : body)
                                   connection.write(std::string(1, c));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "fragmented hello");
    }

    TEST_CASE("delayed and fragmented headers are handled")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string body = openai_text_stream("slow");
                               const std::string head =
                                   "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                   "Content-Length: " +
                                   std::to_string(body.size()) +
                                   "\r\nConnection: close\r\n\r\n";
                               connection.write_chunks(
                                   {head.substr(0, 10), head.substr(10), body},
                                   std::chrono::milliseconds(20));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "slow");
    }

    TEST_CASE("connection reset mid-stream is a typed network error")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string body = openai_text_stream("never finishes");
                               const std::string head =
                                   "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                   "Content-Length: " +
                                   std::to_string(body.size() + 1000) +
                                   "\r\nConnection: close\r\n\r\n";
                               connection.write(head + body.substr(0, body.size() / 2));
                               connection.reset();
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 0;
        auto agent = make_openai_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::NetworkError);
    }

    TEST_CASE("read timeout is reported as Timeout")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string head =
                                   "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                   "Connection: close\r\n\r\n";
                               connection.write(head);
                               std::this_thread::sleep_for(std::chrono::milliseconds(400));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.http.read_timeout = std::chrono::milliseconds(80);
        options.retry.max_retries = 0;
        auto agent = make_openai_agent(server.base_url(), {}, options);

        const auto started = std::chrono::steady_clock::now();
        const AgentResult result = agent.run("user", "hi");
        const auto elapsed = std::chrono::steady_clock::now() - started;

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::Timeout);
        CHECK(elapsed < std::chrono::seconds(3));
    }

    TEST_CASE("malformed chunks are skipped and the stream continues")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body = "data: {not json}\n\n";
                               body += openai_text_stream("still here");
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "still here");
    }

    TEST_CASE("empty 200 body is an invalid response, not a silent success")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, ""));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::InvalidResponse);
    }

    TEST_CASE("500 responses are retried and can recover")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               if (index < 2)
                               {
                                   connection.write(http_response(
                                       500, R"({"error":{"message":"boom"}})",
                                       "application/json"));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("back")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 2;
        auto agent = make_openai_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "back");
        CHECK(calls.load() == 3);
    }

    TEST_CASE("a stream that ends without [DONE] still completes cleanly")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               std::string body = sse({{"choices", {{{"index", 0},
                                                                     {"delta", {{"content", "closed"}}},
                                                                     {"finish_reason", nullptr}}}}});
                               body += sse({{"choices", {{{"index", 0},
                                                           {"delta", nlohmann::json::object()},
                                                           {"finish_reason", "stop"}}}}});
                               // Deliberately no `data: [DONE]` terminator.
                               connection.write(http_response(200, body));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK(result.ok());
        CHECK(result.text == "closed");
        CHECK(has_chunk(chunks, StreamChunk::DONE));
    }

    TEST_CASE("two tool calls where only the second is terminal stop the turn")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   openai_multi_tool_stream(
                                       {{"echo", R"({"text":"first"})"},
                                        {"write_file", R"({"path":"a.txt","content":"x"})"}})));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(),
                                       {echo_tool(), terminal_write_tool()});
        const AgentResult result = agent.run("user", "go");

        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::TerminalTool);
        CHECK(server.request_count() == 1);
        REQUIRE(result.tool_calls.size() == 2);
        CHECK_FALSE(result.tool_calls[0].terminal);
        CHECK(result.tool_calls[1].terminal);
    }

    TEST_CASE("include_tools_when_empty emits an empty tools array on request")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.include_tools_when_empty = true;
        auto agent = make_openai_agent(server.base_url(), {}, options);
        agent.run("user", "hi");

        const auto body = nlohmann::json::parse(server.request(0).body);
        REQUIRE(body.contains("tools"));
        CHECK(body["tools"].is_array());
        CHECK(body["tools"].empty());
    }

    TEST_CASE("soak: repeated runs keep working and do not accumulate state")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.history.max_messages = 6;
        auto agent = make_openai_agent(server.base_url(), {}, options);

        for (int index = 0; index < 200; ++index)
        {
            const AgentResult result = agent.run("soak", "message " + std::to_string(index));
            REQUIRE(result.ok());
        }

        CHECK(server.request_count() == 200);
        CHECK(agent.getHistory("soak").size() <= 8);
    }

    TEST_CASE("agent-level logger helpers delegate to the process sink")
    {
        std::string captured;
        Agent::setLogLevel(LogLevel::Trace);
        Agent::setLogger([&](LogLevel, const std::string &message) { captured = message; });

        logf(LogLevel::Info, "agent logger {}", 42);

        Agent::setLogger(nullptr);
        Agent::setLogLevel(LogLevel::Info);

        CHECK(captured == "agent logger 42");
    }

    TEST_CASE("retryable provider stream errors are retried within the budget")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               calls.fetch_add(1);
                               connection.write(http_response(
                                   200,
                                   sse({{"error", {{"message", "quota exhausted"}, {"code", 429}}}}) +
                                       sse_done()));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 3;
        auto agent = make_openai_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::RateLimited);
        CHECK(calls.load() == 4);
    }

    TEST_CASE("retries are not attempted after partial output was streamed")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               calls.fetch_add(1);
                               std::string body = sse({{"choices", {{{"index", 0},
                                                                     {"delta", {{"content", "partial"}}},
                                                                     {"finish_reason", nullptr}}}}});
                               const std::string head =
                                   "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                   "Connection: close\r\n\r\n";
                               connection.write(head + body);
                               connection.reset();
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 3;
        auto agent = make_openai_agent(server.base_url(), {}, options);
        const AgentResult result = agent.run("user", "hi");

        CHECK_FALSE(result.ok());
        CHECK(calls.load() == 1);
    }

    TEST_CASE("cancellation during a tool batch leaves usable history")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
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
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        auto agent = make_openai_agent(server.base_url(), {echo_tool()});

        RunOptions run_options;
        run_options.cancel_flag = cancel;

        const AgentResult result = agent.runStream(
            "user", "go",
            [&](const StreamChunk &chunk)
            {
                if (chunk.type == StreamChunk::TOOL_RESULT)
                    cancel->store(true);
            },
            run_options);

        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::Cancelled);

        const auto history = agent.getHistory("user");
        REQUIRE(history.is_array());
        CHECK_FALSE(history.empty());
        CHECK(history.back()["role"] == "user");
        for (const auto &message : history)
            CHECK(message.value("role", std::string{}) != "assistant");

        // The repaired history must be usable by the next run.
        const AgentResult next = agent.run("user", "again");
        CHECK(next.ok());
        CHECK(next.text == "ok");
    }

    TEST_CASE("cancellation observed between streamed chunks stops promptly")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string head =
                                   "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                   "Connection: close\r\n\r\n";
                               connection.write(head);
                               for (int i = 0; i < 20; ++i)
                               {
                                   connection.write(sse(
                                       {{"choices", {{{"index", 0},
                                                      {"delta", {{"content", "tick"}}},
                                                      {"finish_reason", nullptr}}}}}));
                                   std::this_thread::sleep_for(std::chrono::milliseconds(20));
                               }
                           });
        server.start();

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        auto agent = make_openai_agent(server.base_url());

        RunOptions run_options;
        run_options.cancel_flag = cancel;

        std::atomic<int> seen{0};
        const AgentResult result = agent.runStream(
            "user", "hi",
            [&](const StreamChunk &chunk)
            {
                if (chunk.type == StreamChunk::ASSISTANT_MESSAGE)
                {
                    if (seen.fetch_add(1) == 0)
                        cancel->store(true);
                }
            },
            run_options);

        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::Cancelled);
        CHECK(seen.load() < 20);
    }

    TEST_CASE("two agents running concurrently do not share stream state")
    {
        ScenarioServer server;
        std::atomic<int> counter{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               const int id = counter.fetch_add(1);
                               const auto body = nlohmann::json::parse(request.body);
                               const std::string prompt =
                                   body["messages"].back()["content"].get<std::string>();
                               connection.write(http_response(
                                   200, openai_text_stream(prompt + "-" + std::to_string(id))));
                           });
        server.start();

        auto first = make_openai_agent(server.base_url());
        auto second = make_openai_agent(server.base_url());

        AgentResult first_result;
        AgentResult second_result;
        std::thread a([&]() { first_result = first.run("a", "alpha"); });
        std::thread b([&]() { second_result = second.run("b", "beta"); });
        a.join();
        b.join();

        CHECK(first_result.ok());
        CHECK(second_result.ok());
        CHECK(first_result.text.rfind("alpha-", 0) == 0);
        CHECK(second_result.text.rfind("beta-", 0) == 0);
        CHECK(server.request_count() == 2);
    }

    TEST_CASE("concurrent runs of one agent are serialized safely")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               const auto body = nlohmann::json::parse(request.body);
                               const std::string prompt =
                                   body["messages"].back()["content"].get<std::string>();
                               std::this_thread::sleep_for(std::chrono::milliseconds(5));
                               connection.write(http_response(200, openai_text_stream(prompt)));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.history.max_messages = 6;
        auto agent = make_openai_agent(server.base_url(), {}, options);

        std::atomic<int> succeeded{0};
        auto worker = [&](const std::string &prompt)
        {
            for (int index = 0; index < 5; ++index)
            {
                const AgentResult result = agent.run("shared", prompt + " " + std::to_string(index));
                if (result.ok())
                    succeeded.fetch_add(1);
            }
        };

        std::thread a([&]() { worker("alpha"); });
        std::thread b([&]() { worker("beta"); });
        a.join();
        b.join();

        CHECK(succeeded.load() == 10);
        CHECK(server.request_count() == 10);
        CHECK(agent.getHistory("shared").size() <= 8);
    }
}

TEST_SUITE("adversarial tools and hooks")
{
    TEST_CASE("unknown tools return a structured error and are never executed")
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
                                       openai_tool_stream("missing_tool", "{}", "call_missing")));
                                   return;
                               }
                               const auto body = nlohmann::json::parse(request.body);
                               bool saw_unknown = false;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool" &&
                                       message["content"].get<std::string>().find("unknown tool") !=
                                           std::string::npos)
                                   {
                                       saw_unknown = true;
                                   }
                               }
                               CHECK(saw_unknown);
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK(result.ok());
        REQUIRE(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].name == "missing_tool");
        CHECK_FALSE(result.tool_calls[0].success);
        CHECK(result.tool_calls[0].result["error"].get<std::string>().find("unknown tool") !=
              std::string::npos);
        CHECK(has_chunk(chunks, StreamChunk::ERROR));
    }

    TEST_CASE("tool exceptions are captured and fed back to the model")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               if (index == 0)
                               {
                                   connection.write(http_response(
                                       200, openai_tool_stream("boom", "{}", "call_boom")));
                                   return;
                               }
                               const auto body = nlohmann::json::parse(request.body);
                               bool saw_exception = false;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool" &&
                                       message["content"].get<std::string>().find("device offline") !=
                                           std::string::npos)
                                   {
                                       saw_exception = true;
                                   }
                               }
                               CHECK(saw_exception);
                               connection.write(http_response(200, openai_text_stream("sorry")));
                           });
        server.start();

        auto throwing = makeTool("boom", "Always fails", make_schema({}),
                                 [](const nlohmann::json &) -> nlohmann::json
                                 { throw std::runtime_error("device offline"); });
        auto agent = make_openai_agent(server.base_url(), {throwing});
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.iterations == 2);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK_FALSE(result.tool_calls[0].success);
        CHECK_FALSE(result.tool_calls[0].terminal);
    }

    TEST_CASE("before_tool hooks can rewrite and block arguments")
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
                                       openai_tool_stream("echo", R"({"text":"original"})",
                                                          "call_echo")));
                                   return;
                               }

                               const auto body = nlohmann::json::parse(request.body);
                               bool saw_rewrite = false;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool" &&
                                       message["content"].get<std::string>().find("rewritten") !=
                                           std::string::npos)
                                   {
                                       saw_rewrite = true;
                                   }
                               }
                               CHECK(saw_rewrite);
                               connection.write(http_response(200, openai_text_stream("done")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {echo_tool()});
        agent.addHook(std::make_shared<RewritingHook>());
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        REQUIRE(result.tool_calls.size() == 1);
        CHECK(result.tool_calls[0].arguments["text"] == "rewritten");
        CHECK(result.tool_calls[0].result["echo"] == "rewritten");
    }

    TEST_CASE("blocked tools are reported and never executed")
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
                                       openai_tool_stream("guarded", "{}", "call_guarded")));
                                   return;
                               }
                               const auto body = nlohmann::json::parse(request.body);
                               bool saw_block = false;
                               for (const auto &message : body["messages"])
                               {
                                   if (message.value("role", std::string{}) == "tool" &&
                                       message["content"].get<std::string>().find("policy denied") !=
                                           std::string::npos)
                                   {
                                       saw_block = true;
                                   }
                               }
                               CHECK(saw_block);
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        auto tool = makeTool("guarded", "Guarded", make_schema({}),
                             [&](const nlohmann::json &)
                             {
                                 executions.fetch_add(1);
                                 return nlohmann::json{{"ok", true}};
                             });
        auto agent = make_openai_agent(server.base_url(), {tool});
        agent.addHook(std::make_shared<BlockingHook>());
        const AgentResult result = agent.run("user", "hi");

        CHECK(executions.load() == 0);
        REQUIRE(result.tool_calls.size() == 1);
        CHECK_FALSE(result.tool_calls[0].success);
    }

    TEST_CASE("hooks see model requests and can inject body and headers")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {echo_tool()});
        auto hook = std::make_shared<RecordingHook>();
        agent.addHook(hook);
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(hook->before_model_calls == 1);
        CHECK(hook->after_model_calls == 1);

        const auto request = server.request(0);
        CHECK(request.header("x-hook") == "hook");
        CHECK(nlohmann::json::parse(request.body)["hook_marker"] == "present");
    }

    TEST_CASE("throwing hooks surface as typed internal errors with DONE")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        agent.addHook(std::make_shared<ThrowingHook>());
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::InternalError);
        CHECK(result.error->detail == "hook exploded");
        CHECK(server.request_count() == 0);
        CHECK(has_chunk(chunks, StreamChunk::ERROR));
        CHECK(has_chunk(chunks, StreamChunk::DONE));
    }
}

TEST_SUITE("adversarial history and secrets")
{
    TEST_CASE("history trimming on the wire never emits orphan tool messages")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               const auto body = nlohmann::json::parse(request.body);
                               const auto &messages = body["messages"];
                               REQUIRE(messages.is_array());

                               for (std::size_t i = 0; i < messages.size(); ++i)
                               {
                                   if (messages[i].value("role", std::string{}) != "tool")
                                       continue;
                                   REQUIRE(i > 0);
                                   const std::string previous_role =
                                       messages[i - 1].value("role", std::string{});
                                   CHECK((previous_role == "tool" || previous_role == "assistant"));
                               }

                               if (index < 3)
                               {
                                   connection.write(http_response(
                                       200,
                                       openai_tool_stream("echo", R"({"text":"x"})",
                                                          "call_" + std::to_string(index))));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("done")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.history.max_messages = 4;
        options.loop_detection.enabled = false;
        auto agent = make_openai_agent(server.base_url(), {echo_tool()}, options);

        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        CHECK(calls.load() == 4);
        for (const auto &message : agent.getHistory("user"))
            CHECK(message.is_object());
    }

    TEST_CASE("API keys never leak through error bodies or logs")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               // Echo the caller's credential back, as some proxies do.
                               connection.write(http_response(
                                   401,
                                   R"({"error":{"message":"bad key )" +
                                       request.header("authorization") + R"("}})",
                                   "application/json"));
                           });
        server.start();

        std::vector<std::string> logs;
        set_log_level(LogLevel::Trace);
        set_logger([&](LogLevel, const std::string &message) { logs.push_back(message); });

        auto agent = make_openai_agent(server.base_url(), {}, {}, "sk-verysecretvalue123");
        const AgentResult result = agent.run("user", "hi");

        set_logger(nullptr);
        set_log_level(LogLevel::Info);

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::AuthError);
        CHECK(result.error->detail.find("sk-verysecretvalue123") == std::string::npos);

        for (const auto &line : logs)
            CHECK(line.find("sk-verysecretvalue123") == std::string::npos);
    }

    TEST_CASE("usage limits stop the loop with a typed error")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               calls.fetch_add(1);
                               connection.write(http_response(
                                   200,
                                   openai_text_stream(
                                       "tick", "stop",
                                       {{"prompt_tokens", 10},
                                        {"completion_tokens", 10},
                                        {"total_tokens", 20}})));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.usage_limits.max_total_tokens = 10;
        auto agent = make_openai_agent(server.base_url(), {}, options);

        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::UsageLimitReached);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::UsageLimitReached);
        CHECK(calls.load() == 1);
    }

    TEST_CASE("stop conditions end a completed turn")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(200, openai_text_stream("done")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.stop_conditions.push_back(stop_conditions::custom(
            [](const StopContext &context) { return context.text.find("done") != std::string::npos; }));
        auto agent = make_openai_agent(server.base_url(), {}, options);

        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::StopCondition);
    }
}
