#include "doctest.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"
#include "agent_sdk/structured/structured.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk::structured;
using namespace agent_sdk_test;

struct ContractWeather
{
    std::string city;
    int temp_c = 0;
    std::string condition;
    std::optional<std::string> alert;
};

AGENT_SDK_STRUCT(
    ContractWeather,
    AGENT_SDK_FIELD(city),
    AGENT_SDK_FIELD(temp_c),
    AGENT_SDK_FIELD_ENUM(condition, "Weather condition", "sunny", "cloudy", "rainy"),
    AGENT_SDK_FIELD(alert))

TEST_SUITE("structured output contract")
{
    TEST_CASE("All 9 provider dialects emit native structured output wire fields with RunOptions and extra_body precedence")
    {
        const nlohmann::json raw_schema = {
            {"type", "object"},
            {"properties",
             {{"city", {{"type", "string"}}},
              {"alert", {{"type", "string"}}}}},
            {"required", nlohmann::json::array({"city"})}};

        AgentOptions agent_opts;
        agent_opts.base_url = "https://example.invalid";
        agent_opts.model.response_format =
            ResponseFormat::json_schema("WeatherOut", raw_schema, true, "Forecast");

        const nlohmann::json msgs = {{{"role", "user"}, {"content", "Weather?"}}};
        const nlohmann::json tools = nlohmann::json::array();

        // 1. OpenAI Compatible / OpenAI / Azure OpenAI
        {
            auto openai = detail::make_provider(LlmProvider::OPENAI, "gpt-4o", "sk-test", agent_opts);
            const auto req = openai->build_request(msgs, tools, agent_opts, RunOptions{});
            REQUIRE(req.body.contains("response_format"));
            CHECK(req.body["response_format"]["type"] == "json_schema");
            CHECK(req.body["response_format"]["json_schema"]["name"] == "WeatherOut");
            CHECK(req.body["response_format"]["json_schema"]["strict"] == true);
            CHECK(req.body["response_format"]["json_schema"]["schema"]["additionalProperties"] == false);
            CHECK(req.body["response_format"]["json_schema"]["schema"]["required"].size() == 2);

            AgentOptions azure_opts = agent_opts;
            azure_opts.base_url = "https://myres.openai.azure.com";
            auto azure = detail::make_provider(LlmProvider::AZURE_OPENAI, "gpt-4o", "az-k", azure_opts);
            const auto areq = azure->build_request(msgs, tools, azure_opts, RunOptions{});
            CHECK(areq.body["response_format"]["type"] == "json_schema");
        }

        // 2. OpenAI Responses (and RunOptions::response_format + extra_body precedence)
        {
            auto resp = detail::make_provider(
                LlmProvider::OPENAI_RESPONSES, "gpt-4.1", "sk-test", agent_opts);
            const auto req = resp->build_request(msgs, tools, agent_opts, RunOptions{});
            REQUIRE(req.body.contains("text"));
            CHECK(req.body["text"]["format"]["type"] == "json_schema");
            CHECK(req.body["text"]["format"]["name"] == "WeatherOut");

            RunOptions run_override;
            run_override.response_format = ResponseFormat::json_object();
            const auto oreq = resp->build_request(msgs, tools, agent_opts, run_override);
            CHECK(oreq.body["text"]["format"] == nlohmann::json{{"type", "json_object"}});

            run_override.extra_body["text"] = {{"format", {{"type", "text"}}}};
            const auto ereq = resp->build_request(msgs, tools, agent_opts, run_override);
            CHECK(ereq.body["text"]["format"] == nlohmann::json{{"type", "text"}});
        }

        // 3. Anthropic (JsonSchema + JsonObject) & Vertex AI Claude
        {
            auto anth = detail::make_provider(
                LlmProvider::ANTHROPIC, "claude-sonnet-4-5", "ant-k", agent_opts);
            const auto req = anth->build_request(msgs, tools, agent_opts, RunOptions{});
            REQUIRE(req.body.contains("output_config"));
            CHECK(req.body["output_config"]["format"]["type"] == "json_schema");
            CHECK(req.body["output_config"]["format"]["schema"]["additionalProperties"] == false);

            RunOptions json_mode;
            json_mode.response_format = ResponseFormat::json_object();
            const auto jreq = anth->build_request(msgs, tools, agent_opts, json_mode);
            CHECK_FALSE(jreq.body.contains("output_config"));
            CHECK(jreq.body["system"].get<std::string>().find("valid JSON object only") !=
                  std::string::npos);

            AgentOptions v_opts = agent_opts;
            v_opts.cloud.gcp_project = "proj";
            v_opts.cloud.gcp_location = "us-east5";
            auto v_claude = detail::make_provider(
                LlmProvider::VERTEX_AI, "claude-3-7-sonnet", "tok", v_opts);
            const auto vcreq = v_claude->build_request(msgs, tools, v_opts, RunOptions{});
            CHECK(vcreq.body["output_config"]["format"]["type"] == "json_schema");
        }

        // 4. Gemini & Vertex AI Gemini
        {
            auto gem = detail::make_provider(
                LlmProvider::GEMINI, "gemini-2.5-flash", "g-k", agent_opts);
            const auto greq = gem->build_request(msgs, tools, agent_opts, RunOptions{});
            CHECK(greq.body["generationConfig"]["responseMimeType"] == "application/json");
            CHECK(greq.body["generationConfig"]["responseJsonSchema"]["additionalProperties"] ==
                  false);

            AgentOptions v_opts = agent_opts;
            v_opts.cloud.gcp_project = "proj";
            v_opts.cloud.gcp_location = "us-central1";
            auto v_gem = detail::make_provider(
                LlmProvider::VERTEX_AI, "gemini-2.5-pro", "tok", v_opts);
            const auto vgreq = v_gem->build_request(msgs, tools, v_opts, RunOptions{});
            CHECK(vgreq.body["generationConfig"]["responseMimeType"] == "application/json");
            CHECK(vgreq.body["generationConfig"].contains("responseJsonSchema"));
        }

        // 5. Ollama
        {
            auto ol = detail::make_provider(LlmProvider::OLLAMA, "llama3.2", "", agent_opts);
            const auto oreq = ol->build_request(msgs, tools, agent_opts, RunOptions{});
            CHECK(oreq.body["format"]["type"] == "object");
            RunOptions jo;
            jo.response_format = ResponseFormat::json_object();
            CHECK(ol->build_request(msgs, tools, agent_opts, jo).body["format"] == "json");
        }

        // 6. Cohere
        {
            auto coh = detail::make_provider(LlmProvider::COHERE, "command-a", "coh-k", agent_opts);
            const auto creq = coh->build_request(msgs, tools, agent_opts, RunOptions{});
            CHECK(creq.body["response_format"]["type"] == "json_object");
            CHECK(creq.body["response_format"]["json_schema"]["type"] == "object");
        }

        // 7. AWS Bedrock ConverseStream
        {
            AgentOptions b_opts = agent_opts;
            b_opts.cloud.aws_region = "us-east-1";
            auto br = detail::make_provider(
                LlmProvider::BEDROCK, "anthropic.claude-3-5-sonnet", "", b_opts);
            const auto breq = br->build_request(msgs, tools, b_opts, RunOptions{});
            REQUIRE(breq.body.contains("outputConfig"));
            const auto &jc = breq.body["outputConfig"]["textFormat"]["structure"]["jsonSchema"];
            CHECK(breq.body["outputConfig"]["textFormat"]["type"] == "json_schema");
            CHECK(jc["name"] == "WeatherOut");
            CHECK(nlohmann::json::parse(jc["schema"].get<std::string>())["additionalProperties"] ==
                  false);

            RunOptions jo;
            jo.response_format = ResponseFormat::json_object();
            const auto bjreq = br->build_request(msgs, tools, b_opts, jo);
            CHECK(bjreq.body["system"][0]["text"].get<std::string>().find("valid JSON object only") !=
                  std::string::npos);
        }
    }

    TEST_CASE("runStructured decodes C++ struct after tool call and retries on invalid JSON/schema")
    {
        ScenarioServer server;
        std::atomic<int> call_count{0};
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const nlohmann::json body = nlohmann::json::parse(req.body);
            REQUIRE(body.contains("response_format"));
            CHECK(body["response_format"]["type"] == "json_schema");
            CHECK(body["response_format"]["json_schema"]["name"] == "ContractWeather");

            const int n = call_count.fetch_add(1);
            if (n == 0)
            {
                // First turn calls a weather tool
                conn.write(http_response(
                    200, openai_tool_stream("get_temp", R"({"city":"Cairo"})", "call_w1")));
                return;
            }
            if (n == 1)
            {
                // After tool result, emits malformed JSON (triggers validation retry!)
                conn.write(http_response(
                    200,
                    openai_text_stream("not valid json {", "stop",
                                       {{"prompt_tokens", 10}, {"completion_tokens", 5}, {"total_tokens", 15}})));
                return;
            }
            if (n == 2)
            {
                // Attempt 2: missing required field + wrong enum (triggers second validation retry!)
                const std::string last_user = detail::message_content_text(body["messages"].back());
                CHECK(last_user.find("ContractWeather") != std::string::npos);
                conn.write(http_response(
                    200,
                    openai_text_stream(R"({"city":"Cairo","temp_c":28,"condition":"snowy"})",
                                       "stop",
                                       {{"prompt_tokens", 12}, {"completion_tokens", 8}, {"total_tokens", 20}})));
                return;
            }
            // Attempt 3: valid fenced JSON with null alert
            conn.write(http_response(
                200,
                openai_text_stream(
                    "```json\n{\"city\":\"Cairo\",\"temp_c\":28,\"condition\":\"sunny\",\"alert\":null}\n```",
                    "stop",
                    {{"prompt_tokens", 14}, {"completion_tokens", 6}, {"total_tokens", 20}})));
        });
        server.start();

        auto get_temp = makeTool(
            "get_temp", "Get temperature",
            make_schema({{"city", {{"type", "string"}}}}, {"city"}),
            [](const nlohmann::json &args)
            {
                return nlohmann::json{{"city", args.value("city", "")}, {"temp_c", 28}};
            });

        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("structured-model")
                          .tools({get_temp})
                          .options(fast_options(server.base_url() + "/v1"))
                          .build();

        StructuredOptions sopts;
        sopts.max_validation_retries = 2;
        const StructuredResult<ContractWeather> res =
            agent.runStructured<ContractWeather>("u1", "Weather in Cairo?", sopts);

        REQUIRE(res.ok());
        REQUIRE(res.value.has_value());
        CHECK(res.value->city == "Cairo");
        CHECK(res.value->temp_c == 28);
        CHECK(res.value->condition == "sunny");
        CHECK_FALSE(res.value->alert.has_value());
        CHECK(res.attempts == 3);
        CHECK(res.agent_result.iterations == 4); // 2 iterations on attempt 1 + 1 + 1
        CHECK(res.agent_result.tool_calls.size() == 1);
        REQUIRE(res.agent_result.usage.has_value());
        CHECK(res.agent_result.usage->total_tokens == 55);
    }

    TEST_CASE("runStructuredJson exhaustion, no-retry on HTTP errors/cancel, JSON config response_format, and stream InvalidConfig invariant")
    {
        // 1. Exhaustion -> InvalidResponse
        {
            ScenarioServer server;
            server.set_handler([](const ScenarioRequest &, RawConnection &conn)
            {
                conn.write(http_response(200, openai_text_stream(R"({"wrong":1})")));
            });
            server.start();

            Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {},
                        fast_options(server.base_url() + "/v1"));
            const nlohmann::json schema = {
                {"type", "object"},
                {"properties", {{"id", {{"type", "integer"}}}}},
                {"required", nlohmann::json::array({"id"})}};

            StructuredOptions sopts;
            sopts.max_validation_retries = 1;
            const auto res = agent.runStructuredJson("u1", "Give id", schema, "IdDoc", sopts);
            CHECK_FALSE(res.ok());
            CHECK_FALSE(res.value.has_value());
            CHECK(res.attempts == 2);
            CHECK_FALSE(res.validation_errors.empty());
            REQUIRE(res.agent_result.error.has_value());
            CHECK(res.agent_result.error->code == ErrorCode::InvalidResponse);
        }

        // 2. HTTP 500 stops immediately without validation retries
        {
            ScenarioServer server;
            std::atomic<int> hits{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
            {
                ++hits;
                conn.write(http_response(500, R"({"error":"boom"})", "application/json"));
            });
            server.start();

            Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {},
                        fast_options(server.base_url() + "/v1"));
            StructuredOptions sopts;
            sopts.max_validation_retries = 3;
            const auto res = agent.runStructured<ContractWeather>("u1", "hi", sopts);
            CHECK_FALSE(res.ok());
            CHECK(hits.load() == 1);
            CHECK(res.attempts == 1);
            REQUIRE(res.agent_result.error.has_value());
            CHECK(res.agent_result.error->code == ErrorCode::ServerError);
        }

        // 3. JSON config parses response_format & RunOptions::response_format validation obeys Invariant #1
        {
            const nlohmann::json cfg = {
                {"provider", "OPENAI_COMPATIBLE"},
                {"model", "m"},
                {"base_url", "http://127.0.0.1:1/v1"},
                {"response_format",
                 {{"type", "json_schema"},
                  {"json_schema",
                   {{"name", "CfgOut"},
                    {"schema", {{"type", "object"}, {"additionalProperties", false}}},
                    {"strict", true}}}}}};
            Agent cfg_agent(cfg, {});
            REQUIRE(cfg_agent.options().model.response_format.has_value());
            CHECK(cfg_agent.options().model.response_format->name == "CfgOut");

            RunOptions bad_ro;
            bad_ro.response_format = ResponseFormat::json_schema("bad name", {{"type", "object"}});
            std::vector<StreamChunk::Type> chunks;
            const AgentResult sres = cfg_agent.runStream(
                "u1", "hi", [&](const StreamChunk &c) { chunks.push_back(c.type); }, bad_ro);
            CHECK_FALSE(sres.ok());
            REQUIRE(sres.error.has_value());
            CHECK(sres.error->code == ErrorCode::InvalidConfig);
            CHECK(chunks == std::vector<StreamChunk::Type>{StreamChunk::ERROR, StreamChunk::DONE});
        }
    }

    TEST_CASE("TerminalTool, StopCondition, preamble text, cumulative UsageLimits, precedence overrides, nlohmann::json, and redaction")
    {
        const nlohmann::json weather_schema = {
            {"type", "object"},
            {"properties", {{"city", {{"type", "string"}}}}},
            {"required", nlohmann::json::array({"city"})}};

        // 1. TerminalTool obeys Behavioral Invariant #2 (1 HTTP request, no validation retries)
        {
            ScenarioServer server;
            std::atomic<int> hits{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
            {
                ++hits;
                conn.write(http_response(
                    200, openai_tool_stream("submit_final", R"({"ok":true})", "call_term")));
            });
            server.start();

            auto term = makeTool(
                "submit_final", "Finish turn",
                make_schema({{"ok", {{"type", "boolean"}}}}, {"ok"}),
                [](const nlohmann::json &) { return nlohmann::json{{"done", true}}; },
                true);

            Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {term},
                        fast_options(server.base_url() + "/v1"));
            StructuredOptions sopts;
            sopts.max_validation_retries = 3;
            const auto res = agent.runStructured<ContractWeather>("u1", "Finish", sopts);
            CHECK(hits.load() == 1);
            CHECK(res.attempts == 1);
            CHECK(res.agent_result.ok());
            CHECK(res.agent_result.stop_reason == StopReason::TerminalTool);
            CHECK_FALSE(res.ok()); // StopReason::TerminalTool stops without triggering repair retries
        }

        // 1b. StopCondition stops without triggering repair retries
        {
            ScenarioServer server;
            std::atomic<int> hits{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
            {
                ++hits;
                conn.write(http_response(200, openai_text_stream("not json at all")));
            });
            server.start();

            AgentOptions stop_opts = fast_options(server.base_url() + "/v1");
            stop_opts.stop_conditions.push_back(
                [](const StopContext &) { return true; });
            Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {}, stop_opts);
            StructuredOptions sopts;
            sopts.max_validation_retries = 3;
            const auto res = agent.runStructured<ContractWeather>("u1", "Stop", sopts);
            CHECK(hits.load() == 1);
            CHECK(res.attempts == 1);
            CHECK(res.agent_result.ok());
            CHECK(res.agent_result.stop_reason == StopReason::StopCondition);
            CHECK_FALSE(res.ok());
        }

        // 2. Iteration-1 preamble text alongside tool call does not pollute iteration-2 JSON extraction
        {
            ScenarioServer server;
            std::atomic<int> hits{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
            {
                const int n = hits.fetch_add(1);
                if (n == 0)
                {
                    const std::string body =
                        sse(nlohmann::json{
                            {"choices",
                             nlohmann::json::array({{{"index", 0},
                                                     {"delta",
                                                      {{"content", "Checking source [1] {\"stale\":1}... "},
                                                       {"tool_calls",
                                                        nlohmann::json::array(
                                                            {{{"index", 0},
                                                              {"id", "call_p1"},
                                                              {"type", "function"},
                                                              {"function",
                                                               {{"name", "lookup"},
                                                                {"arguments", R"({"city":"Cairo"})"}}}}})}}},
                                                     {"finish_reason", "tool_calls"}}})}}) +
                        sse_done();
                    conn.write(http_response(200, body));
                    return;
                }
                conn.write(http_response(
                    200, openai_text_stream(R"({"city":"Cairo","temp_c":31,"condition":"sunny"})")));
            });
            server.start();

            auto lookup = makeTool(
                "lookup", "Lookup", make_schema({{"city", {{"type", "string"}}}}, {"city"}),
                [](const nlohmann::json &) { return nlohmann::json{{"temp_c", 31}}; });

            Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {lookup},
                        fast_options(server.base_url() + "/v1"));
            StructuredOptions sopts;
            sopts.max_validation_retries = 0;
            const auto res = agent.runStructured<ContractWeather>("u1", "Weather?", sopts);
            REQUIRE(res.ok());
            CHECK(hits.load() == 2);
            CHECK(res.attempts == 1);
            CHECK(res.value->city == "Cairo");
            CHECK(res.value->condition == "sunny");
        }

        // 3. UsageLimits::max_total_tokens & max_tool_calls enforced cumulatively across retries
        {
            ScenarioServer server;
            std::atomic<int> hits{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
            {
                const int n = hits.fetch_add(1);
                if (n == 0)
                {
                    conn.write(http_response(
                        200,
                        openai_text_stream("bad json", "stop",
                                           {{"prompt_tokens", 30}, {"completion_tokens", 30}, {"total_tokens", 60}})));
                    return;
                }
                conn.write(http_response(
                    200,
                    openai_text_stream(R"({"city":"Cairo","temp_c":25,"condition":"cloudy"})", "stop",
                                       {{"prompt_tokens", 30}, {"completion_tokens", 30}, {"total_tokens", 60}})));
            });
            server.start();

            AgentOptions opts = fast_options(server.base_url() + "/v1");
            opts.usage_limits.max_total_tokens = 100;
            Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {}, opts);

            StructuredOptions sopts;
            sopts.max_validation_retries = 2;
            const auto res = agent.runStructured<ContractWeather>("u1", "Weather?", sopts);
            CHECK_FALSE(res.ok());
            CHECK(hits.load() == 2);
            REQUIRE(res.agent_result.error.has_value());
            CHECK(res.agent_result.error->code == ErrorCode::UsageLimitReached);
            REQUIRE(res.agent_result.usage.has_value());
            CHECK(res.agent_result.usage->total_tokens == 120);
        }

        {
            ScenarioServer server;
            std::atomic<int> hits{0};
            server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
            {
                const int n = hits.fetch_add(1);
                if (n == 0)
                    conn.write(http_response(200, openai_tool_stream("ping", R"({})", "c1")));
                else if (n == 1)
                    conn.write(http_response(200, openai_text_stream("invalid json")));
                else
                    conn.write(http_response(200, openai_tool_stream("ping", R"({})", "c2")));
            });
            server.start();

            auto ping = makeTool("ping", "Ping", make_schema({}),
                                 [](const nlohmann::json &) { return nlohmann::json{{"ok", true}}; });
            AgentOptions opts = fast_options(server.base_url() + "/v1");
            opts.usage_limits.max_tool_calls = 1;
            Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {ping}, opts);

            StructuredOptions sopts;
            sopts.max_validation_retries = 2;
            const auto res = agent.runStructured<ContractWeather>("u1", "Ping", sopts);
            CHECK_FALSE(res.ok());
            REQUIRE(res.agent_result.error.has_value());
            CHECK(res.agent_result.error->code == ErrorCode::UsageLimitReached);
        }

        // 4. extra_body vs RunOptions::response_format precedence + tagged-union replacement + use_provider_response_format=false
        {
            AgentOptions aopts;
            aopts.base_url = "https://example.invalid";
            aopts.model.response_format = ResponseFormat::json_schema("AgentFmt", weather_schema);
            aopts.extra_body["response_format"] = {{"type", "json_object"}};

            auto openai = detail::make_provider(LlmProvider::OPENAI, "gpt-4o", "sk", aopts);
            const nlohmann::json msgs = {{{"role", "user"}, {"content", "hi"}}};
            const nlohmann::json tools = nlohmann::json::array();

            // options.extra_body overrides options.model.response_format when run_options is unset
            CHECK(openai->build_request(msgs, tools, aopts, RunOptions{}).body["response_format"] ==
                  nlohmann::json{{"type", "json_object"}});

            // run_options.response_format overrides options.extra_body
            RunOptions ro_schema;
            ro_schema.response_format = ResponseFormat::json_schema("RunFmt", weather_schema);
            const auto s_req = openai->build_request(msgs, tools, aopts, ro_schema);
            CHECK(s_req.body["response_format"]["json_schema"]["name"] == "RunFmt");

            // run_options.response_format = Text clears agent response_format & options.extra_body
            RunOptions ro_text;
            ro_text.response_format = ResponseFormat::text();
            CHECK_FALSE(openai->build_request(msgs, tools, aopts, ro_text).body.contains("response_format"));

            // run_options.extra_body replaces tagged response_format cleanly without stale keys
            AgentOptions aopts_schema;
            aopts_schema.base_url = "https://example.invalid";
            aopts_schema.model.response_format = ResponseFormat::json_schema("AgentFmt", weather_schema);
            RunOptions ro_extra;
            ro_extra.extra_body["response_format"] = {{"type", "json_object"}};
            const auto rep = openai->build_request(msgs, tools, aopts_schema, ro_extra);
            CHECK(rep.body["response_format"] == nlohmann::json{{"type", "json_object"}});
            CHECK_FALSE(rep.body["response_format"].contains("json_schema"));

            // OpenAI Responses text.format replacement leaves no stale name/schema/strict
            auto resp = detail::make_provider(LlmProvider::OPENAI_RESPONSES, "gpt-4.1", "sk", aopts_schema);
            RunOptions ro_resp;
            ro_resp.extra_body["text"] = {{"format", {{"type", "text"}}}};
            const auto rrep = resp->build_request(msgs, tools, aopts_schema, ro_resp);
            CHECK(rrep.body["text"]["format"] == nlohmann::json{{"type", "text"}});

            // use_provider_response_format = false must NOT leak options.model.response_format
            ScenarioServer server;
            nlohmann::json seen_body;
            server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
            {
                seen_body = nlohmann::json::parse(req.body);
                conn.write(http_response(200, openai_text_stream(R"({"any":"json","n":7})")));
            });
            server.start();

            AgentOptions leak_opts = fast_options(server.base_url() + "/v1");
            leak_opts.model.response_format = ResponseFormat::json_schema("LeakSchema", weather_schema);
            Agent leak_agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {}, leak_opts);
            StructuredOptions no_pf;
            no_pf.use_provider_response_format = false;
            const auto json_res = leak_agent.runStructured<nlohmann::json>("u1", "hi", no_pf);
            REQUIRE(json_res.ok());
            CHECK(json_res.value->at("n") == 7);
            CHECK_FALSE(seen_body.contains("response_format"));

            // runStructured<nlohmann::json> with use_provider_response_format=true sends json_object
            seen_body = nlohmann::json();
            StructuredOptions with_pf;
            with_pf.use_provider_response_format = true;
            const auto json_pf_res = leak_agent.runStructured<nlohmann::json>("u1", "hi", with_pf);
            REQUIRE(json_pf_res.ok());
            CHECK(json_pf_res.value->at("any") == "json");
            CHECK(seen_body["response_format"] == nlohmann::json{{"type", "json_object"}});
        }

        // 5. Secret redaction across validation_errors (both path and message)
        {
            ScenarioServer server;
            server.set_handler([](const ScenarioRequest &, RawConnection &conn)
            {
                conn.write(http_response(
                    200,
                    openai_text_stream(
                        R"({"city":"Cairo","temp_c":22,"condition":"sk-secretvalue12345","sk-secretvalue12345":1})")));
            });
            server.start();

            Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "", {},
                        fast_options(server.base_url() + "/v1"));
            StructuredOptions sopts;
            sopts.max_validation_retries = 0;
            sopts.run_options.extra_headers["Authorization"] = "Bearer sk-secretvalue12345";
            const auto res = agent.runStructured<ContractWeather>("u1", "Weather?", sopts);
            CHECK_FALSE(res.ok());
            for (const auto &ve : res.validation_errors)
            {
                CHECK(ve.path.find("sk-secretvalue12345") == std::string::npos);
                CHECK(ve.message.find("sk-secretvalue12345") == std::string::npos);
            }
            if (res.agent_result.error)
                CHECK(res.agent_result.error->detail.find("sk-secretvalue12345") == std::string::npos);
        }
    }
}
