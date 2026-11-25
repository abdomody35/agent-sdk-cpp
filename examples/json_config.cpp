/*
 * JSON Configuration Example - Loading agent settings from JSON
 *
 * This example shows how to configure agents using JSON configuration objects.
 * Useful for loading configurations from files or databases.
 */

#define AGENT_SDK_ENABLE_LOGGING

#include "agent_sdk.h"
#include <iostream>
#include <fstream>

// File reader tool for demonstration
class FileReaderTool : public agent_sdk::Tool
{
public:
    std::string getName() const override { return "read_file"; }
    std::string getDescription() const override { return "Read content from a file"; }

    nlohmann::json getSchema() const override
    {
        return {
            {"type", "function"},
            {"function", {{"name", "read_file"}, {"description", "Read and return the content of a file"}, {"parameters", {{"type", "object"}, {"properties", {{"filename", {{"type", "string"}, {"description", "Name of the file to read"}}}}}, {"required", {"filename"}}}}}}};
    }

    nlohmann::json execute(const nlohmann::json &params) override
    {
        std::string filename = params["filename"];

        // For demo purposes, we'll simulate reading different file types
        if (filename == "README.md")
        {
            return {{"content", "This is the README file content..."}, {"filename", filename}};
        }
        else if (filename == "LICENSE")
        {
            return {{"content", "MIT License..."}, {"filename", filename}};
        }
        else
        {
            return {{"error", "File not found: " + filename}};
        }
    }
};

int main()
{
    std::cout << "📄 JSON Configuration Example" << std::endl;
    std::cout << "This example shows different ways to configure agents." << std::endl
              << std::endl;

    // Method 1: Direct JSON configuration
    std::cout << "1. Direct JSON Configuration:" << std::endl;

    nlohmann::json config1 = {
        {"provider", "OLLAMA"},
        {"model", "qwen3"},
        {"system_prompt", "You are a helpful file management assistant."}};

    // Create agent from JSON config
    auto file_tool = std::make_shared<FileReaderTool>();
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {file_tool};

    agent_sdk::Agent agent1(config1, tools);

    std::cout << "   Agent created with provider: " << (config1["provider"] == "OLLAMA" ? "Ollama" : "OpenRouter") << std::endl;
    std::cout << "   Model: " << config1["model"] << std::endl
              << std::endl;

    // Method 2: Loading from file (simulated)
    std::cout << "2. Simulated File-Based Configuration:" << std::endl;

    // In a real application, you would load this from a file:
    // std::ifstream config_file("agent_config.json");
    // nlohmann::json config2;
    // config_file >> config2;

    nlohmann::json config2 = {
        {"provider", "OPENROUTER"},
        {"model", "anthropic/claude-3-haiku"},
        {"system_prompt", "You are a technical documentation expert."},
        {"api_key", "your-api-key-here"} // Would typically come from environment
    };

    agent_sdk::Agent agent2(config2, tools);

    std::cout << "   Agent created with provider: " << (config2["provider"] == "OPENROUTER" ? "OpenRouter" : "Ollama") << std::endl;
    std::cout << "   Model: " << config2["model"] << std::endl
              << std::endl;

    // Method 3: Runtime configuration updates
    std::cout << "3. Dynamic Configuration:" << std::endl;

    // You can modify configurations programmatically
    nlohmann::json dynamic_config = {
        {"provider", "OLLAMA"}, // Start with Ollama
        {"model", "llama3.2:3b"},
        {"system_prompt", "You are a helpful coding assistant."}};

    // Could switch to OpenRouter based on availability or user preference
    bool use_openrouter = false; // This could be a command line flag or environment variable

    if (use_openrouter)
    {
        dynamic_config["provider"] = "OPENROUTER";
        dynamic_config["model"] = "anthropic/claude-3-haiku";
        // OPENROUTER_API_KEY is read automatically when `api_key` is omitted.
    }

    agent_sdk::Agent agent3(dynamic_config, tools);

    std::cout << "   Dynamic agent configured for: "
              << (dynamic_config["provider"] == "OPENROUTER" ? "OpenRouter" : "Ollama")
              << std::endl
              << std::endl;

    // Test the first agent
    std::cout << "Testing agent with file reading capabilities:" << std::endl;
    std::cout << "You: Can you read the README file?" << std::endl;
    std::cout << "Assistant: ";

    agent1.processMessageStream("user", "Can you read the README file?", [](const agent_sdk::Agent::StreamChunk &chunk)
                                {
        if (chunk.type == agent_sdk::Agent::StreamChunk::ASSISTANT_MESSAGE) {
            std::cout << chunk.data["content"];
        } else if (chunk.type == agent_sdk::Agent::StreamChunk::TOOL_CALL) {
            std::cout << "\n(Using tool: " << chunk.data["tool_name"] << ") ";
        } else if (chunk.type == agent_sdk::Agent::StreamChunk::DONE) {
            std::cout << std::endl;
        }
        std::cout.flush(); });

    std::cout << std::endl;
    std::cout << "✅ Configuration examples completed!" << std::endl;

    return 0;
}