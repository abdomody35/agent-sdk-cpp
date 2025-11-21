[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)](https://en.cppreference.com/w/cpp/17)
[![Header-only](https://img.shields.io/badge/style-header--only-brightgreen?style=flat-square)](#)
[![Ollama Ready](https://img.shields.io/badge/ollama-supported-7C3AED?style=flat-square)](#)
[![OpenRouter](https://img.shields.io/badge/openrouter-supported-7C3AED?style=flat-square)](#)

# agent-sdk-cpp

A modern, header-only C++ library for building intelligent ReAct (Reasoning + Acting) AI agents. Leverage large language models with tool integration for complex, multi-step problem solving.

## Table of Contents

- [Features](#features)
- [Quick Start](#quick-start)
- [Installation](#installation)
- [Usage Examples](#usage-examples)
- [API Overview](#api-overview)
- [Tools Integration](#tools-integration)
- [Streaming Support](#streaming-support)
- [LLM Providers](#llm-providers)
- [Configuration](#configuration)
- [Building Examples](#building-examples)
- [Dependencies](#dependencies)
- [Documentation](#documentation)
- [Contributing](#contributing)
- [License](#license)

## Features

✨ **ReAct Pattern**: Implement reasoning + acting agents that can use tools and maintain context  
🔧 **Tool Integration**: Create and integrate custom tools for data access, calculations, and actions  
🎯 **Multiple Providers**: Support for Ollama (local) and OpenRouter (cloud) LLM providers (more to come in the future)
📡 **Streaming Responses**: Real-time streaming for both reasoning and responses  
🏗️ **Builder Pattern**: Fluent API for easy agent construction  
⚙️ **JSON Configuration**: Configure agents using JSON objects  
🔒 **Header-Only**: No compilation required - just include and use

## Quick Start

```cpp
#include "agent_sdk.h"

// Create a simple conversational agent
agent_sdk::Agent agent(
    agent_sdk::LlmProvider::OLLAMA,     // or OPENROUTER
    "qwen3",                            // model name
    "You are a helpful assistant.",     // system prompt
    {}                                  // tools (empty for basic chat)
    , "YOUR_API_KEY"                    // API KEY for providers that require it
);

// Have a conversation
nlohmann::json response = agent.processMessage("user", "Hello, how are you?"); //non streaming
std::cout << response.dump(2) << std::endl;
```

## Installation

### Requirements

- **C++17 or later** - GCC 7+, Clang 5+, MSVC 2017+
- **CMake 3.10+** (for building examples)
- **LLM Access** - Either local Ollama instance or OpenRouter API key

agent-sdk-cpp depends on two header-only libraries:

1. **[nlohmann/json](https://github.com/nlohmann/json)** - JSON for Modern C++
2. **[cpp-httplib](https://github.com/yhirose/cpp-httplib)** - HTTP/HTTPS client

### Setup

1. **Download dependencies:**

   ```bash
   # Download nlohmann/json
   wget https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp -O nlohmann/json.hpp
   ```

   Download cpp-httplib from [Github](https://github.com/yhirose/cpp-httplib/blob/master/httplib.h)

2. **Include in your project:**

   ```cpp
   #include "agent_sdk.h"

   // That's it! The library is header-only.
   ```

### For SSL/HTTPS Support

Define `CPPHTTPLIB_OPENSSL_SUPPORT` in your build and link against OpenSSL:

```cpp
#define CPPHTTPLIB_OPENSSL_SUPPORT
#include "agent_sdk.h"
```

## Usage Examples

### Basic Chat (No Tools)

```cpp
#include "agent_sdk.h"

int main() {
    agent_sdk::Agent agent(
        agent_sdk::LlmProvider::OLLAMA,
        "qwen3",
        "You are a helpful assistant.",
        {}  // No tools
    );

    auto response = agent.processMessage("user123", "Hello!"); // not streaming
    // Process response...
}
```

### Agent with Tools

```cpp
#include "agent_sdk.h"
#include <memory>

// Custom tool implementation
class CalculatorTool : public agent_sdk::Tool {
    std::string getName() const override { return "calculate"; }
    std::string getDescription() const override { return "Basic calculator"; }

    nlohmann::json getSchema() const override {
        return {
            {"type", "function"},
            {"function", {
                {"name", "calculate"},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"expression", {{"type", "string"}}}
                    }},
                    {"required", {"expression"}}
                }}
            }}
        };
    }

    nlohmann::json execute(const nlohmann::json& params) override {
        // Implementation...
        return {{"result", 42}};
    }
};

int main() {
    auto calc_tool = std::make_shared<CalculatorTool>();
    std::vector<std::shared_ptr<agent_sdk::Tool>> tools = {calc_tool};

    agent_sdk::Agent agent(
        agent_sdk::LlmProvider::OLLAMA,
        "qwen3", // make sure to use a model that supports tool calls
        "Use tools when needed to help users.",
        tools
    );

    // Agent can now use the calculator tool automatically
    // when users ask for calculations!
}
```

## API Overview

### Core Classes

- **`Agent`** - Main agent class for conversational AI with tool integration
- **`Tool`** - Abstract base class for implementing custom tools
- **`HttpClient`** - HTTP client for REST API calls (included utility)
- **`Agent::Builder`** - Fluent builder for agent construction
- **`Agent::StreamChunk`** - Structure for streaming response data

### Agent Construction Methods

1. **Direct constructor:**

   ```cpp
   Agent(provider, model, system_prompt, tools, api_key);
   ```

2. **JSON configuration:**

   ```cpp
   nlohmann::json config = {
    {"provider", "OPENROUTER"},
    {"model", "claude-3-sonnet"},
    {"system_prompt", "You are a specialized assistant."},
    {"api_key", "your-key"}
   };

    agent_sdk::Agent agent(config, tools);
   ```

3. **Builder pattern:**

   ```cpp
   agent_sdk::Agent agent = agent_sdk::Agent::Builder()
    .provider(agent_sdk::LlmProvider::OPENROUTER)
    .model("gpt-4")
    .systemPrompt("You are an expert assistant.")
    .tools(myTools)
    .apiKey("your-openrouter-key")
    .build();
   ```

### Message Processing

- **`processMessage(userId, message)`** - Returns complete response as JSON array
- **`processMessageStream(userId, message, callback)`** - Streams response in real-time

## Tools Integration

Tools allow agents to perform actions and access external data. Each tool must implement:

- `getName()` - Unique identifier
- `getDescription()` - Human-readable description
- `getSchema()` - JSON schema for parameters
- `execute(parameters)` - Run the tool with given parameters

The agent automatically decides when to use tools based on user queries.

### Example

```cpp
class GetTimeTool : public agent_sdk::Tool {
public:
    std::string getName() const override { return "get_current_time"; }
    std::string getDescription() const override { return "Get the current time and date"; }

    nlohmann::json getSchema() const override {
        return {
            {"type", "function"},
            {"function", {
                {"name", "get_current_time"},
                {"description", "Returns the current date and time"},
                {"parameters", {{"type", "object"}, {"properties", {}}}}
            }}
        };
    }

    nlohmann::json execute(const nlohmann::json& parameters) override {
        auto now = std::chrono::system_clock::now();
        auto time_t_now = std::chrono::system_clock::to_time_t(now);

        std::stringstream ss;
        ss << std::put_time(std::localtime(&time_t_now), "%Y-%m-%d %H:%M:%S");

        return {{"current_time", ss.str()}, {"message", "The current time is " + ss.str()}};
    }
};
```

## Streaming Support

Receive responses in real-time with detailed activity:

```cpp
agent.processMessageStream("user", "Calculate 123 + 456", [](const agent_sdk::Agent::StreamChunk& chunk) {
    switch(chunk.type) {
        case agent_sdk::Agent::StreamChunk::THINKING:
            std::cout << "🤔 " << chunk.data["content"] << std::endl;
            break;
        case agent_sdk::Agent::StreamChunk::TOOL_CALL:
            std::cout << "🔧 Using tool: " << chunk.data["tool_name"] << std::endl;
            break;
        case agent_sdk::Agent::StreamChunk::TOOL_RESULT:
            std::cout << "📊 Result: " << chunk.data << std::endl;
            break;
        case agent_sdk::Agent::StreamChunk::ASSISTANT_MESSAGE:
            std::cout << chunk.data["content"];
            break;
    }
});
```

## LLM Providers

### Ollama (Local)

- **Free** - Run models locally
- **Private** - No data sent to external services
- **Customizable** - Use any model you have installed

```cpp
agent_sdk::Agent agent(
    agent_sdk::LlmProvider::OLLAMA,
    "qwen3",  // or any model you have
    system_prompt,
    tools
);
```

### OpenRouter (Cloud)

- **Wide variety** - Access to 100+ models including GPT, Claude, Gemini
- **Pay-per-use** - Cost-effective for occasional use
- **High quality** - Production-ready models

```cpp
agent_sdk::Agent agent(
    agent_sdk::LlmProvider::OPENROUTER,
    "microsoft/wizardlm-2-8x22b",  // or any model
    system_prompt,
    tools,
    "your-openrouter-api-key"     // Required
);
```

## Configuration

### Compile-Time Options

```cpp
// Enable logging (optional)
#define AGENT_SDK_ENABLE_LOGGING

// Set log level (optional, defaults to Debug)
#define AGENT_SDK_LOG_LEVEL 1  // 0=Trace, 1=Debug, 2=Info, etc.

// Enable SSL for HTTPS
#define CPPHTTPLIB_OPENSSL_SUPPORT
```

### Environment Variables

For production deployments, consider using environment variables for API keys:

```cpp
std::string api_key = std::getenv("OPENROUTER_API_KEY") ?: "";
```

## Building Examples

1. **Clone and setup:**

   ```bash
   git clone https://github.com/abdomody35/agent-sdk-cpp.git
   cd agent-sdk-cpp
   ```

2. **Create build directory:**

   ```bash
   mkdir build && cd build
   ```

3. **Configure with CMake:**

   ```cmake
   cmake_minimum_required(VERSION 3.10)
   project(AgentExample)

   set(CMAKE_CXX_STANDARD 17)
   set(CMAKE_CXX_STANDARD_REQUIRED ON)

   # Find dependencies
   find_package(nlohmann_json CONFIG REQUIRED)
   find_package(OpenSSL REQUIRED)  # If using SSL

   # Include agent-sdk-cpp
   include_directories(${CMAKE_SOURCE_DIR})

   # Define macros
   add_compile_definitions(
       AGENT_SDK_ENABLE_LOGGING
       CPPHTTPLIB_OPENSSL_SUPPORT
   )

   add_executable(example ../examples/tool_use.cpp)

   target_link_libraries(example PRIVATE
       nlohmann_json::nlohmann_json
       OpenSSL::SSL
       OpenSSL::Crypto
   )
   ```

4. **Build:**

   ```bash
   cmake --build . --config Release
   ```

## Dependencies

| Library                                               | Version  | License | Purpose                         |
| ----------------------------------------------------- | -------- | ------- | ------------------------------- |
| [nlohmann/json](https://github.com/nlohmann/json)     | v3.11.3+ | MIT     | JSON parsing and serialization  |
| [cpp-httplib](https://github.com/yhirose/cpp-httplib) | v0.15.3+ | MIT     | HTTP/HTTPS client functionality |

## Documentation

- **API Reference**: See inline documentation in `agent_sdk.h`
- **Examples**: Check the `examples/` directory
- **Contributing**: See [CONTRIBUTING.md](CONTRIBUTING.md)

## Contributing

We welcome contributions! See [CONTRIBUTING.md](CONTRIBUTING.md) for:

- Development setup instructions
- Code style guidelines
- How to create custom tools
- Testing guidelines
- Pull request process

## License

MIT License - see [LICENSE](LICENSE) file for details.

## Support

- **Issues**: [GitHub Issues](https://github.com/abdomody35/agent-sdk-cpp/issues)
- **Discussions**: [GitHub Discussions](https://github.com/abdomody35/agent-sdk-cpp/discussions)

---
