/*
 * Basic Chat Example - Demonstrates creating an agent without tools and engaging in simple conversation
 *
 * This example shows the fundamental usage of the agent-sdk-cpp library for basic conversational AI
 * without any tool integrations.
 */

#define AGENT_SDK_ENABLE_LOGGING // Enable logging output

#include "agent_sdk.h"
#include <iostream>

int main()
{
    // Create an agent with Ollama provider for basic chat
    agent_sdk::Agent agent(
        agent_sdk::LlmProvider::OLLAMA,                                         // Use local Ollama instance
        "qwen3",                                                          // Model name (you may need to pull this model first)
        "You are a helpful AI assistant that provides clear, concise answers.", // System prompt
        {}                                                                      // No tools for basic chat
    );

    std::cout << "🤖 Basic Chat Agent Ready!" << std::endl;
    std::cout << "Type 'quit' to exit" << std::endl
              << std::endl;

    // Simple conversation loop
    std::string user_input;
    while (true)
    {
        std::cout << "You: ";
        std::getline(std::cin, user_input);

        if (user_input == "quit" || user_input == "exit")
        {
            break;
        }

        try
        {
            // Process the message using non-streaming API
            nlohmann::json response = agent.processMessage("user123", user_input);

            // Extract and display the assistant's final response
            for (const auto &chunk : response)
            {
                if (chunk["type"] == "assistant")
                {
                    std::cout << "Assistant: " << chunk["content"] << std::endl;
                }
                else if (chunk["type"] == "thinking")
                {
                    std::cout << "🤔 " << chunk["content"] << std::endl;
                }
                else if (chunk["type"] == "error")
                {
                    std::cout << "❌ Error: " << chunk["message"] << std::endl;
                }
            }
        }
        catch (const std::exception &e)
        {
            std::cout << "Error processing message: " << e.what() << std::endl;
        }

        std::cout << std::endl;
    }

    std::cout << "Goodbye! 👋" << std::endl;
    return 0;
}
