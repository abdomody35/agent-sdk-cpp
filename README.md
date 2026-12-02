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
  OpenRouter, LM Studio, llama.cpp, vLLM, and Unsloth.
- **Pluggable adapters and transports**: pass your own `ProviderAdapter` or
  `HttpTransport` via `Agent::Builder::adapter` / `transport`.
- **Multimodal messages and tools**: native `ContentPart` support for images
  (bytes, files, URLs), PDFs/documents, audio, and file URIs across all 9 wire
  dialects, including multimodal tool outputs.
- **Native Model Context Protocol (MCP)**: built-in `McpClient` and `McpServer`
  supporting `stdio` subprocesses, Streamable HTTP (`2025-06-18`,
  `Mcp-Session-Id` + SSE), legacy HTTP+SSE, and `InProcess` transports with
  `Agent::Builder::mcpClient`.
- **Realtime Audio/Video WebSocket Pipelines**: native bidirectional
  WebSocket sessions (`realtime/session.hpp`) supporting OpenAI Realtime API and
  Google Gemini Live with audio streaming (`PCM16`, `g711_ulaw`, `g711_alaw`),
  video/image frame streaming, automatic tool execution, bounded queues, and
  pluggable `WebSocketTransport` (`httplib::ws::WebSocketClient`).
- **OpenTelemetry Tracing & Evals**: native OTLP/HTTP JSON exporter
  (`telemetry/otel.hpp`) emitting GenAI semantic attributes and `traceparent`
  headers (`Agent::Builder::tracer`), plus `eval::EvalSuite` (`eval/eval.hpp`)
  with built-in accuracy/tool-trajectory/JSON/budget metrics and LLM judges.
- **Durable Execution, Checkpointing & HITL Interrupts (`durable/`)**: persist
  every step with `InMemoryCheckpointStore` or atomic `0600`
  `JsonFileCheckpointStore`, pause/resume with `ToolApproval` (`approve`,
  `edit`, `reject`), recover across process restarts, and branch alternate
  timelines with `Agent::forkFromCheckpoint`.
- **Compile-time feature toggles**: everything is included in the header by
  default, or opt out via `AGENT_SDK_CORE_ONLY` / `AGENT_SDK_NO_MULTIMODAL` /
  `AGENT_SDK_NO_MCP` / `AGENT_SDK_NO_MEMORY` / `AGENT_SDK_NO_REALTIME` /
  `AGENT_SDK_NO_TELEMETRY` / `AGENT_SDK_NO_EVALS` / `AGENT_SDK_NO_DURABLE`.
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

Three generated single-file headers sit directly at the root of the repository —
copy any of them into your project and `#include` it directly:

| Header | Contents |
| --- | --- |
| `agent_sdk_standalone.hpp` | Everything embedded (`nlohmann/json` + `cpp-httplib` + SDK) — zero external header deps |
| `agent_sdk.hpp` | SDK only; copy alongside `<nlohmann/json.hpp>` and `<httplib.h>` |
| `agent_sdk.h` | Legacy-named copy of `agent_sdk.hpp` for existing `#include "agent_sdk.h"` users |

```cpp
#include "agent_sdk_standalone.hpp"
// compile with: -lssl -lcrypto -pthread (or without HTTPS: no OpenSSL flags)
```

Regenerate after changing modular headers under `include/`:

```bash
python3 tools/amalgamate.py
python3 tools/amalgamate.py --check   # fails on drift
```

## Providers

`LlmProvider::OPENAI_COMPATIBLE` works with any OpenAI-compatible server —
including local inference engines like **llama.cpp**, **vLLM**, **LM Studio**,
**Unsloth**, and custom gateways or proxies. Dedicated first-class presets are
also provided for `LLAMA_CPP`, `VLLM`, `LM_STUDIO`, and `UNSLOTH` (alongside
native `OLLAMA`).

### Supported providers

| Provider (`LlmProvider`) | JSON name / aliases | Wire dialect | Default endpoint / base URL | Auth env var(s) |
| --- | --- | --- | --- | --- |
| `OLLAMA` | `ollama` | Native Ollama (`/api/chat`) | `http://localhost:11434/api/chat` | none |
| `OPENAI` | `openai` | OpenAI Chat Completions | `https://api.openai.com/v1` | `OPENAI_API_KEY` |
| `OPENAI_RESPONSES` | `openai_responses`, `responses` | Native OpenAI Responses (`/responses`) | `https://api.openai.com/v1` | `OPENAI_API_KEY` |
| `ANTHROPIC` | `anthropic`, `claude` | Native Anthropic Messages (`/v1/messages`) | `https://api.anthropic.com` | `ANTHROPIC_API_KEY` |
| `GEMINI` | `gemini`, `google`, `google_gemini` | Native Google Gemini (`:streamGenerateContent?alt=sse`) | `https://generativelanguage.googleapis.com/v1beta` | `GEMINI_API_KEY`, `GOOGLE_API_KEY` |
| `AZURE_OPENAI` | `azure_openai`, `azure` | Native Azure OpenAI / Foundry | requires `base_url` (deployments `?api-version=...` or `/openai/v1`) | `AZURE_OPENAI_API_KEY` (`api-key`) |
| `BEDROCK` | `bedrock`, `aws_bedrock` | Native AWS Bedrock (`converse-stream`) | `https://bedrock-runtime.{aws_region}.amazonaws.com` | `AWS_BEARER_TOKEN_BEDROCK` or AWS SigV4 (`AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY`, `AWS_SESSION_TOKEN`) |
| `VERTEX_AI` | `vertex_ai`, `vertex`, `google_vertex` | Native Vertex AI (Gemini & Claude) | `https://{gcp_location}-aiplatform.googleapis.com/v1/projects/{gcp_project}/locations/{gcp_location}/publishers/...` (or global `aiplatform.googleapis.com`) | `GOOGLE_CLOUD_ACCESS_TOKEN`, `VERTEX_AI_ACCESS_TOKEN` |
| `COHERE` | `cohere` | Native Cohere v2 Chat (`/chat`) | `https://api.cohere.com/v2` | `COHERE_API_KEY` |
| `OPENAI_COMPATIBLE` | `openai_compatible` | OpenAI Chat Completions (generic — local inference engines like llama.cpp, vLLM, LM Studio, Unsloth, proxies, etc.) | requires `base_url` (e.g. `http://127.0.0.1:8888/v1`) | `OPENAI_API_KEY` *(optional)* |
| `OPENROUTER` | `openrouter` | OpenAI-compatible (+ `reasoning_details`) | `https://openrouter.ai/api/v1` | `OPENROUTER_API_KEY` |
| `DEEPSEEK` | `deepseek` | OpenAI-compatible (+ `reasoning_content`) | `https://api.deepseek.com/v1` | `DEEPSEEK_API_KEY` |
| `GROQ` | `groq` | OpenAI-compatible | `https://api.groq.com/openai/v1` | `GROQ_API_KEY` |
| `XAI` | `xai`, `grok` | OpenAI-compatible | `https://api.x.ai/v1` | `XAI_API_KEY`, `GROK_API_KEY` |
| `MISTRAL` | `mistral`, `mistral_ai` | OpenAI-compatible (9-char tool IDs, `any` `tool_choice`) | `https://api.mistral.ai/v1` | `MISTRAL_API_KEY` |
| `TOGETHER` | `together`, `together_ai` | OpenAI-compatible | `https://api.together.ai/v1` | `TOGETHER_API_KEY`, `TOGETHERAI_API_KEY` |
| `FIREWORKS` | `fireworks`, `fireworks_ai` | OpenAI-compatible | `https://api.fireworks.ai/inference/v1` | `FIREWORKS_API_KEY` |
| `CEREBRAS` | `cerebras` | OpenAI-compatible | `https://api.cerebras.ai/v1` | `CEREBRAS_API_KEY` |
| `PERPLEXITY` | `perplexity` | OpenAI-compatible | `https://api.perplexity.ai` | `PERPLEXITY_API_KEY` |
| `NVIDIA` | `nvidia`, `nvidia_nim`, `nim` | OpenAI-compatible | `https://integrate.api.nvidia.com/v1` | `NVIDIA_API_KEY` |
| `SAMBANOVA` | `sambanova` | OpenAI-compatible | `https://api.sambanova.ai/v1` | `SAMBANOVA_API_KEY` |
| `GITHUB_MODELS` | `github_models`, `github` | OpenAI-compatible | `https://models.github.ai/inference` | `GITHUB_TOKEN` |
| `MOONSHOT` | `moonshot`, `kimi` | OpenAI-compatible | `https://api.moonshot.ai/v1` | `MOONSHOT_API_KEY` |
| `DASHSCOPE` | `dashscope`, `qwen` | OpenAI-compatible | `https://dashscope-intl.aliyuncs.com/compatible-mode/v1` | `DASHSCOPE_API_KEY` |
| `LM_STUDIO` | `lm_studio`, `lmstudio` | OpenAI-compatible (local) | `http://localhost:1234/v1` | `LM_STUDIO_API_KEY` *(optional)* |
| `LLAMA_CPP` | `llama_cpp`, `llamacpp` | OpenAI-compatible (local) | `http://localhost:8080/v1` | `LLAMA_API_KEY` *(optional)* |
| `VLLM` | `vllm` | OpenAI-compatible (local) | `http://localhost:8000/v1` | `VLLM_API_KEY` *(optional)* |
| `UNSLOTH` | `unsloth`, `unsloth_studio` | OpenAI-compatible (local) | `http://localhost:8888/v1` | `UNSLOTH_STUDIO_AUTH_TOKEN`, `UNSLOTH_API_KEY` |
| `CUSTOM` | *(adapter only)* | User-supplied `ProviderAdapter` | user-supplied | custom |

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
`MaxIterations`, `LoopDetected`, `UsageLimitReached`, `Cancelled`, `Error`, and `Suspended`.

## Compatibility and migration

- `#include "agent_sdk.h"` still works.
- The four-argument `Agent(provider, model, system_prompt, tools[, api_key])`
  constructor is unchanged.
- `processMessage` / `processMessageStream` keep their signatures and payloads.
- `HttpClient`, `LogLevel`, and logging helpers moved into `namespace agent_sdk`.
  For source compatibility during migration, define
  `AGENT_SDK_LEGACY_GLOBAL_NAMES` to import them into the global namespace.

## Multimodal inputs & MCP

Send images, PDFs, audio, and file URIs alongside text using `ContentPart`:

```cpp
const auto result = agent.run("user-1", {
    agent_sdk::ContentPart::make_text("Summarize this chart and PDF."),
    agent_sdk::ContentPart::image_file("chart.png"),
    agent_sdk::ContentPart::pdf_file("report.pdf")
});
```

Tools can return `make_multimodal_tool_result(...)` to feed images or files back
into the model turn cleanly across OpenAI, Anthropic, Gemini, Bedrock, Vertex,
Ollama, and Cohere.

Connect an external or in-process MCP server (`stdio`, `streamable_http`,
`legacy_sse`, or `in_process`) directly to `Agent::Builder`:

```cpp
auto mcp = agent_sdk::mcp::McpClient::stdio({"/usr/bin/npx", {"-y", "@modelcontextprotocol/server-filesystem", "."}});
agent_sdk::Agent agent = agent_sdk::Agent::Builder()
    .provider(agent_sdk::LlmProvider::OPENAI)
    .model("gpt-4o")
    .mcpClient(mcp)
    .build();
```

### Feature-toggle macros

All modules are enabled by default in both modular and amalgamated headers. To
disable optional modules at compile time:

- `AGENT_SDK_NO_MULTIMODAL` — disables `ContentPart` and multimodal provider mapping
- `AGENT_SDK_NO_MCP` — disables `mcp::McpClient`, `mcp::McpServer`, and MCP transports
- `AGENT_SDK_NO_MEMORY` — disables `memory::MemoryManager`, embeddings, vector stores, and `ContextCompactor`
- `AGENT_SDK_NO_REALTIME` — disables `realtime::RealtimeSession`, OpenAI Realtime / Gemini Live codecs, and WebSocket transports
- `AGENT_SDK_NO_TELEMETRY` — disables `telemetry::Tracer`, spans, and `OtlpHttpSpanExporter`
- `AGENT_SDK_NO_EVALS` — disables `eval::EvalSuite`, built-in metrics, and LLM judges
- `AGENT_SDK_NO_DURABLE` — disables `durable::CheckpointStore`, HITL interrupts, and `Agent::runDurable`/`resumeRun`/`forkFromCheckpoint`
- `AGENT_SDK_NO_STRUCTURED_OUTPUT` — disables `structured::ResponseFormat`, JSON Schema validation, `SchemaTraits<T>` reflection, and `Agent::runStructured`/`runStructuredJson`
- `AGENT_SDK_CORE_ONLY` — disables all optional modules unless selectively
  re-enabled with `AGENT_SDK_ENABLE_MULTIMODAL`, `AGENT_SDK_ENABLE_MCP`,
  `AGENT_SDK_ENABLE_MEMORY`, `AGENT_SDK_ENABLE_REALTIME`,
  `AGENT_SDK_ENABLE_TELEMETRY`, `AGENT_SDK_ENABLE_EVALS`,
  `AGENT_SDK_ENABLE_DURABLE`, or `AGENT_SDK_ENABLE_STRUCTURED_OUTPUT`

## Memory, Embeddings & Context Compaction

Attach semantic/episodic long-term memory and automatic turn-safe context
window compaction using `memory::MemoryManager` and `memory::ContextCompactor`:

```cpp
auto store = std::make_shared<agent_sdk::memory::InMemoryVectorStore>();
auto embedder = std::make_shared<agent_sdk::memory::HashEmbeddingProvider>(128);
agent_sdk::memory::MemoryManagerOptions mem_opts;
mem_opts.auto_retrieve = true;
mem_opts.auto_extract = true;
auto memory = std::make_shared<agent_sdk::memory::MemoryManager>(store, embedder, mem_opts);

agent_sdk::memory::CompactionOptions comp;
comp.enabled = true;
comp.strategy = agent_sdk::memory::CompactionStrategy::Hybrid;
comp.max_context_tokens = 12000;

agent_sdk::Agent agent = agent_sdk::Agent::Builder()
    .provider(agent_sdk::LlmProvider::OPENAI)
    .model("gpt-4o")
    .memory(memory, /*register_tools=*/true)
    .compaction(comp)
    .build();
```

Supported components:
- Embedders (`memory/embedding.hpp`): `HashEmbeddingProvider` (local zero-network), `OpenAiEmbeddingProvider`, `OllamaEmbeddingProvider`, `GeminiEmbeddingProvider`, `FunctionEmbeddingProvider`.
- Stores (`memory/store.hpp`): `InMemoryVectorStore` (hybrid cosine + keyword + importance ranking, namespaces, metadata filters, TTL) and `JsonFileMemoryStore` (atomic persistence).
- Compaction (`memory/compaction.hpp`): `SlidingWindow`, `ToolOutputTruncation`, `Summarize`, `Hybrid`, custom `summarizer` / `make_agent_summarizer`, JSON `"compaction"` config key (`enabled`, `strategy`, `max_context_tokens`, `trigger_ratio`, `target_tokens`, `preserve_recent_turns`, `max_old_tool_result_chars`, `max_summary_chars`, `summary_prefix`), and `Agent::compactHistory`.

## Realtime Audio & Video (`realtime/`)

Use `agent_sdk::realtime::RealtimeSession` for bidirectional low-latency WebSocket conversations with OpenAI Realtime or Gemini Live:

```cpp
agent_sdk::realtime::RealtimeOptions rt;
rt.provider = agent_sdk::realtime::RealtimeProvider::OpenAiRealtime;
rt.model = "gpt-4o-realtime-preview";
rt.api_key = "sk-...";

agent_sdk::realtime::RealtimeSession session(rt, tools);
session.connect();
session.send_audio(pcm_bytes);
session.send_video_frame(jpeg_bytes, "image/jpeg");
session.send_text("What is on screen?");
```

Disable via `AGENT_SDK_NO_REALTIME` (or selective `AGENT_SDK_CORE_ONLY` + `AGENT_SDK_ENABLE_REALTIME`).

## OpenTelemetry Tracing & Agent Evals (`telemetry/`, `eval/`)

```cpp
auto exporter = std::make_shared<agent_sdk::telemetry::OtlpHttpSpanExporter>();
auto tracer = std::make_shared<agent_sdk::telemetry::Tracer>(exporter);

agent_sdk::Agent agent = agent_sdk::Agent::Builder()
    .provider(agent_sdk::LlmProvider::OPENAI)
    .model("gpt-4o")
    .tracer(tracer)
    .build();

agent_sdk::eval::EvalSuite suite("regression");
suite.add_metric(std::make_shared<agent_sdk::eval::ContainsMetric>());
suite.add_metric(std::make_shared<agent_sdk::eval::ToolTrajectoryMetric>());
auto report = suite.run(agent);
```

Disable via `AGENT_SDK_NO_TELEMETRY` / `AGENT_SDK_NO_EVALS`.

## Durable Execution & HITL Interrupts (`durable/`)

```cpp
auto store = std::make_shared<agent_sdk::durable::JsonFileCheckpointStore>("./checkpoints.json");
agent_sdk::durable::DurableOptions durable_opts;
durable_opts.store = store;
durable_opts.interrupt_policy.interrupt_before_tools = {"wire_transfer"};
durable_opts.checkpoint_after_every_tool = true;
durable_opts.auto_restore_history = true;

agent_sdk::Agent agent = agent_sdk::Agent::Builder()
    .provider(agent_sdk::LlmProvider::OPENAI)
    .model("gpt-4o")
    .tools(tools)
    .durable(durable_opts) // or .checkpointStore(store, hitl)
    .build();

auto paused = agent.runDurable("thread-42", "Send $50 to Alice");
if (paused.suspended()) {
    agent_sdk::durable::ResumeOptions resume;
    resume.approvals = {
        agent_sdk::durable::ToolApproval::approve(paused.pending_tools.front().id)};
    auto finished = agent.resumeRun("thread-42", resume);
}
```

Disable via `AGENT_SDK_NO_DURABLE` (or selective `AGENT_SDK_CORE_ONLY` + `AGENT_SDK_ENABLE_DURABLE`).

## Structured Outputs & C++17 Schema Reflection (`structured/`)

Bind a C++17 struct directly to provider constrained decoding (`response_format` /
`text.format` / `output_config` / `generationConfig` / `outputConfig` / `format`)
plus deterministic client-side schema validation and bounded automatic retries:

```cpp
struct WeatherReport
{
    std::string city;
    int temperature_c = 0;
    std::string condition;
    std::optional<std::string> advisory;
};

AGENT_SDK_STRUCT(WeatherReport,
    AGENT_SDK_FIELD_DESC(city, "City name"),
    AGENT_SDK_FIELD_DESC(temperature_c, "Temperature in Celsius"),
    AGENT_SDK_FIELD_ENUM(condition, "Sky condition", "sunny", "cloudy", "rainy"),
    AGENT_SDK_FIELD(advisory)
)

const auto res = agent.runStructured<WeatherReport>("user-1", "Weather in Cairo?");
if (res.ok()) {
    std::cout << res.value->city << ": " << res.value->temperature_c << "C\n";
}
```

Raw JSON schemas are supported via `agent.runStructuredJson(user_id, message, schema)` or
by configuring `AgentOptions::model.response_format` / `RunOptions::response_format`
(and the `"response_format"` JSON config key). Zero-field structs use
`AGENT_SDK_EMPTY_STRUCT(Type)`, and self-referential structs (`std::vector<Node>`)
automatically emit `$defs`/`$ref` with bounded deserialization depth.

Disable via `AGENT_SDK_NO_STRUCTURED_OUTPUT` (or selective `AGENT_SDK_CORE_ONLY` + `AGENT_SDK_ENABLE_STRUCTURED_OUTPUT`).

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
agent_sdk_standalone.hpp  copy-and-include single header (all deps embedded)
agent_sdk.hpp             copy-and-include single header (requires json + httplib)
agent_sdk.h               copy-and-include single header (.h legacy name)
include/agent_sdk/        modular public headers
  detail/                 internal utilities (no stability guarantee)
  mcp/                    MCP protocol, client, server, and transports
  memory/                 embeddings, vector/file stores, context compaction
  realtime/               bidirectional OpenAI Realtime & Gemini Live WebSocket sessions
  telemetry/              OpenTelemetry spans & OTLP/HTTP JSON exporter
  eval/                   evaluation suites, deterministic metrics & LLM judges
  durable/                checkpointing, crash recovery, HITL & time-travel
  structured/             ResponseFormat, JSON Schema validator & C++17 SchemaTraits
  providers/              wire-format adapters
third_party/              pinned nlohmann/json and cpp-httplib
tests/                    unit, contract, adversarial, ODR, standalone
examples/                 runnable examples
tools/amalgamate.py       deterministic single-header generator
scripts/verify.sh         one-command verification
```

## License

MIT. See [LICENSE](LICENSE). Vendored dependencies are MIT-licensed and retain
their upstream headers.
