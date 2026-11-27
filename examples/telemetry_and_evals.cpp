#include <iostream>
#include <memory>

#include "agent_sdk/agent_sdk.hpp"

int main()
{
    auto exporter = std::make_shared<agent_sdk::telemetry::InMemorySpanExporter>();
    agent_sdk::telemetry::TracerOptions trace_opts;
    trace_opts.service_name = "demo-service";
    auto tracer = std::make_shared<agent_sdk::telemetry::Tracer>(exporter, trace_opts);

    {
        auto root = tracer->start_span("demo_pipeline");
        root.set_attribute("demo.step", 4);
        root.set_status(agent_sdk::telemetry::SpanStatusCode::Ok);
    }

    agent_sdk::eval::EvalSuite suite("demo_eval");
    suite.add_metric(std::make_shared<agent_sdk::eval::ExactMatchMetric>());
    suite.add_case({"c1", "eval", "2+2?", "4", {}, false, nlohmann::json::object()});
    const auto report = suite.run([](const agent_sdk::eval::EvalCase &)
    {
        agent_sdk::AgentResult r;
        r.text = "4";
        return r;
    });

    std::cout << "Exported spans=" << exporter->spans().size()
              << " eval_passed=" << report.passed_cases << "/" << report.total_cases << '\n';
    return 0;
}
