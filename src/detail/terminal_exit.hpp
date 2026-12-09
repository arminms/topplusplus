// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <chrono>
#include <ostream>

#include <ftxui/component/event.hpp>

namespace detail {

class terminal_exit
{   using clock = std::chrono::steady_clock;

public:
    enum class error { none, write, timeout };

    terminal_exit(bool interactive, std::ostream& output)
    : interactive_(interactive), output_(output)
    {}

    bool begin(clock::time_point now)
    {   if (!interactive_)
            return true;
        if (waiting_)
            return false;
        // The status reply follows any mouse reports already sent by the terminal.
        output_ << "\033[?1003l\033[?1000l\033[?1015l\033[?1006l\033[5n" << std::flush;
        if (!output_)
        {   error_ = error::write;
            return true;
        }
        waiting_ = true;
        deadline_ = now + std::chrono::milliseconds(500);
        return false;
    }

    bool acknowledge(const ftxui::Event& event)
    {   if (waiting_ && event == ftxui::Event::Special("\033[0n"))
        {   waiting_ = false;
            return true;
        }
        return false;
    }

    bool expire(clock::time_point now)
    {   if (waiting_ && now >= deadline_)
        {   waiting_ = false;
            error_ = error::timeout;
            return true;
        }
        return false;
    }

    bool waiting() const { return waiting_; }
    error failure() const { return error_; }

private:
    bool interactive_;
    std::ostream& output_;
    bool waiting_ = false;
    error error_ = error::none;
    clock::time_point deadline_{};
};

}   // namespace detail
