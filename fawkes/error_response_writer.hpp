// Copyright 2026 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#pragma once

#include <functional>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <variant>

#include <boost/beast/http/status.hpp>

namespace fawkes {

namespace http = boost::beast::http;

class request;
class response;

namespace errors {

struct request_rejected {
    http::status status;
    std::string_view message;
};

struct route_not_found {
    static constexpr auto status = http::status::not_found;
    std::string_view message;
    std::reference_wrapper<const request> req;
};

struct user_handler_error {
    http::status status;
    std::string_view message;
    std::optional<int> code;
    std::reference_wrapper<const request> req;
};

struct unexpected_error {
    static constexpr auto status = http::status::internal_server_error;
    std::string_view message;
    const request* req{nullptr};
};

} // namespace errors

using error_case = std::variant<errors::request_rejected,
                                errors::route_not_found,
                                errors::unexpected_error,
                                errors::user_handler_error>;

// Starts with the default JSON writer.
class error_response_writer {
public:
    using writer_t = std::move_only_function<void(const error_case&, response&) const>;

    // Throws `std::invalid_argument` if `writer` is empty.
    void set_writer(writer_t writer) {
        if (!writer) {
            throw std::invalid_argument("The error response writer must be non-empty");
        }
        writer_ = std::move(writer);
    }

    void reset() {
        writer_ = &default_write;
    }

    void operator()(const error_case& error, response& resp) const {
        writer_(error, resp);
    }

private:
    static void default_write(const error_case& error, response& resp);

    writer_t writer_{&default_write};
};

} // namespace fawkes
