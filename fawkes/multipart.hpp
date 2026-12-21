// Copyright 2026 Zoom Video Communications
// Author: kingsley.chen@zoom.us

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>

namespace fawkes {

class multipart_boundary_parse_error : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

// Extracts the boundary from a multipart/form-data Content-Type field value and decodes
// quoted-pair escapes.
// Throws `multipart_boundary_parse_error` if the field value is malformed or has no valid,
// unique boundary.
[[nodiscard]] std::string parse_multipart_boundary(std::string_view content_type);

class multipart_parse_error : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

// All strings borrow from the body. Parameter values have their surrounding quotes removed,
// but quoted-pair escapes and percent encodings are preserved.
struct form_part {
    std::string_view name;
    // An empty filename is distinct from an absent filename.
    std::optional<std::string_view> filename;
    std::string_view content_type; // Empty when the header is absent.
    std::string_view data;
};

// A non-owning view of multipart/form-data parts, parsed on demand.
// Keep the body and boundary valid and unchanged while iterating.
// The body must outlive any retained parts.
// An empty body yields no parts.
class multipart_view {
    // Each iterator owns its scan state and cached part independently of the view.
    class multipart_iterator {
        enum class scan_state : std::uint8_t {
            initial,
            scanning,
            last, // Closing boundary consumed; current_ is still readable.
            end,
        };

    public:
        using iterator_concept = std::input_iterator_tag;
        using iterator_category = std::input_iterator_tag;
        using value_type = form_part;
        using difference_type = std::ptrdiff_t;
        using reference = const value_type&;
        using pointer = const value_type*;

        // The reference is invalidated by advancing or destroying this iterator.
        [[nodiscard]] reference operator*() const noexcept {
            assert(state_ != scan_state::end);
            return current_;
        }

        [[nodiscard]] pointer operator->() const noexcept {
            assert(state_ != scan_state::end);
            return &current_;
        }

        // Throws `multipart_parse_error` if the next part is malformed.
        multipart_iterator& operator++();

        multipart_iterator operator++(int) {
            auto previous = *this;
            ++*this;
            return previous;
        }

        [[nodiscard]] friend bool operator==(const multipart_iterator& it,
                                             std::default_sentinel_t /*end*/) noexcept {
            return it.state_ == scan_state::end;
        }

    private:
        // The range starts at "--" and includes any trailing CRLF.
        struct boundary_line_match {
            std::size_t match_start;
            std::size_t match_end;
            bool closing;
        };

        multipart_iterator(std::string_view body, std::string_view boundary);

        void advance();

        [[nodiscard]] std::optional<boundary_line_match> match_boundary_line(
            std::string_view body, std::size_t pos) const;

        [[nodiscard]] std::optional<boundary_line_match> next_boundary_line(
            std::string_view body) const;

        [[nodiscard]] std::optional<boundary_line_match> first_boundary_line(
            std::string_view body) const;

        // In scanning, this starts at the next part's headers, after its boundary.
        std::string_view remaining_;
        std::string_view boundary_;
        value_type current_;
        scan_state state_{scan_state::initial};

        friend class multipart_view;
    };

public:
    using iterator = multipart_iterator;
    using const_iterator = iterator;

    // Throws `multipart_parse_error` if the boundary is invalid.
    multipart_view(std::string_view body, std::string_view boundary);

    // Each call starts a new scan for the first part.
    // Throws `multipart_parse_error` if parsing fails.
    [[nodiscard]] iterator begin() const {
        return iterator(body_, boundary_);
    }

    [[nodiscard]] std::default_sentinel_t end() const noexcept {
        return {};
    }

private:
    std::string_view body_;
    std::string_view boundary_;
};

} // namespace fawkes

template<>
inline constexpr bool std::ranges::enable_borrowed_range<fawkes::multipart_view> = true;
