// Copyright 2026 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#pragma once

#include <concepts>
#include <string>
#include <string_view>

namespace fawkes {
namespace detail {

// Stop ordinary lookup here so serializers are found by ADL.
// MSVC rejects valid ADL calls in the requires-expression if this is deleted.
void to_json_string();

template<typename T>
concept has_adl_json_serializer = requires(const T& value) {
    { to_json_string(value) } -> std::same_as<std::string>;
};

struct serialize_json_fn {
    template<has_adl_json_serializer T>
    static std::string operator()(const T& value) {
        return to_json_string(value);
    }
};

} // namespace detail

// Customize with std::string to_json_string(const T&) in T's namespace.
inline constexpr detail::serialize_json_fn serialize_json{};

template<typename T>
concept json_serializable =
    (!std::convertible_to<const T&, std::string_view>) &&
    requires(const T& value) {
        { serialize_json(value) } -> std::same_as<std::string>;
    };

} // namespace fawkes
