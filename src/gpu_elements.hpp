// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ftxui/ftxui.hpp>
#include <hwinfo/hwinfo.h>

#include "monitor.hpp"
#include "commons.hpp"
#include "detail/cpu_elements.hpp"

namespace detail {

// All constansts for GPU plots
constexpr int gpu_min_width = 80;
constexpr int gpu_max_width = 120;
// The minimum height is the natural height of a box with a plot at the
// smallest plot size; the plot absorbs any extra height.
constexpr int gpu_min_height = 32;
constexpr int gpu_max_height = 40;


// A single load series with its legend inside the canvas, like the legends of
// gpu_plot_load_n_memory: a marker shaded by the current load, the name and
// the percentage, in headroom reserved above the plot area.
template <typename Status, typename Value>
ftxui::Element gpu_plot_legend
(   std::string name
,   std::optional<double> current_load
,   circular_buffer_64<hwinfo::result<Status>> const& history
,   Value value
,   bool left_separator = true
,   int min_height = 8
,   double interval = 1.0
)
{   using namespace ftxui;
    const std::size_t n = visible_samples(history.size(), interval);
    auto plot = canvas
    (   [&history, n, interval, value, current_load, name = std::move(name)]
        (Canvas& c)
        {   paint_background(c);
            constexpr int cell_height = 4;
            constexpr int top = cell_height;
            // Room for the widest percentage marker ("100") and a gap
            constexpr int axis_px = 2 * 4;
            const int width = c.width();
            const int height = c.height();
            if (width <= axis_px + 1 || height <= top + 1)
                return;
            c.DrawText
            (   0, 0, "■"
            ,   current_load ? load_color(*current_load) : Color::Default
            );
            c.DrawText(4, 0, name, active_theme().plot_text);
            const int percent_x = 4 + 2 * (string_width(name) + 1);
            if (current_load)
                c.DrawText
                (   percent_x, 0
                ,   std::format("{:5.1f}%", *current_load * 100.0)
                ,   load_color(*current_load)
                );
            else
                c.DrawText(percent_x, 0, "unavailable");
            const auto y = [height](double load)
            {   return top + static_cast<int>
                (   std::lround
                    (   (1.0 - std::clamp(load, 0.0, 1.0)) * (height - 1 - top)
                    )
                );
            };
            int previous_row = -1;
            for (const int percent : {100, 50, 0})
            {   const int row = y(percent / 100.0) / cell_height;
                if (row == previous_row)
                    continue;
                previous_row = row;
                const auto marker = std::to_string(percent);
                c.DrawText
                (   2 * (3 - static_cast<int>(marker.size()))
                ,   row * cell_height
                ,   marker
                ,   active_theme().axis
                );
            }
            if (!n)
                return;
            const int plot_width = width - axis_px;
            const auto x = [width, plot_width, n, interval](std::size_t k)
            {   return width - 1 - static_cast<int>
                (   std::lround
                    (   sample_slots(n - 1 - k, interval) * (plot_width - 1)
                    /   (window - 1)
                    )
                );
            };
            const auto fill = [&](int px, double load)
            {   c.DrawPointLine(px, y(load), px, height - 1, load_color(load));
            };
            std::optional<double> previous;
            int previous_x = 0;
            for (std::size_t k = 0; k < n; ++k)
            {   const auto& sample = history[history.size() - n + k];
                const auto current = sample ? value(*sample) : std::nullopt;
                const int current_x = x(k);
                if (current)
                {   const int span = current_x - previous_x;
                    if (previous && span)
                        for (int px = previous_x + 1; px <= current_x; ++px)
                            fill
                            (   px
                            ,   *previous + (*current - *previous)
                                * (px - previous_x) / span
                            );
                    else
                        fill(current_x, *current);
                }
                previous = current;
                previous_x = current_x;
            }
        }
    )
    |   size(HEIGHT, GREATER_THAN, min_height)
    |   flex
    ;
    return hbox
    (   {   left_separator ? info_separator() : emptyElement()
        ,   text(" ")
        ,   std::move(plot)
        ,   text(" ")
        }
    )
    |   flex
    ;
}

// Both series as lines in a single canvas: GPU load shaded by load_color and
// GPU memory usage in the application's purple graph color. The legends sit in
// the upper left corner of the canvas, in headroom reserved above the plot
// area; the load marker and percentage are shaded like the load line. White
// 0-100 markers on the left give the percentage scale.
template <typename LoadValue, typename MemoryValue>
ftxui::Element gpu_plot_load_n_memory
(   std::string load_name
,   std::optional<double> current_load
,   std::string memory_name
,   std::string memory_percent
,   circular_buffer_64<hwinfo::result<hwinfo::GpuStatus>> const& history
,   LoadValue load_value
,   MemoryValue memory_value
,   double interval = 1.0
)
{   using namespace ftxui;
    const std::size_t n = visible_samples(history.size(), interval);
    auto plot = canvas
    (   [   &history, n, interval, load_value, memory_value, current_load
        ,   load_name = std::move(load_name)
        ,   memory_name = std::move(memory_name)
        ,   memory_percent = std::move(memory_percent)
        ]
        (Canvas& c)
        {   paint_background(c);
            constexpr int legend_rows = 2;
            constexpr int cell_height = 4;
            constexpr int top = legend_rows * cell_height;
            // Room for the widest percentage marker ("100") and a gap
            constexpr int axis_px = 2 * 4;
            const int width = c.width();
            const int height = c.height();
            if (width <= axis_px + 1 || height <= top + 1)
                return;

            c.DrawText
            (   0, 0, "■"
            ,   current_load ? load_color(*current_load) : Color::Default
            );
            c.DrawText(4, 0, load_name, active_theme().plot_text);
            const int percent_x = 4 + 2 * (string_width(load_name) + 1);
            if (current_load)
                c.DrawText
                (   percent_x, 0
                ,   std::format("{:5.1f}%", *current_load * 100.0)
                ,   load_color(*current_load)
                );
            else
                c.DrawText(percent_x, 0, "unavailable");
            c.DrawText(0, cell_height, "■", active_theme().graph);
            c.DrawText(4, cell_height, memory_name, active_theme().plot_text);
            c.DrawText
            (   4 + 2 * (string_width(memory_name) + 1), cell_height
            ,   memory_percent, active_theme().graph
            );

            const auto y = [height](double value)
            {   return top + static_cast<int>
                (   std::lround
                    (   (1.0 - std::clamp(value, 0.0, 1.0))
                    *   (height - 1 - top)
                    )
                );
            };
            // Percentage markers, right-aligned in the column left of the plot
            int previous_row = -1;
            for (const int percent : {100, 75, 50, 25, 0})
            {   const int row = y(percent / 100.0) / cell_height;
                if (row == previous_row)
                    continue;
                previous_row = row;
                const auto marker = std::to_string(percent);
                c.DrawText
                (   2 * (3 - static_cast<int>(marker.size()))
                ,   row * cell_height
                ,   marker
                ,   active_theme().axis
                );
            }

            if (!n)
                return;
            const int plot_width = width - axis_px;
            const auto x = [width, plot_width, n, interval](std::size_t k)
            {   return width - 1 - static_cast<int>
                (   std::lround
                    (   sample_slots(n - 1 - k, interval) * (plot_width - 1)
                    /   (window - 1)
                    )
                );
            };
            // Segments are split into one-pixel pieces so that the shade
            // follows the value along steep slopes
            const auto trace = [&](auto const& value, auto const& shade)
            {   std::optional<std::pair<int, int>> previous;
                double previous_value = 0.0;
                for (std::size_t k = 0; k < n; ++k)
                {   const auto& sample = history[history.size() - n + k];
                    const auto current = sample ? value(*sample) : std::nullopt;
                    if (!current)
                    {   previous.reset();
                        continue;
                    }
                    const std::pair<int, int> point{x(k), y(*current)};
                    if (previous)
                    {   const int dx = point.first - previous->first;
                        const int dy = point.second - previous->second;
                        const int steps
                        =   std::max({std::abs(dx), std::abs(dy), 1});
                        const auto at = [&](int i)
                        {   return std::pair
                            {   previous->first
                                + static_cast<int>(std::lround(double(dx) * i / steps))
                            ,   previous->second
                                + static_cast<int>(std::lround(double(dy) * i / steps))
                            };
                        };
                        for (int i = 0; i < steps; ++i)
                        {   const auto from = at(i);
                            const auto to = at(i + 1);
                            c.DrawPointLine
                            (   from.first, from.second, to.first, to.second
                            ,   shade
                                (   previous_value
                                    + (*current - previous_value)
                                    * (i + 0.5) / steps
                                )
                            );
                        }
                    }
                    else
                        c.DrawPoint(point.first, point.second, true, shade(*current));
                    previous = point;
                    previous_value = *current;
                }
            };
            trace(memory_value, [](double) { return active_theme().graph; });
            trace(load_value, [](double load) { return load_color(load); });
        }
    )
    |   size(HEIGHT, GREATER_THAN, 15)
    |   flex
    ;
    return hbox
    (   {   text(" ")
        ,   std::move(plot)
        ,   text(" ")
        }
    )
    |   flex
    ;
}

inline std::string gpu_memory_string(std::optional<hwinfo::Bytes> memory)
{   return memory
    ?   std::format("{:.2GiB}", *memory)
    :   "Unavailable"
    ;
}

inline ftxui::Element gpu_content
(   decltype(ftxui::App::Fullscreen()) const& screen
,   hwinfo::Gpu const& gpu
,   std::size_t gpu_position
,   monitor const& mon
)
{   using namespace ftxui;
    const auto& snap = mon();
    const hwinfo::GpuStatus* status
    =   gpu_position < snap.gpus.size() && snap.gpus[gpu_position]
    ?   &*snap.gpus[gpu_position]
    :   nullptr
    ;
    const auto total_memory
    =   status && status->memory_total
    ?   status->memory_total
    :   gpu.dedicated_memory ? gpu.dedicated_memory : gpu.shared_memory
    ;
    const auto used_memory = status ? status->memory_used : std::nullopt;
    const auto pcie_link = status && status->pcie_link
    ?   hwinfo::to_string(*status->pcie_link)
    :   std::string("Unavailable")
    ;
    const auto frequency = status && status->frequency
    ?   std::format("{:.0MHz}", *status->frequency)
    :   std::string("Unavailable")
    ;
    const auto memory_frequency = status && status->memory_frequency
    ?   std::format("{:.0MHz}", *status->memory_frequency)
    :   std::string("Unavailable")
    ;
    const auto temperature = status && status->temperature
    ?   std::format("{:.0f} °C", *status->temperature)
    :   std::string("Unavailable")
    ;
    const auto fan_speed = status && status->fan_speed
    ?   std::format("{:.0f}%", *status->fan_speed * 100.0)
    :   std::string("Unavailable")
    ;
    const auto power = status && status->power
    ?   std::format("{:.1W}", *status->power)
    :   std::string("Unavailable")
    ;
    const auto sms_cores = std::format
    (   "{} / {}"
    ,   gpu.compute_units ? std::to_string(*gpu.compute_units) : "Unavailable"
    ,   gpu.cores ? std::to_string(*gpu.cores) : "Unavailable"
    );
    std::string apis;
    for (const auto& api : gpu.compute_apis)
        apis += std::format
        (   "{}{}{}{}"
        ,   apis.empty() ? "" : ", "
        ,   api.name
        ,   api.version.empty() ? "" : " "
        ,   api.version
        );
    if (apis.empty())
        apis = "Unavailable";
    apis += ' ';

    static const circular_buffer_64<hwinfo::result<hwinfo::GpuStatus>> empty_history;
    const auto& history = gpu_position < mon.gpu_history().size()
    ?   mon.gpu_history()[gpu_position]
    :   empty_history
    ;
    const auto load = [](hwinfo::GpuStatus const& sample)
    {   return sample.utilization;
    };
    const auto memory_load = [memory = total_memory](hwinfo::GpuStatus const& sample)
    {   const auto total = sample.memory_total ? sample.memory_total : memory;
        return sample.memory_used && total && total->value
        ?   std::optional<double>
            (   static_cast<double>(sample.memory_used->value)
                / static_cast<double>(total->value)
            )
        :   std::nullopt
        ;
    };
    const auto has_load = std::any_of
    (   history.begin(), history.end()
    ,   [&](const auto& sample)
        {   return sample && load(*sample).has_value();
        }
    );
    const auto has_memory_load = std::any_of
    (   history.begin(), history.end()
    ,   [&](const auto& sample)
        {   return sample && memory_load(*sample).has_value();
        }
    );
    const auto base_load_name = std::format("GPU{}", gpu.index);
    const std::string base_memory_name
    =   gpu.type == hwinfo::GpuType::discrete ? "VRAM" : "RAM";
    // Pad both names to the same width so the percentages line up
    const auto name_width
    =   std::max(base_load_name.size(), base_memory_name.size());
    const auto load_name
    =   std::format("{:<{}}", base_load_name, name_width);
    const auto memory_name
    =   std::format("{:<{}}", base_memory_name, name_width);
    const auto memory_percent = used_memory && total_memory && total_memory->value
    ?   std::format
        (   "{:5.1f}%"
        ,   100.0 * static_cast<double>(used_memory->value)
            / static_cast<double>(total_memory->value)
        )
    :   std::string("unavailable")
    ;

    const auto video_load = [](hwinfo::GpuStatus const& sample)
    {   return sample.video_utilization;
    };
    const auto has_video_load = std::any_of
    (   history.begin(), history.end()
    ,   [&](const auto& sample)
        {   return sample && video_load(*sample).has_value();
        }
    );

    Elements plots;
    if (has_load && has_memory_load)
        plots.push_back
        (   gpu_plot_load_n_memory
            (   load_name
            ,   status ? status->utilization : std::nullopt
            ,   memory_name, memory_percent, history, load, memory_load
            ,   mon.interval_seconds()
            )
        );
    else if (has_load)
        plots.push_back
        (   gpu_plot_legend
            (   load_name, status ? status->utilization : std::nullopt
            ,   history, load, false, 15, mon.interval_seconds()
            )
        );
    else if (has_memory_load)
        plots.push_back
        (   gpu_plot_legend
            (   memory_name
            ,   used_memory && total_memory && total_memory->value
                ?   std::optional<double>
                    (   static_cast<double>(used_memory->value)
                        / static_cast<double>(total_memory->value)
                    )
                :   std::nullopt
            ,   history, memory_load, false, 15, mon.interval_seconds()
            )
        );
    const bool has_plots = !plots.empty();
    Element plot_content = emptyElement();
    if (plots.size() == 2)
        plot_content = screen.dimx() > 76
        ?   hbox(std::move(plots)) | flex
        :   vbox(std::move(plots)) | flex
        ;
    else if (!plots.empty())
        plot_content = std::move(plots.front()) | flex;

    Elements content
    (   {   text(std::format("Device {} - {}", gpu.index, hwinfo::to_string(gpu)))
            |   ftxui::bold
            |   hcenter
        ,   info_separator()
        ,   hbox
            (   {   vbox
            (   {   new_info_row(" Type", std::string(hwinfo::to_string(gpu.type)))
                ,   hbox
                    (   hbox
                        (   {   text(" Memory")
                            |   dim
                            |   size(WIDTH, EQUAL, 16)
                            ,   info_separator()
                            ,   text
                                (   std::format
                                    (   " {}/{}"
                                    ,   gpu_memory_string(used_memory)
                                    ,   gpu_memory_string(total_memory)
                                    )
                                )
                            }
                        )
                    )
                ,   new_info_row(" SMs / Cores", sms_cores)
                ,   new_info_row(" PCIe Link", pcie_link)
                ,   new_info_row(" Frequency", frequency)
                ,   new_info_row(" Memory Freq.", memory_frequency)
                ,   new_info_row(" Temperature", temperature)
                ,   new_info_row(" Fan Speed", fan_speed)
                ,   new_info_row(" Power", power)
                ,   new_info_row(" APIs", apis)
                }
            )
            ,   has_video_load
                ?   gpu_plot_legend
                (   "Video Encode/Decode", status ? status->video_utilization : std::nullopt
                ,   history, video_load, true, 8, mon.interval_seconds()
                )
                |   size(WIDTH, GREATER_THAN, 24)
                |   flex
                :   emptyElement()
            }
            )
        }
    );
    if (has_plots)
    {   content.push_back(info_separator());
        content.push_back(std::move(plot_content));
    }

    return vbox(std::move(content))
    |   borderStyled(active_theme().info_border)
    |   color(active_theme().text)
    |   flex
    ;
}

// Flows the device boxes into rows: as many per row as fit at the minimum
// width, each stretched to share the row but never beyond the maximum width,
// then wraps to the next row. A terminal narrower than the minimum gets one
// box per row at the available width.
// The rows share the available height, each box growing from the minimum
// height up to the maximum height; when the rows do not fit even at the
// minimum height, the caller's scroll view takes over.
inline ftxui::Element gpu_grid
(   int available_width
,   int available_height
,   ftxui::Elements devices
)
{   using namespace ftxui;
    const int count = static_cast<int>(devices.size());
    const int columns = std::max
    (   1, std::min(available_width / gpu_min_width, count)
    );
    const int row_count = (count + columns - 1) / columns;
    const int width = std::min(gpu_max_width, available_width / columns);
    const int height = std::clamp
    (   available_height / std::max(1, row_count)
    ,   gpu_min_height, gpu_max_height
    );
    Elements rows;
    for (int first = 0; first < count; first += columns)
    {   Elements row;
        for (int i = first; i < std::min(first + columns, count); ++i)
            row.push_back
            (   std::move(devices[i])
            |   size(WIDTH, EQUAL, width)
            |   size(HEIGHT, EQUAL, height)
            );
        rows.push_back(hbox(std::move(row)));
    }
    return vbox(std::move(rows));
}

} // namespace detail
