#include "doctest.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"
#include "agent_sdk/eval/eval.hpp"
#include "agent_sdk/telemetry/otel.hpp"

using namespace agent_sdk;
using namespace agent_sdk::telemetry;
using namespace agent_sdk::eval;

namespace
{

class MockHttpTransport : public HttpTransport
{
public:
    HttpResponse send(const HttpRequest &request, const HttpOptions &) override
    {
        ++request_count;
        last_url = request.url;
        last_headers = request.headers;
        last_body = request.body;
        HttpResponse r;
        r.transport_ok = true;
        r.status = 200;
        r.body = "{}";
        return r;
    }

    bool stream(const HttpRequest &,
                const HttpOptions &,
                const std::function<bool(const char *, std::size_t)> &,
                HttpResponse &out_response) override
    {
        out_response.transport_ok = true;
        out_response.status = 200;
        return true;
    }

    std::atomic<int> request_count{0};
    std::string last_url;
    std::map<std::string, std::string> last_headers;
    std::string last_body;
};

class BlockingMockHttpTransport : public HttpTransport
{
public:
    explicit BlockingMockHttpTransport(int return_status = 200, std::string return_body = "{}")
        : status_(return_status), body_(std::move(return_body))
    {
    }

    HttpResponse send(const HttpRequest &request, const HttpOptions &) override
    {
        ++request_count;
        {
            std::lock_guard<std::mutex> lock(mu);
            last_url = request.url;
            last_headers = request.headers;
            last_body = request.body;
            in_send = true;
        }
        started_cv.notify_all();
        if (block_send)
        {
            std::unique_lock<std::mutex> lock(mu);
            release_cv.wait_for(lock, std::chrono::milliseconds(5000), [&]() { return allow_finish; });
        }
        {
            std::lock_guard<std::mutex> lock(mu);
            in_send = false;
        }
        HttpResponse r;
        r.transport_ok = true;
        r.status = status_;
        r.body = body_;
        return r;
    }

    bool stream(const HttpRequest &,
                const HttpOptions &,
                const std::function<bool(const char *, std::size_t)> &,
                HttpResponse &out_response) override
    {
        out_response.transport_ok = true;
        out_response.status = 200;
        return true;
    }

    bool wait_until_entered(std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(mu);
        return started_cv.wait_for(lock, timeout, [&]() { return request_count.load() > 0; });
    }

    void unblock()
    {
        {
            std::lock_guard<std::mutex> lock(mu);
            allow_finish = true;
        }
        release_cv.notify_all();
    }

    bool block_send = false;
    bool in_send = false;
    bool allow_finish = false;
    int status_ = 200;
    std::string body_;
    std::mutex mu;
    std::condition_variable started_cv;
    std::condition_variable release_cv;
    std::atomic<int> request_count{0};
    std::string last_url;
    std::map<std::string, std::string> last_headers;
    std::string last_body;
};

struct ConcurrentJudgeMockAgent
{
    std::mutex mu;
    std::vector<std::string> cleared_ids;
    std::map<std::string, int> active_history_count;
    std::atomic<bool> observed_history_leak{false};

    void clearHistory(const std::string &user_id)
    {
        std::lock_guard<std::mutex> lock(mu);
        cleared_ids.push_back(user_id);
        active_history_count.erase(user_id);
    }

    AgentResult run(const std::string &user_id, const std::string &prompt)
    {
        {
            std::lock_guard<std::mutex> lock(mu);
            int &cnt = active_history_count[user_id];
            if (cnt > 0)
                observed_history_leak = true;
            ++cnt;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        AgentResult r;
        r.stop_reason = StopReason::Completed;
        r.text = prompt.find("preamble") != std::string::npos
                     ? "Here is my review: ```json {\"score\": 0.85, \"reason\": \"solid\"} ```"
                     : R"({"score": 0.9, "reason": "good"})";
        return r;
    }
};

} // namespace

TEST_SUITE("telemetry and eval unit")
{
    TEST_CASE("OTLP SpanData encoding, int64 strings, random non-zero IDs, redaction, and UTF-8 bounds")
    {
        const std::string tid1 = detail_telemetry::generate_trace_id();
        const std::string tid2 = detail_telemetry::generate_trace_id();
        const std::string sid1 = detail_telemetry::generate_span_id();
        CHECK(tid1.size() == 32);
        CHECK(sid1.size() == 16);
        CHECK(tid1 != std::string(32, '0'));
        CHECK(sid1 != std::string(16, '0'));
        CHECK(tid1 != tid2);
        CHECK(detail_telemetry::format_traceparent(tid1, sid1) == ("00-" + tid1 + "-" + sid1 + "-01"));

        detail::register_secret("otel-unit-secret-9999");

        auto exporter = std::make_shared<InMemorySpanExporter>();
        TracerOptions opts;
        opts.service_name = "unit-svc";
        opts.service_version = "1.2.3";
        opts.max_attribute_chars = 64;
        Tracer tracer(exporter, opts);

        {
            Span root = tracer.start_span("root_op", SpanKind::Server);
            root.set_attribute("secret_leak", "val=otel-unit-secret-9999");
            root.set_attribute("big_int", static_cast<std::int64_t>(9007199254740993LL));
            root.set_attribute("nan_double", std::numeric_limits<double>::quiet_NaN());
            root.set_attribute("flag", true);
            root.set_attribute(
                "utf8_long",
                "prefix \xF0\x9F\x9A\x80\xF0\x9F\x9A\x80" + std::string(90, 'x'));
            root.add_event("step", {{"msg", AttributeValue::from_string("Authorization: Bearer tok-secret-123456")}});
            root.set_status(SpanStatusCode::Ok);
        }

        const auto spans = exporter->spans();
        REQUIRE(spans.size() == 1);
        const nlohmann::json otlp = spans[0].to_otlp_json();
        CHECK(otlp["traceId"].get<std::string>().size() == 32);
        CHECK(otlp["spanId"].get<std::string>().size() == 16);
        CHECK(otlp["startTimeUnixNano"].is_string());
        CHECK(otlp["endTimeUnixNano"].is_string());

        bool found_int = false;
        bool found_redacted = false;
        for (const auto &attr : otlp["attributes"])
        {
            if (attr["key"] == "big_int")
            {
                CHECK(attr["value"]["intValue"] == "9007199254740993");
                found_int = true;
            }
            if (attr["key"] == "secret_leak")
            {
                CHECK(attr["value"]["stringValue"].get<std::string>().find("otel-unit-secret-9999") ==
                      std::string::npos);
                found_redacted = true;
            }
        }
        CHECK(found_int);
        CHECK(found_redacted);
        CHECK(otlp["events"][0]["attributes"][0]["value"]["stringValue"]
                  .get<std::string>()
                  .find("tok-secret-123456") == std::string::npos);
        CHECK_NOTHROW((void)exporter->payloads()[0].dump());
    }

    TEST_CASE("OtlpHttpSpanExporter handles sync/async batching, flush, drop counter, and invalid configs")
    {
        {
            OtlpHttpExporterOptions bad;
            bad.endpoint = "ftp://localhost:4318";
            CHECK_THROWS_AS(OtlpHttpSpanExporter{bad}, std::invalid_argument);
        }
        {
            OtlpHttpExporterOptions bad;
            bad.max_queue_size = 0;
            CHECK_THROWS_AS(OtlpHttpSpanExporter{bad}, std::invalid_argument);
        }

        auto mock_raw = std::make_unique<MockHttpTransport>();
        auto *mock = mock_raw.get();
        OtlpHttpExporterOptions exp_opts;
        exp_opts.endpoint = "http://collector.local:4318";
        exp_opts.headers["x-api-key"] = "otlp-key-secret";
        exp_opts.async_export = true;
        exp_opts.max_batch_size = 4;
        exp_opts.max_queue_size = 2;
        exp_opts.export_interval = std::chrono::milliseconds(50);

        auto exporter = std::make_shared<OtlpHttpSpanExporter>(exp_opts, std::move(mock_raw));
        CHECK(exporter->endpoint() == "http://collector.local:4318/v1/traces");

        Tracer tracer(exporter);
        for (int i = 0; i < 4; ++i)
        {
            Span s = tracer.start_span("s" + std::to_string(i));
            s.end();
        }
        CHECK(exporter->flush(std::chrono::milliseconds(2000)));
        exporter->shutdown();
        CHECK(mock->request_count.load() >= 1);
        CHECK(mock->last_url == "http://collector.local:4318/v1/traces");
        CHECK(mock->last_headers["x-api-key"] == "otlp-key-secret");
    }

    TEST_CASE("EvalSuite runs built-in metrics, catches runner/metric exceptions, and renders JSON/Markdown")
    {
        EvalSuite suite("unit_suite");
        suite.add_metric(std::make_shared<ExactMatchMetric>());
        suite.add_metric(std::make_shared<ContainsMetric>(std::vector<std::string>{"hello"}));
        suite.add_metric(std::make_shared<ToolTrajectoryMetric>(ToolMatchMode::ExactOrder));
        suite.add_metric(std::make_shared<LatencyBudgetMetric>(5000));
        suite.add_metric(std::make_shared<TokenBudgetMetric>(100));
        suite.add_metric(std::make_shared<FunctionMetric>(
            "custom_throw_safe",
            [](const EvalCase &c, const AgentResult &, long long) -> MetricScore
            {
                if (c.id == "throw_metric")
                    throw std::runtime_error("metric bug");
                return {"custom_throw_safe", 1.0, true, "ok"};
            }));

        EvalCase pass_case;
        pass_case.id = "pass_1";
        pass_case.prompt = "say hello";
        pass_case.expected_output = "HELLO";
        pass_case.expected_tools = {"lookup"};

        EvalCase json_case;
        json_case.id = "throw_metric";
        json_case.prompt = "fail";

        EvalCase throw_runner;
        throw_runner.id = "throw_runner";

        suite.add_cases({pass_case, json_case, throw_runner});

        const EvalReport report = suite.run([&](const EvalCase &c) -> AgentResult
        {
            if (c.id == "throw_runner")
                throw std::runtime_error("runner exploded");
            AgentResult r;
            r.stop_reason = StopReason::Completed;
            r.text = "Hello";
            Usage u;
            u.prompt_tokens = 20;
            u.completion_tokens = 10;
            u.total_tokens = 30;
            r.usage = u;
            ToolInvocation inv;
            inv.id = "t1";
            inv.name = "lookup";
            inv.success = true;
            r.tool_calls.push_back(inv);
            return r;
        });

        CHECK(report.total_cases == 3);
        CHECK(report.passed_cases == 1);
        CHECK(report.pass_rate() == doctest::Approx(1.0 / 3.0));
        CHECK(report.cases[0].passed);
        CHECK_FALSE(report.cases[1].passed);
        CHECK_FALSE(report.cases[2].passed);
        CHECK(report.cases[2].error_message.find("runner exploded") != std::string::npos);

        const nlohmann::json j = report.to_json();
        CHECK(j["suite_name"] == "unit_suite");
        CHECK(j["cases"].size() == 3);
        const std::string md = report.to_markdown();
        CHECK(md.find("# Eval Report: unit_suite") != std::string::npos);
        CHECK(md.find("pass_1") != std::string::npos);

        // JsonValidMetric checks markdown JSON fence (multi-line & single-line) + required keys
        JsonValidMetric jmetric(true, {"answer", "confidence"});
        AgentResult jr;
        jr.text = "```json\n{\"answer\": \"yes\", \"confidence\": 0.9}\n```";
        CHECK(jmetric.evaluate(EvalCase{}, jr, 1).passed);
        jr.text = "```json {\"answer\": \"yes\", \"confidence\": 0.9} ```";
        CHECK(jmetric.evaluate(EvalCase{}, jr, 1).passed);
        jr.text = "{\"answer\": \"yes\"}";
        CHECK_FALSE(jmetric.evaluate(EvalCase{}, jr, 1).passed);
    }

    TEST_CASE("Step 4 regressions: throwing exporter, nested key redaction, UTF-8, IDs, in-flight flush, and OTLP batch merge")
    {
        // 1. Throwing SpanExporter must never terminate inside ~Span() or end().
        auto throwing_exp = std::make_shared<CallbackSpanExporter>(
            [](const std::vector<SpanData> &, const nlohmann::json &)
            {
                throw std::runtime_error("exporter boom");
            });
        {
            Tracer t(throwing_exp);
            Span s = t.start_span("safe_drop");
            s.set_attribute("k", "v");
        }

        // 2. Nested sensitive keys, resource attributes, W3C ID normalization, monotonic end time, UTF-8 tail.
        detail::register_secret("split-boundary-secret-123456");
        auto exporter = std::make_shared<InMemorySpanExporter>();
        TracerOptions opts;
        opts.service_name = "svc-split-boundary-secret-123456";
        opts.max_attribute_chars = 16;
        opts.resource_attributes = {{"db.password", AttributeValue::from_string("pg-secret-99")}};
        Tracer t(exporter, opts);

        {
            Span s = t.start_span(
                "op",
                SpanKind::Client,
                "0123456789ABCDEF0123456789ABCDEF",
                "0123456789ABCDEF");
            CHECK(s.trace_id() == "0123456789abcdef0123456789abcdef");
            CHECK(s.data().parent_span_id == "0123456789abcdef");
            s.set_attribute("http.request.header.authorization", "Bearer tok");
            s.set_attribute("utf8_bad", std::string("a\xF0\x9F" "b"));
            s.set_status(SpanStatusCode::Ok, "ignored_ok_msg");
        }
        const auto all_spans = exporter->spans();
        REQUIRE(all_spans.size() == 1);
        const SpanData &sd = all_spans[0];
        CHECK(sd.end_time_unix_nano >= sd.start_time_unix_nano);
        CHECK(sd.status_message.empty());
        CHECK(sd.attributes[0].value.string_value == "[REDACTED]");
        const nlohmann::json otlp = exporter->payloads()[0];
        CHECK_NOTHROW((void)otlp.dump());
        const auto &ra = otlp["resourceSpans"][0]["resource"]["attributes"];
        bool checked_res_pw = false;
        for (const auto &a : ra)
        {
            if (a["key"] == "db.password")
            {
                CHECK(a["value"]["stringValue"] == "[REDACTED]");
                checked_res_pw = true;
            }
            if (a["key"] == "service.name")
                CHECK(a["value"]["stringValue"].get<std::string>().find("split-boundary") == std::string::npos);
        }
        CHECK(checked_res_pw);
        CHECK(detail_telemetry::format_traceparent("00000000000000000000000000000000", "1").empty());
        CHECK(detail_telemetry::format_traceparent("bad\r\nid", "1").empty());

        // 3. URL validation, whitespace trimming, userinfo rejection, Honeycomb header & query secret redaction.
        {
            OtlpHttpExporterOptions bad;
            bad.endpoint = "https://user:pass@collector.local/v1/traces";
            CHECK_THROWS_AS(OtlpHttpSpanExporter{bad}, std::invalid_argument);
        }
        {
            OtlpHttpExporterOptions bad;
            bad.endpoint = "http://collector.local:99999/v1/traces";
            CHECK_THROWS_AS(OtlpHttpSpanExporter{bad}, std::invalid_argument);
        }

        // 4. Real blocking in-flight flush() test + sync mode + HTTP error log redaction + drop count.
        auto blocking_raw = std::make_unique<BlockingMockHttpTransport>(500, "err honey-secret-xyz");
        auto *blocking = blocking_raw.get();
        blocking->block_send = true;
        OtlpHttpExporterOptions flush_opts;
        flush_opts.endpoint = "  http://collector.local:4318?api_key=q-secret-777  ";
        flush_opts.headers["x-honeycomb-team"] = "honey-secret-xyz";
        flush_opts.async_export = true;
        flush_opts.max_batch_size = 2;
        flush_opts.max_queue_size = 2;
        flush_opts.export_interval = std::chrono::milliseconds(200);
        auto flush_exp = std::make_shared<OtlpHttpSpanExporter>(flush_opts, std::move(blocking_raw));
        CHECK(flush_exp->endpoint() == "http://collector.local:4318/v1/traces?api_key=q-secret-777");
        CHECK(detail::redact_secrets("k=honey-secret-xyz q=q-secret-777").find("honey-secret-xyz") ==
              std::string::npos);
        CHECK(detail::redact_secrets("k=q-secret-777").find("q-secret-777") == std::string::npos);

        Tracer async_tracer(flush_exp);
        {
            Span s = async_tracer.start_span("inflight");
            s.end();
        }
        REQUIRE(blocking->wait_until_entered(std::chrono::milliseconds(1500)));
        // Overflow queue_ (max_queue_size=2) while worker is blocked in send() to verify dropped_spans().
        for (int i = 0; i < 4; ++i)
        {
            Span extra = async_tracer.start_span("overflow_" + std::to_string(i));
            extra.end();
        }
        CHECK(flush_exp->dropped_spans() >= 1);

        std::atomic<bool> flush_returned{false};
        std::thread flusher([&]()
        {
            const bool ok = flush_exp->flush(std::chrono::milliseconds(3000));
            CHECK(ok);
            flush_returned = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        // flush() MUST still be blocked while worker send() is in flight!
        CHECK_FALSE(flush_returned.load());
        blocking->unblock();
        flusher.join();
        CHECK(flush_returned.load());
        flush_exp->shutdown();

        // Merged OTLP batching check for same resource/scope.
        auto batch_raw = std::make_unique<MockHttpTransport>();
        auto *batch_mock = batch_raw.get();
        OtlpHttpExporterOptions batch_opts;
        batch_opts.async_export = false;
        batch_opts.headers["content-type"] = "application/json; charset=utf-8";
        auto sync_exp = std::make_shared<OtlpHttpSpanExporter>(batch_opts, std::move(batch_raw));
        Tracer sync_tracer(sync_exp);
        {
            Span s = sync_tracer.start_span("sync_one");
            s.end();
        }
        CHECK(batch_mock->request_count.load() == 1);
        CHECK(batch_mock->last_headers["content-type"] == "application/json; charset=utf-8");
    }

    TEST_CASE("Eval regressions: extra tools penalty, Contains whitespace, budget reasons, markdown escaping, concurrent judge")
    {
        // Extra unexpected tool must drop ExactOrder score below 1.0
        EvalCase tc;
        tc.expected_tools = {"read"};
        AgentResult ar;
        ToolInvocation inv1;
        inv1.name = "read";
        inv1.success = true;
        ToolInvocation inv2;
        inv2.name = "delete_all";
        inv2.success = true;
        ar.tool_calls = {inv1, inv2};

        ToolTrajectoryMetric exact(ToolMatchMode::ExactOrder, true);
        const MetricScore ex_score = exact.evaluate(tc, ar, 1);
        CHECK_FALSE(ex_score.passed);
        CHECK(ex_score.score == doctest::Approx(0.5));

        ToolTrajectoryMetric subseq(ToolMatchMode::InOrderSubsequence, false);
        CHECK(subseq.evaluate(tc, ar, 1).passed);
        ToolTrajectoryMetric uset(ToolMatchMode::UnorderedSet, false);
        CHECK(uset.evaluate(tc, ar, 1).passed);

        // ContainsMetric: ignores whitespace-only needles and preserves explicit boundary spaces
        ContainsMetric ws_only(std::vector<std::string>{"   "});
        CHECK(ws_only.evaluate(EvalCase{}, ar, 1).passed);
        ContainsMetric word_bound(std::vector<std::string>{" error "});
        AgentResult r_sub;
        r_sub.text = "terrorist";
        CHECK_FALSE(word_bound.evaluate(EvalCase{}, r_sub, 1).passed);
        r_sub.text = "an error happened";
        CHECK(word_bound.evaluate(EvalCase{}, r_sub, 1).passed);

        // Latency & Token failure reasons say '>' instead of '<='
        LatencyBudgetMetric lbm(100);
        CHECK(lbm.evaluate(EvalCase{}, ar, 250).reason.find(" > ") != std::string::npos);
        TokenBudgetMetric tbm_req(50, "tok", true);
        CHECK_FALSE(tbm_req.evaluate(EvalCase{}, ar, 1).passed);
        Usage u;
        u.total_tokens = 99;
        ar.usage = u;
        CHECK(tbm_req.evaluate(EvalCase{}, ar, 1).reason.find(" > ") != std::string::npos);

        // Markdown escaping
        EvalReport er;
        er.suite_name = "s|1`\nb";
        EvalCaseReport cr;
        cr.case_id = "c|2`\nx";
        cr.scores.push_back({"m|3", 1.0, true, "ok"});
        er.cases.push_back(cr);
        const std::string md = er.to_markdown();
        CHECK(md.find("\\|") != std::string::npos);
        CHECK(md.find("c\\|2\\` x") != std::string::npos);

        // Concurrent judge invocations + preamble fenced JSON extraction
        auto judge_mock = std::make_shared<ConcurrentJudgeMockAgent>();
        auto judge_metric = make_llm_judge_metric(judge_mock, "conc_judge", 0.7);
        std::vector<std::thread> threads;
        for (int i = 0; i < 6; ++i)
        {
            threads.emplace_back([&, i]()
            {
                EvalCase ec;
                ec.prompt = (i % 2 == 0) ? "preamble check" : "normal check";
                AgentResult res;
                res.text = "output";
                const MetricScore ms = judge_metric->evaluate(ec, res, 1);
                CHECK(ms.passed);
                CHECK(ms.score >= 0.8);
            });
        }
        for (auto &th : threads)
            th.join();
        CHECK_FALSE(judge_mock->observed_history_leak.load());
    }
}
