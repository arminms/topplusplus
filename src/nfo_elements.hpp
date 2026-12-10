// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <string>

#include <ftxui/ftxui.hpp>

#include "commons.hpp"

#ifndef TOPPP_VERSION
#define TOPPP_VERSION "unknown"
#endif
#ifndef TOPPP_HOMEPAGE_URL
#define TOPPP_HOMEPAGE_URL "https://github.com/arminms/topplusplus"
#endif

namespace detail {

inline ftxui::Element nfo_content()
{   using namespace ftxui;
    const auto& theme = active_theme();
    static constexpr const char* logo[] =
    {   R"( _              _     _     )"
    ,   R"(| |_ ___  _ __ | |_  | |_   )"
    ,   R"(| __/ _ \| '_ \| __|_| __|_ )"
    ,   R"(| || (_) | |_) | ||_   _||_ )"
    ,   R"( \__\___/| .__/ \__||_|  |_|)"
    ,   R"(        |_|                )"
    };
    Elements lines;
    lines.push_back(filler());
    for (const char* row : logo)
        lines.push_back
        (   text(row) | bold | color(theme.accent) | center
        );
    lines.push_back(text(""));
    lines.push_back
    (   text(std::string("Version ") + TOPPP_VERSION)
        | bold | color(theme.text) | center
    );
    lines.push_back
    (   text("Copyright (c) 2026 Armin Sobhani")
        | color(theme.text) | center
    );
    lines.push_back(text(""));
    lines.push_back
    (   text(TOPPP_HOMEPAGE_URL) | color(theme.accent) | center
    );
    lines.push_back(text("License: MIT") | color(theme.text) | center);
    lines.push_back(filler());
    return vbox(std::move(lines)) | flex;
}

}  // namespace detail
