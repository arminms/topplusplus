// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <cmath>
#include <cstdio>
#include <limits>
#include <sstream>

#include <catch2/catch_test_macros.hpp>

#include "commons.hpp"
#include "detail/terminal_theme.hpp"

namespace {

struct restore_theme_and_color_support
{   std::string_view theme = detail::active_theme().name;
    ftxui::Terminal::Color support = ftxui::Terminal::ColorSupport();

    ~restore_theme_and_color_support()
    {   detail::set_theme(theme);
        ftxui::Terminal::SetColorSupport(support);
    }
};

detail::rgb continuous_load_color(const detail::load_gradient& gradient, double load)
{   for (std::size_t i = 1; i < gradient.stops.size(); ++i)
    {   if (load > gradient.stops[i].at)
            continue;
        const auto& a = gradient.stops[i - 1];
        const auto& b = gradient.stops[i];
        const double t = (load - a.at) / (b.at - a.at);
        const auto mix = [t](int u, int v)
        {   return static_cast<int>(std::lround(u + (v - u) * t));
        };
        return {mix(a.color.r, b.color.r), mix(a.color.g, b.color.g),
                mix(a.color.b, b.color.b)};
    }
    return gradient.stops.back().color;
}

}

TEST_CASE("Top bar status stays centered between unequal sides")
{   for (const int width : {40, 41, 80})
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(1)
        );
        ftxui::Render
        (   screen, detail::center_between
            (   ftxui::text("long host name"), ftxui::text("STATUS"), ftxui::text("[x]")
            )
        );
        const auto row = screen.ToString();
        const auto position = row.find("STATUS");
        REQUIRE(position != std::string::npos);
        REQUIRE(position == static_cast<std::size_t>((width - 6) / 2));
        REQUIRE(row.find("long host name") == 0);
        REQUIRE(row.find("[x]") == static_cast<std::size_t>(width - 3));
    }
}

TEST_CASE("Switching themes changes the colors the UI draws with")
{   const auto first = detail::themes().front().name;
    REQUIRE(first == "Dark");
    REQUIRE(detail::active_theme().name == first);
    const auto dark_idle = detail::load_color(0.0);
    const auto dark_separator = detail::active_theme().button_separator;

    REQUIRE(detail::set_theme("Light"));
    REQUIRE(detail::active_theme().name == "Light");
    REQUIRE(detail::load_color(0.0) != dark_idle);
    REQUIRE(detail::active_theme().button_separator != dark_separator);

    REQUIRE(detail::set_theme("Obsidian"));
    REQUIRE(detail::load_color(0.0) != dark_idle);
    REQUIRE(detail::set_theme("Light"));

    REQUIRE_FALSE(detail::set_theme("No such theme"));
    REQUIRE(detail::active_theme().name == "Light");

    REQUIRE(detail::themes().size() == 3);
    for (std::size_t i = 0; i < detail::themes().size(); ++i)
        detail::next_theme();
    REQUIRE(detail::active_theme().name == "Light");

    REQUIRE(detail::set_theme(first));
    REQUIRE(detail::load_color(0.0) == dark_idle);
    REQUIRE(detail::active_theme().button_separator == dark_separator);
}

TEST_CASE("Load color lookup preserves gradient stops and bounds approximation")
{   restore_theme_and_color_support restore;
    ftxui::Terminal::SetColorSupport(ftxui::Terminal::TrueColor);
    for (const auto& theme : detail::themes())
    {   INFO("theme: " << theme.name);
        REQUIRE(detail::set_theme(theme.name));
        for (const auto& stop : theme.load.stops)
            REQUIRE
            (   detail::load_color(stop.at)
                == ftxui::Color::RGB(stop.color.r, stop.color.g, stop.color.b)
            );
        int max_error = 0;
        bool valid_colors = true;
        for (int i = 0; i <= 10000; ++i)
        {   const double load = static_cast<double>(i) / 10000;
            const auto expected = continuous_load_color(theme.load, load);
            int r = 0, g = 0, b = 0;
            const auto value = detail::load_color(load).Print(false);
            if (std::sscanf(value.c_str(), "38;2;%d;%d;%d", &r, &g, &b) != 3)
            {   valid_colors = false;
                break;
            }
            max_error = std::max
            (   {max_error, std::abs(r - expected.r), std::abs(g - expected.g),
                 std::abs(b - expected.b)}
            );
        }
        REQUIRE(valid_colors);
        REQUIRE(max_error <= 1);
        REQUIRE(detail::load_color(-1.0) == detail::load_color(0.0));
        REQUIRE(detail::load_color(2.0) == detail::load_color(1.0));
        REQUIRE(detail::load_color(-std::numeric_limits<double>::infinity())
                == detail::load_color(0.0));
        REQUIRE(detail::load_color(std::numeric_limits<double>::infinity())
                == detail::load_color(1.0));
        REQUIRE(detail::load_color(std::numeric_limits<double>::quiet_NaN())
                == ftxui::Color::Default);
    }
}

TEST_CASE("Load color cache follows theme and terminal color support")
{   restore_theme_and_color_support restore;
    for (const auto mode : {ftxui::Terminal::TrueColor, ftxui::Terminal::Palette256,
                            ftxui::Terminal::Palette16, ftxui::Terminal::Palette1,
                            ftxui::Terminal::TrueColor})
    {   INFO("terminal color support: " << static_cast<int>(mode));
        ftxui::Terminal::SetColorSupport(mode);
        for (const auto& theme : detail::themes())
        {   REQUIRE(detail::set_theme(theme.name));
            const auto color = continuous_load_color(theme.load, 0.75);
            REQUIRE
            (   detail::load_color(0.75) == ftxui::Color::RGB(color.r, color.g, color.b)
            );
        }
    }
}

TEST_CASE("Terminal background replies are classified by luminance")
{   REQUIRE(detail::osc_background_dark("\033]11;rgb:0000/0000/0000\033\\") == true);
    REQUIRE(detail::osc_background_dark("\033]11;rgb:ff/ff/ff\a") == false);
    REQUIRE(detail::osc_background_dark("\033]11;rgb:0/f/0\033\\") == false);
    REQUIRE(detail::osc_background_dark("\033]11;rgb:f/0/0\033\\") == true);
    REQUIRE_FALSE(detail::osc_background_dark("\033]11;rgb:xx/00/00\a"));
    REQUIRE_FALSE(detail::osc_background_dark("\033]11;rgb:00/00/00"));
    REQUIRE_FALSE(detail::osc_background_dark("\033]11;rgb:00/00/00/00\a"));
}

TEST_CASE("Terminal theme detection uses fallback and live reports")
{   REQUIRE(detail::colorfgbg_dark("15;0") == true);
    REQUIRE(detail::colorfgbg_dark("0;15") == false);
    REQUIRE(detail::colorfgbg_dark("0;8") == true);
    REQUIRE_FALSE(detail::colorfgbg_dark("0;16"));
    REQUIRE_FALSE(detail::colorfgbg_dark("15;"));

    detail::terminal_theme detector("0;15");
    REQUIRE_FALSE(detector.dark());
    REQUIRE(detector.handle("\033]11;rgb:0/0/0\033\\"));
    REQUIRE(detector.dark());
    REQUIRE(detector.handle("\033[?997;2n"));
    REQUIRE_FALSE(detector.dark());
    REQUIRE(detector.handle("\033]11;rgb:0/0/0\033\\"));
    REQUIRE_FALSE(detector.dark());
    REQUIRE_FALSE(detector.handle("q"));
    REQUIRE(detector.handle("\033[?997;1n"));
    REQUIRE(detector.dark());
}

TEST_CASE("Terminal theme detection subscribes only on interactive terminals")
{   detail::terminal_theme detector(nullptr);
    std::ostringstream output;
    REQUIRE(detector.dark());
    REQUIRE(detector.start(false, output));
    REQUIRE(detector.stop(false, output));
    REQUIRE(output.str().empty());
    REQUIRE(detector.start(true, output));
    REQUIRE(output.str() == "\033[?2031h\033[?996n\033]11;?\033\\");
    REQUIRE(detector.stop(true, output));
    REQUIRE(output.str().ends_with("\033[?2031l"));
    output.setstate(std::ios::badbit);
    REQUIRE_FALSE(detector.start(true, output));
    REQUIRE_FALSE(detector.stop(true, output));
}
