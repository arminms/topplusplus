// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <sstream>

#include <catch2/catch_test_macros.hpp>

#include "commons.hpp"
#include "detail/terminal_theme.hpp"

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
