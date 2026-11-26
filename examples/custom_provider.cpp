/*
 * Custom ProviderAdapter, custom HttpTransport, and built-in provider presets.
 *
 * Demonstrates plugging a custom ProviderAdapter and an in-memory HttpTransport
 * into Agent::Builder without relying on internal `detail/` helpers, alongside
 * configuring built-in native cloud providers (Gemini, Bedrock, Vertex AI, etc.).
 */

#include "agent_sdk/agent_sdk.hpp"

#include <cstddef>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace agent_sdk;

namespace
{

class EchoGatewayDecoder : public StreamDecoder
{
public:
    explicit EchoGatewayDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks))
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        if (data != nullptr && size > 0)
            buffer_.append(data, size);
    }

    ProviderTurn finish() override
    {
        ProviderTurn turn;
        std::size_t pos = 0;
        while (pos < buffer_.size())
        {
            const auto nl = buffer_.find('\n', pos);
            const std::string line =
                nl == std::string::npos ? buffer_.substr(pos) : buffer_.substr(pos, nl - pos);
            if (line.rfind("data: ", 0) == 0)
            {
                const std::string payload = line.substr(6);
                if (payload == "[DONE]")
                    break;
                const nlohmann::json event = nlohmann::json::parse(payload, nullptr, false);
                if (event.is_object())
                {
                    if (event.contains("delta") && event["delta"].is_string())
                    {
                        const std::string text = event["delta"].get<std::string>();
                        turn.text += text;
                        if (callbacks_.on_text)
                            callbacks_.on_text(text);
                    }
                    if (event.contains("finish_reason") && event["finish_reason"].is_string())
                        turn.finish_reason = event["finish_reason"].get<std::string>();
                }
            }
            if (nl == std::string::npos)
                break;
            pos = nl + 1;
        }
        return turn;
    }

private:
    StreamCallbacks callbacks_;
    std::string buffer_;
};

class EchoGatewayAdapter : public ProviderAdapter
{
public:
    explicit EchoGatewayAdapter(std::string endpoint) : endpoint_(std::move(endpoint)) {}

    LlmProvider kind() const override { return LlmProvider::CUSTOM; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &,
                                  const AgentOptions &,
                                  const RunOptions &) const override
    {
        ProviderRequest req;
        req.url = endpoint_;
        req.headers["Content-Type"] = "application/json";
        req.body = {{"messages", messages}};
        return req;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override
    {
        return std::make_unique<EchoGatewayDecoder>(callbacks);
    }

private:
    std::string endpoint_;
};

class LocalMockTransport : public HttpTransport
{
public:
    HttpResponse send(const HttpRequest &, const HttpOptions &) override
    {
        HttpResponse resp;
        resp.transport_ok = true;
        resp.status = 200;
        return resp;
    }

    bool stream(const HttpRequest &,
                const HttpOptions &,
                const std::function<bool(const char *, std::size_t)> &on_data,
                HttpResponse &out) override
    {
        static const char kSse[] =
            "data: {\"delta\":\"Hello from custom adapter!\",\"finish_reason\":\"stop\"}\n"
            "data: [DONE]\n";
        out.transport_ok = true;
        out.status = 200;
        on_data(kSse, sizeof(kSse) - 1);
        return true;
    }
};

} // namespace

int main()
{
    Agent custom_agent =
        Agent::Builder()
            .adapter(std::make_unique<EchoGatewayAdapter>("https://gateway.example.com/chat"))
            .transport(std::make_unique<LocalMockTransport>())
            .systemPrompt("Be concise.")
            .build();

    const AgentResult result = custom_agent.run("user-1", "Say hi");
    if (!result.ok())
    {
        std::cerr << "Error: " << result.error->message << '\n';
        return 1;
    }

    std::cout << "provider=" << to_string(custom_agent.provider())
              << " reply=\"" << result.text << "\"\n";

    // Built-in providers (such as Gemini or OpenAI Responses) work identically:
    AgentOptions gemini_opts;
    gemini_opts.model.enable_thinking = true;
    Agent gemini = Agent::Builder()
                       .provider(LlmProvider::GEMINI)
                       .model("gemini-2.5-flash")
                       .systemPrompt("Be concise.")
                       .options(gemini_opts)
                       .apiKey("demo-key")
                       .build();
    std::cout << "configured provider=" << to_string(gemini.provider()) << '\n';

    return 0;
}
