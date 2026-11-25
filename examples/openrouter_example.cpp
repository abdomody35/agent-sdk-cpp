/*
 * OpenRouter Example - Using cloud LLM providers
 *
 * This example demonstrates how to use OpenRouter API with agent-sdk-cpp.
 * You'll need an OpenRouter API key to run this example.
 *
 * OpenRouter provides access to 100+ AI models including GPT-4, Claude, Gemini, etc.
 */

#define AGENT_SDK_ENABLE_LOGGING
#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
#define CPPHTTPLIB_OPENSSL_SUPPORT // Required for HTTPS
#endif

#include "agent_sdk.h"
#include <iostream>

// Currency converter tool (useful for demonstrating API usage)
class CurrencyConverterTool : public agent_sdk::Tool
{
public:
    std::string getName() const override { return "convert_currency"; }
    std::string getDescription() const override { return "Convert between currencies using live exchange rates"; }

    nlohmann::json getSchema() const override
    {
        return {
            {"type", "function"},
            {"function", {{"name", "convert_currency"}, {"description", "Convert an amount from one currency to another"}, {"parameters", {{"type", "object"}, {"properties", {{"amount", {{"type", "number"}, {"description", "Amount to convert"}}}, {"from_currency", {{"type", "string"}, {"description", "Source currency code (USD, EUR, GBP, etc.)"}}}, {"to_currency", {{"type", "string"}, {"description", "Target currency code (USD, EUR, GBP, etc.)"}}}}}, {"required", {"amount", "from_currency", "to_currency"}}}}}}};
    }

    nlohmann::json execute(const nlohmann::json &params) override
    {
        double amount = params["amount"];
        std::string from = params["from_currency"];
        std::string to = params["to_currency"];

        // Mock exchange rate (in real implementation, fetch from API)
        std::map<std::string, double> rates = {
            {"USD", 1.0}, {"EUR", 0.85}, {"GBP", 0.73}, {"JPY", 150.0}};

        double from_rate = rates.count(from) ? rates[from] : 1.0;
        double to_rate = rates.count(to) ? rates[to] : 1.0;

        double usd_amount = amount / from_rate;
        double converted = usd_amount * to_rate;

        return {
            {"original_amount", amount},
            {"from_currency", from},
            {"converted_amount", converted},
            {"to_currency", to},
            {"message", std::to_string(amount) + " " + from + " = " + std::to_string(converted) + " " + to}};
    }
};

int main()
{
    // Check for API key (you should set this environment variable)
    const char *api_key_env = std::getenv("OPENROUTER_API_KEY");
    if (!api_key_env || std::string(api_key_env).empty())
    {
        std::cout << "❌ Error: Please set OPENROUTER_API_KEY environment variable" << std::endl;
        std::cout << "Get your API key from: https://openrouter.ai/keys" << std::endl;
        return 1;
    }

    std::string api_key = api_key_env;

    // Create tool
    auto currency_tool = std::make_shared<CurrencyConverterTool>();
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {currency_tool};

    // Create agent with OpenRouter (using Claude-3.5 Sonnet)
    agent_sdk::Agent agent(
        agent_sdk::LlmProvider::OPENROUTER,
        "anthropic/claude-3-5-sonnet",
        "You are a helpful financial assistant. Use tools when needed to perform calculations or conversions.",
        tools,
        api_key);

    std::cout << "☁️  OpenRouter Agent Ready!" << std::endl;
    std::cout << "Using Claude-3.5 Sonnet via OpenRouter API" << std::endl;
    std::cout << "Available tool: Currency Converter" << std::endl;
    std::cout << "Try: 'Convert 100 USD to EUR' or 'What's the weather like?'" << std::endl;
    std::cout << "Type 'quit' to exit" << std::endl
              << std::endl;

    std::string user_input;
    while (true)
    {
        std::cout << "You: ";
        std::getline(std::cin, user_input);

        if (user_input == "quit" || user_input == "exit")
            break;
        if (user_input.empty())
            continue;

        try
        {
            std::cout << "Assistant: ";

            // Streaming response
            agent.processMessageStream("user", user_input, [](const agent_sdk::Agent::StreamChunk &chunk)
                                       {
                switch(chunk.type) {
                    case agent_sdk::Agent::StreamChunk::THINKING:
                        std::cout << "\n🤔 " << chunk.data["content"];
                        break;
                    case agent_sdk::Agent::StreamChunk::TOOL_CALL:
                        std::cout << "\n🔧 Using tool: " << chunk.data["tool_name"] << std::endl;
                        break;
                    case agent_sdk::Agent::StreamChunk::TOOL_RESULT:
                        std::cout << "📊 Conversion complete" << std::endl;
                        break;
                    case agent_sdk::Agent::StreamChunk::ASSISTANT_MESSAGE:
                        std::cout << chunk.data["content"];
                        break;
                    case agent_sdk::Agent::StreamChunk::ERROR:
                        std::cout << "\n❌ Error: " << chunk.data["message"] << std::endl;
                        break;
                    case agent_sdk::Agent::StreamChunk::DONE:
                        std::cout << "\n";
                        break;
                    case agent_sdk::Agent::StreamChunk::USAGE:
                        break;
                }
                std::cout.flush(); });

            std::cout << std::endl
                      << std::endl;
        }
        catch (const std::exception &e)
        {
            std::cout << "❌ Error: " << e.what() << std::endl
                      << std::endl;
        }
    }

    return 0;
}
