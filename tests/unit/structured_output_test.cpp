#include "doctest.h"

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"
#include "agent_sdk/structured/structured.hpp"

using namespace agent_sdk;
using namespace agent_sdk::structured;

namespace demo_ns
{

struct NestedItem
{
    std::string sku;
    int qty = 0;
};

struct OrderSummary
{
    std::string order_id;
    double total = 0.0;
    std::string status;
    std::vector<NestedItem> items;
    std::optional<std::string> note;
    std::optional<std::string> priority;
};

struct MacroFreePoint
{
    double x = 0.0;
    double y = 0.0;
};

struct TreeNode
{
    std::string label;
    std::vector<TreeNode> children;
    std::optional<int> weight;
};

struct EmptyPayload
{
};

} // namespace demo_ns

AGENT_SDK_STRUCT(
    demo_ns::NestedItem,
    AGENT_SDK_FIELD_DESC(sku, "Stock unit code"),
    AGENT_SDK_FIELD(qty))

AGENT_SDK_STRUCT(
    demo_ns::OrderSummary,
    AGENT_SDK_FIELD(order_id),
    AGENT_SDK_FIELD(total),
    AGENT_SDK_FIELD_ENUM(status, "Order state", "pending", "paid", "shipped"),
    AGENT_SDK_FIELD(items),
    AGENT_SDK_FIELD(note),
    AGENT_SDK_FIELD_ENUM(priority, "Optional priority", "low", "high"))

AGENT_SDK_STRUCT(
    demo_ns::TreeNode,
    AGENT_SDK_FIELD(label),
    AGENT_SDK_FIELD(children),
    AGENT_SDK_FIELD(weight))

AGENT_SDK_EMPTY_STRUCT(demo_ns::EmptyPayload)

namespace agent_sdk
{
namespace structured
{
template <>
struct SchemaTraits<demo_ns::MacroFreePoint>
{
    static const auto &descriptor()
    {
        static const auto d = make_struct_descriptor<demo_ns::MacroFreePoint>(
            "MacroFreePoint",
            make_field("x", &demo_ns::MacroFreePoint::x, "X coordinate"),
            make_field("y", &demo_ns::MacroFreePoint::y, "Y coordinate"));
        return d;
    }
    static std::string schema_name() { return descriptor().schema_name(); }
    static nlohmann::json schema() { return descriptor().schema(); }
    static bool from_json(const nlohmann::json &j, demo_ns::MacroFreePoint &out, std::string &err)
    {
        return descriptor().from_json(j, out, err);
    }
    static nlohmann::json to_json(const demo_ns::MacroFreePoint &v) { return descriptor().to_json(v); }
};
} // namespace structured
} // namespace agent_sdk

TEST_SUITE("structured output unit")
{
    TEST_CASE("ResponseFormat construction, validation, name sanitization, and JSON roundtrip")
    {
        CHECK(sanitize_schema_name("demo_ns::OrderSummary") == "OrderSummary");
        CHECK(sanitize_schema_name("weird name!@#") == "weird_name");
        CHECK(sanitize_schema_name("!!!") == "structured_output");
        CHECK(sanitize_schema_name(std::string(100, 'a')).size() == 64);

        const ResponseFormat t = ResponseFormat::text();
        CHECK_NOTHROW(t.validate());
        CHECK(t.to_json() == nlohmann::json{{"type", "text"}});

        const ResponseFormat jo = ResponseFormat::json_object();
        CHECK_NOTHROW(jo.validate());
        CHECK(ResponseFormat::from_json(jo.to_json()).kind == ResponseFormatKind::JsonObject);

        const ResponseFormat js = ResponseFormat::json_schema(
            "Weather",
            {{"type", "object"}, {"properties", {{"city", {{"type", "string"}}}}}},
            true,
            "City forecast");
        CHECK_NOTHROW(js.validate());
        const ResponseFormat decoded = ResponseFormat::from_json(js.to_json());
        CHECK(decoded.kind == ResponseFormatKind::JsonSchema);
        CHECK(decoded.name == "Weather");
        CHECK(decoded.description == "City forecast");
        CHECK(decoded.strict == true);

        // Flat format parsing
        const ResponseFormat flat = ResponseFormat::from_json(
            {{"type", "json_schema"},
             {"name", "Flat"},
             {"schema", {{"type", "object"}, {"additionalProperties", false}}}});
        CHECK(flat.name == "Flat");

        CHECK_THROWS_AS(ResponseFormat::json_schema("bad name", {{"type", "object"}}).validate(),
                        std::invalid_argument);
        CHECK_THROWS_AS(ResponseFormat::json_schema("ok", nlohmann::json::object()).validate(),
                        std::invalid_argument);
        CHECK_THROWS_AS(ResponseFormat::from_json(nlohmann::json::array()), std::invalid_argument);
    }

    TEST_CASE("normalize_strict_object_schema sets additionalProperties:false, required keys, and nullable optional wrappers")
    {
        const nlohmann::json nested = {
            {"type", "object"},
            {"properties",
             nlohmann::json{
                 {"a", nlohmann::json{{"type", "string"}}},
                 {"b", nlohmann::json{{"type", "boolean"}}}}},
            {"required", nlohmann::json::array({"a"})}};

        const nlohmann::json raw = {
            {"type", "object"},
            {"properties",
             nlohmann::json{
                 {"req_s", nlohmann::json{{"type", "string"}}},
                 {"opt_i", nlohmann::json{{"type", "integer"}}},
                 {"nested", nested}}},
            {"required", nlohmann::json::array({"req_s"})}};

        const nlohmann::json norm = normalize_strict_object_schema(raw);
        CHECK(norm["additionalProperties"] == false);
        CHECK(norm["required"].size() == 3);
        CHECK(norm["properties"]["req_s"] == nlohmann::json{{"type", "string"}});
        REQUIRE(norm["properties"]["opt_i"].contains("anyOf"));
        REQUIRE(norm["properties"]["nested"].contains("anyOf"));
        const nlohmann::json &norm_nested = norm["properties"]["nested"]["anyOf"][0];
        CHECK(norm_nested["additionalProperties"] == false);
        CHECK(norm_nested["required"].size() == 2);
        REQUIRE(norm_nested["properties"]["b"].contains("anyOf"));
    }

    TEST_CASE("extract_json_payload extracts direct, fenced, and prose-wrapped JSON safely")
    {
        nlohmann::json out;
        std::string err;

        CHECK(extract_json_payload(R"(  {"k":1}  )", true, out, err));
        CHECK(out == nlohmann::json{{"k", 1}});

        CHECK(extract_json_payload(
            "Here you go:\n```json\n{\"city\":\"Cairo\",\"temp\":30}\n```\nDone.",
            true, out, err));
        CHECK(out["city"] == "Cairo");

        CHECK_FALSE(extract_json_payload(
            "Only fenced ```json\n{\"a\":1}\n```", false, out, err));

        CHECK(extract_json_payload(
            "Prefix text {\"brace\":\"}\",\"arr\":[1,2]} suffix text", false, out, err));
        CHECK(out["brace"] == "}");
        CHECK(out["arr"].size() == 2);

        CHECK_FALSE(extract_json_payload("no json here", true, out, err));
        CHECK_FALSE(extract_json_payload("   ", true, out, err));
    }

    TEST_CASE("validate_json_schema enforces types, bounds, UTF-8 length, combinators, and $ref cycle guards")
    {
        const nlohmann::json schema = {
            {"type", "object"},
            {"$defs",
             {{"Tag",
               {{"type", "string"}, {"minLength", 2}, {"maxLength", 5}}},
              {"Node",
               {{"type", "object"},
                {"properties",
                 {{"val", {{"type", "integer"}, {"minimum", 0}, {"exclusiveMaximum", 100}}},
                  {"child",
                   {{"anyOf",
                     nlohmann::json::array({{{"$ref", "#/$defs/Node"}}, {{"type", "null"}}})}}}}},
                {"required", nlohmann::json::array({"val"})}}}}},
            {"properties",
             {{"tags",
               {{"type", "array"},
                {"minItems", 1},
                {"maxItems", 3},
                {"uniqueItems", true},
                {"items", {{"$ref", "#/$defs/Tag"}}}}},
              {"mode", {{"enum", nlohmann::json::array({"fast", "safe"})}}},
              {"ver", {{"const", 2}}},
              {"score", {{"type", "number"}, {"minimum", 0}, {"exclusiveMinimum", true}}},
              {"root", {{"$ref", "#/$defs/Node"}}},
              {"choice",
               {{"oneOf",
                 nlohmann::json::array({{{"type", "integer"}}, {{"type", "string"}}})}}}}},
            {"required", nlohmann::json::array({"tags", "mode", "ver"})},
            {"additionalProperties", {{"type", "string"}}}};

        const nlohmann::json valid_doc = {
            {"tags", nlohmann::json::array({"ab", "\xc3\xa9\xc3\xa9"})}, // 2 codepoints in "éé"
            {"mode", "fast"},
            {"ver", 2.0},
            {"score", 0.5},
            {"root", {{"val", 10}, {"child", {{"val", 20}, {"child", nullptr}}}}},
            {"choice", "yes"},
            {"extra_note", "ok"}};

        const ValidationResult ok = validate_json_schema(valid_doc, schema);
        CHECK(ok.valid);
        CHECK(ok.errors.empty());

        // Reject boolean coerced into integer, duplicate uniqueItems (1 == 1.0), wrong extra property type
        nlohmann::json bad = valid_doc;
        bad["root"]["val"] = true;
        bad["tags"] = nlohmann::json::array({"ab", "ab"});
        bad["extra_note"] = 42;
        bad["score"] = 0; // violates Draft-4 exclusiveMinimum: true on minimum: 0
        const ValidationResult bad_res = validate_json_schema(bad, schema);
        CHECK_FALSE(bad_res.valid);
        CHECK(bad_res.errors.size() >= 3);
        CHECK_FALSE(bad_res.summary().empty());

        // Direct $ref cycle (A -> B -> A without descending instance) must terminate with an error.
        const nlohmann::json cyclic_schema = {
            {"$defs",
             {{"A", {{"$ref", "#/$defs/B"}}},
              {"B", {{"$ref", "#/$defs/A"}}}}},
            {"$ref", "#/$defs/A"}};
        const ValidationResult cyc_res = validate_json_schema(nlohmann::json::object(), cyclic_schema);
        CHECK_FALSE(cyc_res.valid);
        CHECK(cyc_res.summary().find("cyclic") != std::string::npos);

        // Boolean schemas
        CHECK(validate_json_schema(123, nlohmann::json(true)).valid);
        CHECK_FALSE(validate_json_schema(123, nlohmann::json(false)).valid);
    }

    TEST_CASE("SchemaTraits primitives, containers, optionals, macro-free descriptors, and AGENT_SDK_STRUCT roundtrip")
    {
        std::string err;

        int iv = 0;
        CHECK_FALSE(SchemaTraits<int>::from_json(nlohmann::json(true), iv, err));
        CHECK_FALSE(SchemaTraits<int>::from_json(nlohmann::json(3.5), iv, err));
        CHECK(SchemaTraits<int>::from_json(nlohmann::json(42.0), iv, err));
        CHECK(iv == 42);

        double dv = 0.0;
        CHECK_FALSE(SchemaTraits<double>::from_json(nlohmann::json(false), dv, err));
        CHECK(SchemaTraits<double>::from_json(nlohmann::json(12.25), dv, err));
        CHECK(dv == doctest::Approx(12.25));

        demo_ns::MacroFreePoint pt;
        CHECK(SchemaTraits<demo_ns::MacroFreePoint>::schema_name() == "MacroFreePoint");
        CHECK(SchemaTraits<demo_ns::MacroFreePoint>::from_json({{"x", 1.5}, {"y", 2.5}}, pt, err));
        CHECK(pt.x == doctest::Approx(1.5));
        CHECK(pt.y == doctest::Approx(2.5));

        const ResponseFormat rf = response_format_for<demo_ns::OrderSummary>();
        CHECK(rf.name == "OrderSummary");
        CHECK(rf.schema["additionalProperties"] == false);
        CHECK(rf.schema["required"].size() == 4); // note & priority are optional

        const nlohmann::json payload = {
            {"order_id", "ORD-100"},
            {"total", 79.5},
            {"status", "paid"},
            {"items", nlohmann::json::array({{{"sku", "ABC"}, {"qty", 2}}})},
            {"note", nullptr},
            {"priority", "high"}};

        const ValidationResult vr = validate_structured_output(payload, rf.schema, true);
        CHECK(vr.valid);

        demo_ns::OrderSummary parsed;
        REQUIRE(SchemaTraits<demo_ns::OrderSummary>::from_json(payload, parsed, err));
        CHECK(parsed.order_id == "ORD-100");
        CHECK(parsed.total == doctest::Approx(79.5));
        CHECK(parsed.status == "paid");
        REQUIRE(parsed.items.size() == 1);
        CHECK(parsed.items[0].sku == "ABC");
        CHECK(parsed.items[0].qty == 2);
        CHECK_FALSE(parsed.note.has_value());
        REQUIRE(parsed.priority.has_value());
        CHECK(*parsed.priority == "high");
        CHECK(SchemaTraits<demo_ns::OrderSummary>::to_json(parsed) == payload);

        // Invalid enum rejected
        nlohmann::json bad_enum = payload;
        bad_enum["status"] = "cancelled";
        CHECK_FALSE(SchemaTraits<demo_ns::OrderSummary>::from_json(bad_enum, parsed, err));

        StructuredOptions sopts;
        sopts.max_validation_retries = -1;
        CHECK_THROWS_AS(sopts.validate(), std::invalid_argument);
    }

    TEST_CASE("Numeric boundary UB safety, unknown fields, recursive structs, empty structs, and json_value format")
    {
        std::string err;

        // 64-bit float-to-int bounds and float narrowing overflow rejection (zero UB)
        std::int64_t i64 = 0;
        CHECK_FALSE(SchemaTraits<std::int64_t>::from_json(nlohmann::json(9223372036854775808.0), i64, err));
        CHECK(SchemaTraits<std::int64_t>::from_json(nlohmann::json(-9223372036854775808.0), i64, err));
        CHECK(i64 == std::numeric_limits<std::int64_t>::min());

        std::uint64_t u64 = 0;
        CHECK_FALSE(SchemaTraits<std::uint64_t>::from_json(nlohmann::json(18446744073709551616.0), u64, err));
        CHECK_FALSE(SchemaTraits<std::uint64_t>::from_json(nlohmann::json(-1.0), u64, err));

        float fv = 0.0f;
        CHECK_FALSE(SchemaTraits<float>::from_json(nlohmann::json(1e308), fv, err));
        CHECK_FALSE(SchemaTraits<float>::from_json(nlohmann::json(-1e308), fv, err));
        CHECK(SchemaTraits<float>::from_json(nlohmann::json(3.5), fv, err));
        CHECK(fv == doctest::Approx(3.5f));

        // Unknown fields rejected in StructDescriptor::from_json
        demo_ns::OrderSummary summary;
        const nlohmann::json with_typo = {
            {"order_id", "ORD-1"},
            {"total", 10.0},
            {"status", "paid"},
            {"items", nlohmann::json::array()},
            {"notes", "misspelled"}};
        CHECK_FALSE(SchemaTraits<demo_ns::OrderSummary>::from_json(with_typo, summary, err));
        CHECK(err.find("unexpected field 'notes'") != std::string::npos);

        // AGENT_SDK_EMPTY_STRUCT accepts empty objects and rejects extra fields
        const nlohmann::json empty_schema = SchemaTraits<demo_ns::EmptyPayload>::schema();
        CHECK(empty_schema["type"] == "object");
        CHECK(empty_schema["properties"] == nlohmann::json::object());
        CHECK(empty_schema["additionalProperties"] == false);
        demo_ns::EmptyPayload emp;
        CHECK(SchemaTraits<demo_ns::EmptyPayload>::from_json(nlohmann::json::object(), emp, err));
        CHECK_FALSE(SchemaTraits<demo_ns::EmptyPayload>::from_json({{"extra", 1}}, emp, err));
        CHECK(SchemaTraits<demo_ns::EmptyPayload>::to_json(emp) == nlohmann::json::object());

        // Recursive struct schema generation via $defs + $ref, normalization, validation, and bounded depth
        const nlohmann::json tree_schema = SchemaTraits<demo_ns::TreeNode>::schema();
        REQUIRE(tree_schema.contains("$defs"));
        REQUIRE(tree_schema["$defs"].contains("TreeNode"));
        CHECK(tree_schema["properties"]["children"]["items"]["$ref"] == "#/$defs/TreeNode");

        const nlohmann::json strict_tree = normalize_strict_object_schema(tree_schema);
        CHECK(strict_tree["$defs"]["TreeNode"]["additionalProperties"] == false);
        CHECK(strict_tree["$defs"]["TreeNode"]["required"].size() == 3);

        const nlohmann::json valid_tree = {
            {"label", "root"},
            {"weight", 5},
            {"children",
             nlohmann::json::array({
                 nlohmann::json{{"label", "leaf-a"}, {"children", nlohmann::json::array()}},
                 nlohmann::json{{"label", "leaf-b"}, {"children", nlohmann::json::array()}, {"weight", nullptr}},
             })}};
        CHECK(validate_structured_output(valid_tree, tree_schema, true).valid);

        demo_ns::TreeNode parsed_tree;
        REQUIRE(SchemaTraits<demo_ns::TreeNode>::from_json(valid_tree, parsed_tree, err));
        CHECK(parsed_tree.label == "root");
        REQUIRE(parsed_tree.children.size() == 2);
        CHECK(parsed_tree.children[0].label == "leaf-a");
        CHECK_FALSE(parsed_tree.children[1].weight.has_value());

        nlohmann::json deep_tree = {{"label", "leaf"}, {"children", nlohmann::json::array()}};
        for (int i = 0; i < 10; ++i)
            deep_tree = {{"label", "n"}, {"children", nlohmann::json::array({deep_tree})}};
        CHECK_FALSE(SchemaTraits<demo_ns::TreeNode>::from_json(deep_tree, parsed_tree, err, 4));
        CHECK(err.find("depth") != std::string::npos);

        // SchemaTraits<nlohmann::json> & ResponseFormat::from_json error check
        const ResponseFormat json_rf = response_format_for<nlohmann::json>();
        CHECK(json_rf.kind == ResponseFormatKind::JsonObject);
        CHECK_THROWS_AS(
            ResponseFormat::from_json({{"type", "json_schema"}, {"json_schema", "bad"}}),
            std::invalid_argument);
    }

    TEST_CASE("Extractor fence desync, citation brackets, linear unclosed braces, and validator precision/UTF-8")
    {
        nlohmann::json out;
        std::string err;

        // Single-line fence must not desync subsequent valid fenced block
        REQUIRE(extract_json_payload(
            "Note: ```inline``` is bad.\n```json\n\"sunny\"\n```", true, out, err));
        CHECK(out == "sunny");

        // Single-line fenced JSON with and without language tag
        REQUIRE(extract_json_payload("```json {\"k\":1}```", true, out, err));
        CHECK(out == nlohmann::json{{"k", 1}});
        REQUIRE(extract_json_payload("```true```", true, out, err));
        CHECK(out == true);

        // Prose citation bracket `[1]` before object payload prefers the object
        REQUIRE(extract_json_payload(
            "According to [1], {\"city\":\"Cairo\"}", false, out, err));
        CHECK(out == nlohmann::json{{"city", "Cairo"}});

        // Pathological unclosed braces stay linear and return false
        CHECK_FALSE(extract_json_payload(std::string(20000, '{'), false, out, err));

        // 64-bit integer comparison accuracy beyond double's 53-bit significand
        const std::int64_t pow2_53 = 9007199254740992LL;
        const std::int64_t pow2_53_plus1 = 9007199254740993LL;
        CHECK(validate_json_schema(pow2_53, {{"const", pow2_53}}).valid);
        CHECK_FALSE(validate_json_schema(pow2_53_plus1, {{"const", pow2_53}}).valid);
        CHECK(validate_json_schema(pow2_53_plus1, {{"minimum", pow2_53_plus1}}).valid);
        CHECK_FALSE(validate_json_schema(pow2_53, {{"minimum", pow2_53_plus1}}).valid);
        CHECK(validate_json_schema(
                  nlohmann::json::array({pow2_53, pow2_53_plus1}),
                  {{"type", "array"}, {"uniqueItems", true}})
                  .valid);

        // OpenAPI nullable:true works with enum/const locally and normalizes to anyOf for strict mode
        const nlohmann::json nullable_enum = {
            {"type", "string"},
            {"nullable", true},
            {"enum", nlohmann::json::array({"fast", "slow"})}};
        CHECK(validate_json_schema(nullptr, nullable_enum).valid);
        CHECK_FALSE(validate_json_schema("invalid", nullable_enum).valid);
        const nlohmann::json strict_nullable = normalize_strict_object_schema(
            {{"type", "object"},
             {"properties", {{"mode", nullable_enum}}},
             {"required", nlohmann::json::array()}});
        CHECK_FALSE(strict_nullable["properties"]["mode"].contains("nullable"));
        REQUIRE(strict_nullable["properties"]["mode"].contains("anyOf"));

        // Bare {"type": "object"} and orig_required extra key preservation
        const nlohmann::json bare_norm = normalize_strict_object_schema({{"type", "object"}});
        CHECK(bare_norm["additionalProperties"] == false);
        CHECK(bare_norm["properties"] == nlohmann::json::object());
        CHECK(bare_norm["required"] == nlohmann::json::array());
        CHECK_FALSE(validate_structured_output({{"extra", 1}}, {{"type", "object"}}, true).valid);

        const nlohmann::json preserved_req = normalize_strict_object_schema(
            {{"type", "object"},
             {"properties", {{"a", {{"type", "string"}}}}},
             {"required", nlohmann::json::array({"a", "legacy_req"})}});
        CHECK(preserved_req["required"] == nlohmann::json::array({"a", "legacy_req"}));

        // Ill-formed UTF-8 bytes must not bypass maxLength
        const nlohmann::json bad_utf8 = nlohmann::json(std::string("\x80\x80\x80\x80"));
        CHECK_FALSE(validate_json_schema(bad_utf8, {{"type", "string"}, {"maxLength", 2}}).valid);
    }
}
