# Changelog

All notable changes to this project are documented here.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Structured outputs & C++17 struct schema reflection
  (`include/agent_sdk/structured/`): `ResponseFormat` (`Text`, `JsonObject`,
  `JsonSchema`), `"response_format"` JSON config support, provider-native wire
  mapping across all 9 dialects (OpenAI Chat & Azure, OpenAI Responses,
  Anthropic & Vertex Claude, Gemini & Vertex Gemini, Ollama, Cohere, Bedrock),
  `normalize_strict_object_schema`, deterministic `validate_json_schema` (draft
  types, bounds, `enum`/`const`, `anyOf`/`oneOf`/`allOf`, `$ref` cycle guard),
  `SchemaTraits<T>`, ISO C++17 `AGENT_SDK_STRUCT` / `AGENT_SDK_EMPTY_STRUCT` /
  `AGENT_SDK_FIELD*` macros (including recursive struct `$defs`/`$ref` reflection)
  and macro-free `make_struct_descriptor`, `Agent::runStructured<T>` /
  `runStructuredJson` with bounded validation repair retries, and
  `examples/structured_outputs.cpp`.
- Durable execution, state checkpointing, HITL interrupts, and time-travel
  (`include/agent_sdk/durable/`, `StopReason::Suspended`): versioned
  `AgentCheckpoint` snapshots, `InMemoryCheckpointStore`, atomic POSIX
  `0600` `O_EXCL` + `fsync` `JsonFileCheckpointStore`, `InterruptPolicy`,
  `ToolApproval` (`approve`, `edit`, `reject`), `DurableOptions`,
  `Agent::Builder::checkpointStore` / `durable`, `Agent::setDurableOptions`,
  `Agent::runDurable` / `runDurableStream`, `resumeRun`,
  `resumeFromCheckpoint`, `forkFromCheckpoint`, `getCheckpoints`,
  `getCheckpointLineage`, and `examples/durable_agent.cpp`.
- Compile-time feature toggles in `include/agent_sdk/config.hpp`
  (`AGENT_SDK_CORE_ONLY`, `AGENT_SDK_NO_MULTIMODAL`, `AGENT_SDK_NO_MCP`,
  `AGENT_SDK_NO_MEMORY`, `AGENT_SDK_NO_REALTIME`, `AGENT_SDK_NO_TELEMETRY`,
  `AGENT_SDK_NO_EVALS`, `AGENT_SDK_NO_DURABLE`, `AGENT_SDK_NO_STRUCTURED_OUTPUT`,
  `AGENT_SDK_ENABLE_MULTIMODAL`, `AGENT_SDK_ENABLE_MCP`,
  `AGENT_SDK_ENABLE_MEMORY`, `AGENT_SDK_ENABLE_REALTIME`,
  `AGENT_SDK_ENABLE_TELEMETRY`, `AGENT_SDK_ENABLE_EVALS`,
  `AGENT_SDK_ENABLE_DURABLE`, `AGENT_SDK_ENABLE_STRUCTURED_OUTPUT`) honored
  across both modular headers and amalgamated root single headers.
- Built-in OpenTelemetry GenAI tracing & evaluation suite (`include/agent_sdk/telemetry/otel.hpp`,
  `include/agent_sdk/eval/eval.hpp`): RAII spans with 128-bit/64-bit IDs,
  W3C `traceparent` header propagation, privacy-by-default attribute redaction/bounds,
  async/sync `OtlpHttpSpanExporter`, `Agent::Builder::tracer`, `EvalSuite` with
  `ExactMatchMetric`, `ContainsMetric`, `ToolTrajectoryMetric`, `JsonValidMetric`,
  `LatencyBudgetMetric`, `TokenBudgetMetric`, `FunctionMetric`,
  `make_llm_judge_metric`, JSON/Markdown reports, and `examples/telemetry_and_evals.cpp`.
- Bidirectional Realtime Audio/Video WebSocket pipelines
  (`include/agent_sdk/realtime/`): `RealtimeProvider` (`OpenAiRealtime` &
  `GeminiLive`), `HttplibWebSocketTransport` (`ws://`/`wss://` via vendored
  `httplib::ws::WebSocketClient`) with injectable `WebSocketTransport`, wire
  codecs for session init, text turns, PCM/G.711 audio chunks, video/image
  frames, automatic tool execution respecting malformed/unknown-tool
  invariants, bounded event queues, secret redaction, and
  `examples/realtime_session.cpp`.
- Advanced memory, embeddings, and context compaction (`include/agent_sdk/memory/`):
  vector math + `HashEmbeddingProvider` + `OpenAiEmbeddingProvider` +
  `OllamaEmbeddingProvider` + `GeminiEmbeddingProvider` +
  `FunctionEmbeddingProvider`; thread-safe `InMemoryVectorStore` and atomic
  `JsonFileMemoryStore` (hybrid cosine + lexical + importance ranking,
  namespaces, TTL, metadata filtering); turn-safe `ContextCompactor`
  (`SlidingWindow`, `ToolOutputTruncation`, `Summarize`, `Hybrid`, JSON
  `"compaction"` config, `Agent::compactHistory`); and `MemoryManager`
  auto-recall/episodic-extraction hooks + `memory_save`/`memory_search`/
  `memory_delete` tools (`Agent::Builder::memory`), plus
  `examples/memory_and_compaction.cpp`.
- First-class multimodal support (`include/agent_sdk/content.hpp`,
  `detail/base64.hpp`): `ContentPart` builders for images, PDFs/documents,
  audio, URLs, and file URIs; `Agent::run` / `runStream` vector overloads;
  `make_multimodal_tool_result`; and wire serialization across all 9 provider
  dialects (including multimodal tool results and batch-safe companion messages).
- Native Model Context Protocol (MCP) client and server support
  (`include/agent_sdk/mcp/`): JSON-RPC 2.0 protocol types, `StdioMcpTransport`,
  `StreamableHttpMcpTransport` (`Mcp-Session-Id`, `MCP-Protocol-Version`, JSON/SSE),
  `LegacySseMcpTransport` (same-origin endpoint pinning + cancellable close),
  `InProcessMcpTransport`, paginated `McpClient`, `McpToolAdapter`, `McpServer`
  (`add_tool`/`add_resource`/`add_prompt`, `serve_stdio`), `McpHttpServer`
  (loopback `Origin` validation, `400`/`404`/`405` conformance, bounded sessions),
  W3C `detail::SseEventParser`, and `examples/mcp_and_multimodal.cpp`.
- `UNSLOTH` provider preset (`LlmProvider::UNSLOTH`, default base URL
  `http://localhost:8888/v1`, reading `UNSLOTH_STUDIO_AUTH_TOKEN` /
  `UNSLOTH_API_KEY`, with streaming usage enabled).
- Native provider adapters for OpenAI Responses (`OPENAI_RESPONSES`), Google
  Gemini (`GEMINI`, including `thoughtSignature` round-tripping), Azure OpenAI /
  Foundry (`AZURE_OPENAI`), AWS Bedrock ConverseStream (`BEDROCK`, with pure-C++17
  AWS EventStream binary decoding, CRC-32 checks, and built-in SigV4 signing),
  Google Vertex AI (`VERTEX_AI`, routing Gemini and Claude models), and Cohere
  v2 Chat (`COHERE`).
- First-class OpenAI-compatible presets (`OPENAI`, `DEEPSEEK`, `GROQ`, `XAI`,
  `MISTRAL`, `TOGETHER`, `FIREWORKS`, `CEREBRAS`, `PERPLEXITY`, `NVIDIA`,
  `SAMBANOVA`, `GITHUB_MODELS`, `MOONSHOT`, `DASHSCOPE`, `LM_STUDIO`,
  `LLAMA_CPP`, `VLLM`), table-driven `providers/registry.hpp`, `to_string(LlmProvider)`,
  cloud `stream_options.include_usage` support, Mistral 9-char tool-call ID
  normalization, and OpenRouter `reasoning_details` fallback decoding.
- Pluggable custom `ProviderAdapter` (`LlmProvider::CUSTOM`, `Agent` adapter
  constructor, `Agent::Builder::adapter`) and custom `HttpTransport`
  (`Agent::Builder::transport`), plus `CloudOptions` (`options.cloud` and JSON
  config keys), `examples/custom_provider.cpp`, and contract/unit coverage for
  all new providers and crypto/framing utilities.
- Public `agent_sdk::to_string(LogLevel)` helper matching `ErrorCode` and
  `StopReason`.
- CMake options `AGENT_SDK_BUILD_TESTS` and `AGENT_SDK_INSTALL` (defaulting to
  `OFF` when consumed via `add_subdirectory`), plus an `agent_sdk_examples`
  aggregate target used by `make examples`.
- Internal dependency inclusion shims (`detail/json_include.hpp`,
  `detail/httplib_include.hpp`) falling back to `agent_sdk/third_party/` so
  non-CMake installed consumers work with `-I<prefix>/include` alone.
- Regression and distribution tests covering HTTP-only builds
  (`AGENT_SDK_ENABLE_HTTPS=OFF`), isolated copy-and-include root headers
  (`agent_sdk_standalone.hpp`, `agent_sdk.hpp`, `agent_sdk.h`), strict
  `ERROR`/`DONE` invariants, truncated streams, `null` wire fields,
  `max_tool_calls`, `RunOptions` validation, re-entrant hooks, secret
  redaction, and concurrent logging.

### Changed

- Generated single-file copy-and-include headers (`agent_sdk.hpp`, `agent_sdk.h`,
  and `agent_sdk_standalone.hpp`) now live directly at the repository root
  instead of under `single_include/`, replacing the old `agent_sdk.h` forwarding
  stub so any root header can be copied straight into external projects.
- JSON `"provider": "unsloth"` now resolves to `LlmProvider::UNSLOTH` instead of
  `LlmProvider::OPENAI_COMPATIBLE`; `TOGETHER` default base URL updated from
  `https://api.together.xyz/v1` to `https://api.together.ai/v1`; `PERPLEXITY`
  enables `stream_options.include_usage`; optional local API key environment
  variables are read for `LM_STUDIO` (`LM_STUDIO_API_KEY`), `LLAMA_CPP`
  (`LLAMA_API_KEY`), and `VLLM` (`VLLM_API_KEY`).
- JSON `"provider": "openai"` now resolves to `LlmProvider::OPENAI`
  (`https://api.openai.com/v1` with `stream_options.include_usage = true`)
  rather than `LlmProvider::OPENAI_COMPATIBLE` (`include_stream_usage = false`).
  Callers targeting strict local servers that reject `stream_options` should
  use `"OPENAI_COMPATIBLE"` (or `"LM_STUDIO"`, `"LLAMA_CPP"`, `"VLLM"`).
- `OllamaAdapter::build_request` now converts canonical string `tool_calls`
  arguments to JSON objects on the wire instead of storing Ollama-specific
  history in `Agent`.
- `apply_extra_body` recursively merges nested JSON objects (preserving
  `options` fields on Ollama and `thinking` fields on Anthropic).
- `UsageLimits::max_tool_calls` is enforced per tool invocation rather than
  between model iterations, allowing `max_tool_calls=1` turns to finish and
  preventing multi-tool batches from exceeding the budget.
- CMake installs vendored third-party headers into
  `${CMAKE_INSTALL_INCLUDEDIR}/agent_sdk/third_party` and exports the repository
  root in the `agent_sdk` build interface for `agent_sdk.h` consumers.
- `Tool::isTerminalResult` treats boolean `"error": false` as success.

### Fixed

- Provider REST spec conformance fixes across six adapters: Cohere v2 omits
  `tool_choice` for `"auto"` or when no tools are provided; Vertex AI Claude
  endpoints preserve literal `@` in publisher model path segments; Gemini omits
  empty `"parameters"` objects on zero-argument function declarations; Ollama
  includes `"tool_name"` on `role: "tool"` messages; Mistral translates
  `tool_choice = "required"` to `"any"`; and Anthropic `message_start` input
  usage sums cached input tokens (`cache_creation_input_tokens` and
  `cache_read_input_tokens`).
- `ModelSettings::tool_choice` now serializes named tool selections as
  `{"type": "function", "function": {"name": ...}}` (and normalizes `"any"` to
  `"required"`) on OpenAI-compatible and Azure OpenAI Chat Completions
  requests instead of sending an invalid raw string.
- Anthropic `thinking.budget_tokens` is no longer retained or re-injected when
  `extra_body["thinking"]["type"]` overrides `enable_thinking` to `"disabled"`
  or `"adaptive"` without an explicit `budget_tokens`.
- Bounded HTTP timeouts and retry backoffs to `INT_MAX` milliseconds (both at
  construction and in `RunOptions::read_timeout`), clamped `configure_timeouts`,
  and replaced `steady_clock` deadline addition in `sleep_cancellable` with
  elapsed-time comparison to prevent signed overflow and `poll()` wraparound.
- Clamped negative wire token counts and used saturating `int` addition in
  `Usage::add` and all three provider decoders so malformed usage payloads
  cannot overflow or bypass `UsageLimits::max_total_tokens`.
- Registered credential headers injected or rotated by `before_model` hooks for
  redaction.
- Stopped `before_tool` hook chains immediately if a hook rewrites `arguments`
  to a non-object, normalized blocked non-object `invocation.arguments`, and
  sanitized/truncated `UnknownTool` `tool_result["error"]` strings.
- Forwarded `"retryable"` on `ERROR` chunks in legacy `Agent::processMessage`
  and marked generated CMake package version files `ARCH_INDEPENDENT`.
- Anthropic extended thinking (`enable_thinking = true`) captures and replays
  signed `thinking` and `redacted_thinking` blocks across multi-turn tool calls,
  clamps `budget_tokens` below `extra_body["max_tokens"]` overrides, and keeps
  empty user turns intact.
- Non-UTF-8 bytes in user messages, tool outputs, or wire payloads serialize via
  UTF-8 replacement (`safe_json_dump`) instead of poisoning per-user history with
  `InternalError`.
- Strict integer JSON parsing (`require_json_int`) across all `options_from_json`
  integer keys prevents float-cast UB and silent 64-bit wraparound; `temperature`
  and `top_p` reject non-finite values.
- Redaction now covers `Error::tool_signature`, runs before 4096-byte truncation,
  handles single-quoted and JSON-escaped header values, registers credential
  headers from `extra_headers`, and covers `InvalidToolArguments` / blocked tool
  results.
- `before_tool` hook argument rewrites are re-checked for `is_object()`, and
  whitespace-only Anthropic `partial_json` no longer masks invalid `base_input`.
- Re-entrant `Agent::run` / `runStream` inside an active hook or callback is
  rejected cleanly with `ErrorCode::InvalidConfig`.
- Provider endpoint helpers preserve `?query` suffixes and strip `#fragment`;
  `perform_stream` clears redirect-hop capture buffers and classifies `Error::Write`
  timeouts; `perform_send` forwards arbitrary HTTP methods via `client.send(req)`;
  `HttpClient::postStream` guards empty callbacks; `OllamaStreamDecoder::finish()`
  skips flushing `<think` prefixes when `turn_.error` is set; `has_orphan_tool_message`
  and `drop_incomplete_tool_turn` handle empty/malformed `tool_calls` arrays;
  `examples/json_config.cpp` avoids passing nullable `std::getenv` to JSON.
- Heap use-after-free (iterator invalidation) in
  `AnthropicStreamDecoder::finish()` when finalizing unclosed `tool_use` blocks.
- HTTP-only builds without `CPPHTTPLIB_OPENSSL_SUPPORT` (`transport.hpp` and
  conditional `https_test.cpp` in `CMakeLists.txt`).
- Silent coercion of malformed/non-object Anthropic `partial_json` / base
  `input` and Ollama scalar tool `arguments` to `{}` before tool validation.
- Data race between `set_logger()` and `log_message()`.
- Non-2xx response bodies no longer stream into `StreamDecoder` or
  `HttpClient::postStream`.
- Type-safe JSON accessors in stream decoders and history helpers prevent
  `nlohmann::json::type_error` exceptions on `null` or mismatched wire fields.
- Re-entrant hook/callback mutations (`clearHistory`, `clearAllHistories`,
  `addHook`) no longer invalidate references or iterators; an RAII guard ensures
  incomplete tool turns are repaired even if a callback throws.
- Secret redaction and 4096-byte truncation now apply to all error paths
  (including HTTP-200 stream errors and exceptions), `Basic`/`Token`/`ApiKey`/short
  `Authorization` headers, and prefix-overlapping secrets.
- `OpenAiStreamDecoder` no longer overwrites tool call IDs on empty-string
  deltas or clobbers specific stream errors on `finish_reason="error"`.
- `drop_incomplete_tool_turn` now tracks duplicate tool call IDs via
  `std::multiset` and never erases completed later turns.
- Timeout detection includes `httplib::Error::Timeout` and measures idle time
  since the last streamed byte rather than request start.
- `RunOptions` validation runs before mutating history or invoking hooks and
  reports `ErrorCode::InvalidConfig`; constructor validation rejects invalid
  timeouts, retry parameters, usage limits, and negative `max_history_messages`.
- Retry backoff sleeps in short cancellable slices and clamps scaled values
  safely; `after_model` hooks still run when `max_total_tokens` triggers.
- `Usage::add()` checks `other.total_tokens`, URL parsing rejects multi-colon
  unbracketed hosts and non-digit ports, Anthropic preserves usage without
  `message_stop` and emits initial `text` blocks, and `agent_sdk.h` falls back
  to `single_include/` when `include/` is absent.

## [1.0.0] - 2026-11-25

### Added

- Header-only, modular SDK layout under `include/agent_sdk/` with an umbrella
  header and a backward-compatible root `agent_sdk.h`.
- OpenAI-compatible, Ollama, and Anthropic Messages provider adapters with
  streaming decoders, usage parsing, and typed errors.
- Terminal tools: a successful side-effecting tool ends the turn after one model
  request. Failed terminal tools are returned to the model for recovery.
- `Agent::run` / `Agent::runStream` returning a structured `AgentResult` with
  text, thinking, tool invocations, aggregate usage, stop reason, iteration
  count, finish reason, and `std::optional<Error>`.
- `AgentOptions` and `RunOptions` covering iteration limits, loop detection,
  connect/read/write timeouts, bounded retries with backoff, TLS verification,
  history limits, model settings, token/tool budgets, stop conditions,
  `extra_body`, `extra_headers`, `base_url`, and `include_tools_when_empty`.
- Per-run cancellation via `std::shared_ptr<std::atomic<bool>>`, including
  mid-stream cancellation.
- Lifecycle hooks: `before_agent`, `before_model`, `after_model`, `before_tool`
  (allow/deny/rewrite), `after_tool`, and `after_agent`.
- Stop conditions (`has_terminal_tool_success`, `has_tool_call`,
  `max_total_tokens`, `custom`).
- `ToolRegistry`, `FunctionTool`, `makeTool`, and `make_schema` helpers, with
  duplicate/null/empty-name rejection.
- Pair-safe, whole-turn history trimming plus `getHistory`, `setHistory`,
  `clearHistory`, and `clearAllHistories`.
- Configurable logging with a pluggable callback and level filter, silent by
  default, plus `Agent::setLogger` / `Agent::setLogLevel`.
- Secret redaction for registered API keys, bearer tokens, provider key headers,
  and `sk-...` shapes, applied to logs and provider error details.
- Deterministic raw-socket scenario server and a test suite covering unit,
  contract (OpenAI-compatible, Ollama, Anthropic, HTTPS), adversarial,
  concurrency, soak, ODR, and standalone-header scenarios.
- Generated `single_include/agent_sdk.hpp` and
  `single_include/agent_sdk_standalone.hpp`, with `tools/amalgamate.py` and
  drift detection.
- Modern CMake package (`agent_sdk::agent_sdk`) with install/export rules,
  example targets, sanitizer option, and `scripts/verify.sh`.

### Changed

- `HttpClient`, `LogLevel`, and logging helpers moved into `namespace agent_sdk`.
  Define `AGENT_SDK_LEGACY_GLOBAL_NAMES` to import them globally during
  migration.
- Stream state is owned per decoder instance; the `thread_local` partial-line
  buffer was removed, fixing re-entrancy and cross-request corruption.
- Empty tool arrays are omitted unless `include_tools_when_empty` is set.
- The four-argument `Agent` constructor keeps its default 10-iteration limit;
  the limit is now configurable.
- `Agent` is move-only and serializes concurrent runs of the same instance.

### Fixed

- A successful terminal tool no longer triggers an unnecessary follow-up model
  request.
- Malformed tool arguments, non-object JSON, and unknown tools no longer execute
  or silently coerce; they produce structured errors and are fed back to the
  model.
- Tool exceptions now preserve `e.what()` in the returned error and tool result.
- Tool calls are executed whenever present, not only when
  `finish_reason == "tool_calls"`.
- Thinking text is read from both `reasoning` and `reasoning_content`, and from
  ` thinking` / `</think>` tags split across arbitrary chunk boundaries.
- Truncated streams (no completion marker) and empty 200 responses are reported
  as `InvalidResponse` instead of succeeding silently.
- Retries are limited to retryable failures and are skipped after output has
  started streaming.
- History trimming no longer separates assistant `tool_calls` from `tool`
  results or produces conversations starting with an assistant message.
- Provider error bodies are truncated and redacted before being exposed.
- HTTP 2xx statuses other than 200 are accepted.

### Removed

- The unused ReAct-era single-file implementation inside `agent_sdk.h`; the
  header now forwards to the modular implementation.
- `thread_local` streaming buffers and duplicated SSL/plain HTTP code paths.

[Unreleased]: https://github.com/abdomody35/agent-sdk-cpp/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/abdomody35/agent-sdk-cpp/compare/v0.1.0...v1.0.0
