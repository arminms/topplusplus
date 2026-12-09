// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <chrono>
#include <sstream>

#include <catch2/catch_test_macros.hpp>

#include "detail/terminal_exit.hpp"

using namespace std::chrono_literals;

TEST_CASE("Terminal exit waits for the status reply")
{   std::ostringstream output;
    detail::terminal_exit exit(true, output);
    const auto now = std::chrono::steady_clock::now();

    REQUIRE_FALSE(exit.begin(now));
    REQUIRE(output.str().find("\033[?1003l") != std::string::npos);
    REQUIRE(output.str().find("\033[5n") != std::string::npos);
    REQUIRE_FALSE(exit.acknowledge(ftxui::Event::Character('q')));
    REQUIRE_FALSE(exit.expire(now + 499ms));
    REQUIRE(exit.acknowledge(ftxui::Event::Special("\033[0n")));
    REQUIRE_FALSE(exit.waiting());
    REQUIRE(exit.failure() == detail::terminal_exit::error::none);
}

TEST_CASE("Terminal exit does not hang when there is no reply")
{   std::ostringstream output;
    detail::terminal_exit exit(true, output);
    const auto now = std::chrono::steady_clock::now();

    REQUIRE_FALSE(exit.begin(now));
    REQUIRE(exit.expire(now + 500ms));
    REQUIRE(exit.failure() == detail::terminal_exit::error::timeout);
    REQUIRE_FALSE(exit.waiting());
}

TEST_CASE("Noninteractive terminal exit does not emit escape sequences")
{   std::ostringstream output;
    detail::terminal_exit exit(false, output);

    REQUIRE(exit.begin(std::chrono::steady_clock::now()));
    REQUIRE(output.str().empty());
}

TEST_CASE("Terminal exit reports output failures")
{   std::ostringstream output;
    output.setstate(std::ios::badbit);
    detail::terminal_exit exit(true, output);

    REQUIRE(exit.begin(std::chrono::steady_clock::now()));
    REQUIRE(exit.failure() == detail::terminal_exit::error::write);
}
