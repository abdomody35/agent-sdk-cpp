// HTTPS contract: certificate verification must be configurable and correct.
//
// The suite runs a real TLS server with a self-signed certificate for
// 127.0.0.1. Verification is therefore expected to succeed only when the
// caller either disables verification explicitly or pins the test CA.
#include "doctest.h"

#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

namespace
{

class TlsScenarioServer
{
public:
    TlsScenarioServer()
        : server_(cert_path().c_str(), key_path().c_str())
    {
        if (!server_.is_valid())
            throw std::runtime_error("failed to load TLS test certificate");

        server_.Post("/v1/chat/completions",
                     [](const httplib::Request &, httplib::Response &response)
                     {
                         response.status = 200;
                         response.set_content(openai_text_stream("secure"), "text/event-stream");
                     });

        port_ = server_.bind_to_any_port("127.0.0.1");
        if (port_ <= 0)
            throw std::runtime_error("failed to bind TLS test server");

        thread_ = std::thread([this]() { server_.listen_after_bind(); });
        server_.wait_until_ready();
    }

    ~TlsScenarioServer()
    {
        server_.stop();
        if (thread_.joinable())
            thread_.join();
    }

    std::string base_url() const
    {
        return "https://127.0.0.1:" + std::to_string(port_);
    }

    static std::string cert_path()
    {
        return std::string(AGENT_SDK_TEST_CERT_DIR) + "/cert.pem";
    }

    static std::string key_path()
    {
        return std::string(AGENT_SDK_TEST_CERT_DIR) + "/key.pem";
    }

private:
    httplib::SSLServer server_;
    int port_ = 0;
    std::thread thread_;
};

Agent make_https_agent(const std::string &base_url, bool verify_ssl,
                       const std::string &ca_path = {})
{
    AgentOptions options;
    options.base_url = base_url + "/v1";
    options.http.verify_ssl = verify_ssl;
    options.http.ca_cert_path = ca_path;
    options.http.connect_timeout = std::chrono::milliseconds(2000);
    options.http.read_timeout = std::chrono::milliseconds(3000);

    return Agent(LlmProvider::OPENAI_COMPATIBLE,
                 "test-model",
                 "system",
                 {},
                 options,
                 "test-key");
}

} // namespace

TEST_SUITE("https contract")
{
    TEST_CASE("self-signed certificates fail verification by default")
    {
        TlsScenarioServer server;
        auto agent = make_https_agent(server.base_url(), /*verify_ssl=*/true);
        const AgentResult result = agent.run("user", "hi");

        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->code == ErrorCode::NetworkError);
    }

    TEST_CASE("disabling verification allows a self-signed server")
    {
        TlsScenarioServer server;
        auto agent = make_https_agent(server.base_url(), /*verify_ssl=*/false);
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "secure");
    }

    TEST_CASE("pinning the test CA makes verification succeed")
    {
        TlsScenarioServer server;
        auto agent = make_https_agent(server.base_url(), /*verify_ssl=*/true,
                                      TlsScenarioServer::cert_path());
        const AgentResult result = agent.run("user", "hi");

        CHECK(result.ok());
        CHECK(result.text == "secure");
    }
}
