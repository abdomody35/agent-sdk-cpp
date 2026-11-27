// Verifies modular headers compile and run HTTP without CPPHTTPLIB_OPENSSL_SUPPORT.
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"
#include "scenario_server.hpp"

#include <chrono>
#include <string>

#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
#error "http_only_test must be compiled without CPPHTTPLIB_OPENSSL_SUPPORT"
#endif

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("http-only build")
{
    TEST_CASE("http requests succeed without OpenSSL")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string body =
                                   "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"plain\"},"
                                   "\"finish_reason\":null}]}\n\n"
                                   "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
                                   "data: [DONE]\n\n";
                               connection.write(http_response(200, body));
                           });
        server.start();

        AgentOptions options;
        options.base_url = server.base_url() + "/v1";
        options.http.read_timeout = std::chrono::milliseconds(2000);
        Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {}, options, "key");

        const AgentResult result = agent.run("u", "hi");
        CHECK(result.ok());
        CHECK(result.text == "plain");
    }

    TEST_CASE("https URLs fail cleanly when OpenSSL support is disabled")
    {
        AgentOptions options;
        options.base_url = "https://127.0.0.1:1/v1";
        Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {}, options, "key");

        const AgentResult result = agent.run("u", "hi");
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::NetworkError);
        CHECK(result.error->detail.find("CPPHTTPLIB_OPENSSL_SUPPORT") != std::string::npos);
    }

    TEST_CASE("wss URLs fail cleanly when OpenSSL support is disabled")
    {
        realtime::HttplibWebSocketTransport ws_transport;
        realtime::RealtimeOptions rt_opts;
        const realtime::RealtimeResult r =
            ws_transport.connect("wss://127.0.0.1:1/rt", {}, rt_opts);
        CHECK_FALSE(r.ok);
        REQUIRE(r.error.has_value());
        CHECK(r.error->code == ErrorCode::InvalidConfig);
        CHECK(r.error->message.find("CPPHTTPLIB_OPENSSL_SUPPORT") != std::string::npos);
    }
}
