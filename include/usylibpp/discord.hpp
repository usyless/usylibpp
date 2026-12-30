#pragma once

#include "aliases.hpp" // IWYU pragma: export
#include "strings.hpp"
#include <concepts>
#include <functional>

namespace usylibpp::discord {
    /**
     * Escapes Discord markdown and formatting characters in a single pass.
     * Also neutralizes @everyone/@here pings (via zero-width space),
     * ordered-list markers (e.g. "1. "), and bare URL auto-embeds ("://").
     */
    [[nodiscard]] inline constexpr std::string escape_chars(const std::string_view str) {
        std::string ret;
        ret.reserve(str.size());

        for (std::size_t i = 0; i < str.size(); ++i) {
            const char c = str[i];
            switch (c) {
                case '\\':
                case '*':
                case '>':
                case '<':
                case '#':
                case '-':
                case '+':
                case '_':
                case '`':
                case '~':
                case '(':
                case ')':
                case '[':
                case ']':
                case '{':
                case '}':
                case '&':
                case '|':
                case '^':
                    ret.push_back('\\');
                    ret.push_back(c);
                    break;
                case '@':
                    // Backslash alone does not prevent @everyone / @here pings in Discord;
                    // inserting a zero-width space after '@' neutralizes them cleanly.
                    ret.push_back('\\');
                    ret.push_back('@');
                    ret.append("\xE2\x80\x8B");
                    break;
                case '.':
                    // Prevent ordered list formatting ("1. item") without escaping ordinary periods.
                    if (i > 0 && str[i - 1] >= '0' && str[i - 1] <= '9' &&
                        (i + 1 == str.size() || str[i + 1] == ' ' || str[i + 1] == '\t'))
                    {
                        ret.push_back('\\');
                    }
                    ret.push_back('.');
                    break;
                case ':':
                    // Prevent bare URL auto-linking / embeds ("https://...") without escaping clock times ("4:30").
                    if (i + 2 < str.size() && str[i + 1] == '/' && str[i + 2] == '/') {
                        ret.push_back('\\');
                    }
                    ret.push_back(':');
                    break;
                default:
                    ret.push_back(c);
                    break;
            }
        }

        return ret;
    }

    inline constexpr void escape_chars_inline(std::string& str) {
        str = escape_chars(str);
    }

    /**
     * Add https:// to link if it does not begin with that
     * URL encodes link with strings::encode_full_url
     */
    [[nodiscard]] inline constexpr std::string https_if_needed(const std::string_view link) {
        if (!(link.starts_with("https://") || link.starts_with("http://"))) {
            std::string ret;
            ret.reserve(link.size() + 8);
            ret.append("https://");
            ret.append(link);
            return strings::encode_full_url(ret);
        }
        
        return strings::encode_full_url(link);
    }

    /**
     * Make sure to escape the content being passed in if desired
     */
    [[nodiscard]] inline constexpr std::string remove_link_embed(const std::string_view link) {
        std::string ret;
        ret.reserve(link.size() + 2);

        ret.push_back('<');
        ret.append(link);
        ret.push_back('>');
        return ret;
    }

    /**
     * Make sure to escape the content being passed in if desired
     */
    [[nodiscard]] inline constexpr std::string as_hyperlink(const std::string_view text, const std::string_view link) {
        std::string ret;
        ret.reserve(text.size() + link.size() + 4);

        ret.push_back('[');
        ret.append(text);
        ret.push_back(']');
        ret.push_back('(');
        ret.append(link);
        ret.push_back(')');
        return ret;
    }

    [[nodiscard]] inline constexpr std::string mention_from_id(const std::string_view id) {
        std::string out;
        out.reserve(id.size() + 3);

        out.push_back('<');
        out.push_back('@');
        out.append(id);
        out.push_back('>');
        return out;
    }

    namespace dpp {
        template <typename C, std::invocable F>
        requires requires(C* c, uint64_t timeout, F f) {
            c->start_timer([](uint64_t){}, timeout);
            c->stop_timer(timeout);
            std::invoke(f);
        }
        inline auto oneshot_timer(C* cluster, F&& func, uint64_t timeout) {
            return cluster->start_timer([cluster, func = std::forward<F>(func)](uint64_t t) mutable {
                cluster->stop_timer(t);
                std::invoke(std::move(func));
            }, timeout);
        }
    }
}