#pragma once
// Lightweight Result<T> — errors are values, never thrown across module boundaries.
// (Avoids the C++23 std::expected dependency so engine-core builds on C++20.)
#include <string>
#include <utility>
#include <variant>

namespace engine {

struct Error {
    std::string module;   // which module produced it
    std::string message;  // human-readable
    int code = 1;
};

template <class T>
class Result {
public:
    static Result ok(T value) { return Result(std::move(value)); }
    static Result err(Error e) { return Result(std::move(e)); }
    static Result err(std::string module, std::string msg, int code = 1) {
        return Result(Error{std::move(module), std::move(msg), code});
    }

    bool has_value() const { return std::holds_alternative<T>(data_); }
    explicit operator bool() const { return has_value(); }

    T& value() { return std::get<T>(data_); }
    const T& value() const { return std::get<T>(data_); }
    const Error& error() const { return std::get<Error>(data_); }

private:
    explicit Result(T v) : data_(std::move(v)) {}
    explicit Result(Error e) : data_(std::move(e)) {}
    std::variant<T, Error> data_;
};

}  // namespace engine
