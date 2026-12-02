#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"

struct DemoWeather
{
    std::string city;
    int temperature_c = 0;
    std::string condition;
    std::optional<std::string> advisory;
};

AGENT_SDK_STRUCT(
    DemoWeather,
    AGENT_SDK_FIELD_DESC(city, "City name"),
    AGENT_SDK_FIELD_DESC(temperature_c, "Air temperature in Celsius"),
    AGENT_SDK_FIELD_ENUM(condition, "Sky condition", "sunny", "cloudy", "rainy"),
    AGENT_SDK_FIELD(advisory))

namespace
{

class DemoTransport : public agent_sdk::HttpTransport
{
public:
    agent_sdk::HttpResponse send(const agent_sdk::HttpRequest &,
                                 const agent_sdk::HttpOptions &) override
    {
        agent_sdk::HttpResponse r;
        r.transport_ok = true;
        r.status = 200;
        return r;
    }

    bool stream(const agent_sdk::HttpRequest &,
                const agent_sdk::HttpOptions &,
                const std::function<bool(const char *, std::size_t)> &,
                agent_sdk::HttpResponse &r) override
    {
        r.transport_ok = true;
        r.status = 200;
        return true;
    }
};

class DemoStructuredAdapter : public agent_sdk::ProviderAdapter
{
public:
    agent_sdk::LlmProvider kind() const override { return agent_sdk::LlmProvider::CUSTOM; }

    agent_sdk::ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                             const nlohmann::json &,
                                             const agent_sdk::AgentOptions &,
                                             const agent_sdk::RunOptions &) const override
    {
        agent_sdk::ProviderRequest req;
        req.url = "in-process://structured-demo";
        req.body = {{"messages", messages}};
        return req;
    }

    std::unique_ptr<agent_sdk::StreamDecoder> create_decoder(
        const agent_sdk::StreamCallbacks &callbacks) const override
    {
        class Decoder : public agent_sdk::StreamDecoder
        {
        public:
            explicit Decoder(agent_sdk::StreamCallbacks cb) : cb_(std::move(cb)) {}
            void feed(const char *, std::size_t) override {}
            agent_sdk::ProviderTurn finish() override
            {
                agent_sdk::ProviderTurn t;
                t.text = R"({"city":"Cairo","temperature_c":29,"condition":"sunny","advisory":null})";
                t.finish_reason = "stop";
                if (cb_.on_text)
                    cb_.on_text(t.text);
                return t;
            }

        private:
            agent_sdk::StreamCallbacks cb_;
        };
        return std::make_unique<Decoder>(callbacks);
    }
};

} // namespace

int main()
{
    agent_sdk::Agent agent = agent_sdk::Agent::Builder()
                                 .adapter(std::make_unique<DemoStructuredAdapter>())
                                 .transport(std::make_unique<DemoTransport>())
                                 .build();

    const auto res = agent.runStructured<DemoWeather>("user-1", "Weather in Cairo?");
    if (!res.ok())
        return 1;

    std::cout << "Structured city=" << res.value->city
              << " temp=" << res.value->temperature_c
              << " condition=" << res.value->condition << '\n';
    return 0;
}
