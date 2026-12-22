// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <ftxui/ftxui.hpp>

#include "commons.hpp"
#include "circular_buffer.hpp"
#include "scroll_view.hpp"
#include "sysproc.hpp"

namespace detail {

inline std::string process_text(std::string value)
{   for (auto& ch : value)
        if (static_cast<unsigned char>(ch) < 32 || ch == 127)
            ch = ' ';
    return value;
}

inline std::string process_command(const sysproc::process_info& process)
{   std::string command;
    for (const auto& arg : process.args)
    {   if (!command.empty())
            command += ' ';
        command += arg;
    }
    return process_text(command.empty() ? process.name : command);
}

inline std::string process_number(double value, std::size_t width)
{   auto formatted = std::format("{:.1f}", value);
    return formatted.size() <= width ? formatted : std::format("{:.1e}", value);
}

inline std::string process_io_rate(double bytes_per_sec, std::size_t width)
{   if (!std::isfinite(bytes_per_sec))
        return bytes_per_sec < 0.0 ? "-inf" : "nan";

    constexpr double kibibyte = 1024.0;
    double value = bytes_per_sec;
    std::string_view unit = "B/s";
    if (std::abs(value) >= kibibyte)
    {   value /= kibibyte;
        unit = "K/s";
    }
    if (std::abs(value) >= kibibyte)
    {   value /= kibibyte;
        unit = "M/s";
    }
    if (std::abs(value) >= kibibyte)
    {   value /= kibibyte;
        unit = "G/s";
    }
    if (std::abs(value) >= kibibyte)
    {   value /= kibibyte;
        unit = "T/s";
    }

    auto formatted = std::format("{:.2f} {}", value, unit);
    if (formatted.size() <= width)
        return formatted;
    return std::format("{:.1e} {}", value, unit);
}

struct plot_series
{   std::string label;
    std::optional<double> value;
    const circular_buffer_64<std::optional<double>>* history;
    bool load_colored;                    // Shaded by load instead of the theme graph color
};

// Plot of two series in [0, 1] with a one-line legend:
// "PID: <pid> | ■ <label>: <value> | ■ <label>: <value>", the PID number in bold yellow.
inline ftxui::Element usage_plot
(   std::optional<uint32_t> pid
,   plot_series first
,   plot_series second
,   double interval = 1.0
)
{
    using namespace ftxui;
    auto plot = canvas
    ([pid, first, second, interval](Canvas& c)
    {   paint_background(c);
        constexpr int legend_rows = 1;
        constexpr int cell_height = 4;
        constexpr int top = legend_rows * cell_height;
        constexpr int axis_px = 8;
        const int width = c.width();
        const int height = c.height();
        if (width <= axis_px + 1 || height <= top + 1)
            return;

        int legend_x = 0;
        const auto text = [&](std::string_view value, Color color = Color::Default)
        {   c.DrawText(legend_x, 0, value, color);
            legend_x += 2 * string_width(value);
        };
        const auto separator = [&]
        {   c.DrawText(legend_x, 0, " | ", [](Cell& cell) { cell.dim = true; });
            legend_x += 6;
        };
        const auto shade_of = [](const plot_series& series, double value)
        {   return series.load_colored ? load_color(value) : active_theme().graph;
        };
        const auto legend = [&](const plot_series& series)
        {   const auto color = series.load_colored
                ? series.value ? load_color(*series.value) : Color::Default
                : active_theme().graph;
            c.DrawText(legend_x, 0, "■", color);
            legend_x += 2;
            text(" " + series.label + ": ", active_theme().plot_text);
            const auto value = series.value
                ? std::format("{:.1f}%", *series.value * 100.0) : "unavailable";
            c.DrawText(legend_x, 0, value, color);
            legend_x += 2 * string_width(value);
        };
        text("PID: ", active_theme().plot_text);
        if (pid)
        {   const auto number = std::to_string(*pid);
            c.DrawText
            (   legend_x, 0, number
            ,   [](Cell& cell)
                {   cell.bold = true;
                    cell.foreground_color = active_theme().pid;
                }
            );
            legend_x += 2 * string_width(number);
        }
        else
            text("unavailable");
        separator();
        legend(first);
        separator();
        legend(second);

        const auto y = [height](double value)
        {   return top + static_cast<int>
            (std::lround((1.0 - std::clamp(value, 0.0, 1.0))
                         * (height - 1 - top)));
        };
        int previous_row = -1;
        for (const int percent : {100, 50, 0})
        {   const int row = y(percent / 100.0) / cell_height;
            if (row == previous_row)
                continue;
            previous_row = row;
            const auto marker = std::to_string(percent);
            c.DrawText(2 * (3 - static_cast<int>(marker.size())),
                       row * cell_height, marker, active_theme().axis);
        }

        const int plot_width = width - axis_px;
        const auto trace = [&](const plot_series& series)
        {   const auto& history = *series.history;
            const std::size_t n = detail::visible_samples(history.size(), interval);
            std::optional<std::pair<int, int>> previous;
            double previous_value = 0.0;
            for (std::size_t k = 0; k < n; ++k)
            {   const auto current = history[history.size() - n + k];
                if (!current)
                {   previous.reset();
                    continue;
                }
                const int x = width - 1 - static_cast<int>
                    (std::lround(detail::sample_slots(n - 1 - k, interval)
                                  * (plot_width - 1)
                                  / (detail::window - 1)));
                const std::pair<int, int> point{x, y(*current)};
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
                        c.DrawPointLine(from.first, from.second,
                                        to.first, to.second,
                                        shade_of(series, previous_value
                                            + (*current - previous_value)
                                            * (i + 0.5) / steps));
                    }
                }
                else
                    c.DrawPoint(point.first, point.second, true,
                                shade_of(series, *current));
                previous = point;
                previous_value = *current;
            }
        };
        trace(first);
        trace(second);
    }) | flex;

    return hbox({text(" "), std::move(plot), text(" ")})
        | borderStyled(active_theme().plot_border)
        | size(HEIGHT, GREATER_THAN, 10)
        | size(HEIGHT, LESS_THAN, 15);
}

inline ftxui::Element process_usage_plot
(   std::optional<uint32_t> pid
,   std::optional<double> cpu_load
,   std::optional<double> ram_load
,   const circular_buffer_64<std::optional<double>>& cpu_history
,   const circular_buffer_64<std::optional<double>>& ram_history
,   double interval = 1.0
)
{   return usage_plot
    (   pid
    ,   {"CPU", cpu_load, &cpu_history, true}
    ,   {"RAM", ram_load, &ram_history, false}
    ,   interval
    );
}

// With several GPUs the plots are told apart by the index that the GPU tab uses
inline ftxui::Element process_gpu_plot
(   std::optional<uint32_t> pid
,   std::optional<std::size_t> index
,   std::optional<double> gpu_load
,   std::optional<double> vram_load
,   const circular_buffer_64<std::optional<double>>& gpu_history
,   const circular_buffer_64<std::optional<double>>& vram_history
,   double interval = 1.0
)
{   const auto suffix = index ? std::to_string(*index) : std::string{};
    return usage_plot
    (   pid
    ,   {"GPU" + suffix, gpu_load, &gpu_history, true}
    ,   {"VRAM" + suffix, vram_load, &vram_history, false}
    ,   interval
    );
}

// Narrowest a plot is laid out: it holds the longest legend, a seven-digit PID
// with 100.0% on a GPU of two digits
inline constexpr int process_plot_min_width = 54;
inline constexpr int process_plot_row_height = 10;

// Plots in as many columns of at least process_plot_min_width as fit in
// width, with the plots of each row sharing it equally. The rows are filled
// evenly (4 plots in 3 columns are 2 + 2); only an odd count can leave the
// last row with fewer plots, which then share the whole width.
inline ftxui::Element process_plot_grid(ftxui::Elements plots, int width)
{   using namespace ftxui;
    const int count = static_cast<int>(plots.size());
    if (count == 0)
        return emptyElement();
    const int columns = std::clamp(width / process_plot_min_width, 1, count);
    const int rows = (count + columns - 1) / columns;
    const int per_row = (count + rows - 1) / rows;
    Elements lines;
    for (int first = 0; first < count; first += per_row)
    {   Elements line;
        for (int i = first; i < std::min(first + per_row, count); ++i)
            line.push_back(std::move(plots[static_cast<std::size_t>(i)]) | xflex);
        auto row = hbox(std::move(line));
        lines.push_back
        (   rows > 1 ? std::move(row) | size(HEIGHT, EQUAL, process_plot_row_height)
                     : std::move(row)
        );
    }
    return vbox(std::move(lines));
}

inline std::string process_time
(   sysproc::time_point start_time
,   sysproc::time_point now = std::chrono::time_point_cast<std::chrono::microseconds>
        (std::chrono::system_clock::now())
)
{   if (start_time.time_since_epoch().count() == 0)
        return "--:--:--";
    const auto elapsed = now - start_time;
    if (elapsed.count() < 0)
        return "--:--:--";
    const auto total_seconds
        = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(elapsed).count());
    const auto hours = total_seconds / 3600;
    const auto minutes = (total_seconds % 3600) / 60;
    const auto remaining_seconds = total_seconds % 60;
    return std::format("{:02d}:{:02d}:{:02d}", hours, minutes, remaining_seconds);
}

enum class prc_column
{   pid, user, state, threads, cpu, memory, gpu, vram, time, read, write, command, count
};

inline constexpr int prc_header_lines = 1;

struct prc_sort_state
{   std::optional<prc_column> column;
    bool descending = true;
    std::optional<uint32_t> selected_pid;
    bool tree = false;
    bool per_core = false;
    std::string filter;
    std::unordered_map<uint32_t, uint64_t> collapsed;
    std::unordered_map<uint32_t, int> tree_marker_offsets;
    std::array<ftxui::Box, static_cast<std::size_t>(prc_column::count)> headers;
    std::vector<prc_column> visible;
};

struct process_row
{   const sysproc::process_info* process;
    std::string command;
    std::string username;
    std::string prefix;
    bool has_children = false;
};

inline std::vector<process_row> prc_rows
(   const std::vector<sysproc::process_info>& processes, const prc_sort_state* sort
)
{   std::vector<process_row> ordered;
    ordered.reserve(processes.size());
    for (const auto& process : processes)
        ordered.push_back({&process, process_command(process), process_text(process.username)});
    const auto matches = [sort](const process_row& row)
    {   return !sort || sort->filter.empty()
            || std::to_string(row.process->pid).find(sort->filter) != std::string::npos
            || row.username.find(sort->filter) != std::string::npos
            || row.command.find(sort->filter) != std::string::npos;
    };
    if (sort && sort->column)
    {   const auto less = [column = *sort->column](const process_row& a, const process_row& b)
        {   const auto& x = *a.process;
            const auto& y = *b.process;
            const auto number_less = [](double lhs, double rhs)
            {   if (std::isnan(lhs)) return !std::isnan(rhs);
                if (std::isnan(rhs)) return false;
                return lhs < rhs;
            };
            switch (column)
            {   case prc_column::pid:     return x.pid < y.pid;
                case prc_column::user:    return a.username < b.username;
                case prc_column::state:   return std::string_view(sysproc::to_string(x.state)) < sysproc::to_string(y.state);
                case prc_column::threads: return x.thread_count < y.thread_count;
                case prc_column::cpu:     return number_less(x.cpu_percent, y.cpu_percent);
                case prc_column::memory:  return x.memory_bytes < y.memory_bytes;
                case prc_column::gpu:     return number_less(x.gpu.percent, y.gpu.percent);
                case prc_column::vram:    return x.gpu.vram_bytes < y.gpu.vram_bytes;
                case prc_column::time:    return x.start_time < y.start_time;
                case prc_column::read:    return number_less(x.io_read_bytes_per_sec, y.io_read_bytes_per_sec);
                case prc_column::write:   return number_less(x.io_write_bytes_per_sec, y.io_write_bytes_per_sec);
                case prc_column::command: return a.command < b.command;
                case prc_column::count:   return false;
            }
            return false;
        };
        std::stable_sort(ordered.begin(), ordered.end(), [&](const auto& a, const auto& b)
        {   return sort->descending ? less(b, a) : less(a, b); });
    }
    if (!sort || !sort->tree)
    {   std::erase_if(ordered, [&](const auto& row) { return !matches(row); });
        return ordered;
    }

    std::vector<std::size_t> rank(processes.size());
    for (std::size_t i = 0; i < ordered.size(); ++i)
        rank[ordered[i].process - processes.data()] = i;
    auto roots = sysproc::build_process_tree(processes);
    std::vector<process_row> tree_rows;
    tree_rows.reserve(ordered.size());
    const auto visit = [&](auto&& self, std::vector<sysproc::process_node>& nodes,
                           const std::string& indent, bool root) -> void
    {   std::stable_sort(nodes.begin(), nodes.end(), [&](const auto& a, const auto& b)
        {   return rank[a.proc_index] < rank[b.proc_index]; });
        for (std::size_t i = 0; i < nodes.size(); ++i)
        {   auto& node = nodes[i];
            const bool last = i + 1 == nodes.size();
            auto row = ordered[rank[node.proc_index]];
            row.prefix = root ? "" : indent + (last ? "└─ " : "├─ ");
            row.has_children = !node.children.empty() && sort->filter.empty();
            const auto collapsed = sort->collapsed.find(row.process->pid);
            const bool closed = collapsed != sort->collapsed.end()
                && collapsed->second == row.process->start_time_raw;
            if (matches(row))
                tree_rows.push_back(std::move(row));
            if (!closed || !sort->filter.empty())
                self(self, node.children, root ? "" : indent + (last ? "   " : "│  "), false);
        }
    };
    visit(visit, roots, "", true);
    return tree_rows;
}

inline bool prc_row_click
(   ftxui::Event event
,   const scroll_state& scroll
,   const std::vector<sysproc::process_info>& processes
,   prc_sort_state& sort
,   uint64_t total_memory_bytes = 0
)
{
    (void)total_memory_bytes;
    using namespace ftxui;
    if (!event.is_mouse())
        return false;
    const auto& mouse = event.mouse();
    if (mouse.button != Mouse::Left || mouse.motion != Mouse::Pressed
        || !scroll.view.Contain(mouse.x, mouse.y))
        return false;
    const int first_row_y = scroll.view.y_min + prc_header_lines;
    if (mouse.y < first_row_y)
        return false;
    const std::size_t row_index
        = static_cast<std::size_t>(mouse.y - first_row_y + scroll.offset);
    auto ordered = prc_rows(processes, &sort);
    if (row_index >= ordered.size())
        return false;
    const auto& row = ordered[row_index];
    if (sort.tree && row.has_children)
    {   const auto& command = sort.headers[static_cast<std::size_t>(prc_column::command)];
        const auto marker = sort.tree_marker_offsets.find(row.process->pid);
        if (marker == sort.tree_marker_offsets.end())
            return false;
        const int marker_x = command.x_min + 1 + marker->second;
        if (mouse.x == marker_x)
        {   const auto it = sort.collapsed.find(row.process->pid);
            if (it != sort.collapsed.end() && it->second == row.process->start_time_raw)
                sort.collapsed.erase(it);
            else
                sort.collapsed[row.process->pid] = row.process->start_time_raw;
        }
    }
    sort.selected_pid = row.process->pid;
    return true;
}

inline bool prc_sort_click
(   ftxui::Event event, const scroll_state& scroll, prc_sort_state& sort
)
{   using namespace ftxui;
    if (!event.is_mouse())
        return false;
    const auto& mouse = event.mouse();
    if (mouse.button != Mouse::Left || mouse.motion != Mouse::Pressed
        || !scroll.view.Contain(mouse.x, mouse.y)
        || mouse.y != scroll.view.y_min)
        return false;
    for (const auto column : sort.visible)
    {   const auto& box = sort.headers[static_cast<std::size_t>(column)];
        if (mouse.x < box.x_min || mouse.x > box.x_max)
            continue;
        sort.descending = sort.column == column ? !sort.descending : true;
        sort.column = column;
        return true;
    }
    return false;
}

struct prc_cell
{   std::string value;
    int max_width;
    bool numeric = false;
    bool bright = false;
    std::optional<ftxui::Color> foreground;
};

struct prc_table_row
{   std::vector<prc_cell> cells;
    bool selected = false;
};

class prc_table_node : public ftxui::Node, public virtual_scroll_content
{
public:
    prc_table_node
    (   std::vector<prc_table_row> rows, std::vector<int> column_widths
    ,   int min_width, prc_sort_state* sort
    )
    :   rows_(std::move(rows)), column_widths_(std::move(column_widths))
    ,   min_width_(min_width), sort_(sort)
    ,   columns_(sort ? sort->visible : std::vector<prc_column>{})
    {}

    void set_scroll_view(ftxui::Box view, int offset, int pinned) override
    {   view_ = view;
        offset_ = offset;
        pinned_ = pinned;
        has_view_ = true;
    }

    void ComputeRequirement() override
    {   for (auto& child : children_)
            child->ComputeRequirement();
        requirement_ = {};
        requirement_.min_x = min_width_;
        requirement_.min_y = static_cast<int>(rows_.size());
        requirement_.flex_grow_x = 1;
        requirement_.flex_shrink_x = 1;
    }

    void SetBox(ftxui::Box box) override
    {   Node::SetBox(box);
        const auto view = has_view_ ? view_ : box;
        const int offset = has_view_ ? offset_ : 0;
        const int pinned = has_view_ ? pinned_ : 0;
        has_view_ = false;
        const int height = std::max(0, view.y_max - view.y_min + 1);
        const auto row_count = rows_.size();
        std::vector<std::size_t> visible;
        visible.reserve(std::min(row_count, static_cast<std::size_t>(height)));
        for (int i = 0; i < pinned && i < height
             && static_cast<std::size_t>(i) < row_count; ++i)
            visible.push_back(static_cast<std::size_t>(i));
        const auto first = std::min
        (   row_count, static_cast<std::size_t>(pinned) + static_cast<std::size_t>(offset)
        );
        for (auto i = first; i < row_count && visible.size() < static_cast<std::size_t>(height); ++i)
            visible.push_back(i);

        if (visible != visible_)
        {   visible_ = std::move(visible);
            build_visible_table();
        }
        if (!children_.empty())
        {   auto table_box = view;
            table_box.y_max = table_box.y_min + static_cast<int>(visible_.size()) - 1;
            children_[0]->SetBox(table_box);
        }
    }

private:
    void build_visible_table()
    {   using namespace ftxui;
        children_.clear();
        if (visible_.empty())
            return;

        std::vector<std::vector<Element>> elements;
        elements.reserve(visible_.size());
        for (const auto index : visible_)
        {   const auto& row = rows_[index];
            std::vector<Element> cells;
            cells.reserve(row.cells.size());
            for (std::size_t i = 0; i < row.cells.size(); ++i)
            {   const auto& cell = row.cells[i];
                auto element = text(cell.value) | size(WIDTH, LESS_THAN, cell.max_width);
                if (cell.numeric)
                    element = std::move(element) | align_right | xflex_grow_factor(0);
                if (index > 0 && !cell.bright && !row.selected)
                    element = std::move(element) | dim;
                if (cell.foreground)
                    element = std::move(element) | color(*cell.foreground);
                if (i < column_widths_.size())
                    element = std::move(element) | size(WIDTH, EQUAL, column_widths_[i]);
                cells.push_back(std::move(element));
            }
            elements.push_back(std::move(cells));
        }

        auto table = Table(std::move(elements));
        table.SelectAll().SeparatorVertical(EMPTY);
        table.SelectAll().DecorateCells
        (   [](Element cell)
            {   return hbox({text(" "), std::move(cell) | xflex_grow})
                | xflex_grow_factor(0);
            }
        );
        table.SelectColumn(-1).DecorateCells(xflex);
        for (std::size_t i = 0; i < visible_.size(); ++i)
        {   const auto index = visible_[i];
            auto row = table.SelectRow(static_cast<int>(i));
            if (index == 0)
            {   row.Decorate(ftxui::bold);
                row.DecorateCells(bgcolor(active_theme().header_row));
                row.DecorateSeparatorVertical(bgcolor(active_theme().header_row));
                if (sort_)
                    for (std::size_t column = 0; column < columns_.size(); ++column)
                        table.SelectCell(static_cast<int>(column), static_cast<int>(i)).DecorateCells
                        (   reflect(sort_->headers[static_cast<std::size_t>(columns_[column])])
                        );
            }
            else if (rows_[index].selected)
            {   row.DecorateCells(bgcolor(active_theme().selected_row));
                row.DecorateSeparatorVertical(bgcolor(active_theme().selected_row));
            }
            else if (index % 2 == 0)
            {   row.DecorateCells(bgcolor(active_theme().stripe_row));
                row.DecorateSeparatorVertical(bgcolor(active_theme().stripe_row));
            }
        }
        children_.push_back(table.Render());
        children_[0]->ComputeRequirement();
    }

    std::vector<prc_table_row> rows_;
    std::vector<int> column_widths_;
    int min_width_;
    prc_sort_state* sort_;
    std::vector<prc_column> columns_;
    ftxui::Box view_;
    int offset_ = 0;
    int pinned_ = 0;
    bool has_view_ = false;
    std::vector<std::size_t> visible_;
};

// gpu_memory_bytes is empty when no GPU was detected, which hides the GPU
// columns; it is zero when GPUs exist but their memory is unknown.
inline ftxui::Element prc_content
(   const std::vector<sysproc::process_info>& processes, int width
,   uint64_t total_memory_bytes = 0
,   prc_sort_state* sort = nullptr
,   std::size_t logical_cpus = 0
,   std::optional<uint64_t> gpu_memory_bytes = std::nullopt
)
{   using namespace ftxui;
    if (sort)
        sort->visible.clear();
    if (sort && !sort->collapsed.empty())
    {   std::unordered_map<uint32_t, uint64_t> current;
        for (const auto& process : processes)
            current[process.pid] = process.start_time_raw;
        std::erase_if(sort->collapsed, [&](const auto& entry)
        {   const auto it = current.find(entry.first);
            return it == current.end() || it->second != entry.second;
        });
    }
    if (processes.empty())
    {   if (sort)
            sort->selected_pid.reset();
        return text("No processes available (enumeration may have failed)");
    }
    auto ordered = prc_rows(processes, sort);
    if (sort && !sort->filter.empty()
        && std::none_of(ordered.begin(), ordered.end(), [&](const auto& row)
           { return sort->selected_pid == row.process->pid; }))
        sort->selected_pid = ordered.empty() ? std::nullopt
            : std::optional<uint32_t>(ordered.front().process->pid);
    if (sort && !sort->selected_pid && !ordered.empty())
        sort->selected_pid = ordered.front().process->pid;

    bool show_details = width >= 60;
    bool show_state = width >= 100;
    bool show_io = width >= 140;
    bool show_gpu = gpu_memory_bytes.has_value();
    int pid_width = 10;
    int cpu_width = 8;
    std::vector<prc_table_row> rows;
    std::vector<std::string> commands;
    std::vector<int> column_widths;
    rows.reserve(processes.size() + 1);
    commands.reserve(processes.size() + 1);
    auto make_row = [&](const process_row* entry)
    {   const auto* process = entry ? entry->process : nullptr;
        prc_table_row row;
        row.selected = process && sort && sort->selected_pid == process->pid;
        const auto cell = [&](prc_column id, std::string value, int max_width,
                              bool numeric = false, bool bright = false)
        {   const auto column = row.cells.size();
            if (!process && sort)
            {   sort->visible.push_back(id);
                if (sort->column == id)
                    value = (sort->descending ? "▼ " : "▲ ") + value;
                max_width = std::max(max_width, string_width(value));
            }
            if (column_widths.size() <= column)
                column_widths.resize(column + 1);
            column_widths[column] = std::max
            (   column_widths[column], std::min(string_width(value), max_width)
            );
            row.cells.push_back({std::move(value), max_width, numeric, bright});
        };
        auto pid = process ? std::to_string(process->pid) : "PID";
        if (process && static_cast<int>(pid.size()) > pid_width)
            pid = pid.substr(0, static_cast<std::size_t>(pid_width - 1)) + "…";
        cell(prc_column::pid, std::move(pid), pid_width, true);
        if (show_details)
            cell(prc_column::user, process ? entry->username : "USER", 8);
        if (show_state)
        {   cell(prc_column::state, process ? sysproc::to_string(process->state) : "STATE", 9);
            cell(prc_column::threads, process ? std::to_string(process->thread_count) : "THR", 10, true);
        }
        const auto cpu_load = process
            ? sysproc::process_cpu_load(process->cpu_percent, !(sort && sort->per_core), logical_cpus)
            : std::nullopt;
        cell
        (   prc_column::cpu
        ,   process
            ?   cpu_load ? process_number(*cpu_load * 100.0, cpu_width) : "--"
            :   "CPU%"
        ,   cpu_width, true, true
        );
        if (process)
            row.cells.back().foreground = cpu_load ? load_color(*cpu_load) : Color::Default;
        if (show_details)
        {   cell
            (   prc_column::memory, process
                    ?   total_memory_bytes
                        ?   process_number
                            (   static_cast<double>(process->memory_bytes)
                                / static_cast<double>(total_memory_bytes) * 100.0
                            ,   9
                            )
                        :   "--"
                    :   "MEM%"
            ,   9, true
            );
        }
        if (show_gpu)
        {   const bool gpu_active = process && process->gpu.active;
            cell
            (   prc_column::gpu
            ,   process
                ?   gpu_active ? process_number(process->gpu.percent, 7) : "--"
                :   "GPU%"
            ,   7, true, gpu_active
            );
            if (gpu_active)
                row.cells.back().foreground = load_color(process->gpu.percent / 100.0);
            const auto vram_load = process
                ? sysproc::process_vram_load(process->gpu.vram_bytes, *gpu_memory_bytes)
                : std::nullopt;
            cell
            (   prc_column::vram
            ,   process
                ?   vram_load && process->gpu.vram_bytes > 0
                    ?   process_number(*vram_load * 100.0, 7)
                    :   "--"
                :   "VRAM%"
            ,   7, true
            );
        }
        if (show_details)
            cell(prc_column::time, process ? process_time(process->start_time) : "ELAPSED", 10, true);
        if (show_io)
        {   cell(prc_column::read, process ? process_io_rate(process->io_read_bytes_per_sec, 12) : "IO/R", 12, true);
            cell(prc_column::write, process ? process_io_rate(process->io_write_bytes_per_sec, 12) : "IO/W", 12, true);
        }
        auto command = process ? entry->command : "COMMAND";
        if (!process && sort)
        {   sort->visible.push_back(prc_column::command);
            if (sort->column == prc_column::command)
                command = (sort->descending ? "▼ " : "▲ ") + command;
        }
        commands.push_back(std::move(command));
        return row;
    };
    int fixed_width = 0;
    while (true)
    {   rows.clear();
        commands.clear();
        column_widths.clear();
        if (sort)
            sort->visible.clear();
        rows.push_back(make_row(nullptr));
        for (const auto& entry : ordered)
            rows.push_back(make_row(&entry));
        fixed_width = 2 * static_cast<int>(column_widths.size()) + 1;
        for (const auto column_width : column_widths)
            fixed_width += column_width;
        // Keep enough room for commands and the scrollbar at narrow widths.
        if (!sort || width - fixed_width >= 19)
            break;
        if (show_io)
            show_io = false;
        else if (show_state)
            show_state = false;
        else if (show_gpu)
            show_gpu = false;
        else if (show_details)
            show_details = false;
        else if (pid_width > 3)
            --pid_width;
        else if (cpu_width > 4)
            --cpu_width;
        else
            break;
    }
    const int command_width = std::max(1, width - fixed_width);
    if (sort)
        sort->tree_marker_offsets.clear();
    int command_min_width = 0;
    for (std::size_t i = 0; i < rows.size(); ++i)
    {   if (i > 0 && sort && sort->tree)
        {   const auto& entry = ordered[i - 1];
            auto prefix = entry.prefix;
            const int prefix_limit = std::max
            (   0, command_width - 3 - std::min(8, string_width(commands[i]))
            );
            while (string_width(prefix) > prefix_limit)
            {   if (string_width(prefix) <= 3)
                {   prefix.clear();
                    break;
                }
                prefix.erase(0, prefix.starts_with("│") ? std::string("│  ").size() : 3);
            }
            if (entry.has_children)
                sort->tree_marker_offsets[entry.process->pid] = string_width(prefix);
            const auto collapsed = sort->collapsed.find(entry.process->pid);
            const bool closed = collapsed != sort->collapsed.end()
                && collapsed->second == entry.process->start_time_raw;
            commands[i] = prefix
                + (entry.has_children ? (closed ? "▶ " : "▼ ") : "  ")
                + commands[i];
        }
        command_min_width = std::max
        (   command_min_width, std::min(string_width(commands[i]), command_width)
        );
        rows[i].cells.push_back({std::move(commands[i]), command_width});
    }

    return std::make_shared<prc_table_node>
    (   std::move(rows), std::move(column_widths), fixed_width + command_min_width, sort
    );
}

} // namespace detail

#include "detail/prc_tab.hpp"
