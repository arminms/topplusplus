// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <catch2/catch_test_macros.hpp>

#include "sysproc.hpp"
#include "prc_elements.hpp"
#include "scroll_view.hpp"
#include "detail/process_control.hpp"

#if defined(__linux__)
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

std::string render(ftxui::Element element, int width, int height = 10)
{   auto screen = ftxui::Screen::Create
    (   ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(height)
    );
    ftxui::Render(screen, std::move(element));
    return screen.ToString();
}

}

TEST_CASE("Process tab controls remain usable after construction")
{   using namespace ftxui;
    monitor monitors;
    auto app = App::Fullscreen();
    scroll_state scroll;
    detail::prc_tab_state state;
    auto tab = detail::prc_tab_content(app, monitors, scroll, state);

    auto screen = Screen::Create(Dimension::Fixed(100), Dimension::Fixed(30));
    Render(screen, tab->Render());
    REQUIRE(state.prc_table);

    state.per_core_button->TakeFocus();
    REQUIRE(tab->OnEvent(Event::Return));
    REQUIRE(state.prc_sort.per_core);
    REQUIRE_FALSE(state.prc_table);

    state.tree_button->TakeFocus();
    REQUIRE(tab->OnEvent(Event::Return));
    REQUIRE(state.prc_sort.tree);

    state.prc_sort.filter = "original";
    scroll.offset = 5;
    state.filter_button->TakeFocus();
    REQUIRE(tab->OnEvent(Event::Return));
    REQUIRE(state.captures_input());
    REQUIRE(tab->OnEvent(Event::Character('x')));
    REQUIRE(state.prc_sort.filter != "original");
    REQUIRE(scroll.offset == 0);
    REQUIRE(tab->OnEvent(Event::Escape));
    REQUIRE(state.prc_sort.filter == "original");
    REQUIRE_FALSE(state.captures_input());

    if (!monitors().processes.empty())
    {   const auto& process = monitors().processes.front();
        state.prc_sort.selected_pid = process.pid;
        state.kill_button->TakeFocus();
        REQUIRE(tab->OnEvent(Event::Return));
        REQUIRE(state.captures_input());
        REQUIRE_FALSE(state.process_error);
        REQUIRE(state.target_pid == process.pid);
        REQUIRE(state.target_start == process.start_time_raw);
        REQUIRE(state.target_action == detail::process_action::kill);
        REQUIRE(tab->OnEvent(Event::Return));
        REQUIRE_FALSE(state.captures_input());
    }

    state.prc_sort.selected_pid.reset();
    state.terminate_button->TakeFocus();
    REQUIRE(tab->OnEvent(Event::Return));
    REQUIRE(state.captures_input());
    REQUIRE(state.process_error);
    REQUIRE(state.process_message == "No process is selected.");
    REQUIRE(tab->OnEvent(Event::Return));
    REQUIRE_FALSE(state.captures_input());

    if (!monitors().processes.empty())
    {   state.prc_sort.filter.clear();
        state.prc_sort.tree = false;
        state.prc_table = detail::prc_content
            (monitors().processes, 100, 0, &state.prc_sort);
        auto table_screen = Screen::Create(Dimension::Fixed(100), Dimension::Fixed(5));
        Render(table_screen, state.prc_table | scroll_view(scroll, true, detail::prc_header_lines));
        Mouse mouse;
        mouse.button = Mouse::Left;
        mouse.motion = Mouse::Pressed;
        mouse.x = scroll.view.x_min + 1;
        mouse.y = scroll.view.y_min + 1;
        REQUIRE(detail::prc_tab_click(Event::Mouse("", mouse), scroll, monitors, state));
        REQUIRE(state.prc_sort.selected_pid == monitors().processes.front().pid);
        REQUIRE(monitors.selected_process_pid() == state.prc_sort.selected_pid);
        REQUIRE_FALSE(state.prc_table);
    }
}

TEST_CASE("Process plot shows PID and usage on one line")
{   circular_buffer_64<std::optional<double>> cpu_history;
    circular_buffer_64<std::optional<double>> ram_history;
    const auto draw = [&](std::optional<uint32_t> pid, std::optional<double> cpu,
                          std::optional<double> ram)
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(90), ftxui::Dimension::Fixed(12)
        );
        ftxui::Render
        (   screen, detail::process_usage_plot(pid, cpu, ram, cpu_history, ram_history)
        );
        return screen;
    };
    const auto line = [](ftxui::Screen& screen, int y)
    {   std::string result;
        for (int x = 0; x < screen.dimx(); ++x)
        {   const auto& character = screen.PixelAt(x, y).character;
            result += character.empty() ? " " : character.size() > 1 ? "#" : character;
        }
        return result;
    };
    auto screen = draw(12345, 0.5, 0.25);
    auto legend = line(screen, 1);
    REQUIRE(legend.find("PID: 12345 | # CPU: 50.0% | # RAM: 25.0%") != std::string::npos);
    const auto first_separator = legend.find(" | ");
    const auto second_separator = legend.find(" | ", first_separator + 3);
    REQUIRE(first_separator != std::string::npos);
    REQUIRE(second_separator != std::string::npos);
    for (const auto start : {first_separator, second_separator})
        for (std::size_t x = start; x < start + 3; ++x)
        {   INFO("legend: " << legend << ", separator cell " << x
                 << ": " << screen.PixelAt(static_cast<int>(x), 1).character);
            REQUIRE(screen.PixelAt(static_cast<int>(x), 1).dim);
        }
    const auto cpu = legend.find("50.0%");
    const auto ram = legend.find("25.0%");
    REQUIRE(screen.PixelAt(static_cast<int>(cpu), 1).foreground_color == detail::load_color(0.5));
    REQUIRE(screen.PixelAt(static_cast<int>(ram), 1).foreground_color == detail::active_theme().graph);

    screen = draw(std::nullopt, std::nullopt, std::nullopt);
    legend = line(screen, 1);
    REQUIRE(legend.find("PID: unavailable | # CPU: unavailable | # RAM: unavailable")
            != std::string::npos);
}

TEST_CASE("Process plot shows only 100, 50 and 0 axis markers")
{   circular_buffer_64<std::optional<double>> history;
    for (const int height : {10, 12, 15})
    {   INFO("height " << height);
        auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(80), ftxui::Dimension::Fixed(height)
        );
        ftxui::Render
        (   screen, detail::process_usage_plot(1, 0.5, 0.25, history, history)
        );
        std::vector<std::string> markers;
        for (int y = 2; y < height - 1; ++y)
        {   std::string marker;
            for (int x = 2; x < 5; ++x)
            {   const auto& character = screen.PixelAt(x, y).character;
                if (character >= "0" && character <= "9")
                    marker += character;
            }
            if (!marker.empty())
                markers.push_back(marker);
        }
        REQUIRE(markers == std::vector<std::string>{"100", "50", "0"});
    }
}

TEST_CASE("Process plot Chaikin smoothing preserves endpoints and softens peaks")
{   const std::vector<detail::plot_point> points
    {   {0.0, 0.0, 0.0}
    ,   {2.0, 2.0, 1.0}
    ,   {4.0, 0.0, 0.0}
    };
    const auto smoothed = detail::chaikin_smooth(points);
    REQUIRE(smoothed.size() == 6);
    REQUIRE(smoothed.front().x == points.front().x);
    REQUIRE(smoothed.front().y == points.front().y);
    REQUIRE(smoothed.back().x == points.back().x);
    REQUIRE(smoothed.back().y == points.back().y);
    REQUIRE(smoothed[2].value == 0.75);
    REQUIRE(smoothed[3].value == 0.75);
}

TEST_CASE("Process plot reflects normalized CPU values and history")
{   circular_buffer_64<std::optional<double>> raw;
    circular_buffer_64<std::optional<double>> scaled;
    circular_buffer_64<std::optional<double>> ram;
    raw.push(sysproc::process_cpu_load(200, false, 4));
    scaled.push(sysproc::process_cpu_load(200, true, 4));
    const auto draw = [&](bool per_core)
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(80), ftxui::Dimension::Fixed(12)
        );
        ftxui::Render
        (   screen, detail::process_usage_plot
            (   1, sysproc::process_cpu_load(200, !per_core, 4), std::nullopt
            ,   per_core ? raw : scaled, ram
            )
        );
        return screen;
    };
    auto single = draw(true);
    auto total = draw(false);
    const auto legend = [](ftxui::Screen& screen)
    {   std::string result;
        for (int x = 0; x < screen.dimx(); ++x)
            result += screen.PixelAt(x, 1).character;
        return result;
    };
    REQUIRE(legend(single).find("CPU: 200.0%") != std::string::npos);
    REQUIRE(legend(total).find("CPU: 50.0%") != std::string::npos);
    const auto trace_row = [](ftxui::Screen& screen, ftxui::Color shade)
    {   for (int y = 2; y < screen.dimy() - 1; ++y)
            for (int x = 5; x < screen.dimx() - 1; ++x)
                if (screen.PixelAt(x, y).foreground_color == shade)
                    return y;
        return -1;
    };
    const int single_row = trace_row(single, detail::load_color(2.0));
    const int total_row = trace_row(total, detail::load_color(0.5));
    REQUIRE(single_row >= 0);
    REQUIRE(total_row > single_row);
}

TEST_CASE("Process table shows sampled information and adapts to width")
{   sysproc::process_info process;
    process.pid = 123;
    process.username = "alice";
    process.state = sysproc::process_state::running;
    process.thread_count = 4;
    process.cpu_percent = 125.5;
    process.memory_bytes = 32 * 1024 * 1024;
    process.cpu_time_sec = 12.5;
    process.start_time = std::chrono::time_point_cast<std::chrono::microseconds>
        (std::chrono::system_clock::now())
        - std::chrono::seconds(12);
    process.io_read_bytes_per_sec = 2048;
    process.io_write_bytes_per_sec = 3072;
    process.args = {"worker", "--test"};
    const std::vector processes{process};

    const auto compact = render
    (   detail::prc_content(processes, 80, 1024ull * 1024 * 1024, nullptr, 1), 80
    );
    REQUIRE(compact.find("123") != std::string::npos);
    REQUIRE(compact.find("alice") != std::string::npos);
    REQUIRE(compact.find("125.5") != std::string::npos);
    REQUIRE(compact.find("3.1") != std::string::npos);
    REQUIRE(compact.find("ELAPSED") != std::string::npos);
    REQUIRE(compact.find("00:00:12") != std::string::npos);
    REQUIRE(compact.find("worker --test") != std::string::npos);
    REQUIRE(compact.find("IO/R") == std::string::npos);

    const auto wide = render
    (   detail::prc_content(processes, 160, 1024ull * 1024 * 1024, nullptr, 1), 160
    );
    REQUIRE(wide.find("Running") != std::string::npos);
    REQUIRE(wide.find("IO/R") != std::string::npos);
    REQUIRE(wide.find("IO/W") != std::string::npos);
    REQUIRE(wide.find("2.00 K/s") != std::string::npos);
    REQUIRE(wide.find("3.00 K/s") != std::string::npos);

    const auto narrow = render(detail::prc_content(processes, 35, 0, nullptr, 1), 35);
    REQUIRE(narrow.find("123") != std::string::npos);
    REQUIRE(narrow.find("125.5") != std::string::npos);
    REQUIRE(narrow.find("worker") != std::string::npos);
    REQUIRE(narrow.find("MEM%") == std::string::npos);
}

TEST_CASE("Process table handles empty snapshots and scrolling")
{   REQUIRE(render(detail::prc_content({}, 80), 80).find("No processes available")
            != std::string::npos);
    std::vector<sysproc::process_info> processes(20);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].name = "worker" + std::to_string(i + 1);
    }
    scroll_state scroll;
    auto draw = [&]
    {   return render(detail::prc_content(processes, 80) | scroll_view(scroll, true, detail::prc_header_lines), 80, 5);
    };
    REQUIRE(draw().find("worker1") != std::string::npos);
    REQUIRE(scroll.max_offset > 0);
    REQUIRE(scroll.view_height == 4);
    scroll.offset = scroll.max_offset;
    const auto bottom = draw();
    REQUIRE(bottom.find("PID") != std::string::npos);
    REQUIRE(bottom.find("COMMAND") != std::string::npos);
    REQUIRE(bottom.find("worker20") != std::string::npos);
    REQUIRE(bottom.find("worker1 ") == std::string::npos);
}

TEST_CASE("Process table keeps its header aligned while scrolling")
{   std::vector<sysproc::process_info> processes(20);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = i == processes.size() - 1 ? 123456 : 1;
        processes[i].cpu_percent = i == processes.size() - 1 ? 1234.5 : 1.0;
        processes[i].name = "worker" + std::to_string(i + 1);
    }
    for (const int width : {35, 80, 110, 160})
    {   INFO("width: " << width);
        scroll_state scroll;
        const auto draw = [&]
        {   auto screen = ftxui::Screen::Create
            (   ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(7)
            );
            ftxui::Render(screen, detail::prc_content(processes, width, 0, nullptr, 1) | scroll_view(scroll, true, detail::prc_header_lines));
            return screen;
        };
        const auto line = [&](ftxui::Screen& screen, int y)
        {   std::string result;
            for (int x = 0; x < width; ++x)
            {   const auto& character = screen.PixelAt(x, y).character;
                result += character.empty() ? " " : character;
            }
            return result;
        };
        auto top = draw();
        REQUIRE(scroll.max_offset > 0);
        const auto header = line(top, 0);
        scroll.offset = scroll.max_offset;
        auto bottom = draw();
        REQUIRE(line(bottom, 0) == header);
        const auto row = line(bottom, 6);
        INFO(header << "\n" << row);
        for (const auto& [label, value] : std::vector<std::pair<std::string, std::string>>
             {{"PID", "123456"}, {"CPU%", "1234.5"}})
        {   const auto position = header.find(label);
            REQUIRE(position != std::string::npos);
            const auto end = position + label.size();
            REQUIRE(end >= value.size());
            REQUIRE(row.substr(end - value.size(), value.size()) == value);
        }
        REQUIRE(row.find("worker20") != std::string::npos);
    }
}

TEST_CASE("Cached process table follows the viewport and keeps global column widths")
{   using namespace ftxui;
    std::vector<sysproc::process_info> processes(300);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].name = "worker" + std::to_string(i + 1);
    }
    processes.back().pid = 12345678;
    processes.back().username = "longuser";
    detail::prc_sort_state sort;
    sort.selected_pid = 199;
    scroll_state scroll;
    auto table = detail::prc_content(processes, 80, 0, &sort, 1)
        | scroll_view(scroll, true, detail::prc_header_lines);
    const auto draw = [&](int height)
    {   auto screen = Screen::Create(Dimension::Fixed(80), Dimension::Fixed(height));
        Render(screen, table);
        return screen;
    };
    const auto line = [](Screen& screen, int y)
    {   std::string result;
        for (int x = 0; x < screen.dimx(); ++x)
            result += screen.PixelAt(x, y).character;
        return result;
    };
    auto screen = draw(5);
    const auto header = line(screen, 0);
    REQUIRE(scroll.max_offset == 296);
    REQUIRE(line(screen, 1).find("worker1") != std::string::npos);

    scroll.offset = 198;
    screen = draw(5);
    REQUIRE(line(screen, 0) == header);
    REQUIRE(line(screen, 1).find("worker199") != std::string::npos);
    REQUIRE(screen.PixelAt(0, 1).background_color == detail::active_theme().selected_row);
    Mouse mouse;
    mouse.button = Mouse::Left;
    mouse.motion = Mouse::Pressed;
    mouse.x = 1;
    mouse.y = 2;
    REQUIRE(detail::prc_row_click(Event::Mouse("", mouse), scroll, processes, sort));
    REQUIRE(sort.selected_pid == 200);

    scroll.offset = scroll.max_offset;
    screen = draw(5);
    REQUIRE(line(screen, 0) == header);
    REQUIRE(line(screen, 4).find("12345678") != std::string::npos);
    REQUIRE(line(screen, 4).find("worker300") != std::string::npos);
    screen = draw(8);
    REQUIRE(scroll.offset == scroll.max_offset);
    REQUIRE(line(screen, 0) == header);
    REQUIRE(line(screen, 7).find("worker300") != std::string::npos);
    scroll.offset = 1000;
    screen = draw(1);
    REQUIRE(scroll.offset == scroll.max_offset);
    REQUIRE(line(screen, 0).find("worker300") != std::string::npos);
}

TEST_CASE("Filtered virtual process table clamps a previous scroll position")
{   std::vector<sysproc::process_info> processes(30);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].name = "worker";
    }
    processes[27].name = "unique-match";
    detail::prc_sort_state sort;
    scroll_state scroll;
    auto draw = [&]
    {   return render(detail::prc_content(processes, 80, 0, &sort, 1)
                     | scroll_view(scroll, true, detail::prc_header_lines), 80, 5);
    };
    draw();
    scroll.offset = scroll.max_offset;
    sort.filter = "unique-match";
    auto output = draw();
    REQUIRE(scroll.offset == 0);
    REQUIRE(scroll.max_offset == 0);
    REQUIRE(sort.selected_pid == 28);
    REQUIRE(output.find("unique-match") != std::string::npos);
    sort.filter = "no match";
    output = draw();
    REQUIRE_FALSE(sort.selected_pid);
    REQUIRE(output.find("COMMAND") != std::string::npos);
    REQUIRE(output.find("unique-match") == std::string::npos);
}

TEST_CASE("Cached virtual process rows support and clear text selection")
{   using namespace ftxui;
    std::vector<sysproc::process_info> processes(20);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].name = "worker" + std::to_string(i + 1);
    }
    scroll_state scroll;
    auto table = detail::prc_content(processes, 80, 0, nullptr, 1)
        | scroll_view(scroll, true, detail::prc_header_lines);
    auto screen = Screen::Create(Dimension::Fixed(80), Dimension::Fixed(5));
    Render(screen, table);
    scroll.offset = 10;
    Selection selection(0, 1, 78, 1);
    screen = Screen::Create(Dimension::Fixed(80), Dimension::Fixed(5));
    Render(screen, table.get(), selection);
    REQUIRE(selection.GetParts().find("worker11") != std::string::npos);
    int selected_x = -1;
    for (int x = 0; x < 79; ++x)
        if (screen.PixelAt(x, 1).character == "w")
        {   selected_x = x;
            break;
        }
    REQUIRE(selected_x >= 0);
    REQUIRE(screen.PixelAt(selected_x, 1).inverted);

    screen = Screen::Create(Dimension::Fixed(80), Dimension::Fixed(5));
    Render(screen, table);
    REQUIRE_FALSE(screen.PixelAt(selected_x, 1).inverted);
}

TEST_CASE("Process command falls back to name and removes control characters")
{   sysproc::process_info process;
    process.name = "task\nname";
    REQUIRE(detail::process_command(process) == "task name");
    process.args = {"task", "arg\tvalue"};
    REQUIRE(detail::process_command(process) == "task arg value");
}

TEST_CASE("Process filter matches PID user and command in flat and tree views")
{   std::vector<sysproc::process_info> processes(3);
    processes[0].pid = 123;
    processes[0].name = "parent";
    processes[0].start_time_raw = 1;
    processes[1].pid = 456;
    processes[1].ppid = 123;
    processes[1].username = "alice";
    processes[1].args = {"worker", "--special"};
    processes[2].pid = 789;
    processes[2].username = "bob";
    processes[2].name = "other";
    detail::prc_sort_state sort;
    sort.selected_pid = 123;
    for (const bool tree : {false, true})
    {   sort.tree = tree;
        sort.collapsed[123] = 1;
        for (const std::string filter : {"456", "lic", "special"})
        {   sort.filter = filter;
            const auto rows = detail::prc_rows(processes, &sort);
            REQUIRE(rows.size() == 1);
            REQUIRE(rows.front().process->pid == 456);
            const auto output = render(detail::prc_content(processes, 80, 0, &sort), 80);
            REQUIRE(output.find("worker --special") != std::string::npos);
            REQUIRE(output.find("parent") == std::string::npos);
            REQUIRE(sort.selected_pid == 456);
        }
        sort.filter = "no match";
        REQUIRE(detail::prc_rows(processes, &sort).empty());
        render(detail::prc_content(processes, 80, 0, &sort), 80);
        REQUIRE_FALSE(sort.selected_pid);
    }
    sort.tree = false;
    sort.filter = "o";
    sort.column = detail::prc_column::pid;
    sort.descending = true;
    scroll_state scroll;
    render(detail::prc_content(processes, 80, 0, &sort)
           | scroll_view(scroll, true, detail::prc_header_lines), 80, 5);
    ftxui::Mouse mouse;
    mouse.button = ftxui::Mouse::Left;
    mouse.motion = ftxui::Mouse::Pressed;
    mouse.x = scroll.view.x_min;
    mouse.y = scroll.view.y_min + 1;
    REQUIRE(detail::prc_row_click(ftxui::Event::Mouse("", mouse), scroll, processes, sort));
    REQUIRE(sort.selected_pid == 789);
}

#if defined(__linux__)
TEST_CASE("Process actions target the confirmed process identity")
{   for (const auto action : {detail::process_action::terminate, detail::process_action::kill})
    {   const pid_t child = fork();
        REQUIRE(child >= 0);
        if (child == 0)
        {   for (;;)
                pause();
        }
        struct child_guard
        {   pid_t pid;
            ~child_guard()
            {   if (pid > 0)
                {   ::kill(pid, SIGKILL);
                    waitpid(pid, nullptr, 0);
                }
            }
        } guard{child};
        const auto processes = sysproc::list_processes();
        const auto found = std::find_if(processes.begin(), processes.end(),
            [&](const auto& process) { return process.pid == static_cast<uint32_t>(child); });
        REQUIRE(found != processes.end());
        REQUIRE(found->start_time_raw != 0);
        REQUIRE_FALSE(detail::send_process_action(child, found->start_time_raw + 1, action).empty());
        REQUIRE(::kill(child, 0) == 0);
        REQUIRE(detail::send_process_action(child, found->start_time_raw, action).empty());
        int status = 0;
        REQUIRE(waitpid(child, &status, 0) == child);
        guard.pid = -1;
        REQUIRE(WIFSIGNALED(status));
        REQUIRE(WTERMSIG(status) == (action == detail::process_action::terminate ? SIGTERM : SIGKILL));
    }
    REQUIRE_FALSE(detail::send_process_action(0, 1, detail::process_action::kill).empty());
}
#endif

TEST_CASE("Process table keeps large numeric values readable")
{   sysproc::process_info process;
    process.pid = 4294967295u;
    process.thread_count = 4294967295u;
    process.cpu_percent = 123456789.0;
    process.memory_bytes = UINT64_MAX;
    process.name = "worker";
    const auto output = render
    (   detail::prc_content({process}, 100, 1024ull * 1024 * 1024, nullptr, 1), 100
    );
    REQUIRE(output.find("4294967295") != std::string::npos);
    REQUIRE(output.find("1.2e+08") != std::string::npos);
    REQUIRE(output.find("1.7e+12") != std::string::npos);
    REQUIRE(output.find("worker") != std::string::npos);
}

TEST_CASE("Process table has a shaded header and alternating borderless rows")
{   std::vector<sysproc::process_info> processes(3);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].username = "alice";
        processes[i].name = "worker";
    }
    auto screen = ftxui::Screen::Create
    (   ftxui::Dimension::Fixed(80), ftxui::Dimension::Fixed(5)
    );
    ftxui::Render(screen, detail::prc_content(processes, 80));
    const auto stripe = detail::active_theme().stripe_row;
    const auto header_background = detail::active_theme().header_row;
    for (int x = 0; x < 80; ++x)
    {   REQUIRE(screen.PixelAt(x, 0).background_color == header_background);
        REQUIRE(screen.PixelAt(x, 1).background_color != stripe);
        REQUIRE(screen.PixelAt(x, 2).background_color == stripe);
        REQUIRE(screen.PixelAt(x, 3).background_color != stripe);
        for (int y = 0; y < 4; ++y)
        {   REQUIRE(screen.PixelAt(x, y).character != "│");
            REQUIRE(screen.PixelAt(x, y).character != "─");
        }
    }
    std::string row;
    for (int x = 0; x < screen.dimx(); ++x)
    {   const auto& character = screen.PixelAt(x, 1).character;
        row += character.empty() ? " " : character;
    }
    REQUIRE(row.find("1  alice") != std::string::npos);
}

TEST_CASE("Process selection highlights the entire row")
{   std::vector<sysproc::process_info> processes(2);
    processes[0].pid = 1;
    processes[0].name = "first";
    processes[1].pid = 2;
    processes[1].name = "second";
    processes[1].cpu_percent = 50;
    detail::prc_sort_state sort;
    scroll_state scroll;
    const auto draw = [&]
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(80), ftxui::Dimension::Fixed(6)
        );
        ftxui::Render
        (   screen, detail::prc_content(processes, 80, 0, &sort, 1)
                    | scroll_view(scroll, true, detail::prc_header_lines)
        );
        return screen;
    };
    auto screen = draw();
    ftxui::Mouse mouse;
    mouse.button = ftxui::Mouse::Left;
    mouse.motion = ftxui::Mouse::Pressed;
    mouse.x = 10;
    mouse.y = scroll.view.y_min + 2;
    REQUIRE(detail::prc_row_click(ftxui::Event::Mouse("", mouse), scroll, processes, sort));
    REQUIRE(sort.selected_pid == 2);
    screen = draw();
    const auto highlight = detail::active_theme().selected_row;
    for (int x = 0; x < 80; ++x)
    {   INFO("column " << x);
        REQUIRE(screen.PixelAt(x, 2).background_color == highlight);
        REQUIRE(screen.PixelAt(x, 1).background_color != highlight);
    }
    bool cpu_color_seen = false;
    for (int x = 0; x < 80; ++x)
        if (screen.PixelAt(x, 2).foreground_color == detail::load_color(0.5))
            cpu_color_seen = true;
    REQUIRE(cpu_color_seen);
}

TEST_CASE("Process row selection follows the scrolled and sorted table")
{   std::vector<sysproc::process_info> processes(8);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].name = "worker";
    }
    detail::prc_sort_state sort;
    sort.column = detail::prc_column::pid;
    sort.descending = true;
    scroll_state scroll;
    const auto draw = [&]
    {   return render(detail::prc_content(processes, 80, 0, &sort)
                     | scroll_view(scroll, true, detail::prc_header_lines), 80, 4);
    };
    draw();
    scroll.offset = 2;
    draw();
    ftxui::Mouse mouse;
    mouse.button = ftxui::Mouse::Left;
    mouse.motion = ftxui::Mouse::Pressed;
    mouse.x = 1;
    mouse.y = scroll.view.y_min;
    REQUIRE_FALSE(detail::prc_row_click(ftxui::Event::Mouse("", mouse), scroll, processes, sort));
    mouse.y += 1;
    REQUIRE(detail::prc_row_click(ftxui::Event::Mouse("", mouse), scroll, processes, sort));
    REQUIRE(sort.selected_pid == 6);
}

TEST_CASE("Only selected process values and CPU values are undimmed")
{   std::vector<sysproc::process_info> processes(2);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   auto& process = processes[i];
        process.pid = static_cast<uint32_t>(i + 1);
        process.username = "user";
        process.state = sysproc::process_state::running;
        process.thread_count = 4;
        process.cpu_percent = 50;
        process.memory_bytes = 100;
        process.io_read_bytes_per_sec = 1024;
        process.io_write_bytes_per_sec = 2048;
        process.name = i == 0 ? "first" : "second";
    }
    detail::prc_sort_state sort;
    scroll_state scroll;
    const auto draw = [&]
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(160), ftxui::Dimension::Fixed(6)
        );
        ftxui::Render
        (   screen, detail::prc_content(processes, 160, 1000, &sort, 1)
                    | scroll_view(scroll, true, detail::prc_header_lines) | ftxui::color(detail::active_theme().text)
        );
        return screen;
    };
    const auto check_row = [](ftxui::Screen& screen, int y, bool selected)
    {   int cpu_chars = 0;
        int other_chars = 0;
        for (int x = 1; x < 159; ++x)
        {   const auto& cell = screen.PixelAt(x, y);
            if (cell.character.empty() || cell.character == " ")
                continue;
            INFO("row " << y << ", column " << x << ": " << cell.character);
            if (cell.foreground_color == detail::load_color(0.5))
            {   REQUIRE_FALSE(cell.dim);
                ++cpu_chars;
            }
            else
            {   REQUIRE(cell.dim == !selected);
                ++other_chars;
            }
        }
        REQUIRE(cpu_chars > 0);
        REQUIRE(other_chars > 0);
    };
    auto screen = draw();
    check_row(screen, 1, true);
    check_row(screen, 2, false);

    ftxui::Mouse mouse;
    mouse.button = ftxui::Mouse::Left;
    mouse.motion = ftxui::Mouse::Pressed;
    mouse.x = 10;
    mouse.y = scroll.view.y_min + 2;
    REQUIRE(detail::prc_row_click(ftxui::Event::Mouse("", mouse), scroll, processes, sort));
    screen = draw();
    check_row(screen, 1, false);
    check_row(screen, 2, true);
}

TEST_CASE("Process table adds left padding to every column")
{   sysproc::process_info process;
    process.pid = 123;
    process.username = "user";
    process.state = sysproc::process_state::running;
    process.thread_count = 123;
    process.cpu_percent = 12.3;
    process.memory_bytes = 12 * 1024 * 1024;
    process.cpu_time_sec = 12.3;
    process.io_read_bytes_per_sec = 12.3 * 1024;
    process.io_write_bytes_per_sec = 12.3 * 1024;
    process.name = "worker";
    constexpr int width = 160;
    constexpr int height = 12;
    auto screen = ftxui::Screen::Create
    (   ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(height)
    );
    ftxui::Render(screen, detail::prc_content({process}, width));
    const auto line = [&](int y)
    {   std::string result;
        for (int x = 0; x < width; ++x)
        {   const auto& character = screen.PixelAt(x, y).character;
            result += character.empty() ? " " : character;
        }
        return result;
    };
    const auto header = line(0);
    std::string output;
    for (int y = 0; y < height; ++y)
        output += line(y) + '\n';
    INFO(header << "\n" << output);
    REQUIRE(header.find("IO/R") != std::string::npos);
    REQUIRE(header.find("IO/W") != std::string::npos);
    REQUIRE(output.find("COMMAND") != std::string::npos);
    REQUIRE(output.find("123") != std::string::npos);
    REQUIRE(output.find("worker") != std::string::npos);
}

TEST_CASE("Process table header is bold and unselected process contents are dim")
{   sysproc::process_info process;
    process.pid = 123;
    process.name = "worker";
    auto screen = ftxui::Screen::Create
    (   ftxui::Dimension::Fixed(80), ftxui::Dimension::Fixed(10)
    );
    ftxui::Render(screen, detail::prc_content({process}, 80));
    bool header_seen = false;
    bool process_seen = false;
    for (int y = 0; y < screen.dimy(); ++y)
        for (int x = 0; x < screen.dimx(); ++x)
        {   const auto& cell = screen.PixelAt(x, y);
            if (cell.character == "P")
            {   REQUIRE_FALSE(cell.dim);
                REQUIRE(cell.bold);
                header_seen = true;
            }
            if (cell.character == "w")
            {   REQUIRE(cell.dim);
                process_seen = true;
            }
        }
    REQUIRE(header_seen);
    REQUIRE(process_seen);
}

TEST_CASE("Process CPU values use load colors")
{   std::vector<sysproc::process_info> processes(4);
    const std::vector<double> loads{0.0, 50.0, 100.0, 250.0};
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].cpu_percent = loads[i];
        processes[i].name = "worker";
    }
    auto screen = ftxui::Screen::Create
    (   ftxui::Dimension::Fixed(80), ftxui::Dimension::Fixed(8)
    );
    ftxui::Render(screen, detail::prc_content(processes, 80, 0, nullptr, 1) | ftxui::color(detail::active_theme().text));
    int cpu_end = -1;
    for (int x = 0; x < screen.dimx(); ++x)
        if (screen.PixelAt(x, 0).character == "%")
            cpu_end = x;
    REQUIRE(cpu_end >= 0);
    REQUIRE(screen.PixelAt(cpu_end, 0).foreground_color == detail::active_theme().text);
    for (std::size_t i = 0; i < loads.size(); ++i)
    {   const auto value = std::format("{:.1f}", loads[i]);
        const int row = static_cast<int>(i) + 1;
        int start = -1;
        for (int x = 0; x + static_cast<int>(value.size()) <= screen.dimx(); ++x)
        {   bool matches = true;
            for (std::size_t j = 0; j < value.size(); ++j)
            {   const auto& cell = screen.PixelAt(x + static_cast<int>(j), row);
                if (cell.character != std::string(1, value[j]))
                {   matches = false;
                    break;
                }
            }
            if (matches)
            {   start = x;
                break;
            }
        }
        REQUIRE(start >= 0);
        for (std::size_t j = 0; j < value.size(); ++j)
        {   const auto& cell = screen.PixelAt(start + static_cast<int>(j), row);
            REQUIRE(cell.character == std::string(1, value[j]));
            REQUIRE(cell.foreground_color == detail::load_color(loads[i] / 100.0));
        }
        REQUIRE(screen.PixelAt(1, row).foreground_color == detail::active_theme().text);
    }
}

TEST_CASE("Process table fills the width by expanding the command column")
{   sysproc::process_info process;
    process.pid = 123;
    process.name = std::string(200, 'x');
    const auto draw = [&](int width)
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(5)
        );
        ftxui::Render(screen, detail::prc_content({process}, width));
        return screen;
    };
    auto narrow = draw(80);
    auto wider = draw(90);
    REQUIRE(narrow.PixelAt(79, 1).character == "x");
    REQUIRE(wider.PixelAt(89, 1).character == "x");
    for (int x = 0; x < 80; ++x)
        REQUIRE(narrow.PixelAt(x, 0).character == wider.PixelAt(x, 0).character);

    auto wide = draw(160);
    REQUIRE(wide.PixelAt(159, 1).character == "x");
    int command_characters = 0;
    for (int x = 0; x < 160; ++x)
        if (wide.PixelAt(x, 1).character == "x")
            ++command_characters;
    REQUIRE(command_characters > 60);
}

TEST_CASE("Process table right-aligns numeric columns at each layout width")
{   sysproc::process_info first;
    first.pid = 1;
    first.username = "alice";
    first.state = sysproc::process_state::running;
    first.thread_count = 2;
    first.cpu_percent = 1.0;
    first.memory_bytes = 1024 * 1024;
    first.cpu_time_sec = 3.0;
    first.start_time = std::chrono::time_point_cast<std::chrono::microseconds>
        (std::chrono::system_clock::now()) - std::chrono::seconds(3);
    first.io_read_bytes_per_sec = 1024;
    first.io_write_bytes_per_sec = 2048;
    first.name = "worker";
    auto second = first;
    second.pid = 123456;
    second.thread_count = 12345;
    second.cpu_percent = 1234.5;
    second.memory_bytes = 123456ull * 1024 * 1024;
    second.cpu_time_sec = 3603.45;
    second.start_time = std::chrono::time_point_cast<std::chrono::microseconds>
        (std::chrono::system_clock::now()) - std::chrono::seconds(3603);
    second.io_read_bytes_per_sec = 123456 * 1024;
    second.io_write_bytes_per_sec = 123456 * 1024;

    for (const int width : {35, 80, 110, 160})
    {   INFO("width: " << width);
        auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(6)
        );
        ftxui::Render
        (   screen
        ,   detail::prc_content({first, second}, width, 1000ull * 1024 * 1024, nullptr, 1)
        );
        const auto line = [&](int y)
        {   std::string result;
            for (int x = 0; x < width; ++x)
            {   const auto& character = screen.PixelAt(x, y).character;
                result += character.empty() ? " " : character;
            }
            return result;
        };
        const auto header = line(0);
        const auto short_row = line(1);
        const auto long_row = line(2);
        INFO(header << "\n" << short_row << "\n" << long_row);
        const auto check = [&](std::string_view label, std::string_view short_value,
                               std::string_view long_value)
        {   const auto h = header.find(label);
            REQUIRE(h != std::string::npos);
            const auto end = h + label.size();
            REQUIRE(end >= short_value.size());
            REQUIRE(end >= long_value.size());
            REQUIRE(short_row.substr(end - short_value.size(), short_value.size()) == short_value);
            REQUIRE(long_row.substr(end - long_value.size(), long_value.size()) == long_value);
        };
        check("PID", "1", "123456");
        check("CPU%", "1.0", "1234.5");
        if (width >= 60)
        {   check("MEM%", "0.1", "12345.6");
            check("ELAPSED", "00:00:03", "01:00:03");
        }
        if (width >= 100)
            check("THR", "2", "12345");
        if (width >= 140)
        {   check("IO/R", "1.00 K/s", "120.56 M/s");
            check("IO/W", "2.00 K/s", "120.56 M/s");
        }
    }
}

TEST_CASE("Process table uses the available width beside the scrollbar")
{   sysproc::process_info process;
    process.pid = 4294967295u;
    process.username = "longusername";
    process.cpu_percent = 123456789.0;
    process.memory_bytes = UINT64_MAX;
    process.cpu_time_sec = 123456789.0;
    process.name = std::string(100, 'x');
    std::vector processes(10, process);
    scroll_state scroll;
    auto draw = [&]
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(80), ftxui::Dimension::Fixed(5)
        );
        ftxui::Render(screen, detail::prc_content(processes, 80) | scroll_view(scroll, true, detail::prc_header_lines));
        return screen;
    };
    auto top = draw();
    REQUIRE(top.PixelAt(78, 0).background_color == detail::active_theme().header_row);
    REQUIRE(scroll.max_offset > 0);
    scroll.offset = scroll.max_offset;
    auto bottom = draw();
    REQUIRE(bottom.PixelAt(78, 4).character == "x");

    processes.resize(1);
    auto unscrolled = draw();
    REQUIRE(scroll.max_offset == 0);
    REQUIRE(unscrolled.PixelAt(79, 0).background_color == detail::active_theme().header_row);
}

TEST_CASE("Process table sorts each visible column when clicked")
{   sysproc::process_info first;
    first.pid = 2;
    first.username = "zebra";
    first.state = sysproc::process_state::zombie;
    first.thread_count = 20;
    first.cpu_percent = 20;
    first.memory_bytes = 200;
    first.cpu_time_sec = 20;
    first.io_read_bytes_per_sec = 200;
    first.io_write_bytes_per_sec = 200;
    first.start_time = std::chrono::time_point_cast<std::chrono::microseconds>
        (std::chrono::system_clock::now()) - std::chrono::seconds(20);
    first.args = {"z-command"};
    auto second = first;
    second.pid = 10;
    second.username = "alice";
    second.state = sysproc::process_state::running;
    second.thread_count = 3;
    second.cpu_percent = 3;
    second.memory_bytes = 30;
    second.cpu_time_sec = 3;
    second.io_read_bytes_per_sec = 30;
    second.io_write_bytes_per_sec = 30;
    second.start_time = std::chrono::time_point_cast<std::chrono::microseconds>
        (std::chrono::system_clock::now()) - std::chrono::seconds(3);
    second.args = {"a-command"};

    for (const auto& [label, high_command] :
         std::vector<std::pair<std::string, std::string>>
         {{"PID", "a-command"}, {"USER", "z-command"}, {"STATE", "z-command"},
          {"THR", "z-command"}, {"CPU%", "z-command"}, {"MEM%", "z-command"},
          {"ELAPSED", "a-command"}, {"IO/R", "z-command"},
          {"IO/W", "z-command"}, {"COMMAND", "z-command"}})
    {   INFO(label);
        detail::prc_sort_state sort;
        scroll_state scroll;
        std::vector processes{first, second};
        const auto draw = [&]
        {   auto screen = ftxui::Screen::Create
            (   ftxui::Dimension::Fixed(160), ftxui::Dimension::Fixed(6)
            );
            ftxui::Render(screen, detail::prc_content(processes, 160, 1000, &sort)
                          | scroll_view(scroll, true, detail::prc_header_lines));
            return screen;
        };
        auto screen = draw();
        int x = -1;
        for (int i = 0; i + static_cast<int>(label.size()) <= 160; ++i)
        {   std::string text;
            for (std::size_t j = 0; j < label.size(); ++j)
                text += screen.PixelAt(i + static_cast<int>(j), 0).character;
            if (text == label)
            {   x = i;
                break;
            }
        }
        REQUIRE(x >= 0);
        ftxui::Mouse mouse;
        mouse.button = ftxui::Mouse::Left;
        mouse.motion = ftxui::Mouse::Pressed;
        mouse.x = x;
        mouse.y = scroll.view.y_min;
        const auto click = [&]
        {   return detail::prc_sort_click(ftxui::Event::Mouse("", mouse), scroll, sort); };
        REQUIRE(click());
        auto output = draw().ToString();
        INFO("x=" << x << " selected=" << static_cast<int>(*sort.column) << "\n" << output);
        REQUIRE(output.find("▼ " + label) != std::string::npos);
        const auto low_command = high_command == "z-command" ? "a-command" : "z-command";
        REQUIRE(output.find(high_command) != std::string::npos);
        REQUIRE(output.find(low_command) != std::string::npos);
        REQUIRE(output.find(high_command) < output.find(low_command));
        REQUIRE(click());
        output = draw().ToString();
        REQUIRE(output.find("▲ " + label) != std::string::npos);
        REQUIRE(output.find(low_command) < output.find(high_command));
    }
}

TEST_CASE("Process sorting tracks headers through scrolling and snapshot updates")
{   std::vector<sysproc::process_info> processes(20);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].name = "worker" + std::to_string(i + 1);
    }
    detail::prc_sort_state sort;
    scroll_state scroll;
    const auto draw = [&](int width)
    {   return render(detail::prc_content(processes, width, 1000, &sort)
                     | scroll_view(scroll, true, detail::prc_header_lines), width, 6);
    };
    draw(80);
    scroll.offset = scroll.max_offset;
    draw(80);
    const auto click = [&](detail::prc_column column, ftxui::Mouse::Button button,
                           ftxui::Mouse::Motion motion, int y)
    {   const auto& box = sort.headers[static_cast<std::size_t>(column)];
        ftxui::Mouse mouse;
        mouse.button = button;
        mouse.motion = motion;
        mouse.x = box.x_min;
        mouse.y = y;
        return detail::prc_sort_click(ftxui::Event::Mouse("", mouse), scroll, sort);
    };
    const int header_y = scroll.view.y_min;
    REQUIRE_FALSE(click(detail::prc_column::pid, ftxui::Mouse::Left, ftxui::Mouse::Released, header_y));
    REQUIRE_FALSE(click(detail::prc_column::pid, ftxui::Mouse::Right, ftxui::Mouse::Pressed, header_y));
    REQUIRE_FALSE(click(detail::prc_column::pid, ftxui::Mouse::Left, ftxui::Mouse::Pressed, header_y + 2));
    REQUIRE(click(detail::prc_column::pid, ftxui::Mouse::Left, ftxui::Mouse::Pressed, header_y));
    auto output = draw(80);
    REQUIRE(output.find("▼ PID") != std::string::npos);
    REQUIRE(click(detail::prc_column::cpu, ftxui::Mouse::Left, ftxui::Mouse::Pressed, header_y));
    output = draw(80);
    REQUIRE(output.find("▼ CPU%") != std::string::npos);
    REQUIRE(output.find("▼ PID") == std::string::npos);
    processes.back().cpu_percent = 100;
    scroll.offset = 0;
    output = draw(80);
    REQUIRE(output.find("worker20") != std::string::npos);
    output = draw(35);
    REQUIRE(output.find("▼ CPU%") != std::string::npos);
    REQUIRE(std::find(sort.visible.begin(), sort.visible.end(), detail::prc_column::user) == sort.visible.end());
    processes.clear();
    draw(80);
    REQUIRE(sort.visible.empty());
}

TEST_CASE("Process tree parent arrows follow the scrolled table")
{   std::vector<sysproc::process_info> processes(6);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].name = "process" + std::to_string(i + 1);
        processes[i].start_time_raw = i + 1;
    }
    processes[1].ppid = 1;
    processes[2].ppid = 2;
    processes[3].ppid = 1;
    processes[5].ppid = 5;
    detail::prc_sort_state sort;
    scroll_state scroll;
    const auto draw = [&](int width = 80)
    {   return render(detail::prc_content(processes, width, 0, &sort)
                     | scroll_view(scroll, true, detail::prc_header_lines), width, 4);
    };
    sort.tree = true;
    auto output = draw();
    ftxui::Mouse mouse;
    mouse.button = ftxui::Mouse::Left;
    mouse.motion = ftxui::Mouse::Pressed;
    REQUIRE(output.find("▼ process1") != std::string::npos);
    REQUIRE(output.find("├─ ▼ process2") != std::string::npos);
    REQUIRE(output.find("│  └─   process3") != std::string::npos);

    scroll.offset = 1;
    draw();
    mouse.y = scroll.view.y_min + 1;
    mouse.x = sort.headers[static_cast<std::size_t>(detail::prc_column::command)].x_min
        + 1 + ftxui::string_width("├─ ");
    REQUIRE(detail::prc_row_click(ftxui::Event::Mouse("", mouse), scroll, processes, sort));
    REQUIRE(sort.selected_pid == 2);
    output = draw();
    REQUIRE(output.find("├─ ▶ process2") != std::string::npos);
    REQUIRE(output.find("process3") == std::string::npos);
    REQUIRE(output.find("└─   process4") != std::string::npos);

    REQUIRE(detail::prc_row_click(ftxui::Event::Mouse("", mouse), scroll, processes, sort));
    output = draw();
    REQUIRE(output.find("process3") != std::string::npos);
    sort.tree = false;
    scroll.offset = 0;
    output = draw(35);
    REQUIRE(output.find("process1") != std::string::npos);
}

TEST_CASE("Process tree sorts siblings and forgets recycled collapsed parents")
{   std::vector<sysproc::process_info> processes(5);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].name = "p" + std::to_string(i + 1);
        processes[i].start_time_raw = 10 + i;
    }
    processes[1].ppid = 1;
    processes[2].ppid = 1;
    processes[3].ppid = 2;
    detail::prc_sort_state sort;
    sort.tree = true;
    sort.column = detail::prc_column::pid;
    sort.descending = true;
    auto rows = detail::prc_rows(processes, &sort);
    std::vector<uint32_t> ids;
    for (const auto& row : rows)
        ids.push_back(row.process->pid);
    REQUIRE(ids == std::vector<uint32_t>{5, 1, 3, 2, 4});

    sort.collapsed[2] = processes[1].start_time_raw;
    rows = detail::prc_rows(processes, &sort);
    REQUIRE(rows.size() == 4);
    processes[1].start_time_raw = 100;
    render(detail::prc_content(processes, 80, 0, &sort), 80);
    REQUIRE(sort.collapsed.empty());
    REQUIRE(detail::prc_rows(processes, &sort).size() == 5);

    sort.collapsed[1] = processes[0].start_time_raw;
    render(detail::prc_content({}, 80, 0, &sort), 80);
    REQUIRE(sort.collapsed.empty());
}

TEST_CASE("Process table keeps command header at responsive widths")
{   sysproc::process_info process;
    process.pid = 1234567890;
    process.username = "longusername";
    process.thread_count = 1234567890;
    process.cpu_percent = 1234567;
    process.memory_bytes = 1234567890;
    process.io_read_bytes_per_sec = 1e12;
    process.io_write_bytes_per_sec = 1e12;
    process.name = "worker";
    for (int width : {35, 60, 80, 100, 140, 160})
    {   INFO("width " << width);
        detail::prc_sort_state sort;
        const auto output = render(detail::prc_content({process}, width, 1000, &sort), width);
        REQUIRE(output.find("COMMAND") != std::string::npos);
        REQUIRE(output.find("[tree]") == std::string::npos);
        REQUIRE(output.find("[per-core]") == std::string::npos);
        sort.tree = true;
        const auto active = render(detail::prc_content({process}, width, 1000, &sort), width);
        REQUIRE(active.find("COMMAND") != std::string::npos);
    }
}

TEST_CASE("Process per-core toggle selects raw table usage without changing sorting")
{   sysproc::process_info first;
    first.pid = 1;
    first.name = "first";
    first.cpu_percent = 200;
    auto second = first;
    second.pid = 2;
    second.name = "second";
    second.cpu_percent = 100;
    std::vector processes{first, second};
    detail::prc_sort_state sort;
    sort.column = detail::prc_column::cpu;
    scroll_state scroll;
    const auto draw = [&](std::size_t count)
    {   return render(detail::prc_content(processes, 80, 0, &sort, count)
                     | scroll_view(scroll, true, detail::prc_header_lines), 80, 4);
    };
    auto output = draw(4);
    REQUIRE(output.find("50.0") != std::string::npos);
    REQUIRE(output.find("25.0") != std::string::npos);
    REQUIRE(output.find("first") < output.find("second"));
    output = draw(0);
    REQUIRE(output.find("--") != std::string::npos);
    REQUIRE(output.find("200.0") == std::string::npos);
    sort.per_core = true;
    REQUIRE(sort.per_core);
    REQUIRE(sort.column == detail::prc_column::cpu);
    REQUIRE_FALSE(sort.tree);
    output = draw(4);
    REQUIRE(output.find("200.0") != std::string::npos);
    REQUIRE(output.find("100.0") != std::string::npos);
    REQUIRE(output.find("first") < output.find("second"));
    REQUIRE(draw(0).find("200.0") != std::string::npos);
    sort.per_core = false;
    REQUIRE_FALSE(sort.per_core);

    processes.resize(10, first);
    draw(4);
    scroll.offset = 3;
    draw(4);
    sort.per_core = true;
    REQUIRE(sort.per_core);
}

TEST_CASE("Process table shows GPU columns only when a GPU was detected")
{   sysproc::process_info busy;
    busy.pid = 1;
    busy.name = "busy";
    busy.gpu.active = true;
    busy.gpu.percent = 42.5;
    busy.gpu.vram_bytes = 256ull << 20;
    sysproc::process_info idle;
    idle.pid = 2;
    idle.name = "idle";
    const std::vector processes{idle, busy};
    constexpr uint64_t gpu_memory = 1024ull << 20;

    const auto hidden = render(detail::prc_content(processes, 120, 1000), 120, 4);
    REQUIRE(hidden.find("GPU%") == std::string::npos);
    REQUIRE(hidden.find("VRAM%") == std::string::npos);

    const auto shown = render
    (   detail::prc_content(processes, 120, 1000, nullptr, 0, gpu_memory), 120, 4
    );
    REQUIRE(shown.find("GPU%") != std::string::npos);
    REQUIRE(shown.find("VRAM%") != std::string::npos);
    REQUIRE(shown.find("42.5") != std::string::npos);
    REQUIRE(shown.find("25.0") != std::string::npos);
    // The process that does not use the GPU has no values
    REQUIRE(shown.substr(0, shown.find("idle")).rfind("--") != std::string::npos);

    const auto unknown = render
    (   detail::prc_content(processes, 120, 1000, nullptr, 0, 0), 120, 4
    );
    REQUIRE(unknown.find("42.5") != std::string::npos);
    REQUIRE(unknown.find("25.0") == std::string::npos);

    detail::prc_sort_state sort;
    sort.column = detail::prc_column::gpu;
    auto sorted = render
    (   detail::prc_content(processes, 120, 1000, &sort, 0, gpu_memory), 120, 4
    );
    REQUIRE(sorted.find("busy") < sorted.find("idle"));
    sort.column = detail::prc_column::vram;
    sort.descending = false;
    sorted = render
    (   detail::prc_content(processes, 120, 1000, &sort, 0, gpu_memory), 120, 4
    );
    REQUIRE(sorted.find("idle") < sorted.find("busy"));

    const auto narrow = render
    (   detail::prc_content(processes, 45, 1000, &sort, 0, gpu_memory), 45, 4
    );
    REQUIRE(narrow.find("PID") != std::string::npos);
    REQUIRE(narrow.find("GPU%") == std::string::npos);
}

TEST_CASE("Process GPU plot shows the PID with GPU and VRAM usage")
{   circular_buffer_64<std::optional<double>> gpu_history;
    circular_buffer_64<std::optional<double>> vram_history;
    gpu_history.push(0.5);
    vram_history.push(0.25);
    const auto draw = [&](std::optional<uint32_t> pid, std::optional<std::size_t> index,
                          std::optional<double> gpu, std::optional<double> vram)
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(70), ftxui::Dimension::Fixed(12)
        );
        ftxui::Render
        (   screen
        ,   detail::process_gpu_plot(pid, index, gpu, vram, gpu_history, vram_history)
        );
        return screen;
    };
    const auto legend = [](ftxui::Screen& screen)
    {   std::string result;
        for (int x = 0; x < screen.dimx(); ++x)
        {   const auto& character = screen.PixelAt(x, 1).character;
            result += character.empty() ? " " : character.size() > 1 ? "#" : character;
        }
        return result;
    };
    auto screen = draw(4242, std::nullopt, 0.5, 0.25);
    REQUIRE(legend(screen).find("PID: 4242 | # GPU: 50.0% | # VRAM: 25.0%") != std::string::npos);
    screen = draw(std::nullopt, std::nullopt, std::nullopt, std::nullopt);
    REQUIRE(legend(screen).find("PID: unavailable | # GPU: unavailable | # VRAM: unavailable")
            != std::string::npos);
    screen = draw(4242, 1, 0.5, 0.25);
    REQUIRE(legend(screen).find("PID: 4242 | # GPU1: 50.0% | # VRAM1: 25.0%") != std::string::npos);
}

TEST_CASE("Process plots show the PID number in bold PID color")
{   circular_buffer_64<std::optional<double>> history;
    const auto check = [&](ftxui::Element plot)
    {   auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(70), ftxui::Dimension::Fixed(12)
        );
        ftxui::Render(screen, std::move(plot));
        std::string legend;
        for (int x = 0; x < screen.dimx(); ++x)
        {   const auto& character = screen.PixelAt(x, 1).character;
            legend += character.empty() ? " " : character.size() > 1 ? "#" : character;
        }
        const auto number = legend.find("4242");
        REQUIRE(number != std::string::npos);
        for (std::size_t x = 0; x < legend.size(); ++x)
        {
            const auto& pixel = screen.PixelAt(static_cast<int>(x), 1);
            const bool digit = x >= number && x < number + 4;
            REQUIRE(pixel.bold == digit);
            if (digit)
                REQUIRE(pixel.foreground_color == detail::active_theme().pid);
        }
    };
    check(detail::process_usage_plot(4242, 0.5, 0.25, history, history));
    check(detail::process_gpu_plot(4242, std::nullopt, 0.5, 0.25, history, history));
}

TEST_CASE("Process plots share the width in columns of a common minimum width")
{   circular_buffer_64<std::optional<double>> history;
    const auto grid = [&](std::size_t count, int width, int height)
    {   ftxui::Elements plots;
        plots.push_back(detail::process_usage_plot(7, 0.5, 0.25, history, history));
        for (std::size_t i = 1; i < count; ++i)
            plots.push_back(detail::process_gpu_plot(7, i - 1, 0.5, 0.25, history, history));
        auto screen = ftxui::Screen::Create
        (   ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(height)
        );
        ftxui::Render(screen, detail::process_plot_grid(std::move(plots), width));
        // Where the legends start: the row and column of every plot
        std::vector<std::pair<int, int>> starts;
        for (int y = 0; y < height; ++y)
        {   std::string line;
            for (int x = 0; x < width; ++x)
            {   const auto& character = screen.PixelAt(x, y).character;
                line += character.empty() ? " " : character.size() > 1 ? "#" : character;
            }
            for (auto at = line.find("PID:"); at != std::string::npos;
                 at = line.find("PID:", at + 1))
                starts.emplace_back(y, static_cast<int>(at));
        }
        return std::pair{starts, screen};
    };
    constexpr int min_width = detail::process_plot_min_width;

    // Only CPU and RAM fill the whole width
    auto [single, single_screen] = grid(1, 130, 12);
    REQUIRE(single.size() == 1);
    REQUIRE(single_screen.PixelAt(129, 0).character == "╮");
    REQUIRE(single_screen.PixelAt(0, 0).character == "╭");

    // Two plots of equal width, as are three
    auto [two, two_screen] = grid(2, 130, 12);
    REQUIRE(two.size() == 2);
    REQUIRE(two[0].first == two[1].first);
    REQUIRE(two_screen.PixelAt(64, 0).character == "╮");
    REQUIRE(two_screen.PixelAt(65, 0).character == "╭");
    auto [three, three_screen] = grid(3, 3 * min_width, 12);
    REQUIRE(three.size() == 3);
    REQUIRE(three[0].first == three[2].first);
    REQUIRE(three_screen.PixelAt(min_width - 1, 0).character == "╮");
    REQUIRE(three_screen.PixelAt(2 * min_width - 1, 0).character == "╮");

    // Plots wrap into rows that are filled evenly once a row cannot hold more
    // than the minimum width: 4 plots in 3 columns are 2 + 2
    auto [four, four_screen] = grid(4, 3 * min_width, 24);
    REQUIRE(four.size() == 4);
    REQUIRE(four[0].first == four[1].first);
    REQUIRE(four[2].first == four[3].first);
    REQUIRE(four[2].first == four[0].first + detail::process_plot_row_height);
    REQUIRE(four_screen.PixelAt(3 * min_width / 2 - 1, 0).character == "╮");
    REQUIRE(four_screen.PixelAt(3 * min_width / 2 - 1, detail::process_plot_row_height).character == "╮");

    // A terminal narrower than one plot still shows every plot, one per row
    auto [narrow, narrow_screen] = grid(3, min_width - 5, 32);
    REQUIRE(narrow.size() == 3);
    REQUIRE(narrow[1].first == narrow[0].first + detail::process_plot_row_height);
    REQUIRE(narrow[2].first == narrow[1].first + detail::process_plot_row_height);
}

TEST_CASE("Deep process tree parents remain collapsible in narrow tables")
{   std::vector<sysproc::process_info> processes(12);
    for (std::size_t i = 0; i < processes.size(); ++i)
    {   processes[i].pid = static_cast<uint32_t>(i + 1);
        processes[i].ppid = static_cast<uint32_t>(i);
        processes[i].name = "p" + std::to_string(i + 1);
    }
    detail::prc_sort_state sort;
    sort.tree = true;
    scroll_state scroll;
    const auto draw = [&]
    {   return render(detail::prc_content(processes, 35, 0, &sort)
                     | scroll_view(scroll, true, detail::prc_header_lines), 35, 5);
    };
    draw();
    scroll.offset = 9;
    auto output = draw();
    REQUIRE(output.find("▼ p10") != std::string::npos);
    ftxui::Mouse mouse;
    mouse.button = ftxui::Mouse::Left;
    mouse.motion = ftxui::Mouse::Pressed;
    mouse.x = sort.headers[static_cast<std::size_t>(detail::prc_column::command)].x_min
        + 1 + sort.tree_marker_offsets.at(10);
    mouse.y = scroll.view.y_min + 10 - scroll.offset;
    REQUIRE(detail::prc_row_click(ftxui::Event::Mouse("", mouse), scroll, processes, sort));
    REQUIRE(sort.collapsed.contains(10));
    output = draw();
    REQUIRE(output.find("p11") == std::string::npos);
}
