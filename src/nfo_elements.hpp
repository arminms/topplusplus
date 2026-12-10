// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include <ftxui/ftxui.hpp>

#include "commons.hpp"

#ifndef TOPPP_VERSION
#define TOPPP_VERSION "unknown"
#endif
#ifndef TOPPP_HOMEPAGE_URL
#define TOPPP_HOMEPAGE_URL "https://github.com/arminms/topplusplus"
#endif

namespace detail {

// "top++" as a surface mesh drawn like plot_2d_mesh (same oblique projection
// and load_color shading): the letters are plateaus raised from a flat floor.
inline ftxui::Element nfo_logo()
{   using namespace ftxui;
    static constexpr std::array<std::array<const char*, 7>, 5> glyphs
    {{  {"..#..", "..#..", "#####", "..#..", "..#..", "..#..", "...##"}
    ,   {".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."}
    ,   {".....", ".....", "####.", "#...#", "#...#", "####.", "#...."}
    ,   {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}
    ,   {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}
    }};
    constexpr int cols = 61;
    constexpr int rows = 17;
    constexpr int column_px = 2;
    constexpr int row_px = 4;
    constexpr int peak_px = 8;
    constexpr int shear_px = 16;
    constexpr int bitmap_cols = 5 * 5 + 4 + 2;
    constexpr int bitmap_rows = 7 + 2;
    constexpr double sigma = 0.5;
    constexpr int span_px = (cols - 1) * column_px;
    constexpr int depth_px = (rows - 1) * row_px;
    constexpr int width = span_px + shear_px + 1;
    constexpr int height = depth_px + peak_px + 1;

    std::vector<double> surface(cols * rows, 0.0);
    for (int row = 0; row < rows; ++row)
        for (int col = 0; col < cols; ++col)
        {   // mesh position in bitmap cells; bitmap row 0 is the back
            const double u = double(col) * (bitmap_cols - 1) / (cols - 1);
            const double v = double(rows - 1 - row) * (bitmap_rows - 1) / (rows - 1);
            double z = 0.0;
            for (int g = 0; g < 5; ++g)
                for (int r = 0; r < 7; ++r)
                    for (int i = 0; i < 5; ++i)
                        if (glyphs[g][r][i] == '#')
                        {   const double du = u - (1 + g * 6 + i);
                            const double dv = v - (1 + r);
                            z += std::exp
                            (   -0.5 * (du * du + dv * dv) / (sigma * sigma)
                            );
                        }
            surface[row * cols + col] = std::min(z, 1.0);
        }

    return canvas
    (   width, height
    ,   [surface = std::move(surface)](Canvas& c)
        {   paint_background(c, active_theme().background);
            const auto project = [](int col, int row, double z)
            {   return std::pair
                {   col * column_px + shear_px * row / (rows - 1)
                ,   static_cast<int>
                    (   std::lround
                        (   height - 1 - double(row_px) * row - peak_px * z
                        )
                    )
                };
            };
            const auto edge = [&](int c0, int r0, int c1, int r1)
            {   const double z0 = surface[r0 * cols + c0];
                const double z1 = surface[r1 * cols + c1];
                const auto [ax, ay] = project(c0, r0, z0);
                const auto [bx, by] = project(c1, r1, z1);
                c.DrawPointLine(ax, ay, bx, by, load_color((z0 + z1) / 2));
            };
            for (int row = 0; row < rows; ++row)
                for (int col = 0; col < cols; ++col)
                {   if (col)
                        edge(col - 1, row, col, row);
                    if (row)
                        edge(col, row - 1, col, row);
                }
        }
    );
}

inline ftxui::Element nfo_content()
{   using namespace ftxui;
    const auto& theme = active_theme();
    Elements lines;
    lines.push_back(filler());
    lines.push_back(nfo_logo() | center);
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
