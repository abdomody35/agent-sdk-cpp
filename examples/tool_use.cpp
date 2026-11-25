/*
 * Tool Use Example - How agents can use tools to perform actions
 *
 * This example demonstrates how to create custom tools and use them with an agent.
 * The agent can automatically call tools based on user requests.
 */

#define AGENT_SDK_ENABLE_LOGGING

#include "agent_sdk.h"
#include <iostream>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <thread>

// Tool 1: Get Current Time
class GetTimeTool : public agent_sdk::Tool
{
public:
    std::string getName() const override { return "get_current_time"; }
    std::string getDescription() const override { return "Get the current time and date"; }

    nlohmann::json getSchema() const override
    {
        return {
            {"type", "function"},
            {"function", {{"name", "get_current_time"}, {"description", "Returns the current date and time"}, {"parameters", {{"type", "object"}, {"properties", {}}}}}}};
    }

    nlohmann::json execute(const nlohmann::json & /*parameters*/) override
    {
        auto now = std::chrono::system_clock::now();
        auto time_t_now = std::chrono::system_clock::to_time_t(now);

        std::stringstream ss;
        ss << std::put_time(std::localtime(&time_t_now), "%Y-%m-%d %H:%M:%S");

        return {{"current_time", ss.str()}, {"message", "The current time is " + ss.str()}};
    }
};

// Tool 2: Simple Calculator
class CalculatorTool : public agent_sdk::Tool
{
public:
    std::string getName() const override { return "calculate"; }
    std::string getDescription() const override { return "Perform basic arithmetic operations"; }

    nlohmann::json getSchema() const override
    {
        return {
            {"type", "function"},
            {"function", {{"name", "calculate"}, {"description", "Calculate result of two numbers with an operation"}, {"parameters", {{"type", "object"}, {"properties", {{"a", {{"type", "number"}, {"description", "First number"}}}, {"b", {{"type", "number"}, {"description", "Second number"}}}, {"operation", {{"type", "string"}, {"enum", {"add", "subtract", "multiply", "divide"}}, {"description", "Operation to perform"}}}}}, {"required", {"a", "b", "operation"}}}}}}};
    }

    nlohmann::json execute(const nlohmann::json &parameters) override
    {
        double a = parameters["a"];
        double b = parameters["b"];
        std::string op = parameters["operation"];

        double result;
        std::string operation_symbol;

        if (op == "add")
        {
            result = a + b;
            operation_symbol = "+";
        }
        else if (op == "subtract")
        {
            result = a - b;
            operation_symbol = "-";
        }
        else if (op == "multiply")
        {
            result = a * b;
            operation_symbol = "*";
        }
        else if (op == "divide")
        {
            if (b == 0)
                return {{"error", "Division by zero"}};
            result = a / b;
            operation_symbol = "/";
        }
        else
        {
            return {{"error", "Unknown operation: " + op}};
        }

        std::stringstream ss;
        ss << a << " " << operation_symbol << " " << b << " = " << result;

        return {
            {"result", result},
            {"expression", ss.str()},
            {"message", "Calculation result: " + ss.str()}};
    }
};

int main()
{
    // Create tools
    auto time_tool = std::make_shared<GetTimeTool>();
    auto calc_tool = std::make_shared<CalculatorTool>();
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {time_tool, calc_tool};

    // Create agent with tools
    agent_sdk::Agent agent(
        agent_sdk::LlmProvider::OLLAMA,
        "qwen3",
        "You are an assistant with access to tools. Use them when appropriate to help users. Explain what you're doing.",
        tools);

    std::cout << "🛠️  Tool-Use Agent Ready!" << std::endl;
    std::cout << "Available tools: Time checker, Calculator" << std::endl;
    std::cout << "Try asking: 'What time is it?', 'Calculate 15 + 27', 'What's 100 divided by 5?'" << std::endl;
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
            // Process message and display all activity
            nlohmann::json response = agent.processMessage("user", user_input);

            for (const auto &chunk : response)
            {
                if (chunk["type"] == "thinking")
                {
                    std::cout << "🤔 " << chunk["content"];
                }
                else if (chunk["type"] == "tool_call")
                {
                    std::cout << "🔧 Calling tool: " << chunk["tool_name"] << std::endl;
                }
                else if (chunk["type"] == "tool_result")
                {
                    std::cout << "📊 Tool result: " << chunk["result"] << std::endl;
                }
                else if (chunk["type"] == "assistant")
                {
                    std::cout << "Assistant: " << chunk["content"] << std::endl;
                }
                else if (chunk["type"] == "error")
                {
                    std::cout << "❌ Error: " << chunk["message"] << std::endl;
                }
            }
        }
        catch (const std::exception &e)
        {
            std::cout << "❌ Error: " << e.what() << std::endl;
        }

        std::cout << std::endl;
    }

    std::cout << "Goodbye! 👋" << std::endl;
    return 0;
}