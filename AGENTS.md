# AGENTS.md

Instructions for any agent (human or AI) working on `agent-sdk-cpp`.

Do this professionally. Use best practices and established conventions. You own
this code: keep it free of duplication, easy to understand, scalable,
maintainable, and rigorous about errors.

## What this repository is

A header-only C++17 SDK for tool-using LLM agents. Public modular headers live in
`include/agent_sdk/`; the generated copy-and-include single headers live at the
repository root (`agent_sdk.hpp`, `agent_sdk.h`, and `agent_sdk_standalone.hpp`). Wire-format adapters live in
`include/agent_sdk/providers/`, internal utilities in
`include/agent_sdk/detail/`. Dependencies are vendored:

- `third_party/nlohmann/json.hpp` — nlohmann/json v3.11.3
- `third_party/httplib.h` — cpp-httplib v0.67.0 (needs OpenSSL >= 3.0 for HTTPS)
- `tests/third_party/doctest.h` — doctest v2.4.11

Never upgrade a vendored dependency casually: check the API differences used by
this project, update the version note here, run the full suite, and commit the
vendor file separately.

## Build, test, verify

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DBUILD_TESTING=ON -DAGENT_SDK_BUILD_EXAMPLES=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# One command for everything, including amalgamation drift:
./scripts/verify.sh
./scripts/verify.sh --release
./scripts/verify.sh --asan       # when the sanitizer runtime is installed
```

The tests are the specification. Do not merge a change with a failing test, and
add a regression test for every bug fix.

## Architecture

Layering, from leaves to root:

1. `config.hpp`, `detail/` — feature-toggle macros and pure utilities: URL parsing,
   Base64/MIME helpers, line buffering, SSE, think tags, strict JSON parsing,
   redaction (note `detail/provider_utils.hpp` bridges Layer 2/3 `content.hpp`
   and `options.hpp` into Layer 4 `providers/*`).
2. `error.hpp`, `types.hpp`, `content.hpp`, `structured/schema.hpp` — `ErrorCode`, `Error`, `Usage`,
   `ToolCall`, `ToolInvocation`, `AgentResult`, `StreamChunk`, `ContentPart`,
   structured `ResponseFormat`, JSON Schema validator, and C++17 `SchemaTraits<T>` reflection.
3. `logging.hpp`, `options.hpp`, `hooks.hpp`, `history.hpp`, `tool.hpp`,
   `transport.hpp` — configuration, lifecycle, tools, HTTP.
4. `provider.hpp`, `providers/*`, `mcp/*`, `memory/*`, `realtime/*`,
   `telemetry/*`, `eval/*`, `durable/*`, `structured/structured.hpp` — build requests,
   decode streams, native MCP JSON-RPC protocol/transports/client/server, embeddings,
   vector/file memory, context compaction, bidirectional realtime WebSocket sessions,
   OpenTelemetry GenAI tracing/OTLP export, evaluation suites/metrics, durable
   execution/checkpointing, and structured output orchestration types.
5. `agent.hpp` — the run loop, durable checkpointing & HITL resume/fork, structured
   output validation/retry loop, hooks, retries, limits, cancellation, MCP, memory &
   telemetry wiring.
6. `agent_sdk.hpp` — modular umbrella header, amalgamated into the root single headers.

Rules:

- A header may only include headers in its own or a lower layer. No cycles.
- Optional module headers (`content.hpp`, `mcp/*`, `memory/*`, `realtime/*`,
  `telemetry/*`, `eval/*`, `durable/*`, `structured/*`) must
  `#include "agent_sdk/config.hpp"` and wrap their entire body (including system
  includes) in `#if AGENT_SDK_HAS_*` so `AGENT_SDK_CORE_ONLY` / `AGENT_SDK_NO_*`
  work identically in modular and amalgamated single-header distributions.
- `detail/` is internal; it has no stability guarantee, but it must still be
  clean and tested.
- All public symbols live in `namespace agent_sdk`. Global names are opt-in via
  `AGENT_SDK_LEGACY_GLOBAL_NAMES`.
- Header-only means everything is `inline` or a template. Never add a `.cpp` to
  the library target.
- No new third-party dependency without a pinned vendored copy and a license
  check.

## Behavioral invariants

Breaking any of these requires a test change and a CHANGELOG entry.

1. **Exactly one `DONE` chunk per run**, including every failure path.
   `ERROR` (when applicable) comes before `DONE`.
2. **A successful terminal tool stops the turn after one model request.** A
   failed terminal tool is fed back to the model as a normal tool result.
3. **Malformed or non-object tool arguments never execute a tool.** The model
   receives a structured error; `success=false` is recorded.
4. **Unknown tools are never executed**; they produce a structured error.
5. **Loop detection runs before `max_iterations`** and reports the canonical
   tool signature.
6. **Streams must be complete.** A stream with no completion marker or no
   payload at all is `InvalidResponse`, not a silent success.
7. **Retries are bounded** and only happen before any output is streamed.
8. **Secrets never reach logs or error details.** Register every API key and
   redact provider error bodies.
9. **Stream state is per-instance.** No `thread_local`, no shared mutable
   buffers, no per-process parser state.
10. **History trimming never splits a turn** and never emits a `tool` message
    without the preceding assistant `tool_calls`.
11. **Empty tool arrays are omitted** unless `include_tools_when_empty`.
12. **The legacy API stays source-compatible**: four-argument `Agent`,
    `processMessage`, `processMessageStream`, root `agent_sdk.h`,
    `Agent::StreamChunk`, `Agent::LlmProvider`.
13. **Default `max_iterations` is 10.** Do not raise it implicitly.

## Adding a provider

1. Implement a `ProviderAdapter` in `include/agent_sdk/providers/<name>.hpp`
   with `build_request` and `create_decoder`.
2. Keep provider-specific wire conversion in that file (or in `detail/` helpers
   it owns). Do not leak provider quirks into `agent.hpp`.
3. Return typed `Error` values from decoders; never throw for wire errors.
4. Emit text, thinking, tool calls, usage, and finish reason.
5. Register the provider in `providers/registry.hpp` and `providers/factory.hpp`
   and document its default base URL and auth variable.
6. Add contract tests to `tests/contract/` using the scenario server. Cover
   normal text, tool calls, terminal tools, usage, malformed chunks, and errors.
7. Update `README.md`, `CHANGELOG.md`, and, if relevant, `examples/`.

## Adding configuration

- Extend `AgentOptions` / `RunOptions` in `options.hpp`; add JSON parsing in
  `detail::options_from_json` in `agent.hpp`; document the key in README.
- Preserve precedence: per-run overrides > agent options > provider defaults.
- Validate at construction (`AgentImpl`) and throw `std::invalid_argument` with
  an actionable message.

## Testing conventions

- One doctest binary; new `tests/**/*.cpp` files must be added to
  `CMakeLists.txt`.
- Use `ScenarioServer` (`tests/support/scenario_server.hpp`) for anything that
  touches the network. Never call a real provider in tests.
- Use `tests/support/protocol_helpers.hpp` for wire fixtures.
- Tests must be deterministic. No sleeps unless testing timeouts, and keep them
  short (tens of milliseconds).
- For a new failure mode, assert the typed `ErrorCode`, the `StopReason`, the
  stream chunks emitted, and the request count where relevant.
- The ODR test links two translation units that both include the umbrella
  header. Keep it that way.
- The standalone and single-header tests copy each root generated header
  (`agent_sdk_standalone.hpp`, `agent_sdk.hpp`, `agent_sdk.h`) into an isolated
  directory without `include/` on the include path. Do not let them acquire the
  modular include path.

## Single-header distribution

After changing anything under `include/` or `third_party/`:

```bash
python3 tools/amalgamate.py
python3 tools/amalgamate.py --check   # must pass in CI
```

Commit the generated root headers (`agent_sdk.hpp`, `agent_sdk.h`, and
`agent_sdk_standalone.hpp`) together with the source change.
Never hand-edit generated headers.

## Style

- C++17, 4-space indentation, braces on their own lines, `snake_case` for
  functions and variables, `PascalCase` for types, `kConstant` only for
  `constexpr` locals.
- Prefer `std::optional`, `std::variant`-free explicit structs, and
  `enum class`. Avoid exceptions for control flow inside the run loop; use
  `Error`.
- Keep functions small and single-purpose. Extract duplicated logic into
  `detail/`.
- Include what you use. Standard headers first, then third-party, then local.
- All exported functions are `inline` or templates.
- Comments explain *why*, not *what*. Keep Doxygen on public API.
- No `using namespace` in headers.
- No `std::endl` outside demo code; use `'\n'`.
- Compile warning-clean under `-Wall -Wextra -Wpedantic`.

## Error handling

- Public constructors: throw `std::invalid_argument` for invalid configuration.
- Runtime: populate `AgentResult::error` with the most specific `ErrorCode`,
  a short message, a detail string, and `retryable` when appropriate.
- Never swallow exceptions silently. Tool exceptions become structured tool
  results; hook exceptions before DONE become `InternalError`; `after_agent`
  exceptions are logged; unknown exceptions become `InternalError`.
- Never include an unbounded provider body in an error. Truncate and redact.

## Security

- Redact secrets at the logging boundary and at the error-detail boundary.
- TLS verification is on by default. Any bypass must be explicit and documented.
- Do not execute tool arguments that failed parsing, and do not coerce arrays or
  scalars into objects.
- Do not log full request bodies at `Info` or below; use `Trace`.

## Commits and changelog

Use Conventional Commits:

```
<type>[optional scope]: <description>

[optional body]

[optional footer(s)]
```

Types: `feat`, `fix`, `docs`, `test`, `refactor`, `build`, `ci`, `chore`,
`perf`, `style`. Examples:

- `feat(provider): add Anthropic Messages adapter`
- `fix(agent): stop after a successful terminal tool`
- `test(adversarial): cover fragmented SSE and resets`

Every user-visible change updates `CHANGELOG.md` under `Unreleased`. Keep one
logical change per commit; do not mix formatting-only edits with behavior.

## Definition of done

- `./scripts/verify.sh` passes (including `--release` when possible).
- New behavior has unit/contract/adversarial coverage.
- Generated headers are regenerated and drift-checked.
- `README.md`, `AGENTS.md`, `CHANGELOG.md`, and examples are updated when the
  public surface changes.
- No new compiler warnings.
- No secrets, credentials, or local paths committed.
