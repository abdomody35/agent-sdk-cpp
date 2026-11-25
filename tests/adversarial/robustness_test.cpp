#include "doctest.h"

#include <atomic>
#include <chrono>
#include <limits>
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
        CHECK(has_single_terminal_done(chunks));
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

    TEST_CASE("non-2xx bodies matching provider shapes do not stream chunks or disable retries")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       500, openai_text_stream("bogus error payload")));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("real")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 1;
        auto agent = make_openai_agent(server.base_url(), {}, options);

        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK(result.ok());
        CHECK(result.text == "real");
        CHECK(calls.load() == 2);
        CHECK(chunk_text(chunks, StreamChunk::ASSISTANT_MESSAGE) == "real");
        CHECK(has_single_terminal_done(chunks));

        // HttpClient::postStream must also suppress error-body chunks on non-2xx.
        ScenarioServer post_stream_server;
        post_stream_server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                                       {
                                           connection.write(http_response(
                                               500, "bogus-line-1\nbogus-line-2", "text/plain"));
                                       });
        post_stream_server.start();

        HttpClient client(fast_options(post_stream_server.base_url()).http);
        std::vector<std::string> delivered;
        const bool ok = client.postStream(
            post_stream_server.base_url() + "/stream", nlohmann::json{{"x", 1}}, {},
            [&](const std::string &line) { delivered.push_back(line); });
        CHECK_FALSE(ok);
        CHECK(delivered.empty());
    }

    TEST_CASE("mid-stream TCP reset after exceeding read_timeout is NetworkError not Timeout")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string body = openai_text_stream("longer");
                               const std::string head =
                                   "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                   "Content-Length: " +
                                   std::to_string(body.size() + 500) +
                                   "\r\nConnection: close\r\n\r\n";
                               connection.write(head);
                               for (int i = 0; i < 4; ++i)
                               {
                                   connection.write(sse({{"choices", {{{"index", 0},
                                                                         {"delta", {{"content", "a"}}},
                                                                         {"finish_reason", nullptr}}}}}));
                                   std::this_thread::sleep_for(std::chrono::milliseconds(30));
                               }
                               connection.reset();
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.http.read_timeout = std::chrono::milliseconds(80);
        options.retry.max_retries = 0;
        auto agent = make_openai_agent(server.base_url(), {}, options);

        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::NetworkError);
    }

    TEST_CASE("cancellation during retry backoff aborts promptly as Cancelled")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               calls.fetch_add(1);
                               connection.write(http_response(
                                   500, R"({"error":{"message":"retry me"}})",
                                   "application/json"));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 3;
        options.retry.initial_backoff = std::chrono::milliseconds(400);
        options.retry.max_backoff = std::chrono::milliseconds(400);
        auto agent = make_openai_agent(server.base_url(), {}, options);

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        RunOptions run_options;
        run_options.cancel_flag = cancel;

        std::thread trigger([&]()
                            {
                                std::this_thread::sleep_for(std::chrono::milliseconds(40));
                                cancel->store(true);
                            });

        const auto started = std::chrono::steady_clock::now();
        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "hi",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); },
            run_options);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        trigger.join();

        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::Cancelled);
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::Cancelled);
        CHECK(calls.load() == 1);
        CHECK(elapsed < std::chrono::milliseconds(300));
        CHECK(has_error_before_done(chunks));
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
        CHECK(has_single_terminal_done(chunks));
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
        CHECK(has_error_before_done(chunks));
    }

    TEST_CASE("re-entrant hooks mutating histories and hooks do not crash or corrupt state")
    {
        class ReEntrantHook : public AgentHook
        {
        public:
            explicit ReEntrantHook(Agent *agent_ptr) : agent(agent_ptr) {}

            void before_agent(const std::string &user_id, std::vector<nlohmann::json> &) override
            {
                agent->clearHistory(user_id);
                agent->addHook(std::make_shared<RecordingHook>());
            }

            void before_model(const std::string &, nlohmann::json &,
                              std::map<std::string, std::string> &) override
            {
                agent->addHook(std::make_shared<RecordingHook>());
            }

            ToolDecision before_tool(const std::string &, const ToolCall &,
                                     nlohmann::json &) override
            {
                agent->clearAllHistories();
                return ToolDecision::proceed();
            }

            void after_tool(const std::string &, const ToolInvocation &) override
            {
                agent->addHook(std::make_shared<RecordingHook>());
            }

            Agent *agent;
        };

        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       200,
                                       openai_tool_stream("echo", R"({"text":"hi"})", "c1")));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("done")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {echo_tool()});
        agent.addHook(std::make_shared<ReEntrantHook>(&agent));

        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        CHECK(result.text == "done");
    }

    TEST_CASE("throwing stream callback during catch still repairs incomplete tool turn")
    {
        class ThrowAfterToolHook : public AgentHook
        {
        public:
            void after_tool(const std::string &, const ToolInvocation &) override
            {
                throw std::runtime_error("after_tool failure");
            }
        };

        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   openai_multi_tool_stream(
                                       {{"echo", R"({"text":"one"})"},
                                        {"echo", R"({"text":"two"})"}})));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {echo_tool()});
        agent.addHook(std::make_shared<ThrowAfterToolHook>());

        bool threw = false;
        try
        {
            agent.runStream("user", "go",
                            [&](const StreamChunk &chunk)
                            {
                                if (chunk.type == StreamChunk::ERROR)
                                    throw std::runtime_error("callback exploded");
                            });
        }
        catch (const std::runtime_error &)
        {
            threw = true;
        }
        CHECK(threw);

        const auto history = agent.getHistory("user");
        REQUIRE(history.is_array());
        CHECK_FALSE(history.empty());
        CHECK(history.back()["role"] == "user");
        for (const auto &message : history)
            CHECK(message.value("role", std::string{}) != "assistant");
    }

    TEST_CASE("after_model runs when max_total_tokens triggers UsageLimitReached")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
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
        auto hook = std::make_shared<RecordingHook>();
        agent.addHook(hook);

        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::UsageLimitReached);
        CHECK(hook->after_model_calls == 1);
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

    TEST_CASE("max_tool_calls budget enforces per-call limit and cleans partial batches")
    {
        // Budget of 1 allows 1 tool call + follow-up final answer.
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200,
                                           openai_tool_stream("echo", R"({"text":"one"})", "c1")));
                                       return;
                                   }
                                   connection.write(http_response(200, openai_text_stream("done")));
                               });
            server.start();

            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.usage_limits.max_tool_calls = 1;
            auto agent = make_openai_agent(server.base_url(), {echo_tool()}, options);
            const AgentResult result = agent.run("user", "go");
            CHECK(result.ok());
            CHECK(result.stop_reason == StopReason::Completed);
            CHECK(result.tool_calls.size() == 1);
        }

        // Budget of 1 on a 3-tool batch stops after 1 execution and repairs history.
        {
            ScenarioServer server;
            std::atomic<int> executions{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200,
                                       openai_multi_tool_stream(
                                           {{"echo", R"({"text":"1"})"},
                                            {"echo", R"({"text":"2"})"},
                                            {"echo", R"({"text":"3"})"}})));
                               });
            server.start();

            auto counting = makeTool("echo", "Echo", make_schema({}),
                                     [&](const nlohmann::json &args)
                                     {
                                         executions.fetch_add(1);
                                         return args;
                                     });
            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.usage_limits.max_tool_calls = 1;
            auto agent = make_openai_agent(server.base_url(), {counting}, options);

            std::vector<StreamChunk> chunks;
            const AgentResult result = agent.runStream(
                "user", "go", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

            CHECK_FALSE(result.ok());
            CHECK(result.stop_reason == StopReason::UsageLimitReached);
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::UsageLimitReached);
            CHECK(executions.load() == 1);
            CHECK(has_error_before_done(chunks));
            CHECK(agent.getHistory("user").back()["role"] == "user");
        }

        // Budget of 0 allows text-only responses and blocks tool execution.
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            std::atomic<int> executions{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(200, openai_text_stream("text")));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200,
                                       openai_tool_stream("echo", R"({"text":"x"})", "c1")));
                               });
            server.start();

            auto counting = makeTool("echo", "Echo", make_schema({}),
                                     [&](const nlohmann::json &args)
                                     {
                                         executions.fetch_add(1);
                                         return args;
                                     });
            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.usage_limits.max_tool_calls = 0;
            auto agent = make_openai_agent(server.base_url(), {counting}, options);

            const AgentResult text_only = agent.run("u1", "hi");
            CHECK(text_only.ok());
            CHECK(text_only.text == "text");

            std::vector<StreamChunk> chunks;
            const AgentResult blocked = agent.runStream(
                "u2", "call", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });
            CHECK_FALSE(blocked.ok());
            CHECK(blocked.stop_reason == StopReason::UsageLimitReached);
            CHECK(executions.load() == 0);
            CHECK(has_error_before_done(chunks));
        }
    }

    TEST_CASE("RunOptions validation fails cleanly before mutating history or calling hooks")
    {
        class CountingHook : public AgentHook
        {
        public:
            int before_agent_calls = 0;
            void before_agent(const std::string &, std::vector<nlohmann::json> &) override
            {
                ++before_agent_calls;
            }
        };

        ScenarioServer server;
        server.start();

        auto agent = make_openai_agent(server.base_url());
        auto hook = std::make_shared<CountingHook>();
        agent.addHook(hook);

        for (const int bad_iter : {0, -2})
        {
            RunOptions run;
            run.max_iterations = bad_iter;
            std::vector<StreamChunk> chunks;
            const AgentResult result = agent.runStream(
                "user", "hi", [&](const StreamChunk &chunk) { chunks.push_back(chunk); }, run);
            CHECK_FALSE(result.ok());
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::InvalidConfig);
            CHECK(has_error_before_done(chunks));
        }

        RunOptions bad_timeout;
        bad_timeout.read_timeout = std::chrono::milliseconds(0);
        std::vector<StreamChunk> chunks;
        const AgentResult timeout_result = agent.runStream(
            "user", "hi",
            [&](const StreamChunk &chunk) { chunks.push_back(chunk); }, bad_timeout);
        CHECK_FALSE(timeout_result.ok());
        REQUIRE(timeout_result.error.has_value());
        CHECK(timeout_result.error->code == ErrorCode::InvalidConfig);
        CHECK(has_error_before_done(chunks));

        CHECK(agent.getHistory("user").empty());
        CHECK(hook->before_agent_calls == 0);
        CHECK(server.request_count() == 0);
    }

    TEST_CASE("RunOptions overrides extra_body, extra_headers, and read_timeout")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(200, openai_text_stream("ok")));
                                   return;
                               }
                               connection.write(
                                   "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                   "Connection: close\r\n\r\n");
                               std::this_thread::sleep_for(std::chrono::milliseconds(200));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.extra_body["override_me"] = "agent";
        options.extra_headers["X-Override"] = "agent";
        options.http.read_timeout = std::chrono::milliseconds(3000);
        auto agent = make_openai_agent(server.base_url(), {}, options);

        RunOptions first;
        first.extra_body["override_me"] = "run";
        first.extra_headers["X-Override"] = "run";
        const AgentResult ok_res = agent.run("u1", "hi", first);
        CHECK(ok_res.ok());
        const auto req = server.request(0);
        CHECK(nlohmann::json::parse(req.body)["override_me"] == "run");
        CHECK(req.header("x-override") == "run");

        RunOptions second;
        second.read_timeout = std::chrono::milliseconds(60);
        const AgentResult timed_out = agent.run("u2", "hi", second);
        CHECK_FALSE(timed_out.ok());
        REQUIRE(timed_out.error.has_value());
        CHECK(timed_out.error->code == ErrorCode::Timeout);
    }

    TEST_CASE("HTTP-200 stream errors and throwing tools redact secrets and bound detail length")
    {
        const std::string huge_secret_text =
            std::string("Authorization: Basic dXNlcjpwYXNz secret_token_abc ") +
            std::string(5000, 'x');

        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       200,
                                       sse({{"error",
                                             {{"message", huge_secret_text},
                                              {"code", "err"}}}}) +
                                           sse_done()));
                                   return;
                               }
                               if (calls.load() == 2)
                               {
                                   connection.write(http_response(
                                       200, openai_tool_stream("boom", "{}", "c1")));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("done")));
                           });
        server.start();

        auto throwing = makeTool("boom", "Fails with secret", make_schema({}),
                                 [&](const nlohmann::json &) -> nlohmann::json
                                 { throw std::runtime_error(huge_secret_text); });
        auto agent = make_openai_agent(server.base_url(), {throwing}, {}, "secret_token_abc");

        std::vector<StreamChunk> err_chunks;
        const AgentResult stream_err = agent.runStream(
            "u1", "hi", [&](const StreamChunk &chunk) { err_chunks.push_back(chunk); });
        CHECK_FALSE(stream_err.ok());
        REQUIRE(stream_err.error.has_value());
        CHECK(stream_err.error->message.find("secret_token_abc") == std::string::npos);
        CHECK(stream_err.error->message.find("dXNlcjpwYXNz") == std::string::npos);
        CHECK(stream_err.error->message.size() <= 4100);
        CHECK(has_error_before_done(err_chunks));

        std::vector<StreamChunk> tool_chunks;
        const AgentResult tool_res = agent.runStream(
            "u2", "hi", [&](const StreamChunk &chunk) { tool_chunks.push_back(chunk); });
        CHECK(tool_res.ok());
        REQUIRE(tool_res.tool_calls.size() == 1);
        const std::string tool_err = tool_res.tool_calls[0].result["error"].get<std::string>();
        CHECK(tool_err.find("secret_token_abc") == std::string::npos);
        CHECK(tool_err.find("dXNlcjpwYXNz") == std::string::npos);
        CHECK(tool_err.size() <= 4100);
        CHECK(has_single_terminal_done(tool_chunks));
    }

    TEST_CASE("LoopDetected redacts secrets and bounds tool_signature")
    {
        const std::string huge_arg =
            std::string("{\"payload\":\"secret_loop_key ") + std::string(5000, 'a') + "\"}";

        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, openai_tool_stream("echo", huge_arg, "c_loop")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.loop_detection.max_repeats = 2;
        auto agent = make_openai_agent(server.base_url(), {echo_tool()}, options, "secret_loop_key");

        std::vector<StreamChunk> chunks;
        const AgentResult result = agent.runStream(
            "user", "go", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });

        CHECK_FALSE(result.ok());
        CHECK(result.stop_reason == StopReason::LoopDetected);
        REQUIRE(result.error.has_value());
        CHECK(result.error->tool_signature.find("secret_loop_key") == std::string::npos);
        CHECK(result.error->tool_signature.size() <= 4100);
        CHECK(has_error_before_done(chunks));

        bool checked_error_chunk = false;
        for (const auto &chunk : chunks)
        {
            if (chunk.type == StreamChunk::ERROR)
            {
                checked_error_chunk = true;
                const std::string sig = chunk.data.value("tool_signature", std::string{});
                CHECK(sig.find("secret_loop_key") == std::string::npos);
                CHECK(sig.size() <= 4100);
            }
        }
        CHECK(checked_error_chunk);
    }

    TEST_CASE("straddling secret past 4096 bytes and extra_headers credentials are redacted")
    {
        const std::string body =
            std::string(4085, 'a') + "my_straddling_secret custom_hdr_secret_value tok_hdr_secret";

        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(500, body, "text/plain"));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.extra_headers["x-api-key"] = "custom_hdr_secret_value";
        options.extra_headers["Authorization"] = "Token tok_hdr_secret";
        auto agent = make_openai_agent(server.base_url(), {}, options, "my_straddling_secret");

        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->detail.find("my_straddling_secret") == std::string::npos);
        CHECK(result.error->detail.find("my_straddl") == std::string::npos);
        CHECK(result.error->detail.find("custom_hdr_secret_value") == std::string::npos);
        CHECK(result.error->detail.find("tok_hdr_secret") == std::string::npos);
    }

    TEST_CASE("non-UTF-8 bytes in user message and tool output do not poison history")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               if (index == 0)
                               {
                                   connection.write(http_response(
                                       200, openai_tool_stream("raw_tool", "{}", "c_raw")));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("ok")));
                           });
        server.start();

        auto raw_tool = makeTool(
            "raw_tool", "Returns raw bytes", make_schema({}),
            [](const nlohmann::json &)
            {
                return nlohmann::json{{"ok", true}, {"bytes", std::string("bad\xFF\xFE" "bytes")}};
            });
        auto agent = make_openai_agent(server.base_url(), {raw_tool});

        const AgentResult first = agent.run("user", std::string("hello \xFF\xFE"));
        CHECK(first.ok());
        CHECK(first.text == "ok");

        const AgentResult second = agent.run("user", "follow-up");
        CHECK(second.ok());
        CHECK(second.text == "ok");
    }

    TEST_CASE("before_tool rewrite to non-object is rejected without executing tool")
    {
        class RefMutateHook : public AgentHook
        {
        public:
            ToolDecision before_tool(const std::string &, const ToolCall &,
                                     nlohmann::json &arguments) override
            {
                arguments = nlohmann::json::array({1, 2});
                return ToolDecision::proceed();
            }
        };

        class DecisionMutateHook : public AgentHook
        {
        public:
            ToolDecision before_tool(const std::string &, const ToolCall &,
                                     nlohmann::json &) override
            {
                return ToolDecision::modify(nlohmann::json(42));
            }
        };

        for (const bool use_decision : {false, true})
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            std::atomic<int> executions{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200, openai_tool_stream("echo", "{}", "c1")));
                                       return;
                                   }
                                   connection.write(http_response(200, openai_text_stream("fixed")));
                               });
            server.start();

            auto tool = makeTool("echo", "Echo", make_schema({}),
                                 [&](const nlohmann::json &args)
                                 {
                                     executions.fetch_add(1);
                                     return args;
                                 });
            auto agent = make_openai_agent(server.base_url(), {tool});
            if (use_decision)
                agent.addHook(std::make_shared<DecisionMutateHook>());
            else
                agent.addHook(std::make_shared<RefMutateHook>());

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

    TEST_CASE("re-entrant agent.run inside hook fails cleanly without corrupting outer run")
    {
        class NestedRunHook : public AgentHook
        {
        public:
            explicit NestedRunHook(Agent *agent_ptr) : agent(agent_ptr) {}

            ToolDecision before_tool(const std::string &user_id, const ToolCall &,
                                     nlohmann::json &) override
            {
                if (!triggered)
                {
                    triggered = true;
                    nested = agent->run(user_id, "nested");
                }
                return ToolDecision::proceed();
            }

            Agent *agent;
            bool triggered = false;
            AgentResult nested;
        };

        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       200, openai_tool_stream("echo", R"({"text":"x"})", "c1")));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("outer ok")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {echo_tool()});
        auto hook = std::make_shared<NestedRunHook>(&agent);
        agent.addHook(hook);

        const AgentResult outer = agent.run("user", "outer");
        CHECK(outer.ok());
        CHECK(outer.text == "outer ok");
        CHECK_FALSE(hook->nested.ok());
        REQUIRE(hook->nested.error.has_value());
        CHECK(hook->nested.error->code == ErrorCode::InvalidConfig);
    }

    TEST_CASE("follow_redirects clears redirect body and postStream allows empty callback")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               if (request.target == "/v1/chat/completions")
                               {
                                   connection.write(http_response(
                                       307, "<html>307</html>", "text/html",
                                       {{"Location", server.base_url() + "/final"}}));
                                   return;
                               }
                               if (request.target == "/final")
                               {
                                   connection.write(http_response(
                                       401, R"({"error":{"message":"real auth failure"}})",
                                       "application/json"));
                                   return;
                               }
                               connection.write(http_response(200, "line-1\n", "text/plain"));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.http.follow_redirects = true;
        auto agent = make_openai_agent(server.base_url(), {}, options);

        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::AuthError);
        CHECK(result.error->detail == "real auth failure");

        HttpClient client(options.http);
        CHECK(client.postStream(server.base_url() + "/stream", nlohmann::json{{"a", 1}}, {}, nullptr));
    }

    TEST_CASE("read_timeout above INT_MAX fails and large retry backoff cancels without overflow")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(503, R"({"error":{"message":"busy"}})"));
                           });
        server.start();

        {
            auto agent = make_openai_agent(server.base_url());
            RunOptions bad_timeout;
            bad_timeout.read_timeout = std::chrono::milliseconds(
                static_cast<long long>(std::numeric_limits<int>::max()) + 1);
            std::vector<StreamChunk> chunks;
            const AgentResult res = agent.runStream(
                "user", "hi", [&](const StreamChunk &chunk) { chunks.push_back(chunk); }, bad_timeout);
            CHECK_FALSE(res.ok());
            REQUIRE(res.error.has_value());
            CHECK(res.error->code == ErrorCode::InvalidConfig);
            CHECK(has_error_before_done(chunks));
            CHECK(agent.getHistory("user").empty());
            CHECK(server.request_count() == 0);
        }

        {
            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.retry.max_retries = 1;
            options.retry.initial_backoff = std::chrono::milliseconds(std::numeric_limits<int>::max());
            options.retry.max_backoff = std::chrono::milliseconds(std::numeric_limits<int>::max());
            auto agent = make_openai_agent(server.base_url(), {}, options);

            auto cancel_flag = std::make_shared<std::atomic<bool>>(false);
            std::thread canceller([&]()
                                  {
                                      std::this_thread::sleep_for(std::chrono::milliseconds(30));
                                      cancel_flag->store(true);
                                  });
            RunOptions run;
            run.cancel_flag = cancel_flag;
            const auto started = std::chrono::steady_clock::now();
            const AgentResult res = agent.run("user", "hi", run);
            const auto elapsed = std::chrono::steady_clock::now() - started;
            canceller.join();

            CHECK_FALSE(res.ok());
            CHECK(res.stop_reason == StopReason::Cancelled);
            REQUIRE(res.error.has_value());
            CHECK(res.error->code == ErrorCode::Cancelled);
            CHECK(server.request_count() == 1);
            CHECK(elapsed < std::chrono::seconds(2));
        }
    }

    TEST_CASE("negative and overflowing wire token counts cannot bypass max_total_tokens")
    {
        auto make_usage_stream = [](const nlohmann::json &usage_obj) -> std::string
        {
            const nlohmann::json tool_call = {
                {"index", 0},
                {"id", "c_u"},
                {"type", "function"},
                {"function", {{"name", "echo"}, {"arguments", "{}"}}}};
            const nlohmann::json first_chunk = {
                {"id", "chatcmpl-u"},
                {"object", "chat.completion.chunk"},
                {"choices",
                 {{{"index", 0},
                   {"delta", {{"role", "assistant"}, {"tool_calls", nlohmann::json::array({tool_call})}}},
                   {"finish_reason", nullptr}}}}};
            const nlohmann::json second_chunk = {
                {"id", "chatcmpl-u"},
                {"object", "chat.completion.chunk"},
                {"choices", {{{"index", 0}, {"delta", nlohmann::json::object()}, {"finish_reason", "tool_calls"}}}},
                {"usage", usage_obj}};
            return sse(first_chunk) + sse(second_chunk) + sse_done();
        };

        for (const nlohmann::json &bad_usage : {
                 nlohmann::json{{"prompt_tokens", 100}, {"completion_tokens", 100}, {"total_tokens", -500}},
                 nlohmann::json{{"prompt_tokens", 1500000000}, {"completion_tokens", 1500000000}}})
        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(200, make_usage_stream(bad_usage)));
                               });
            server.start();

            std::atomic<int> executions{0};
            auto tool = makeTool("echo", "Echo", make_schema({}),
                                 [&](const nlohmann::json &args)
                                 {
                                     executions.fetch_add(1);
                                     return args;
                                 });
            AgentOptions options = fast_options(server.base_url() + "/v1");
            options.usage_limits.max_total_tokens = 50;
            auto agent = make_openai_agent(server.base_url(), {tool}, options);

            const AgentResult result = agent.run("user", "go");
            CHECK_FALSE(result.ok());
            CHECK(result.stop_reason == StopReason::UsageLimitReached);
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::UsageLimitReached);
            REQUIRE(result.usage.has_value());
            CHECK(result.usage->total_tokens >= 50);
            CHECK(executions.load() == 0);
        }
    }

    TEST_CASE("before_model credential header injection is redacted from error details")
    {
        class HeaderSecretHook : public AgentHook
        {
        public:
            void before_model(const std::string &, nlohmann::json &,
                              std::map<std::string, std::string> &headers) override
            {
                headers["x-api-key"] = "hook_rotated_secret_999";
            }
        };

        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   500, "rejected credential hook_rotated_secret_999", "text/plain"));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        agent.addHook(std::make_shared<HeaderSecretHook>());
        const AgentResult result = agent.run("user", "hi");
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->detail.find("hook_rotated_secret_999") == std::string::npos);
    }

    TEST_CASE("before_tool chain stops on non-object rewrite and normalizes blocked arguments")
    {
        class ArrayRewriteHook : public AgentHook
        {
        public:
            ToolDecision before_tool(const std::string &, const ToolCall &,
                                     nlohmann::json &) override
            {
                return ToolDecision::modify(nlohmann::json::array({1, 2}));
            }
        };

        class ObjectReaderHook : public AgentHook
        {
        public:
            int calls = 0;
            ToolDecision before_tool(const std::string &, const ToolCall &,
                                     nlohmann::json &arguments) override
            {
                ++calls;
                const std::string path = arguments.value("path", std::string{});
                (void)path;
                return ToolDecision::proceed();
            }
        };

        class RefMutateAndBlockHook : public AgentHook
        {
        public:
            ToolDecision before_tool(const std::string &, const ToolCall &,
                                     nlohmann::json &arguments) override
            {
                arguments = 42;
                return ToolDecision::block("blocked non-object");
            }
        };

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            std::atomic<int> executions{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200, openai_tool_stream("echo", R"({"path":"/tmp"})", "c1")));
                                       return;
                                   }
                                   connection.write(http_response(200, openai_text_stream("recovered")));
                               });
            server.start();

            auto tool = makeTool("echo", "Echo", make_schema({}),
                                 [&](const nlohmann::json &args)
                                 {
                                     executions.fetch_add(1);
                                     return args;
                                 });
            auto reader = std::make_shared<ObjectReaderHook>();
            auto agent = make_openai_agent(server.base_url(), {tool});
            agent.addHook(std::make_shared<ArrayRewriteHook>());
            agent.addHook(reader);

            std::vector<StreamChunk> chunks;
            const AgentResult result = agent.runStream(
                "user", "go", [&](const StreamChunk &chunk) { chunks.push_back(chunk); });
            CHECK(result.ok());
            CHECK(result.text == "recovered");
            CHECK(executions.load() == 0);
            CHECK(reader->calls == 0);
            REQUIRE(result.tool_calls.size() == 1);
            CHECK_FALSE(result.tool_calls[0].success);

            bool saw_invalid_args = false;
            for (const auto &chunk : chunks)
            {
                if (chunk.type == StreamChunk::ERROR &&
                    chunk.data.value("code", std::string{}) == "invalid_tool_arguments")
                {
                    saw_invalid_args = true;
                }
            }
            CHECK(saw_invalid_args);
        }

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       connection.write(http_response(
                                           200, openai_tool_stream("echo", "{}", "c1")));
                                       return;
                                   }
                                   connection.write(http_response(200, openai_text_stream("ok")));
                               });
            server.start();

            auto agent = make_openai_agent(server.base_url(), {echo_tool()});
            agent.addHook(std::make_shared<RefMutateAndBlockHook>());

            const AgentResult result = agent.run("user", "go");
            CHECK(result.ok());
            REQUIRE(result.tool_calls.size() == 1);
            CHECK_FALSE(result.tool_calls[0].success);
            CHECK(result.tool_calls[0].arguments.is_object());
        }
    }

    TEST_CASE("unknown tool result error redacts secrets and bounds length")
    {
        const std::string bad_tool_name =
            std::string("secret_unknown_key_") + std::string(5000, 'z');

        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       200, openai_tool_stream(bad_tool_name, "{}", "c_unk")));
                                   return;
                               }
                               connection.write(http_response(200, openai_text_stream("done")));
                           });
        server.start();

        auto agent = make_openai_agent(server.base_url(), {}, {}, "secret_unknown_key_");
        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        REQUIRE(result.tool_calls.size() == 1);
        CHECK_FALSE(result.tool_calls[0].success);
        const std::string err = result.tool_calls[0].result["error"].get<std::string>();
        CHECK(err.find("secret_unknown_key_") == std::string::npos);
        CHECK(err.size() <= 4100);
    }

    TEST_CASE("legacy processMessage includes retryable flag on error items")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(503, R"({"error":{"message":"unavailable"}})"));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/v1");
        options.retry.max_retries = 0;
        auto agent = make_openai_agent(server.base_url(), {}, options);

        const nlohmann::json events = agent.processMessage("user", "hi");
        bool saw_retryable_error = false;
        for (const auto &item : events)
        {
            if (item.value("type", std::string{}) == "error")
            {
                CHECK(item.contains("retryable"));
                CHECK(item["retryable"] == true);
                saw_retryable_error = true;
            }
        }
        CHECK(saw_retryable_error);
    }
}
