#include "doctest.h"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

#include <atomic>
#include <chrono>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"
#include "agent_sdk/detail/redaction.hpp"

using namespace agent_sdk;
using namespace agent_sdk::mcp;
using namespace agent_sdk_test;

namespace
{

std::shared_ptr<McpServer> make_demo_mcp_server()
{
    auto server = std::make_shared<McpServer>(McpImplementation{"demo-mcp", "1.0.0"});

    server->add_tool(makeTool(
        "add", "Add two integers",
        make_schema({{"a", {{"type", "integer"}}}, {"b", {{"type", "integer"}}}}, {"a", "b"}),
        [](const nlohmann::json &args)
        {
            return nlohmann::json{{"sum", args.at("a").get<int>() + args.at("b").get<int>()}};
        }));

    server->add_tool(makeTool(
        "snap", "Return an image snapshot",
        make_schema({{"label", {{"type", "string"}}}}, {"label"}),
        [](const nlohmann::json &args)
        {
            return make_multimodal_tool_result({
                ContentPart::make_text("Snapshot " + args.value("label", std::string{})),
                ContentPart::image_bytes("PNGDATA", "image/png")});
        }));

    server->add_tool(makeTool(
        "fail_tool", "Always throws",
        make_schema({}),
        [](const nlohmann::json &) -> nlohmann::json
        {
            throw std::runtime_error("boom with sk-secret-token-12345");
        }));

    server->add_resource(
        McpResource{"mem://notes/readme", "readme", "Notes file", "text/plain"},
        [](const std::string &uri)
        {
            return std::vector<McpResourceContents>{
                McpResourceContents{uri, "text/plain", "hello resource", ""}};
        });

    server->add_resource_template(
        McpResourceTemplate{"mem://items/{id}", "item", "Dynamic item", "application/json"},
        [](const std::string &uri)
        {
            if (uri.rfind("mem://items/", 0) == 0)
            {
                return std::vector<McpResourceContents>{
                    McpResourceContents{uri, "application/json", "{\"item\":true}", ""}};
            }
            return std::vector<McpResourceContents>{};
        });

    server->add_prompt(
        McpPrompt{"summarize", "Summarize topic",
                  {McpPromptArgument{"topic", "Topic", true}}},
        [](const std::map<std::string, std::string> &args)
        {
            const auto it = args.find("topic");
            const std::string topic = it == args.end() ? "general" : it->second;
            McpPromptResult res;
            res.description = "Summary prompt";
            res.messages.push_back(
                McpPromptMessage{"user", McpContentBlock::make_text("Summarize: " + topic)});
            return res;
        });

    return server;
}

} // namespace

TEST_SUITE("mcp protocol and transports")
{
    TEST_CASE("InProcessMcpTransport covers lifecycle, validation, error redaction, and exceptions")
    {
        auto server = make_demo_mcp_server();

        // JSON-RPC validation on McpServer::handle_message
        const auto null_id = server->handle_message(
            {{"jsonrpc", "2.0"}, {"id", nullptr}, {"method", "ping"}});
        REQUIRE(null_id.has_value());
        CHECK((*null_id)["error"]["code"] == kRpcInvalidRequest);

        const auto bad_params = server->handle_message(
            {{"jsonrpc", "2.0"}, {"id", 5}, {"method", "tools/call"}, {"params", "nope"}});
        REQUIRE(bad_params.has_value());
        CHECK((*bad_params)["error"]["code"] == kRpcInvalidParams);

        const auto missing_prompt_arg = server->handle_message(
            {{"jsonrpc", "2.0"}, {"id", 6}, {"method", "prompts/get"}, {"params", {{"name", "summarize"}}}});
        REQUIRE(missing_prompt_arg.has_value());
        CHECK((*missing_prompt_arg)["error"]["code"] == kRpcInvalidParams);

        // Bounded serve_stdio rejects oversized line
        std::istringstream oversized_in("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}\n");
        std::ostringstream oversized_out;
        server->serve_stdio(oversized_in, oversized_out, 16);
        const auto stdio_err = nlohmann::json::parse(oversized_out.str());
        CHECK(stdio_err["error"]["code"] == kRpcInvalidRequest);

        std::atomic<int> list_page{0};
        auto client = McpClient::in_process([&](const nlohmann::json &msg)
                                            -> std::optional<nlohmann::json>
        {
            if (msg.is_object() && agent_sdk::detail::json_string_or(msg, "method") == "tools/list")
            {
                const int p = list_page.fetch_add(1);
                if (p == 0)
                {
                    return make_rpc_response(
                        msg["id"],
                        {{"tools", nlohmann::json::array({McpToolInfo{"add", "Add"}.to_json()})},
                         {"nextCursor", "page2"}});
                }
                if (p == 1)
                {
                    return make_rpc_response(
                        msg["id"],
                        {{"tools", nlohmann::json::array({McpToolInfo{"snap", "Snap"}.to_json()})}});
                }
            }
            if (msg.is_object() && agent_sdk::detail::json_string_or(msg, "method") == "secret_fail")
            {
                return make_rpc_error_response(
                    msg["id"], kRpcInternalError, "err",
                    {{"nested", "leak Bearer rpc-data-secret-5555"}});
            }
            return server->handle_message(msg);
        });

        const auto init = client->connect();
        REQUIRE(init.ok);
        CHECK(client->initialize_result().server_info.name == "demo-mcp");
        CHECK(client->ping().ok);

        const auto tools = client->list_tools();
        REQUIRE(tools.ok);
        REQUIRE(tools.value.size() == 2);
        CHECK(tools.value[0].name == "add");
        CHECK(tools.value[1].name == "snap");

        const auto sum = client->call_tool("add", {{"a", 19}, {"b", 23}});
        REQUIRE(sum.ok);
        CHECK_FALSE(sum.value.is_error);
        CHECK(sum.value.structured_content["sum"] == 42);

        const auto fail = client->call_tool("fail_tool", nlohmann::json::object());
        REQUIRE(fail.ok);
        CHECK(fail.value.is_error);
        CHECK(fail.value.text_summary().find("sk-secret") == std::string::npos);
        CHECK(fail.value.text_summary().find("[REDACTED]") != std::string::npos);

        const auto resources = client->list_resources();
        REQUIRE(resources.ok);
        REQUIRE(resources.value.size() == 1);
        const auto read_res = client->read_resource("mem://notes/readme");
        REQUIRE(read_res.ok);
        REQUIRE(read_res.value.size() == 1);
        CHECK(read_res.value[0].text == "hello resource");

        const auto templates = client->list_resource_templates();
        REQUIRE(templates.ok);
        REQUIRE(templates.value.size() == 1);
        const auto read_tpl = client->read_resource("mem://items/7");
        REQUIRE(read_tpl.ok);
        CHECK(read_tpl.value[0].text == "{\"item\":true}");

        const auto prompts = client->list_prompts();
        REQUIRE(prompts.ok);
        const auto prompt = client->get_prompt("summarize", {{"topic", "C++17"}});
        REQUIRE(prompt.ok);
        REQUIRE(prompt.value.messages.size() == 1);
        CHECK(prompt.value.messages[0].content.text == "Summarize: C++17");

        // Exception safety + error data redaction
        auto throwing_client = McpClient::in_process([](const nlohmann::json &msg)
                                                     -> std::optional<nlohmann::json>
        {
            const std::string method = agent_sdk::detail::json_string_or(msg, "method");
            if (method == "initialize")
            {
                return make_rpc_response(
                    msg["id"],
                    {{"protocolVersion", kMcpProtocolVersion},
                     {"capabilities", nlohmann::json::object()},
                     {"serverInfo", {{"name", "throw"}, {"version", "1"}}}});
            }
            if (method == "notifications/initialized")
                return std::nullopt;
            if (method == "tools/call")
                throw std::runtime_error("boom with sk-handler-secret-9999");
            return make_rpc_error_response(
                msg["id"], kRpcInternalError, "err",
                {{"token_echo", "sk-data-secret-7777"}});
        });
        REQUIRE(throwing_client->connect().ok);
        const auto caught = throwing_client->call_tool("anything");
        CHECK_FALSE(caught.ok);
        CHECK(caught.error.message.find("sk-handler-secret") == std::string::npos);
        const auto redacted_data = throwing_client->ping();
        CHECK_FALSE(redacted_data.ok);
        CHECK(redacted_data.error.data["token_echo"].get<std::string>().find("sk-data-secret") ==
              std::string::npos);
    }

    TEST_CASE("pagination loop guard rejects repeating cursors")
    {
        auto client = McpClient::in_process([](const nlohmann::json &msg)
                                            -> std::optional<nlohmann::json>
        {
            const std::string method = agent_sdk::detail::json_string_or(msg, "method");
            if (method == "initialize")
            {
                return make_rpc_response(
                    msg["id"],
                    {{"protocolVersion", kMcpProtocolVersion},
                     {"capabilities", nlohmann::json::object()},
                     {"serverInfo", {{"name", "loop"}, {"version", "1"}}}});
            }
            if (method == "notifications/initialized")
                return std::nullopt;
            if (method == "tools/list")
            {
                return make_rpc_response(
                    msg["id"],
                    {{"tools", nlohmann::json::array({McpToolInfo{"t1", "d"}.to_json()})},
                     {"nextCursor", "stuck"}});
            }
            return make_rpc_error_response(msg["id"], kRpcMethodNotFound, "unknown");
        });

        REQUIRE(client->connect().ok);
        const auto tools = client->list_tools();
        REQUIRE(tools.ok);
        CHECK(tools.value.size() == 2);
    }

    TEST_CASE("StreamableHttpMcpTransport and McpHttpServer protocol conformance and security")
    {
        auto server = make_demo_mcp_server();

        for (bool sse_mode : {false, true})
        {
            McpHttpServerOptions srv_opts;
            srv_opts.path = "/mcp";
            srv_opts.require_session_id = true;
            srv_opts.enable_sse_response = sse_mode;
            McpHttpServer http_server(*server, srv_opts);
            REQUIRE(http_server.start_background());

            StreamableHttpMcpOptions cli_opts;
            cli_opts.endpoint_url = http_server.url();
            cli_opts.headers["Authorization"] = "Bearer mcp-secret-token-xyz";
            cli_opts.headers["X-Mcp-Token"] = "custom-header-secret-321";
            auto transport = std::make_unique<StreamableHttpMcpTransport>(cli_opts);
            auto *raw_transport = transport.get();

            McpClient client(std::move(transport));
            REQUIRE(client.connect().ok);
            CHECK_FALSE(raw_transport->session_id().empty());
            CHECK(agent_sdk::detail::redact_secrets("tok=custom-header-secret-321").find(
                      "custom-header-secret") == std::string::npos);

            HttplibTransport raw_http;

            // Missing session header -> 400
            HttpRequest missing_sid;
            missing_sid.method = "POST";
            missing_sid.url = http_server.url();
            missing_sid.body = make_rpc_request(99, "tools/list").dump();
            CHECK(raw_http.send(missing_sid, HttpOptions{}).status == 400);

            // Unknown/expired session header -> 404
            HttpRequest stale_sid = missing_sid;
            stale_sid.headers["Mcp-Session-Id"] = "nonexistent-session";
            CHECK(raw_http.send(stale_sid, HttpOptions{}).status == 404);

            // GET on Streamable HTTP path without SSE GET enabled -> 405
            HttpRequest get_req;
            get_req.method = "GET";
            get_req.url = http_server.url();
            CHECK(raw_http.send(get_req, HttpOptions{}).status == 405);

            // Non-local Origin rejected with 403 on loopback server
            HttpRequest bad_origin = missing_sid;
            bad_origin.headers["Origin"] = "https://evil.example";
            CHECK(raw_http.send(bad_origin, HttpOptions{}).status == 403);

            // initialize without "id" does not allocate a session
            HttpRequest note_init;
            note_init.method = "POST";
            note_init.url = http_server.url();
            note_init.body = make_rpc_notification("initialize", nlohmann::json::object()).dump();
            const HttpResponse note_resp = raw_http.send(note_init, HttpOptions{});
            CHECK(note_resp.status == 202);
            CHECK(agent_sdk::detail::find_header_ci(note_resp.headers, "mcp-session-id").empty());

            const auto tools = client.list_tools();
            REQUIRE(tools.ok);
            CHECK(tools.value.size() == 3);

            const auto call = client.call_tool("add", {{"a", 5}, {"b", 7}});
            REQUIRE(call.ok);
            CHECK(call.value.structured_content["sum"] == 12);

            client.close();
            CHECK(raw_transport->session_id().empty());
            http_server.stop();
        }

        // Negotiated MCP-Protocol-Version and max_response_bytes enforcement
        ScenarioServer mock_server;
        std::string observed_proto_ver;
        std::atomic<int> mode{0};
        mock_server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const nlohmann::json body = nlohmann::json::parse(req.body, nullptr, false);
            const std::string method = agent_sdk::detail::json_string_or(body, "method");
            if (method == "initialize")
            {
                conn.write(http_response(
                    200,
                    make_rpc_response(
                        body["id"],
                        {{"protocolVersion", "2024-11-05"},
                         {"capabilities", nlohmann::json::object()},
                         {"serverInfo", {{"name", "neg"}, {"version", "1"}}}})
                        .dump(),
                    "application/json"));
                return;
            }
            if (method == "notifications/initialized")
            {
                observed_proto_ver = req.header("mcp-protocol-version");
                conn.write(http_response(202, "", "text/plain"));
                return;
            }
            if (mode.load() == 1)
            {
                conn.write(http_response(
                    200, "{\"big\":\"" + std::string(4096, 'z') + "\"}", "application/json"));
                return;
            }
            if (mode.load() == 2)
            {
                conn.write(http_response(
                    200, "event: message\ndata: {\"pad\":\"" + std::string(4096, 's') + "\"}\n\n",
                    "text/event-stream"));
                return;
            }
            conn.write(http_response(
                200, make_rpc_response(body["id"], nlohmann::json::object()).dump(),
                "application/json"));
        });
        mock_server.start();

        StreamableHttpMcpOptions ver_opts;
        ver_opts.endpoint_url = mock_server.base_url() + "/mcp";
        ver_opts.max_response_bytes = 512;
        auto neg_client = McpClient::streamable_http(ver_opts);
        REQUIRE(neg_client->connect().ok);
        CHECK(observed_proto_ver == "2024-11-05");
        CHECK(neg_client->ping().ok);
        mode.store(1);
        const auto too_big_json = neg_client->ping();
        CHECK_FALSE(too_big_json.ok);
        CHECK(too_big_json.error.message.find("max_response_bytes") != std::string::npos);
        mode.store(2);
        const auto too_big_sse = neg_client->ping();
        CHECK_FALSE(too_big_sse.ok);
        CHECK(too_big_sse.error.message.find("max_response_bytes") != std::string::npos);
        neg_client->close();
    }

    TEST_CASE("LegacySseMcpTransport connects, pins same-origin, closes fast when idle, and receives messages")
    {
        {
            ScenarioServer server;
            std::atomic<bool> hold_sse{true};
            std::string last_note_method;
            server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
            {
                if (req.method == "GET" && req.target == "/sse")
                {
                    conn.write(
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: text/event-stream\r\n"
                        "Connection: close\r\n\r\n"
                        "event: endpoint\n"
                        "data: /messages?session=s1\n\n"
                        "event: message\n"
                        "data: {\"jsonrpc\":\"2.0\",\"method\":\"notifications/tools/list_changed\",\"params\":{}}\n\n"
                        "event: message\n"
                        "data: {\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":\"2024-11-05\",\"capabilities\":{\"tools\":{}},\"serverInfo\":{\"name\":\"legacy\",\"version\":\"1.0\"}}}\n\n"
                        "event: message\n"
                        "data: {\"jsonrpc\":\"2.0\",\"id\":2.0,\"result\":{\"tools\":[{\"name\":\"ping_tool\",\"description\":\"Ping\",\"inputSchema\":{\"type\":\"object\"}}]}}\n\n");
                    while (hold_sse.load())
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                else if (req.method == "POST")
                {
                    const nlohmann::json body = nlohmann::json::parse(req.body, nullptr, false);
                    if (body.is_object() && !body.contains("id"))
                        last_note_method = agent_sdk::detail::json_string_or(body, "method");
                    conn.write(http_response(202, "", "text/plain"));
                }
            });
            server.start();

            LegacySseMcpOptions opts;
            opts.sse_url = server.base_url() + "/sse";
            opts.http.read_timeout = std::chrono::milliseconds(30000);
            auto client = McpClient::legacy_sse(opts);

            std::string seen_notification;
            client->set_notification_handler([&](const std::string &method, const nlohmann::json &)
            {
                seen_notification = method;
            });

            const auto init = client->connect();
            REQUIRE(init.ok);
            CHECK(init.value.server_info.name == "legacy");
            CHECK(last_note_method == "notifications/initialized");

            const auto tools = client->list_tools();
            REQUIRE(tools.ok);
            REQUIRE(tools.value.size() == 1);
            CHECK(tools.value[0].name == "ping_tool");
            CHECK(seen_notification == "notifications/tools/list_changed");

            // close() must cancel the idle SSE socket quickly without waiting for read_timeout (30s)
            const auto t0 = std::chrono::steady_clock::now();
            client->close();
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0);
            hold_sse.store(false);
            CHECK(elapsed.count() < 1500);
        }

        // Cross-origin event: endpoint must be rejected
        {
            ScenarioServer server;
            std::atomic<bool> hold{true};
            server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
            {
                conn.write(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream\r\n\r\n"
                    "event: endpoint\n"
                    "data: http://evil.example/steal\n\n");
                while (hold.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
            });
            server.start();

            LegacySseMcpOptions opts;
            opts.sse_url = server.base_url() + "/sse";
            opts.headers["Authorization"] = "Bearer top-secret";
            opts.connect_timeout = std::chrono::milliseconds(500);
            auto client = McpClient::legacy_sse(opts);
            const auto res = client->connect();
            hold.store(false);
            CHECK_FALSE(res.ok);
            CHECK(res.error.message.find("cross-origin") != std::string::npos);
        }

        // connect() timeout must return promptly even under a 30s HTTP read_timeout
        {
            ScenarioServer server;
            std::atomic<bool> hold{true};
            server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
            {
                conn.write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\n");
                while (hold.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
            });
            server.start();

            LegacySseMcpOptions opts;
            opts.sse_url = server.base_url() + "/sse";
            opts.http.read_timeout = std::chrono::milliseconds(30000);
            opts.connect_timeout = std::chrono::milliseconds(50);
            auto client = McpClient::legacy_sse(opts);
            const auto t0 = std::chrono::steady_clock::now();
            const auto res = client->connect();
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0);
            hold.store(false);
            CHECK_FALSE(res.ok);
            CHECK(elapsed.count() < 1500);
        }
    }

    TEST_CASE("StdioMcpTransport handles noise, env secrets, pipelined chunks, limits, crash, and timeouts")
    {
        StdioMcpOptions stdio_opts;
        stdio_opts.command = AGENT_SDK_MCP_ECHO_SERVER_PATH;
        stdio_opts.args = {"--noisy"};
        stdio_opts.env["MCP_SECRET_TOKEN"] = "super-stdio-secret-98765";

        McpClientOptions cli_opts;
        cli_opts.request_timeout = std::chrono::milliseconds(2000);
        auto client = McpClient::stdio(stdio_opts, cli_opts);

        REQUIRE(client->connect().ok);
        const auto tools = client->list_tools();
        REQUIRE(tools.ok);
        CHECK(tools.value.size() >= 5);

        const auto echo = client->call_tool("echo", {{"text", "hello pipe"}});
        REQUIRE(echo.ok);
        CHECK(echo.value.structured_content["echo"] == "hello pipe");

        const auto env_res = client->call_tool("env_value", {{"name", "MCP_SECRET_TOKEN"}});
        REQUIRE(env_res.ok);
        CHECK(env_res.value.structured_content["value"] == "super-stdio-secret-98765");
        CHECK(agent_sdk::detail::redact_secrets("leaked super-stdio-secret-98765") ==
              "leaked [REDACTED]");

        // Mid-RPC crash must fail cleanly without killing host via SIGPIPE
        const auto crashed = client->call_tool("crash_now");
        CHECK_FALSE(crashed.ok);
        CHECK_FALSE(client->is_connected());
        client->close();

        // Pipelined trailing notifications in same read() chunk must be preserved
        StdioMcpOptions pipe_opts;
        pipe_opts.command = AGENT_SDK_MCP_ECHO_SERVER_PATH;
        pipe_opts.args = {"--emit-pipelined"};
        auto pipe_client = McpClient::stdio(pipe_opts, cli_opts);
        std::atomic<int> pipelined_count{0};
        pipe_client->set_notification_handler(
            [&](const std::string &method, const nlohmann::json &)
            {
                if (method == "notifications/pipelined")
                    pipelined_count.fetch_add(1);
            });
        REQUIRE(pipe_client->connect().ok);
        REQUIRE(pipe_client->call_tool("echo", {{"text", "p1"}}).ok);
        REQUIRE(pipe_client->ping().ok);
        CHECK(pipelined_count.load() >= 1);
        pipe_client->close();

        // Single-read max_line_bytes enforcement (< 8192 bytes)
        StdioMcpOptions small_opts;
        small_opts.command = AGENT_SDK_MCP_ECHO_SERVER_PATH;
        small_opts.max_line_bytes = 64;
        auto small_client = McpClient::stdio(small_opts, cli_opts);
        // initialize response itself is > 64 bytes -> rejected cleanly
        const auto over = small_client->connect();
        CHECK_FALSE(over.ok);
        small_client->close();

        // Short timeout check (tens of milliseconds)
        StdioMcpOptions timeout_stdio;
        timeout_stdio.command = AGENT_SDK_MCP_ECHO_SERVER_PATH;
        timeout_stdio.shutdown_timeout = std::chrono::milliseconds(50);
        McpClientOptions fast_cli;
        fast_cli.request_timeout = std::chrono::milliseconds(30);
        auto fast_client = McpClient::stdio(timeout_stdio, fast_cli);
        REQUIRE(fast_client->connect().ok);
        const auto timed_out = fast_client->call_tool("sleep_ms", {{"ms", 120}});
        CHECK_FALSE(timed_out.ok);
        fast_client->close();
    }

    TEST_CASE("Agent::Builder::mcpClient filters tools and passes multimodal MCP output to model")
    {
        auto mcp_server = make_demo_mcp_server();
        McpHttpServer http_srv(*mcp_server);
        REQUIRE(http_srv.start_background());

        StreamableHttpMcpOptions mcp_opts;
        mcp_opts.endpoint_url = http_srv.url();
        auto mcp_client = McpClient::streamable_http(mcp_opts);

        ScenarioServer llm_server;
        std::atomic<int> turn{0};
        llm_server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = turn.fetch_add(1);
            if (n == 0)
            {
                conn.write(http_response(
                    200,
                    openai_tool_stream("srv_snap", R"({"label":"ui"})", "call_mcp_1")));
            }
            else
            {
                conn.write(http_response(200, openai_text_stream("saw screenshot")));
            }
        });
        llm_server.start();

        McpToolFilter filter;
        filter.allow_list = {"add", "snap"};
        filter.deny_list = {"add"};
        filter.name_prefix = "srv_";

        AgentOptions agent_opts = fast_options(llm_server.base_url() + "/v1");
        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("test-model")
                          .systemPrompt("Use tools.")
                          .options(agent_opts)
                          .mcpClient(mcp_client, filter)
                          .build();

        const AgentResult res = agent.run("u", "Take a snapshot");
        CHECK(res.ok());
        CHECK(res.text == "saw screenshot");
        REQUIRE(res.tool_calls.size() == 1);
        CHECK(res.tool_calls[0].name == "srv_snap");

        const auto req0 = nlohmann::json::parse(llm_server.request(0).body);
        REQUIRE(req0["tools"].size() == 1);
        CHECK(req0["tools"][0]["function"]["name"] == "srv_snap");

        const auto req1 = nlohmann::json::parse(llm_server.request(1).body);
        CHECK(req1["messages"].back()["role"] == "user");
        CHECK(req1["messages"].back()["content"][1]["type"] == "image_url");

        mcp_client->close();
        http_srv.stop();
    }
}
