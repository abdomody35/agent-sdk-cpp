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

namespace
{

class MutatingHeaderHook : public AgentHook
{
public:
    void before_model(const std::string &,
                      nlohmann::json &body,
                      std::map<std::string, std::string> &) override
    {
        body["mutated_by_hook"] = true;
    }
};

} // namespace

TEST_SUITE("bedrock contract")
{
    TEST_CASE("encodes model id, supports bearer auth, and decodes fragmented binary frames")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string payload =
                                   bedrock_text_stream("bedrock hello", "end_turn", 14, 6);
                               std::vector<std::string> chunks;
                               chunks.push_back(
                                   "HTTP/1.1 200 OK\r\n"
                                   "Content-Type: application/vnd.amazon.eventstream\r\n"
                                   "Content-Length: " +
                                   std::to_string(payload.size()) +
                                   "\r\nConnection: close\r\n\r\n");
                               for (std::size_t i = 0; i < payload.size(); ++i)
                                   chunks.push_back(payload.substr(i, 1));
                               connection.write_chunks(chunks);
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.model.temperature = 0.2;
        options.model.max_tokens = 256;

        auto agent = make_bedrock_agent(server.base_url(), {echo_tool()}, options);
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "bedrock hello");
        CHECK(result.finish_reason == "end_turn");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->prompt_tokens == 14);
        CHECK(result.usage->completion_tokens == 6);
        CHECK(result.usage->total_tokens == 20);

        const auto request = server.request(0);
        CHECK(request.target ==
              "/model/anthropic.claude-3-5-sonnet-20241022-v2%3A0/converse-stream");
        CHECK(request.header("authorization") == "Bearer test-bedrock-key");
        CHECK(request.header("accept") == "application/vnd.amazon.eventstream");

        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["system"][0]["text"] == "You are a deterministic test agent.");
        CHECK(body["inferenceConfig"]["temperature"] == doctest::Approx(0.2));
        CHECK(body["inferenceConfig"]["maxTokens"] == 256);
        CHECK(body["toolConfig"]["tools"][0]["toolSpec"]["name"] == "echo");
    }

    TEST_CASE("sigv4 signs final body after before_model hooks and redacts AWS secrets")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               const std::string body_hash = detail::sha256_hex(request.body);
                               CHECK(request.header("x-amz-content-sha256") == body_hash);
                               CHECK_FALSE(request.header("x-amz-date").empty());
                               CHECK(request.header("x-amz-security-token") == "sess-secret-token-999");

                               const std::string auth = request.header("authorization");
                               CHECK(auth.rfind("AWS4-HMAC-SHA256 ", 0) == 0);
                               CHECK(auth.find("Credential=AKIAIOSFODNN7EXAMPLE/") != std::string::npos);
                               CHECK(auth.find("/us-west-2/bedrock/aws4_request") != std::string::npos);

                               connection.write(http_response(
                                   403,
                                   R"({"message":"denied for secret aws-secret-key-xyz and sess-secret-token-999"})",
                                   "application/json"));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.cloud.aws_region = "us-west-2";
        options.cloud.aws_access_key_id = "AKIAIOSFODNN7EXAMPLE";
        options.cloud.aws_secret_access_key = "aws-secret-key-xyz";
        options.cloud.aws_session_token = "sess-secret-token-999";

        auto agent = make_bedrock_agent(server.base_url(), {}, options, "");
        agent.addHook(std::make_shared<MutatingHeaderHook>());
        const AgentResult result = agent.run("user", "test sigv4");

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::AuthError);
        CHECK(result.error->detail.find("aws-secret-key-xyz") == std::string::npos);
        CHECK(result.error->detail.find("sess-secret-token-999") == std::string::npos);

        const auto sent_body = nlohmann::json::parse(server.request(0).body);
        CHECK(sent_body["mutated_by_hook"] == true);
    }

    TEST_CASE("tool calls, reasoning replay, and terminal tool work over EventStream")
    {
        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       std::string payload;
                                       payload += bedrock_event_frame(
                                           "contentBlockDelta",
                                           {{"contentBlockIndex", 0},
                                            {"delta", {{"reasoningContent", {{"text", "step 1"}}}}}});
                                       payload += bedrock_event_frame(
                                           "contentBlockDelta",
                                           {{"contentBlockIndex", 0},
                                            {"delta", {{"reasoningContent", {{"signature", "sig_b1"}}}}}});
                                       payload += bedrock_event_frame(
                                           "contentBlockStop",
                                           {{"contentBlockIndex", 0}});
                                       payload += bedrock_event_frame(
                                           "contentBlockStart",
                                           {{"contentBlockIndex", 1},
                                            {"start",
                                             {{"toolUse",
                                               {{"toolUseId", "tu_1"}, {"name", "echo"}}}}}});
                                       payload += bedrock_event_frame(
                                           "contentBlockDelta",
                                           {{"contentBlockIndex", 1},
                                            {"delta", {{"toolUse", {{"input", R"({"text":"ok"})"}}}}}});
                                       payload += bedrock_event_frame(
                                           "contentBlockStop",
                                           {{"contentBlockIndex", 1}});
                                       payload += bedrock_event_frame(
                                           "messageStop",
                                           {{"stopReason", "tool_use"}});
                                       connection.write(http_response(
                                           200, payload, "application/vnd.amazon.eventstream"));
                                       return;
                                   }

                                   const auto body = nlohmann::json::parse(request.body);
                                   REQUIRE(body["messages"].size() == 3);
                                   const auto &assistant_content = body["messages"][1]["content"];
                                   REQUIRE(assistant_content.size() == 2);
                                   CHECK(assistant_content[0]["reasoningContent"]["reasoningText"]["signature"] ==
                                         "sig_b1");
                                   CHECK(assistant_content[1]["toolUse"]["toolUseId"] == "tu_1");
                                   const auto &user_result = body["messages"][2]["content"][0]["toolResult"];
                                   CHECK(user_result["toolUseId"] == "tu_1");
                                   CHECK(user_result["content"][0]["json"]["echo"] == "ok");

                                   connection.write(http_response(
                                       200, bedrock_text_stream("done"),
                                       "application/vnd.amazon.eventstream"));
                               });
            server.start();

            auto agent = make_bedrock_agent(server.base_url(), {echo_tool()});
            const AgentResult result = agent.run("user", "go");
            CHECK(result.ok());
            CHECK(result.thinking == "step 1");
            CHECK(result.text == "done");
            CHECK(calls.load() == 2);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200,
                                       bedrock_tool_stream(
                                           "write_file", R"({"path":"a.txt","content":"x"})"),
                                       "application/vnd.amazon.eventstream"));
                               });
            server.start();

            auto agent = make_bedrock_agent(server.base_url(), {terminal_write_tool()});
            const AgentResult result = agent.run("user", "write");
            CHECK(result.ok());
            CHECK(result.stop_reason == StopReason::TerminalTool);
            CHECK(server.request_count() == 1);
        }
    }

    TEST_CASE("exception frames, corrupted CRCs, and truncated streams fail cleanly")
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
                                           bedrock_exception_frame(
                                               "throttlingException",
                                               {{"message", "Too many requests"}}),
                                           "application/vnd.amazon.eventstream"));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, bedrock_text_stream("recovered"),
                                       "application/vnd.amazon.eventstream"));
                               });
            server.start();

            AgentOptions options = fast_options(server.base_url());
            options.retry.max_retries = 1;
            auto agent = make_bedrock_agent(server.base_url(), {}, options);
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(result.text == "recovered");
            CHECK(calls.load() == 2);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200,
                                       bedrock_exception_frame(
                                           "accessDeniedException",
                                           {{"message", "No access"}}),
                                       "application/vnd.amazon.eventstream"));
                               });
            server.start();

            auto agent = make_bedrock_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK_FALSE(result.ok());
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::AuthError);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   std::string frame = bedrock_text_stream("bad");
                                   frame[frame.size() - 1] ^= static_cast<char>(0xFF);
                                   connection.write(http_response(
                                       200, frame, "application/vnd.amazon.eventstream"));
                               });
            server.start();

            auto agent = make_bedrock_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK_FALSE(result.ok());
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::InvalidResponse);
        }

        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   const std::string frame = bedrock_event_frame(
                                       "contentBlockDelta",
                                       {{"contentBlockIndex", 0}, {"delta", {{"text", "partial"}}}});
                                   connection.write(http_response(
                                       200, frame, "application/vnd.amazon.eventstream"));
                               });
            server.start();

            auto agent = make_bedrock_agent(server.base_url());
            const AgentResult result = agent.run("user", "hi");
            CHECK_FALSE(result.ok());
            REQUIRE(result.error.has_value());
            CHECK(result.error->code == ErrorCode::InvalidResponse);
        }
    }

    TEST_CASE("SigV4 requests do not grow SecretRegistry, :error-code frames retry, and Claude thinking clamps")
    {
        {
            ScenarioServer server;
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   connection.write(http_response(
                                       200, bedrock_text_stream("ok"),
                                       "application/vnd.amazon.eventstream"));
                               });
            server.start();

            AgentOptions options = fast_options(server.base_url());
            options.cloud.aws_region = "us-east-1";
            options.cloud.aws_access_key_id = "AKIAIOSFODNN7EXAMPLE";
            options.cloud.aws_secret_access_key = "bounded-aws-secret-key";

            auto agent = make_bedrock_agent(server.base_url(), {}, options, "");
            const std::size_t before = detail::registered_secret_count();
            CHECK(agent.run("user", "one").ok());
            CHECK(agent.run("user", "two").ok());
            CHECK(agent.run("user", "three").ok());
            CHECK(detail::registered_secret_count() == before);
        }

        {
            ScenarioServer server;
            std::atomic<int> calls{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                               {
                                   if (calls.fetch_add(1) == 0)
                                   {
                                       const std::string frame = encode_aws_event_stream_frame(
                                           {{":message-type", "error"},
                                            {":error-code", "throttlingException"},
                                            {":error-message", "Slow down via header"}},
                                           "");
                                       connection.write(http_response(
                                           200, frame, "application/vnd.amazon.eventstream"));
                                       return;
                                   }
                                   connection.write(http_response(
                                       200, bedrock_text_stream("ok"),
                                       "application/vnd.amazon.eventstream"));
                               });
            server.start();

            AgentOptions options = fast_options(server.base_url());
            options.retry.max_retries = 1;
            auto agent = make_bedrock_agent(server.base_url(), {}, options);
            const AgentResult result = agent.run("user", "hi");
            CHECK(result.ok());
            CHECK(calls.load() == 2);
        }

        {
            AgentOptions options;
            options.cloud.aws_access_key_id = "AKIA";
            options.cloud.aws_secret_access_key = "secret-val";
            options.model.enable_thinking = true;
            options.extra_body["inferenceConfig"] = {{"maxTokens", 1500}};

            detail::BedrockAdapter adapter(
                "anthropic.claude-3-7-sonnet-20250219-v1:0",
                "",
                "https://bedrock-runtime.eu-west-1.amazonaws.com",
                "");
            const ProviderRequest req = adapter.build_request(
                {{{"role", "user"}, {"content", "hi"}}},
                nlohmann::json::array(),
                options,
                RunOptions{});
            CHECK(req.body["inferenceConfig"]["maxTokens"] == 1500);
            CHECK(req.body["additionalModelRequestFields"]["thinking"]["budget_tokens"].get<int>() < 1500);

            HttpRequest http_req;
            http_req.url = req.url;
            http_req.headers = req.headers;
            http_req.body = req.body.dump();
            adapter.finalize_http_request(http_req, options, RunOptions{});
            CHECK(http_req.headers["Authorization"].find("/eu-west-1/bedrock/aws4_request") !=
                  std::string::npos);
        }
    }
}
