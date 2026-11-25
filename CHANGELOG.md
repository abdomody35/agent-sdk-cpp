# Changelog

All notable changes to this project are documented here.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and
this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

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
