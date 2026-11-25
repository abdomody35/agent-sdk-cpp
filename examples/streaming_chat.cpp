/*
 * Streaming Chat Example - Real-time agent responses with live updates
 *
 * This example shows how to receive agent responses in real-time using streaming.
 * You'll see live updates for thinking, tool usage, and assistant messages.
 */

#define AGENT_SDK_ENABLE_LOGGING

#include "agent_sdk.h"
#include <iostream>
#include <chrono>
#include <thread>

// Simple time tool for demonstration
class GetTimeTool : public agent_sdk::Tool
{
public:
    std::string getName() const override { return "get_time"; }
    std::string getDescription() const override { return "Get current time"; }

    nlohmann::json getSchema() const override
    {
        return {
            {"type", "function"},
            {"function", {{"name", "get_time"}, {"description", "Returns the current time"}, {"parameters", {{"type", "object"}, {"properties", {}}}}}}};
    }

    nlohmann::json execute(const nlohmann::json & /*params*/) override
    {
        auto now = std::chrono::system_clock::now();
        auto time_t_now = std::chrono::system_clock::to_time_t(now);

        std::stringstream ss;
        ss << std::put_time(std::localtime(&time_t_now), "%H:%M:%S");

        return {{"time", ss.str()}};
    }
};

int main()
{
    // Create tool
    auto time_tool = std::make_shared<GetTimeTool>();
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {time_tool};

    // Create agent
    agent_sdk::Agent agent(
        agent_sdk::LlmProvider::OLLAMA,
        "qwen3",
        "You are a helpful assistant. Use tools when appropriate and explain your actions.",
        tools);

    std::cout << "🎯 Streaming Agent Ready!" << std::endl;
    std::cout << "Watch the agent think and use tools in real-time!" << std::endl;
    std::cout << "Try: 'What time is it?' or 'Tell me a short story'" << std::endl;
    std::cout << "Type 'quit' to exit" << std::endl
              << std::endl;

    std::string message;
    while (true)
    {
        std::cout << "You: ";
        std::getline(std::cin, message);

        if (message == "quit" || message == "exit")
            break;
        if (message.empty())
            continue;

        std::cout << "Assistant: ";

        // Use streaming API for real-time responses
        agent.processMessageStream("user", message, [](const agent_sdk::Agent::StreamChunk &chunk)
                                   {
            switch(chunk.type) {
                case agent_sdk::Agent::StreamChunk::THINKING:
                    std::cout << "\n🤔 Thinking: " << chunk.data["content"];
                    break;
                case agent_sdk::Agent::StreamChunk::TOOL_CALL:
                    std::cout << "\n🔧 Calling tool: " << chunk.data["tool_name"] << std::endl;
                    break;
                case agent_sdk::Agent::StreamChunk::TOOL_RESULT:
                    std::cout << "📊 Tool result received" << std::endl;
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

    return 0;
}