// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <charconv>
#include <cstdlib>
#include <optional>
#include <ostream>
#include <string_view>

namespace detail {

inline std::optional<bool> colorfgbg_dark(std::string_view value)
{   const auto separator = value.rfind(';');
    if (separator == value.npos)
        return std::nullopt;
    value.remove_prefix(separator + 1);
    int background = -1;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), background);
    if (error != std::errc{} || end != value.data() + value.size()
        || background < 0 || background > 15)
        return std::nullopt;
    return background < 7 || background == 8;
}

inline std::optional<bool> osc_background_dark(std::string_view response)
{   constexpr std::string_view prefix = "\033]11;rgb:";
    if (!response.starts_with(prefix))
        return std::nullopt;
    response.remove_prefix(prefix.size());
    if (response.ends_with("\033\\"))
        response.remove_suffix(2);
    else if (response.ends_with('\a'))
        response.remove_suffix(1);
    else
        return std::nullopt;

    double channels[3]{};
    for (int i = 0; i < 3; ++i)
    {   const auto separator = response.find('/');
        if ((i < 2 && separator == response.npos)
            || (i == 2 && separator != response.npos))
            return std::nullopt;
        const auto channel = response.substr(0, separator);
        if (channel.empty() || channel.size() > 4)
            return std::nullopt;
        unsigned value = 0;
        const auto [end, error] = std::from_chars
            (channel.data(), channel.data() + channel.size(), value, 16);
        if (error != std::errc{} || end != channel.data() + channel.size())
            return std::nullopt;
        channels[i] = static_cast<double>(value) / ((1u << (channel.size() * 4)) - 1);
        if (i < 2)
            response.remove_prefix(separator + 1);
    }
    return 0.2126 * channels[0] + 0.7152 * channels[1] + 0.0722 * channels[2] < 0.5;
}

class terminal_theme
{ public:
    explicit terminal_theme(const char* colorfgbg = std::getenv("COLORFGBG"))
    : dark_(colorfgbg ? colorfgbg_dark(colorfgbg).value_or(true) : true)
    {}

    bool start(bool interactive, std::ostream& output)
    {   if (!interactive)
            return true;
        output << "\033[?2031h\033[?996n\033]11;?\033\\" << std::flush;
        return static_cast<bool>(output);
    }

    bool stop(bool interactive, std::ostream& output)
    {   if (!interactive)
            return true;
        output << "\033[?2031l" << std::flush;
        return static_cast<bool>(output);
    }

    bool handle(std::string_view input)
    {   if (input == "\033[?997;1n" || input == "\033[?997;2n")
        {   dark_ = input == "\033[?997;1n";
            received_mode_ = true;
            return true;
        }
        if (const auto dark = osc_background_dark(input))
        {   if (!received_mode_)
                dark_ = *dark;
            return true;
        }
        return false;
    }

    bool dark() const { return dark_; }

private:
    bool dark_;
    bool received_mode_ = false;
};

}   // namespace detail
