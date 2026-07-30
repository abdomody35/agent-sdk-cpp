

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)
[![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)](https://en.cppreference.com/w/cpp/17)
[![Header-only](https://img.shields.io/badge/style-header--only-brightgreen?style=flat-square)](#)
[![Ollama Ready](https://img.shields.io/badge/ollama-supported-7C3AED?style=flat-square)](#)
[![OpenRouter](https://img.shields.io/badge/openrouter-supported-7C3AED?style=flat-square)](#)

# agent-sdk-cpp

Una biblioteca moderna en C++ solo de encabezados para construir agentes de IA inteligentes ReAct (Razonamiento + Acción). Aprovecha los grandes modelos de lenguaje con integración de herramientas para la resolución de problemas complejos en múltiples pasos.

## Tabla de Contenidos

- [Características](#features)
- [Inicio Rápido](#quick-start)
- [Instalación](#installation)
- [Ejemplos de Uso](#usage-examples)
- [Vista General de la API](#api-overview)
- [Integración de Herramientas](#tools-integration)
- [Soporte para Streaming](#streaming-support)
- [Proveedores de LLM](#llm-providers)
- [Configuración](#configuration)
- [Compilación de Ejemplos](#building-examples)
- [Dependencias](#dependencies)
- [Documentación](#documentation)
- [Contribuir](#contributing)
- [Licencia](#license)

## Características

✨ **Patrón ReAct**: Implementa agentes de razonamiento + acción que pueden utilizar herramientas y mantener el contexto  
🔧 **Integración de Herramientas**: Crea e integra herramientas personalizadas para acceso a datos, cálculos y acciones  
🎯 **Múltiples Proveedores**: Soporte para proveedores de LLM Ollama (local) y OpenRouter (en la nube) (más en el futuro)
📡 **Respuestas en Streaming**: Transmisión en tiempo real tanto para el razonamiento como para las respuestas  
🏗️ **Patrón Builder**: API fluida para una fácil construcción de agentes  
⚙️ **Configuración JSON**: Configura agentes utilizando objetos JSON  
🔒 **Solo Encabezados**: No requiere compilación - solo inclúyelo y úsalo

## Inicio Rápido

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

## Instalación

### Requisitos

- **C++17 o posterior** - GCC 7+, Clang 5+, MSVC 2017+
- **CMake 3.10+** (para compilar ejemplos)
- **Acceso a LLM** - Instancia local de Ollama o clave API de OpenRouter

agent-sdk-cpp depende de dos bibliotecas solo de encabezados:

1. **[nlohmann/json](https://github.com/nlohmann/json)** - JSON para C++ moderno
2. **[cpp-httplib](https://github.com/yhirose/cpp-httplib)** - Cliente HTTP/HTTPS

### Configuración

1. **Descargar dependencias:**

   ```bash
   # Download nlohmann/json
   wget https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp -O nlohmann/json.hpp
   ```

   Descarga cpp-httplib desde [Github](https://github.com/yhirose/cpp-httplib/blob/master/httplib.h)

2. **Incluir en tu proyecto:**

   ```cpp
   #include "agent_sdk.h"

   // That's it! The library is header-only.
   ```

### Para Soporte SSL/HTTPS

Define `CPPHTTPLIB_OPENSSL_SUPPORT` en tu compilación y vincula contra OpenSSL:

```cpp
#define CPPHTTPLIB_OPENSSL_SUPPORT
#include "agent_sdk.h"
```

## Ejemplos de Uso

### Chat Básico (Sin Herramientas)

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

### Agente con Herramientas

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

## Vista General de la API

### Clases Principales

- **`Agent`** - Clase principal de agente para IA conversacional con integración de herramientas
- **`Tool`** - Clase base abstracta para implementar herramientas personalizadas
- **`HttpClient`** - Cliente HTTP para llamadas REST API (utilidad incluida)
- **`Agent::Builder`** - Constructor fluido para la construcción de agentes
- **`Agent::StreamChunk`** - Estructura para datos de respuesta en streaming

### Métodos de Construcción de Agentes

1. **Constructor directo:**

   ```cpp
   Agent(provider, model, system_prompt, tools, api_key);
   ```

2. **Configuración JSON:**

   ```cpp
   nlohmann::json config = {
    {"provider", "OPENROUTER"},
    {"model", "claude-3-sonnet"},
    {"system_prompt", "You are a specialized assistant."},
    {"api_key", "your-key"}
   };

    agent_sdk::Agent agent(config, tools);
   ```

3. **Patrón Builder:**

   ```cpp
   agent_sdk::Agent agent = agent_sdk::Agent::Builder()
    .provider(agent_sdk::LlmProvider::OPENROUTER)
    .model("gpt-4")
    .systemPrompt("You are an expert assistant.")
    .tools(myTools)
    .apiKey("your-openrouter-key")
    .build();
   ```

### Procesamiento de Mensajes

- **`processMessage(userId, message)`** - Devuelve la respuesta completa como un array JSON
- **`processMessageStream(userId, message, callback)`** - Transmite la respuesta en tiempo real

## Integración de Herramientas

Las herramientas permiten a los agentes realizar acciones y acceder a datos externos. Cada herramienta debe implementar:

- `getName()` - Identificador único
- `getDescription()` - Descripción legible por humanos
- `getSchema()` - Esquema JSON para los parámetros
- `execute(parameters)` - Ejecutar la herramienta con los parámetros dados

El agente decide automáticamente cuándo usar herramientas basándose en las consultas del usuario.

### Ejemplo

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

## Soporte para Streaming

Recibe respuestas en tiempo real con actividad detallada:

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

## Proveedores de LLM

### Ollama (Local)

- **Gratuito** - Ejecuta modelos localmente
- **Privado** - No se envía datos a servicios externos
- **Personalizable** - Usa cualquier modelo que tengas instalado

```cpp
agent_sdk::Agent agent(
    agent_sdk::LlmProvider::OLLAMA,
    "qwen3",  // or any model you have
    system_prompt,
    tools
);
```

### OpenRouter (Nube)

- **Amplia variedad** - Acceso a más de 100 modelos, incluidos GPT, Claude, Gemini
- **Pago por uso** - Rentable para uso ocasional
- **Alta calidad** - Modelos listos para producción

```cpp
agent_sdk::Agent agent(
    agent_sdk::LlmProvider::OPENROUTER,
    "microsoft/wizardlm-2-8x22b",  // or any model
    system_prompt,
    tools,
    "your-openrouter-api-key"     // Required
);
```

## Configuración

### Opciones en Tiempo de Compilación

```cpp
// Enable logging (optional)
#define AGENT_SDK_ENABLE_LOGGING

// Set log level (optional, defaults to Debug)
#define AGENT_SDK_LOG_LEVEL 1  // 0=Trace, 1=Debug, 2=Info, etc.

// Enable SSL for HTTPS
#define CPPHTTPLIB_OPENSSL_SUPPORT
```

### Variables de Entorno

Para implementaciones en producción, considera usar variables de entorno para las claves API:

```cpp
std::string api_key = std::getenv("OPENROUTER_API_KEY") ?: "";
```

## Compilación de Ejemplos

1. **Clonar y configurar:**

   ```bash
   git clone https://github.com/abdomody35/agent-sdk-cpp.git
   cd agent-sdk-cpp
   ```

2. **Crear directorio de compilación:**

   ```bash
   mkdir build && cd build
   ```

3. **Configurar con CMake:**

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

4. **Compilar:**

   ```bash
   cmake --build . --config Release
   ```

## Dependencias

| Biblioteca                                               | Versión  | Licencia | Propósito                         |
| ----------------------------------------------------- | -------- | ------- | ------------------------------- |
| [nlohmann/json](https://github.com/nlohmann/json)     | v3.11.3+ | MIT     | Análisis y serialización JSON  |
| [cpp-httplib](https://github.com/yhirose/cpp-httplib) | v0.15.3+ | MIT     | Funcionalidad de cliente HTTP/HTTPS |

## Documentación

- **Referencia de API**: Consulta la documentación en línea en `agent_sdk.h`
- **Ejemplos**: Revisa el directorio `examples/`
- **Contribuir**: Ver [CONTRIBUTING.md](CONTRIBUTING.md)

## Contribuir

¡Damos la bienvenida a contribuciones! Consulta [CONTRIBUTING.md](CONTRIBUTING.md) para:

- Instrucciones de configuración de desarrollo
- Pautas de estilo de código
- Cómo crear herramientas personalizadas
- Pautas de pruebas
- Proceso de Pull Request

## Licencia

Licencia MIT - consulta el archivo [LICENSE](LICENSE) para más detalles.

## Soporte

- **Problemas**: [GitHub Issues](https://github.com/abdomody35/agent-sdk-cpp/issues)
- **Discusiones**: [GitHub Discussions](https://github.com/abdomody35/agent-sdk-cpp/discussions)

---
