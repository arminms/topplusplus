// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <array>
#include <cstddef>
#include <string_view>
#include <vector>

#include <ftxui/screen/color.hpp>

namespace detail {

struct rgb
{   int r, g, b;
};

// A point of the load gradient, `at` being a load in [0, 1]
struct load_stop
{   double at;
    rgb color;
};

inline constexpr std::size_t load_color_steps = 1024;

// Stops increase from 0 to 1, with RGB components in [0, 255].
struct load_gradient
{   std::array<load_stop, 4> stops;
    std::array<rgb, load_color_steps + 1> colors{};

    consteval explicit load_gradient(std::array<load_stop, 4> values)
    :   stops(values)
    {   for (std::size_t i = 0; i <= load_color_steps; ++i)
        {   const double load = static_cast<double>(i) / load_color_steps;
            colors[i] = stops.back().color;
            for (std::size_t j = 1; j < stops.size(); ++j)
            {   if (load > stops[j].at)
                    continue;
                const auto& a = stops[j - 1];
                const auto& b = stops[j];
                const double t = (load - a.at) / (b.at - a.at);
                const auto mix = [t](int u, int v)
                {   return static_cast<int>(u + (v - u) * t + 0.5);
                };
                colors[i] = {mix(a.color.r, b.color.r), mix(a.color.g, b.color.g),
                             mix(a.color.b, b.color.b)};
                break;
            }
        }
    }
};

inline constexpr load_gradient obsidian_load
(   {{{0.00, { 80, 200,  80}}, {0.50, {240, 220,  60}},
      {0.75, {245, 150,  50}}, {1.00, {230,  60,  60}}}}
);
inline constexpr load_gradient dark_load
(   {{{0.00, {134, 207, 134}}, {0.50, {224, 185, 127}},
      {0.75, {205, 134,  26}}, {1.00, {239, 135, 115}}}}
);
inline constexpr load_gradient light_load
(   {{{0.00, { 64, 160,  43}}, {0.50, {223, 142,  29}},
      {0.75, {254, 100,  11}}, {1.00, {210,  15,  57}}}}
);

// Every color used by the UI. To add a theme, define its load_gradient, write
// a function like obsidian() below and list it in themes().
struct theme
{   std::string_view name;
    ftxui::Color text;              // Regular text
    ftxui::Color plot_text;         // Text labels in plots
    ftxui::Color accent;            // Logo and the active tab
    ftxui::Color frame;             // Outer frame, tabs and boxes
    ftxui::Color button_separator;  // Separators between buttons and controls
    ftxui::Color background;        // Application background
    ftxui::Color plot_border;       // Borders of plots and their cells
    ftxui::Color info_border;       // Borders of information boxes
    ftxui::Color plot_background;   // Canvas background of plots
    ftxui::Color axis;              // Axis markers of plots
    ftxui::Color graph;             // Series not shaded by load
    ftxui::Color pid;               // PID in legends
    ftxui::Color header_row;        // Process table header
    ftxui::Color stripe_row;        // Alternate rows of the process table
    ftxui::Color selected_row;      // Selected row of the process table
    const load_gradient& load;     // Gradient from idle to saturated
};

inline theme obsidian()
{   using ftxui::Color;
    return
    {   .name = "Obsidian"
    ,   .text = Color::RGB(197, 207, 245)
    ,   .plot_text = Color::RGB(197, 207, 245)
    ,   .accent = Color::RGB(138, 92, 245)
    ,   .frame = Color::RGB(126, 133, 163)
    ,   .button_separator = Color::RGB(73, 77, 103)
    ,   .background = Color::RGB(36, 39, 58)
    ,   .plot_border = Color::RGB(126, 133, 163)
    ,   .info_border = Color::RGB(126, 133, 163)
    ,   .plot_background = Color::RGB(24, 26, 38)
    ,   .axis = Color::White
    ,   .graph = Color::RGB(198, 160, 246)
    ,   .pid = Color::Yellow
    ,   .header_row = Color::RGB(16, 17, 26)
    ,   .stripe_row = Color::RGB(24, 25, 38)
    ,   .selected_row = Color::RGB(73, 77, 103)
    ,   .load = obsidian_load
    };
}

// After VS Code's "Dark 2026" theme
inline theme dark()
{   using ftxui::Color;
    return
    {   .name = "Dark"
    ,   .text = Color::RGB(191, 191, 191)
    ,   .plot_text = Color::RGB(191, 191, 191)
    ,   .accent = Color::RGB(57, 148, 188)
    ,   .frame = Color::RGB(110, 111, 112)
    ,   .button_separator = Color::RGB(60, 61, 62)
    ,   .background = Color::RGB(25, 26, 27)
    ,   .plot_border = Color::RGB(68, 68, 68)
    ,   .info_border = Color::RGB(68, 68, 68)
    ,   .plot_background = Color::RGB(18, 19, 20)
    ,   .axis = Color::RGB(191, 191, 191)
    ,   .graph = Color::RGB(57, 148, 188)
    ,   .pid = Color::RGB(224, 185, 127)
    ,   .header_row = Color::RGB(40, 41, 42)
    ,   .stripe_row = Color::RGB(32, 33, 34)
    ,   .selected_row = Color::RGB(49, 50, 51)
    ,   .load = dark_load
    };
}

// After VS Code's "Light 2026" theme
inline theme light()
{   using ftxui::Color;
    return
    {   .name = "Light"
    ,   .text = Color::RGB(76, 79, 105)
    ,   .plot_text = Color::RGB(76, 79, 105)
    ,   .accent = Color::RGB(0, 105, 204)
    ,   .frame = Color::RGB(164, 165, 166)
    ,   .button_separator = Color::RGB(218, 219, 220)
    ,   .background = Color::RGB(250, 250, 253)
    ,   .plot_border = Color::RGB(218, 219, 220)
    ,   .info_border = Color::RGB(218, 219, 220)
    ,   .plot_background = Color::RGB(220, 224, 232)
    ,   .axis = Color::RGB(76, 79, 105)
    ,   .graph = Color::RGB(0, 105, 204)
    ,   .pid = Color::RGB(155, 164, 98)
    ,   .header_row = Color::RGB(204, 208, 218)
    ,   .stripe_row = Color::RGB(230, 233, 239)
    ,   .selected_row = Color::RGB(172, 176, 190)
    ,   .load = light_load
    };
}

// The first theme is the default one
inline const std::vector<theme>& themes()
{   static const std::vector<theme> all = {dark(), light(), obsidian()};
    return all;
}

inline std::size_t& theme_index()
{   static std::size_t index = 0;
    return index;
}

inline const theme& active_theme()
{   return themes()[theme_index()];
}

// Returns false, leaving the theme unchanged, if there is no such theme
inline bool set_theme(std::string_view name)
{   const auto& all = themes();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].name == name)
        {   theme_index() = i;
            return true;
        }
    return false;
}

inline void next_theme()
{   theme_index() = (theme_index() + 1) % themes().size();
}

}   // namespace detail
