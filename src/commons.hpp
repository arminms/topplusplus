// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ftxui/ftxui.hpp>

#include "theme.hpp"

namespace detail {

inline ftxui::Element center_between
(   ftxui::Element left, ftxui::Element middle, ftxui::Element right
)
{   left->ComputeRequirement();
    right->ComputeRequirement();
    const int side_width = std::max(left->requirement().min_x, right->requirement().min_x);
    return ftxui::hbox
    (   {   ftxui::hbox({std::move(left), ftxui::filler()})
            | ftxui::size(ftxui::WIDTH, ftxui::GREATER_THAN, side_width)
            | ftxui::xflex
        ,   std::move(middle)
        ,   ftxui::hbox({ftxui::filler(), std::move(right)})
            | ftxui::size(ftxui::WIDTH, ftxui::GREATER_THAN, side_width)
            | ftxui::xflex
        }
    );
}

// Plots show the last `window` seconds, with the newest sample at the right edge
constexpr std::size_t window = 60;

// Number of samples, taken `interval` seconds apart, that fit in the window
inline std::size_t visible_samples(std::size_t size, double interval = 1.0)
{   return std::min
    (   size, static_cast<std::size_t>((window - 1) / interval) + 1
    );
}

// Distance of a sample from the right edge of the window, in window slots
// (one per second), when it is `age` samples older than the newest.
inline double sample_slots(std::size_t age, double interval = 1.0)
{   return static_cast<double>(age) * interval;
}

struct plot_point
{   double x;
    double y;
    double value;
};

inline std::vector<plot_point> chaikin_smooth(const std::vector<plot_point>& points)
{   if (points.size() < 3)
        return points;

    const auto blend = [](const plot_point& a, const plot_point& b, double t)
    {   return plot_point
        {   a.x + (b.x - a.x) * t
        ,   a.y + (b.y - a.y) * t
        ,   a.value + (b.value - a.value) * t
        };
    };
    std::vector<plot_point> smoothed;
    smoothed.reserve(points.size() * 2);
    smoothed.push_back(points.front());
    for (std::size_t i = 0; i + 1 < points.size(); ++i)
    {   smoothed.push_back(blend(points[i], points[i + 1], 0.25));
        smoothed.push_back(blend(points[i], points[i + 1], 0.75));
    }
    smoothed.push_back(points.back());
    return smoothed;
}

inline void draw_plot_trace
(   ftxui::Canvas& canvas
,   const std::vector<plot_point>& path
,   auto const& shade
)
{   const auto points = chaikin_smooth(path);
    std::optional<std::pair<int, int>> previous;
    double previous_value = 0.0;
    for (const auto& current : points)
    {   const std::pair<int, int> point
        {   static_cast<int>(std::lround(current.x))
        ,   static_cast<int>(std::lround(current.y))
        };
        if (previous)
        {   const int dx = point.first - previous->first;
            const int dy = point.second - previous->second;
            const int steps = std::max({std::abs(dx), std::abs(dy), 1});
            const auto at = [&](int i)
            {   return std::pair
                {   previous->first + static_cast<int>
                    (std::lround(double(dx) * i / steps))
                ,   previous->second + static_cast<int>
                    (std::lround(double(dy) * i / steps))
                };
            };
            for (int i = 0; i < steps; ++i)
            {   const auto from = at(i);
                const auto to = at(i + 1);
                canvas.DrawPointLine
                (   from.first, from.second, to.first, to.second
                ,   shade
                    (   previous_value
                        + (current.value - previous_value) * (i + 0.5) / steps
                    )
                );
            }
        }
        else
            canvas.DrawPoint(point.first, point.second, true, shade(current.value));
        previous = point;
        previous_value = current.value;
    }
}

inline void draw_filled_plot
(   ftxui::Canvas& canvas
,   const std::vector<plot_point>& path
,   int baseline
,   auto const& shade
)
{   const auto points = chaikin_smooth(path);
    std::optional<plot_point> previous;
    for (const auto& current : points)
    {   const int x = static_cast<int>(std::lround(current.x));
        const auto fill = [&](int px, double y, double value)
        {   canvas.DrawPointLine
            (   px, static_cast<int>(std::lround(y)), px, baseline, shade(value)
            );
        };
        const int previous_x = previous
            ? static_cast<int>(std::lround(previous->x)) : x;
        if (previous && x > previous_x)
            for (int px = previous_x + 1; px <= x; ++px)
            {   const double t = double(px - previous_x) / (x - previous_x);
                fill
                (   px, previous->y + (current.y - previous->y) * t
                ,   previous->value + (current.value - previous->value) * t
                );
            }
        else
            fill(x, current.y, current.value);
        previous = current;
    }
}

inline std::string join(auto&& range, std::string_view separator = ",")
{   std::string out;
    for (const auto& value : range)
        out += std::format("{}{}", out.empty() ? "" : separator, value);
    return out;
}

// Canvas nodes overwrite whole cells, so bgcolor() cannot be used on them;
// the background has to be set on every cell before anything is drawn.
inline void paint_background
(   ftxui::Canvas& c, ftxui::Color background = active_theme().plot_background
)
{
    for (int y = 0; y < c.height(); y += 4)
        for (int x = 0; x < c.width(); x += 2)
            c.Style
            (   x, y
            ,   [background](ftxui::Cell& cell)
                {   cell.background_color = background;
                }
            );
}

// The closest of 1025 shades along the active theme's load gradient.
inline ftxui::Color load_color(double load)
{   // NaN has no meaningful shade; infinities are clamped below.
    if (std::isnan(load))
        return ftxui::Color::Default;

    using colors = std::array<ftxui::Color, load_color_steps + 1>;
    constexpr auto modes = static_cast<std::size_t>(ftxui::Terminal::TrueColor) + 1;
    // FTXUI converts RGB to the terminal palette, which can change after startup.
    static std::vector<std::array<std::optional<colors>, modes>> cache(themes().size());
    const auto theme = theme_index();
    const auto mode = static_cast<std::size_t>(ftxui::Terminal::ColorSupport());
    auto& palette = cache[theme][mode];
    if (!palette)
    {   palette.emplace();
        const auto& gradient = themes()[theme].load.colors;
        for (std::size_t i = 0; i < gradient.size(); ++i)
        {   const auto& color = gradient[i];
            (*palette)[i] = ftxui::Color::RGB
            (   static_cast<std::uint8_t>(color.r)
            ,   static_cast<std::uint8_t>(color.g)
            ,   static_cast<std::uint8_t>(color.b)
            );
        }
    }

    load = std::clamp(load, 0.0, 1.0);
    const auto index = static_cast<std::size_t>(load * load_color_steps + 0.5);
    return (*palette)[index];
}

// Wireframe surface in the style of canvas_animated.cpp's "2D gaussian plot".
// The mesh's x axis is time (newest on the right), its y axis is memory
// usage in [0, 1] and its height is load in [0, 1]: each time step raises
// a gaussian ridge cross-section at its memory usage with its load as the
// height, so the history reads as a moving mountain range.
template <typename SampleValue, typename DrawLegend>
ftxui::Element plot_2d_mesh
(   std::string title
,   std::size_t sample_count
,   SampleValue sample_value
,   std::string legend
,   int legend_rows
,   DrawLegend draw_legend
,   std::string axis_label
,   std::string time_label
,   double interval = 1.0
)
{   using namespace ftxui;
    const std::size_t n = visible_samples(sample_count, interval);
    auto plot = canvas
    (   [sample_count, n, interval, sample_value, legend_rows, draw_legend
        ,   axis_label = std::move(axis_label)
        ,   time_label = std::move(time_label)
        ](Canvas& c)
        {   paint_background(c);
            const int width = c.width();
            const int height = c.height();
            const int axis_px
            =   axis_label.empty() ? 0 : 2 * (string_width(axis_label) + 6);
            const int top = legend_rows * 4;
            const int bottom = height - 1 - (time_label.empty() ? 0 : 4);
            if (width < 2 || height <= top + 1)
                return;
            draw_legend(c);
            if (width <= axis_px + 1 || bottom <= top + 1)
                return;

            constexpr int rows = 15;
            constexpr double peak_width = 0.2;
            constexpr int column_px = 3;

            // Oblique projection: x runs right, y runs back (up and sideways)
            const double peak_px = 0.3 * (bottom - top);
            const double depth_px = (bottom - top) - peak_px;
            const double shear_px = std::min
            (   0.6 * depth_px, 0.4 * (width - 1 - axis_px)
            );
            const double available_span = (width - 1 - axis_px) - shear_px;
            const double span_px = time_label.empty()
            ?   available_span
            :   std::min
                (   available_span
                ,   std::max
                    (   1.0
                    ,   double(width - axis_px - 2 * string_width(time_label) - 2)
                    )
                )
            ;
            const int cols = std::clamp
            (   static_cast<int>(span_px / column_px), 2, static_cast<int>(window)
            );

            const auto project = [=](int col, int row, double z)
            {   return std::pair
                {   axis_px + static_cast<int>
                    (   std::lround
                        (   span_px * col / (cols - 1)
                        +   shear_px * row / (rows - 1)
                        )
                    )
                ,   static_cast<int>
                    (   std::lround
                        (   bottom
                        -   depth_px * row / (rows - 1)
                        -   peak_px * z
                        )
                    )
                };
            };
            const auto draw_axis = [&]
            {   if (!axis_label.empty())
                    for (const int percent : {0, 50, 100})
                    {   const auto [x, y] = project(0, percent * (rows - 1) / 100, 0);
                        const auto marker = percent
                        ?   std::format("{} {}%", axis_label, percent)
                        :   std::string("0")
                        ;
                        c.DrawText
                        (   (x / 2) * 2 - 2 * (string_width(marker) + 1)
                        ,   !percent && !time_label.empty() ? height - 4 : (y / 4) * 4
                        ,   marker, active_theme().axis
                        );
                    }
                if (!time_label.empty())
                {   const int x = project(cols - 1, 0, 0).first;
                    c.DrawText
                    (   2 * (x / 2 + 1)
                    ,   height - 4, time_label, active_theme().axis
                    );
                }
            };
            if (!n)
            {   draw_axis();
                return;
            }

            // The (load, memory) pairs of the visible samples, oldest first
            std::vector<std::optional<std::pair<double, double>>> series(n);
            for (std::size_t k = 0; k < n; ++k)
            {   const auto sample = sample_value(sample_count - n + k);
                if (sample)
                    series[k] = std::pair
                    {   std::clamp(sample->first, 0.0, 1.0)
                    ,   std::clamp(sample->second, 0.0, 1.0)
                    };
            }
            const auto at = [&](long index)
                -> std::optional<std::pair<double, double>>
            {   return index >= 0 && index < static_cast<long>(n)
                ?   series[index]
                :   std::nullopt
                ;
            };

            // Resample the series onto the mesh columns, by time
            std::vector<double> surface(cols * rows, 0.0);
            for (int col = 0; col < cols; ++col)
            {   const double pos = double(col) * (window - 1) / (cols - 1);
                const double index
                =   double(n - 1) - ((window - 1) - pos) / interval;
                const double lo = std::floor(index);
                const double t = index - lo;
                const auto a = at(static_cast<long>(lo));
                const auto b = at(static_cast<long>(lo) + 1);
                std::optional<std::pair<double, double>> point;
                if (a && b)
                    point = std::pair
                    {   a->first + (b->first - a->first) * t
                    ,   a->second + (b->second - a->second) * t
                    };
                else
                    point = t < 0.5 ? a : b;
                if (!point)
                    continue;
                const double centre = point->second * (rows - 1);
                for (int row = 0; row < rows; ++row)
                {   const double d = row - centre;
                    surface[row * cols + col]
                    =   point->first * std::exp(-peak_width * d * d);
                }
            }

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
            draw_axis();
        }
    )
    |   size(HEIGHT, GREATER_THAN, 15)
    |   flex
    ;
    Elements content;
    if (!title.empty())
    {   content.push_back
        (   text(std::move(title))
            | color(active_theme().plot_text) | ftxui::bold | hcenter
        );
        content.push_back(separator());
    }
    content.push_back
    (   hbox
            (   {   text(" ")
                ,   std::move(plot)
                ,   text(" ")
                }
            )
        |   flex
    );
    if (!legend.empty())
        content.push_back(text(std::move(legend)) | dim | hcenter);
    return vbox(std::move(content))
    |   borderStyled(active_theme().plot_border)
    |   flex
    ;
}

template <typename History, typename LoadValue, typename MemoryValue>
ftxui::Element plot_2d_mesh
(   std::string title
,   History const& history
,   LoadValue load_value
,   MemoryValue memory_value
,   double interval = 1.0
)
{   return plot_2d_mesh
    (   std::move(title), history.size()
    ,   [&history, load_value, memory_value](std::size_t index)
        -> std::optional<std::pair<double, double>>
        {   const auto& sample = history[index];
            if (sample)
            {   const auto load = load_value(*sample);
                const auto memory = memory_value(*sample);
                if (load && memory)
                    return std::pair{*load, *memory};
            }
            return std::nullopt;
        }
    ,   "x: time  y: memory usage  height: GPU load"
    ,   0
    ,   [](ftxui::Canvas&) {}
    ,   ""
    ,   ""
    ,   interval
    );
}

inline ftxui::Element info_separator()
{   return ftxui::separator() | ftxui::color(active_theme().info_border);
}

inline ftxui::Element new_info_row(std::string label, std::string value)
{   using namespace ftxui;
    value[0] = std::toupper(value[0]);
    return hbox
    (   {   text(std::move(label))
        |   dim
        |   size(WIDTH, EQUAL, 16)
        ,   info_separator()
        ,   text(std::format(" {}", value))
        }
    );
}

inline ftxui::Element new_info_box
(   std::vector<std::pair<std::string, std::string>> rows
)
{   using namespace ftxui;
    Elements labels;
    Elements values;
    labels.reserve(rows.size());
    values.reserve(rows.size());
    for (auto& [label, value] : rows)
    {   labels.push_back
        (   text(std::move(label))
            |   dim
            |   size(WIDTH, EQUAL, 16)
        );
        values.push_back(text(std::format(" {}", value)));
    }
    return hbox
    (   {   vbox(std::move(labels))
        ,   info_separator()
        ,   vbox(std::move(values))
        }
    );
}

}   // namespace detail
