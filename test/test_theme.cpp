// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <catch2/catch_test_macros.hpp>

#include "commons.hpp"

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
