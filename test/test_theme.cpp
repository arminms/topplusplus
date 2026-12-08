// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <catch2/catch_test_macros.hpp>

#include "commons.hpp"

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
