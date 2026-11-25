/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/types.hpp"

namespace agent_sdk
{

class Tool
{
public:
    virtual ~Tool() = default;

    virtual std::string getName() const = 0;
    virtual std::string getDescription() const = 0;
    virtual nlohmann::json getSchema() const = 0;
    virtual nlohmann::json execute(const nlohmann::json &parameters) = 0;

    /// A successful call to a terminal tool completes the agent turn.
    virtual bool isTerminal() const { return false; }

    /**
     * Decide whether a result from this tool ends the turn.
     *
     * By default a terminal tool is successful unless the result is an object
     * with `"ok": false`, a non-empty `"error"`, or `"success": false`.
     */
    virtual bool isTerminalResult(const nlohmann::json &result) const
    {
        if (!isTerminal())
            return false;

        if (result.is_object())
        {
            if (result.contains("ok") && result["ok"].is_boolean())
                return result["ok"].get<bool>();

            if (result.contains("success") && result["success"].is_boolean())
                return result["success"].get<bool>();

            if (result.contains("error"))
            {
                const auto &error = result["error"];
                if (error.is_boolean())
                    return !error.get<bool>();
                if (!error.is_null())
                {
                    if (error.is_string() && error.get<std::string>().empty())
                        return true;
                    return false;
                }
            }
        }

        return true;
    }
};

/// Convenience tool built from a lambda instead of a subclass.
class FunctionTool : public Tool
{
public:
    using Function = std::function<nlohmann::json(const nlohmann::json &)>;

    FunctionTool(std::string name,
                 std::string description,
                 nlohmann::json parameters_schema,
                 Function function,
                 bool terminal = false)
        : name_(std::move(name)),
          description_(std::move(description)),
          parameters_(std::move(parameters_schema)),
          function_(std::move(function)),
          terminal_(terminal)
    {
        if (!function_)
            throw std::invalid_argument("FunctionTool requires a callable");
    }

    std::string getName() const override { return name_; }
    std::string getDescription() const override { return description_; }

    nlohmann::json getSchema() const override
    {
        return {
            {"type", "function"},
            {"function",
             {{"name", name_},
              {"description", description_},
              {"parameters", parameters_}}}};
    }

    nlohmann::json execute(const nlohmann::json &parameters) override
    {
        return function_(parameters);
    }

    bool isTerminal() const override { return terminal_; }

private:
    std::string name_;
    std::string description_;
    nlohmann::json parameters_;
    Function function_;
    bool terminal_ = false;
};

inline std::shared_ptr<Tool> makeTool(std::string name,
                                      std::string description,
                                      nlohmann::json parameters_schema,
                                      FunctionTool::Function function,
                                      bool terminal = false)
{
    return std::make_shared<FunctionTool>(
        std::move(name), std::move(description), std::move(parameters_schema),
        std::move(function), terminal);
}

inline nlohmann::json make_schema(std::map<std::string, nlohmann::json> properties,
                                  std::vector<std::string> required = {})
{
    nlohmann::json property_object = nlohmann::json::object();
    for (auto &entry : properties)
        property_object[entry.first] = std::move(entry.second);

    nlohmann::json schema = {
        {"type", "object"},
        {"properties", std::move(property_object)}};

    if (!required.empty())
        schema["required"] = std::move(required);

    return schema;
}

/// Owns tools, rejects null/duplicate/empty names, and generates wire schemas.
class ToolRegistry
{
public:
    void add(std::shared_ptr<Tool> tool)
    {
        if (!tool)
            throw std::invalid_argument("tool must not be null");

        std::string name = tool->getName();
        if (name.empty())
            throw std::invalid_argument("tool name must not be empty");

        if (tools_.count(name) != 0)
            throw std::invalid_argument("duplicate tool name: " + name);

        tools_.emplace(std::move(name), std::move(tool));
    }

    void add_all(const std::vector<std::shared_ptr<Tool>> &tools)
    {
        for (const auto &tool : tools)
            add(tool);
    }

    bool contains(const std::string &name) const { return tools_.count(name) != 0; }

    std::shared_ptr<Tool> find(const std::string &name) const
    {
        const auto it = tools_.find(name);
        return it == tools_.end() ? nullptr : it->second;
    }

    const std::map<std::string, std::shared_ptr<Tool>> &all() const { return tools_; }
    std::size_t size() const { return tools_.size(); }
    bool empty() const { return tools_.empty(); }

    nlohmann::json schemas() const
    {
        nlohmann::json result = nlohmann::json::array();
        for (const auto &entry : tools_)
            result.push_back(entry.second->getSchema());
        return result;
    }

private:
    std::map<std::string, std::shared_ptr<Tool>> tools_;
};

} // namespace agent_sdk
