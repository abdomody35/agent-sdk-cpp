# agent-sdk-cpp

A modern, header-only C++17 SDK for building tool-using LLM agents. It speaks
OpenAI Chat Completions & Responses, Anthropic Messages, Google Gemini,
Azure OpenAI, AWS Bedrock Converse, Google Vertex AI, Cohere v2, Ollama, and
popular OpenAI-compatible inference providers, streams responses, executes tools
safely, and exposes structured results instead of stringly-typed errors.

```cpp
#include "agent_sdk/agent_sdk.hpp"

auto weather = agent_sdk::makeTool(
    "get_weather", "Return the weather for a city",
    agent_sdk::make_schema({{"city", {{"type", "string"}}}}, {"city"}),
    [](const nlohmann::json &args) {
        return nlohmann::json{{"ok", true}, {"temp_c", 21}};
    });

agent_sdk::AgentOptions options;
options.base_url = "http://127.0.0.1:11434";       // Ollama
agent_sdk::Agent agent(agent_sdk::LlmProvider::OLLAMA, "qwen3", "Be concise.",
                       {weather}, options);

agent_sdk::AgentResult result = agent.run("user-1", "What's the weather in Cairo?");
if (!result.ok()) {
    std::cerr << agent_sdk::to_string(result.error->code) << ": "
              << result.error->message << '\n';
}
```

## Highlights

- **Header-only C++17** with no build step for consumers.
- **Nine native wire dialects plus cloud/local presets**: OpenAI Chat
  Completions, OpenAI Responses (`/v1/responses`), Anthropic `/v1/messages`,
  Google Gemini `streamGenerateContent`, Azure OpenAI / AI Foundry, AWS Bedrock
  `ConverseStream` (Bearer or built-in SigV4 + binary EventStream), Google
  Vertex AI (Gemini & Claude), Cohere `/v2/chat`, Ollama `/api/chat`, and
  presets for DeepSeek, Groq, xAI, Mistral, Together, Fireworks, Cerebras,
  Perplexity, NVIDIA NIM, SambaNova, GitHub Models, Moonshot, DashScope,
  OpenRouter, LM Studio, llama.cpp, and vLLM.
- **Pluggable adapters and transports**: pass your own `ProviderAdapter` or
  `HttpTransport` via `Agent::Builder::adapter` / `transport`.
- **Terminal tools** end a turn after a successful side effect — no wasted
  follow-up request, no loop.
- **Typed results and errors** (`AgentResult`, `Error`, `ErrorCode`,
  `StopReason`) plus aggregate token usage.
- **Robust streaming** for fragmented SSE, CRLF lines, reasoning channels
  (`reasoning`, `reasoning_content`, `thinking` blocks), and multiple tool calls.
- **Configurable limits**: iterations, loop detection, timeouts, retries,
  history trimming, token/tool budgets, stop conditions.
- **Provider escape hatches**: `extra_body`, `extra_headers`, `base_url`,
  `enable_thinking`, and per-run overrides.
- **Hooks** for prompt mutation, request mutation, tool allow/deny/rewrite, and
  auditing.
- **Cancellation** through an atomic flag, including mid-stream.
- **Secret hygiene**: API keys are redacted from logs and error details.
- **Hardened transport**: no `thread_local` stream state, typed network/timeout
  errors, bounded retries, HTTPS verification controls.
- **Everything is tested** with a deterministic scenario server, including
  adversarial fragmentation, resets, timeouts, TLS, concurrency, and soak runs.

## Requirements

- A C++17 compiler (GCC 9+, Clang 10+, MSVC 2019+).
- CMake 3.16+ when using the CMake package.
- OpenSSL 3.0+ for HTTPS. Define `AGENT_SDK_ENABLE_HTTPS=OFF` (CMake) or omit
  `CPPHTTPLIB_OPENSSL_SUPPORT` for HTTP-only builds.
- No external dependencies at runtime: `nlohmann/json` and `cpp-httplib` are
  vendored and pinned.

## Installation

### CMake (add_subdirectory)

```cmake
add_subdirectory(third_party/agent-sdk-cpp)
target_link_libraries(my_app PRIVATE agent_sdk::agent_sdk)
```

### CMake (installed package)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix /usr/local
```

```cmake
find_package(agent-sdk-cpp CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE agent_sdk::agent_sdk)
```

### Single header

Two generated headers are published:

| Header | Contents |
| --- | --- |
| `single_include/agent_sdk.hpp` | SDK only; requires `nlohmann/json.hpp` and `httplib.h` |
| `single_include/agent_sdk_standalone.hpp` | SDK + pinned dependencies embedded |

```cpp
#include "agent_sdk_standalone.hpp"
// compile with: -lssl -lcrypto -pthread (or without HTTPS: no OpenSSL flags)
```

Regenerate after changing modular headers:

```bash
python3 tools/amalgamate.py
python3 tools/amalgamate.py --check   # fails on drift
```

The legacy root header `agent_sdk.h` still forwards to the new API.

## Providers

### Native wire dialects

| Provider | Default endpoint | Auth |
| --- | --- | --- |
| `LlmProvider::OLLAMA` | `http://localhost:11434/api/chat` | none |
| `LlmProvider::OPENAI` | `https://api.openai.com/v1/chat/completions` | `OPENAI_API_KEY` |
| `LlmProvider::OPENAI_RESPONSES` | `https://api.openai.com/v1/responses` | `OPENAI_API_KEY` |
| `LlmProvider::ANTHROPIC` | `https://api.anthropic.com/v1/messages` | `ANTHROPIC_API_KEY` |
| `LlmProvider::GEMINI` | `https://generativelanguage.googleapis.com/v1beta/models/{model}:streamGenerateContent?alt=sse` | `GEMINI_API_KEY` / `GOOGLE_API_KEY` |
| `LlmProvider::AZURE_OPENAI` | requires `base_url` (deployments or `/openai/v1`) | `AZURE_OPENAI_API_KEY` (`api-key`) |
| `LlmProvider::BEDROCK` | `https://bedrock-runtime.{aws_region}.amazonaws.com/model/{model}/converse-stream` | `AWS_BEARER_TOKEN_BEDROCK` or AWS SigV4 (`AWS_ACCESS_KEY_ID` / `AWS_SECRET_ACCESS_KEY`) |
| `LlmProvider::VERTEX_AI` | `https://{gcp_location}-aiplatform.googleapis.com/v1/projects/{gcp_project}/locations/{gcp_location}/publishers/...` | `GOOGLE_CLOUD_ACCESS_TOKEN` / `VERTEX_AI_ACCESS_TOKEN` |
| `LlmProvider::COHERE` | `https://api.cohere.com/v2/chat` | `COHERE_API_KEY` |
| `LlmProvider::CUSTOM` | user-supplied `ProviderAdapter` | custom |

### OpenAI-compatible presets

| Provider | Default base URL | Auth env var |
| --- | --- | --- |
| `LlmProvider::OPENROUTER` | `https://openrouter.ai/api/v1` | `OPENROUTER_API_KEY` |
| `LlmProvider::OPENAI_COMPATIBLE` | requires `base_url` (e.g. `http://127.0.0.1:8888/v1`) | `OPENAI_API_KEY` |
| `LlmProvider::DEEPSEEK` | `https://api.deepseek.com/v1` | `DEEPSEEK_API_KEY` |
| `LlmProvider::GROQ` | `https://api.groq.com/openai/v1` | `GROQ_API_KEY` |
| `LlmProvider::XAI` | `https://api.x.ai/v1` | `XAI_API_KEY` / `GROK_API_KEY` |
| `LlmProvider::MISTRAL` | `https://api.mistral.ai/v1` | `MISTRAL_API_KEY` |
| `LlmProvider::TOGETHER` | `https://api.together.xyz/v1` | `TOGETHER_API_KEY` / `TOGETHERAI_API_KEY` |
| `LlmProvider::FIREWORKS` | `https://api.fireworks.ai/inference/v1` | `FIREWORKS_API_KEY` |
| `LlmProvider::CEREBRAS` | `https://api.cerebras.ai/v1` | `CEREBRAS_API_KEY` |
| `LlmProvider::PERPLEXITY` | `https://api.perplexity.ai` | `PERPLEXITY_API_KEY` |
| `LlmProvider::NVIDIA` | `https://integrate.api.nvidia.com/v1` | `NVIDIA_API_KEY` |
| `LlmProvider::SAMBANOVA` | `https://api.sambanova.ai/v1` | `SAMBANOVA_API_KEY` |
| `LlmProvider::GITHUB_MODELS` | `https://models.github.ai/inference` | `GITHUB_TOKEN` |
| `LlmProvider::MOONSHOT` | `https://api.moonshot.ai/v1` | `MOONSHOT_API_KEY` |
| `LlmProvider::DASHSCOPE` | `https://dashscope-intl.aliyuncs.com/compatible-mode/v1` | `DASHSCOPE_API_KEY` |
| `LlmProvider::LM_STUDIO` | `http://localhost:1234/v1` | none |
| `LlmProvider::LLAMA_CPP` | `http://localhost:8080/v1` | none |
| `LlmProvider::VLLM` | `http://localhost:8000/v1` | none |

Environment variables are read for the JSON-config constructor when `api_key`
is omitted. Explicit keys take precedence and are registered for redaction.
`CloudOptions` (`options.cloud`) configures `azure_api_version`, `aws_region`,
`aws_access_key_id`, `aws_secret_access_key`, `aws_session_token`, `gcp_project`,
and `gcp_location` (JSON keys match those field names).

```cpp
agent_sdk::Agent claude(
    nlohmann::json{{"provider", "ANTHROPIC"},
                   {"model", "claude-sonnet-4-5"},
                   {"system_prompt", "Be precise."}},
    {});
```

### Custom provider adapters and transports

Implement `agent_sdk::ProviderAdapter` (and optionally `agent_sdk::HttpTransport`)
and attach it with `Agent::Builder`:

```cpp
auto agent = agent_sdk::Agent::Builder()
    .adapter(std::make_unique<MyProviderAdapter>())
    .transport(std::make_unique<MyHttpTransport>())
    .systemPrompt("Be precise.")
    .build();
```

## Tools

Subclass `agent_sdk::Tool` or use `makeTool`:

```cpp
auto write_file = agent_sdk::makeTool(
    "write_file", "Write the final artifact to disk",
    agent_sdk::make_schema(
        {{"path", {{"type", "string"}}}, {"content", {{"type", "string"}}}},
        {"path", "content"}),
    [](const nlohmann::json &args) {
        // ... write the file ...
        return nlohmann::json{{"ok", true}, {"bytes", args["content"].size()}};
    },
    /*terminal=*/true);
```

Terminal semantics:

- `Tool::isTerminal()` marks a side-effecting tool.
- `Tool::isTerminalResult(result)` defaults to true unless the result is an
  object containing `"ok": false`, `"success": false`, or a non-empty
  `"error"`. Override it for custom result shapes.
- A successful terminal call stops the turn **without another model request**.
- A failed terminal call is returned to the model as a normal tool result so it
  can recover.
- If any tool in a multi-call batch is terminal and succeeds, the turn stops
  after the whole batch has been executed in order.

Malformed arguments and unknown tools are never executed: a structured error is
returned to the model, `success=false` is recorded, and an `ERROR` chunk is
emitted.

`ToolRegistry` rejects null tools, empty names, and duplicates at construction
time, so misconfiguration fails fast.

## Running and streaming

```cpp
agent_sdk::AgentResult result = agent.run("user-1", "Summarize this file.");

result.text;          // concatenated visible text
result.thinking;      // concatenated reasoning text
result.tool_calls;    // ordered invocations with parsed args/results/durations
result.usage;         // aggregated prompt/completion/total tokens
result.stop_reason;   // Completed, TerminalTool, StopCondition, ...
result.iterations;
result.error;         // std::optional<Error>
```

Streaming emits `agent_sdk::StreamChunk`:

| Chunk | Payload |
| --- | --- |
| `THINKING` | `{"content": "..."}` |
| `ASSISTANT_MESSAGE` | `{"content": "..."}` |
| `TOOL_CALL` | `{"tool_name", "arguments", "tool_call_id"}` |
| `TOOL_RESULT` | `{"tool_name", "result", "tool_call_id", "success", "terminal"}` |
| `USAGE` | `{"prompt_tokens", "completion_tokens", "total_tokens"}` |
| `ERROR` | `{"message", "code", "detail"?, "http_status"?, "tool_signature"?, "retryable"?}` |
| `DONE` | `{}` — always the final chunk |

`DONE` is emitted exactly once for every run, including failures and
cancellation. The legacy `processMessage` / `processMessageStream` API returns or
streams the same event shapes and remains source-compatible.

## Configuration

```cpp
struct AgentOptions {
    int max_iterations = 10;
    LoopDetectionOptions loop_detection;   // enabled, max_repeats = 2
    HttpOptions http;                      // connect/read/write timeouts, TLS
    RetryOptions retry;                    // max_retries, bounded backoff
    HistoryOptions history;                // max_messages (0 = unlimited)
    ModelSettings model;                   // temperature, top_p, max_tokens, stop, ...
    UsageLimits usage_limits;              // max_total_tokens, max_tool_calls
    CloudOptions cloud;                    // azure_api_version, aws_region/keys, gcp_project/location
    std::map<std::string, nlohmann::json> extra_body;
    std::map<std::string, std::string> extra_headers;
    std::string base_url;
    bool include_tools_when_empty = false;
    std::vector<StopCondition> stop_conditions;
};
```

Per-run overrides:

```cpp
agent_sdk::RunOptions run;
run.max_iterations = 3;
run.extra_body["enable_thinking"] = false;
run.extra_headers["X-Request-Id"] = "abc";
run.read_timeout = std::chrono::seconds(30);
run.cancel_flag = cancel_flag;   // std::shared_ptr<std::atomic<bool>>
```

Notes:

- Tools are omitted from the request when none are registered. Set
  `include_tools_when_empty` for servers that require the field.
- `extra_body` overrides generated model fields; per-run values override agent
  values.
- A stream that ends without a completion marker (or with no content at all) is
  reported as `InvalidResponse` instead of a silent success.
- Retries happen only for retryable failures (timeouts, network errors, 429,
  5xx) and only before any output has been streamed.
- History is trimmed in whole turns, preserves the system prompt, and never
  separates assistant `tool_calls` from `tool` results.

### JSON configuration

```cpp
agent_sdk::Agent agent(nlohmann::json{
    {"provider", "OPENAI_COMPATIBLE"},
    {"model", "unsloth/Qwen3-8B"},
    {"base_url", "http://127.0.0.1:8888/v1"},
    {"api_key", "sk-..."},
    {"system_prompt", "You are a precise coding agent."},
    {"max_iterations", 8},
    {"read_timeout_ms", 300000},
    {"max_history_messages", 40},
    {"temperature", 0.2},
    {"extra_body", {{"enable_thinking", false}}}
}, tools);
```

Invalid types and unknown providers throw `std::invalid_argument` with a
specific message.

## Hooks

```cpp
class Audit : public agent_sdk::AgentHook {
public:
    agent_sdk::ToolDecision before_tool(const std::string &, const agent_sdk::ToolCall &call,
                                        nlohmann::json &args) override {
        if (call.name == "write_file" && args.value("path", "") == "/etc/passwd")
            return agent_sdk::ToolDecision::block("path is not allowed");
        return agent_sdk::ToolDecision::proceed();
    }
};

agent.addHook(std::make_shared<Audit>());
```

Available callbacks: `before_agent`, `before_model` (mutate body/headers),
`after_model`, `before_tool` (allow/deny/rewrite), `after_tool`, `after_agent`.
Hook exceptions fail the run with `InternalError` and still emit `ERROR` +
`DONE`.

Stop conditions run after each model turn:

```cpp
options.stop_conditions.push_back(
    agent_sdk::stop_conditions::max_total_tokens(50'000));
options.stop_conditions.push_back(
    agent_sdk::stop_conditions::has_terminal_tool_success());
```

## Logging and secrets

Logging is silent by default. Install a callback and level at process scope:

```cpp
agent_sdk::set_log_level(agent_sdk::LogLevel::Debug);
agent_sdk::set_logger([](agent_sdk::LogLevel level, const std::string &message) {
    my_logger(agent_sdk::to_string(level), message);
});
```

Equivalent helpers: `Agent::setLogger`, `Agent::setLogLevel`. Define
`AGENT_SDK_ENABLE_LOGGING` to log to stderr by default.

Every API key passed to an `Agent` is registered for exact-match redaction;
`Bearer` tokens, `Authorization`/`x-api-key`/`x-goog-api-key`/`x-amz-security-token`/`api_key`
values, AWS SigV4 `Authorization` headers, `sk-...` keys, and `AIza...` Google
keys are also scrubbed. Error bodies returned by providers are redacted before
they reach `Error::detail`.

## Error handling

```cpp
enum class ErrorCode {
    None, AuthError, RateLimited, HttpError, ServerError, Timeout,
    NetworkError, InvalidResponse, InvalidToolArguments, UnknownTool,
    ToolExecutionError, MaxIterationsReached, LoopDetected,
    UsageLimitReached, Cancelled, InvalidConfig, InternalError
};
```

```cpp
if (!result.ok()) {
    const auto &error = *result.error;
    if (error.retryable) { /* your own retry policy */ }
    log(error.code, error.message, error.detail, error.http_status);
}
```

`StopReason` distinguishes `Completed`, `TerminalTool`, `StopCondition`,
`MaxIterations`, `LoopDetected`, `UsageLimitReached`, `Cancelled`, and `Error`.

## Compatibility and migration

- `#include "agent_sdk.h"` still works.
- The four-argument `Agent(provider, model, system_prompt, tools[, api_key])`
  constructor is unchanged.
- `processMessage` / `processMessageStream` keep their signatures and payloads.
- `HttpClient`, `LogLevel`, and logging helpers moved into `namespace agent_sdk`.
  For source compatibility during migration, define
  `AGENT_SDK_LEGACY_GLOBAL_NAMES` to import them into the global namespace.

Intentional hardening changes in 1.0:

- Streaming requires a completion marker; truncated streams are errors.
- Empty tool schemas are not sent unless `include_tools_when_empty` is set.
- Tool arguments must be a JSON object; anything else is rejected before
  execution.
- `HttpClient` no longer uses `thread_local` state.

See [CHANGELOG.md](CHANGELOG.md) for the full list.

## Building and testing

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DBUILD_TESTING=ON -DAGENT_SDK_BUILD_EXAMPLES=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Or simply:

```bash
./scripts/verify.sh            # amalgamation check + build + tests
./scripts/verify.sh --asan     # sanitizer build when the runtime is available
```

The suite covers unit tests (URLs, SSE, buffering, crypto/SigV4, EventStream,
redaction, history), contract tests against a deterministic raw-socket scenario
server (OpenAI-compatible & presets, OpenAI Responses, Ollama, Anthropic,
Gemini, Azure OpenAI, AWS Bedrock, Google Vertex AI, Cohere, custom adapters,
HTTPS), adversarial tests (fragmentation, resets, timeouts, malformed payloads,
hooks, concurrency, soak), an ODR check across translation units, and
standalone/HTTP-only isolation tests.

## Project layout

```
include/agent_sdk/        modular public headers
  detail/                 internal utilities (no stability guarantee)
  providers/              wire-format adapters
third_party/              pinned nlohmann/json and cpp-httplib
single_include/           generated single-file distributions
tests/                    unit, contract, adversarial, ODR, standalone
examples/                 runnable examples
tools/amalgamate.py       deterministic single-header generator
scripts/verify.sh         one-command verification
```

## License

MIT. See [LICENSE](LICENSE). Vendored dependencies are MIT-licensed and retain
their upstream headers.
