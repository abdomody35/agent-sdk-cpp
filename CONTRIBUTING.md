# Contributing to agent-sdk-cpp

**Your contributions are welcome and appreciated!**
Thank you for your interest in contributing to agent-sdk-cpp! This document provides guidelines and information for contributors.

## Table of Contents

- [Getting Started](#getting-started)
- [Development Setup](#development-setup)
- [Building and Testing](#building-and-testing)
- [Code Style Guidelines](#code-style-guidelines)
- [Development Workflow](#development-workflow)
- [Documentation](#documentation)
- [Submitting Changes](#submitting-changes)
- [Code Review Process](#code-review-process)
- [Reporting Issues](#reporting-issues)
- [Community Guidelines](#community-guidelines)

## Getting Started

### Prerequisites

- C++ compiler with C++17 support or later
- CMake (for building examples and tests, version 3.10+)
- Git

### Dependencies

The library depends on the following header-only libraries:

- **[nlohmann/json](https://github.com/nlohmann/json)** - JSON for Modern C++
- **[cpp-httplib](https://github.com/yhirose/cpp-httplib)** - A C++ header-only HTTP/HTTPS library

For SSL/TLS support with HTTPS requests, compile with `CPPHTTPLIB_OPENSSL_SUPPORT` defined.

## Development Setup

1. **Clone the repository:**

   ```bash
   git clone https://github.com/abdomody35/agent-sdk-cpp.git
   cd agent-sdk-cpp
   ```

2. **Install dependencies:**

   **Manual installation:**

   - Download `json.hpp` from [nlohmann/json releases](https://github.com/nlohmann/json/releases)
   - Download `httplib.h` from [cpp-httplib releases](https://github.com/yhirose/cpp-httplib/releases)
   - Place both headers in a location accessible to your include path

   or follow the guide of each dependency

3. **Set up your development environment:**

   Create a simple test file to verify setup:

   ```cpp
   #include "agent_sdk.h"

   int main() {
       // Your test code here
       return 0;
   }
   ```

   Compile with:

   ```bash
   g++ -std=c++17 -I/path/to/dependencies test.cpp -o test
   ```

## Building and Testing

### Header-Only Library

agent-sdk-cpp is a header-only library, meaning:

- No separate compilation step is required for the library itself
- Include `agent_sdk.h` directly in your projects
- All functionality is contained in the single header file

### Examples and Tests

While the library itself is header-only, you may want to build examples or tests:

1. **Create a CMakeLists.txt for examples:**

   ```cmake
    cmake_minimum_required(VERSION 3.10)
    project(agent-sdk-examples)

    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)

    # Find dependencies
    find_package(nlohmann_json REQUIRED)
    find_package(OpenSSL REQUIRED) # if you enable ssl

    # Include directories
    include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}
    )

    # Define Macros
    target_compile_definitions(travelai PRIVATE
        CPPHTTPLIB_OPENSSL_SUPPORT      # enable ssl
        AGENT_SDK_ENABLE_LOGGING        # enable logging
        AGENT_SDK_LOGGING_LEVEL=1     # optional: configure logging level (1 = debug)
    )

    # Link Libraries
    target_link_libraries(example PRIVATE
        nlohmann_json::nlohmann_json
        OpenSSL::SSL        # if you enable ssl
        OpenSSL::Crypto     # if you enable ssl
    )

    # Build example
    add_executable(example example.cpp)
   ```

2. **Compile examples:**

   ```bash
   mkdir build && cd build
   cmake ..
   make
   ```

### Testing

Currently, the project does not have an automated test suite. When contributing:

1. Test your changes with real usecases
2. Ensure backward compatibility
3. Test with different compilers if possible
4. Verify that examples still compile and work

### Integration Testing

Since this is an LLM agent library, consider testing:

- Integration with Ollama (local setup)
- Integration with OpenRouter API
- Tool execution functionality
- Streaming vs non-streaming responses
- Error handling scenarios

## Code Style Guidelines

### C++ Standards

- Use C++17 as the minimum standard (the library uses features like `std::optional`, smart pointers, lambdas)
- Prefer modern C++ idioms and the standard library
- Use `auto` when it improves readability and type is obvious from context

### Naming Conventions

- **Types** (classes, structs, enums, type aliases): PascalCase (`HttpClient`, `AgentBuilder`)
- **Functions and methods**: camelCase (`getName()`, `processMessage()`)
- **Variables**: snake_case (`user_id`, `system_prompt`)
- **Constants**: UPPER_SNAKE_CASE (`AGENT_SDK_ENABLE_LOGGING`)
- **Private member variables**: snake*case with trailing underscore (`model*`)

### Code Organization

- **Include guards**: Use `#pragma once`
- **Namespaces**: Use the `agent_sdk` namespace for all public APIs
- **Internal implementation**: Use `detail` namespace for internal utilities
- **Class organization**: Public interface first, then protected, then private
- **One class/function per responsibility**

### Documentation Style

- Use Doxygen-style comments for all public APIs
- Document parameters, return values, and exceptions
- Include usage examples in class-level documentation
- Keep comments up-to-date with code changes

### Error Handling

- Use exceptions sparingly - prefer returning `std::optional<T>` or error codes
- Log errors appropriately using the library's logging system when enabled
- Document exception safety guarantees
- Fail fast on invalid input parameters

### Const-Correctness

- Mark methods `const` when they don't modify the object
- Use `const` references for parameters when possible
- Return `const` references when appropriate

### Header Organization

```cpp
/*
 *  Copyright notice and license
 */

#pragma once

// System includes (C++ standard library)
#include <string>
#include <vector>

// External libraries
#include <nlohmann/json.hpp>
#include <httplib.h>

// Macros and preprocessor defines
#define AGENT_SDK_ENABLE_LOGGING

// Forward declarations (if needed)

// Types and classes
namespace agent_sdk {
    class Agent {
        // Implementation
    };
}
```

## Development Workflow

### Branching Strategy

- `main`: Production-ready code, should always be stable
- `dev`: Integration branch for features
- Feature branches: `feat/descriptive-name`
- Bug fixes: `bug/issue-description`
- Hotfixes: `fix/critical-bug`

### Commit Guidelines

Follow conventional commits:

```bash
type(scope): description

[optional body]

[optional footer]
```

Types:

- `feat`: New features
- `fix`: Bug fixes
- `docs`: Documentation changes
- `style`: Code style changes (formatting, etc.)
- `refactor`: Code refactoring
- `test`: Testing related changes
- `chore`: Maintenance tasks

Examples:

```bash
feat: add streaming support for OpenRouter API
fix(logging): resolve timestamp format issue on Windows
docs: update installation instructions
```

### Pull Request Process

1. **Create a feature branch:**

   ```bash
   git checkout -b feature/your-feature-name
   ```

2. **Make your changes:**

   - Write clean, well-documented code
   - Test thoroughly
   - Update documentation if needed

3. **Commit your changes:**

   ```bash
   git add .
   git commit -m "feat: add amazing new feature"
   ```

4. **Push and create PR:**

   ```bash
   git push origin feat/your-feature-name
   ```

5. **PR Template:**
   Include in your PR description:
   - What changes were made and why
   - How to test the changes
   - Any breaking changes

## Documentation

### Updating Documentation

- Keep docstrings in sync with code changes
- Update this CONTRIBUTING.md for process changes
- Add code examples for new functionality
- Document any new dependencies or requirements

### Documentation Tools

Currently using Doxygen-style comments. To generate docs (if set up):

```bash
# If using Doxygen
doxygen Doxyfile
```

## Submitting Changes

### Checklist for Contributions

Before submitting your changes, ensure:

- [ ] Code compiles without warnings
- [ ] Follows the code style guidelines
- [ ] Includes appropriate documentation
- [ ] Has been tested manually
- [ ] Doesn't break existing functionality
- [ ] Commit messages follow conventional format
- [ ] Changes include tests if applicable

### Types of Contributions

- **Bug fixes**: Fix existing issues
- **Features**: Add new functionality
- **Documentation**: Improve docs or examples
- **Tests**: Add test coverage
- **Performance**: Optimize existing code
- **Tooling**: Improve build system or development workflow

## Code Review Process

### Review Guidelines

- All changes require review before merging
- Reviewers should check for:
  - Code quality and style compliance
  - Correctness and edge cases
  - Documentation completeness
  - Performance implications
  - Security considerations

### Addressing Feedback

- Be open to constructive criticism
- Explain your reasoning when defending decisions
- Make requested changes or provide justification for not making them
- Keep discussions civil and focused on the code

## Reporting Issues

### Bug Reports

When reporting bugs, include:

- **Steps to reproduce**: Clear, numbered steps
- **Expected behavior**: What should happen
- **Actual behavior**: What actually happens
- **Environment**: OS, compiler, dependency versions
- **Code snippets**: Minimal code to reproduce the issue
- **Logs**: Any relevant log output

### Feature Requests

For new features:

- **Use case**: Why do you need this feature?
- **Proposed solution**: How should it work?
- **Alternatives**: What other approaches have you considered?
- **Additional context**: Any other relevant information

## Community Guidelines

### Code of Conduct

- Be respectful and inclusive
- Focus on constructive feedback
- Help newcomers learn and contribute
- Maintain professional communication
- Respect differing opinions

### Getting Help

- Check existing issues and documentation first
- Use clear, descriptive titles for issues
- Be patient when waiting for responses
- Help others when possible

---

## Questions?

If you have questions about contributing, feel free to:

- Open a [GitHub issue](https://github.com/abdomody35/agent-sdk-cpp/issues) with your question
- Check the existing issues for similar questions
- Review the codebase and examples for guidance
