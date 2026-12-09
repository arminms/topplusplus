// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <algorithm>
#include <chrono>
#include <ctime>
#include <limits>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <vector>

#include "monitor.hpp"
#include "cpu_elements.hpp"
#include "gpu_elements.hpp"
#include "ram_elements.hpp"
#include "prc_elements.hpp"
#include "detail/process_control.hpp"
#include "detail/terminal_exit.hpp"
#include "sys_elements.hpp"
#include "scroll_view.hpp"
#include "commons.hpp"

#include <ftxui/dom/node.hpp>

#if !defined(_WIN32)
#include <unistd.h>
#endif

using namespace std::chrono_literals;
using namespace ftxui;
using namespace hwinfo::literals;

int main()
{   const auto os = hwinfo::os();
    const auto computer = hwinfo::computer();
    const auto virtualization = hwinfo::virtualization();
    const auto mainboard = hwinfo::mainboard();
    const auto cpus = hwinfo::cpus();
    const auto gpus = hwinfo::gpus();
    const auto disks = hwinfo::disks();
    const auto networks = hwinfo::network_interfaces();
    double fps = 0.0, target_fps = 6.0;
    monitor monitors;
    auto screen = App::Fullscreen();

#if defined(_WIN32)
    constexpr bool terminal_shutdown_handshake = false;
#else
    const bool terminal_shutdown_handshake = isatty(STDOUT_FILENO);
#endif
    detail::terminal_exit terminal_exit(terminal_shutdown_handshake, std::cout);
    const auto request_exit = [&]
    {   if (terminal_exit.begin(std::chrono::steady_clock::now()))
            screen.Exit();
    };

    scroll_state cpu_scroll;
    scroll_state gpu_scroll;
    scroll_state ram_scroll;
    scroll_state sys_scroll;
    scroll_state prc_scroll;

// -----------------------------------------------------------------------------
// CPU tab
// -----------------------------------------------------------------------------

    auto cpu_tab = Renderer
    (   [&screen, &cpus, &monitors, &cpu_scroll]
        {   if (!cpus)
                return text(std::format("Error: {}", cpus.error())) | flex;
            if (cpus->empty())
                return text("No CPUs were detected") | flex;
            return detail::cpu_content
            (   screen, *cpus, monitors, scroll_view(cpu_scroll)
            );
        }
    );

// -----------------------------------------------------------------------------
// GPU tab
// -----------------------------------------------------------------------------

    auto gpu_tab = Renderer
    (   [&screen, &gpus, &monitors, &gpu_scroll]
        {   if (!gpus)
                return text(std::format("Error: {}", gpus.error())) | flex;
            if (gpus->empty())
                return text("No GPUs were detected") | flex;

            Elements devices;
            for (std::size_t i = 0; i < gpus->size(); ++i)
                devices.push_back(detail::gpu_content(screen, (*gpus)[i], i, monitors));
            const int term_width = screen.dimx() > 6 ? screen.dimx() - 6 : 40;
            auto content = detail::gpu_grid
            (   term_width, gpu_scroll.view_height, std::move(devices)
            )
            |   size(WIDTH, LESS_THAN, term_width)
            |   color(detail::active_theme().frame);
            return content | scroll_view(gpu_scroll) | flex;
        }
    );

// -----------------------------------------------------------------------------
// RAM tab
// -----------------------------------------------------------------------------

    auto modules = detail::ram_modules(monitors.memory_info());
    auto ram_tab = Renderer
    (   modules
    ,   [&monitors, &ram_scroll, &modules]
        {   return detail::ram_content(monitors, modules)
            |   scroll_view(ram_scroll)
            |   flex;
        }
    );

// -----------------------------------------------------------------------------
// SYS tab
// -----------------------------------------------------------------------------

    detail::sys_state system_state;
    auto system = detail::sys_content
    (   computer, virtualization, mainboard, os, disks, networks, system_state
    );
    auto sys_tab = Renderer
    (   system
    ,   [&system, &sys_scroll]
        {   return system->Render() | scroll_view(sys_scroll) | flex;
        }
    );

// -----------------------------------------------------------------------------
// PRC tab
// -----------------------------------------------------------------------------

    Element prc_table;
    detail::prc_sort_state prc_sort;
    const bool has_gpus = monitors.gpu_count() > 0;
    std::size_t prc_generation = 0;
    int prc_width = -1;
    const circular_buffer_64<std::optional<double>> empty_history;
    bool editing_filter = false;
    bool show_process_dialog = false;
    bool process_error = false;
    std::string filter_before_edit;
    std::string process_message;
    std::string no_button_label = "no";
    uint32_t target_pid = 0;
    uint64_t target_start = 0;
    detail::process_action target_action = detail::process_action::terminate;
    Component filter_button;
    Component filter_input;
    Component no_button;
    auto toggle_option = [](const bool& enabled)
    {   auto option = ButtonOption::Ascii();
        const auto transform = option.transform;
        option.transform = [&enabled, transform](const EntryState& entry)
        {   auto element = transform(entry);
            return enabled ? std::move(element) | inverted : std::move(element);
        };
        return option;
    };
    auto per_core_button = Button("per-core", [&]
    {   prc_sort.per_core = !prc_sort.per_core;
        prc_table = nullptr;
    }, toggle_option(prc_sort.per_core));
    auto tree_button = Button("tree", [&]
    {   prc_sort.tree = !prc_sort.tree;
        prc_table = nullptr;
    }, toggle_option(prc_sort.tree));
    const auto request_action = [&](detail::process_action action)
    {   const auto it = std::find_if
        (   monitors().processes.begin(), monitors().processes.end()
        ,   [&](const auto& process) { return prc_sort.selected_pid == process.pid; }
        );
        process_error = it == monitors().processes.end();
        no_button_label = process_error ? "ok" : "no";
        if (process_error)
            process_message = "No process is selected.";
        else
        {   target_pid = it->pid;
            target_start = it->start_time_raw;
            target_action = action;
#if defined(_WIN32)
            process_message = std::format("{} PID {}?",
                action == detail::process_action::terminate ? "Terminate" : "Kill", target_pid);
#else
            process_message = std::format("Send {} to PID {}?",
                action == detail::process_action::terminate ? "SIGTERM (15)" : "SIGKILL (9)", target_pid);
#endif
        }
        show_process_dialog = true;
        no_button->TakeFocus();
    };
    auto terminate_button = Button("terminate", [&]
    {   request_action(detail::process_action::terminate); }, ButtonOption::Ascii());
    auto kill_button = Button("kill", [&]
    {   request_action(detail::process_action::kill); }, ButtonOption::Ascii());
    filter_button = Button("filter", [&]
    {   filter_before_edit = prc_sort.filter;
        editing_filter = true;
        filter_input->TakeFocus();
    }, ButtonOption::Ascii());
    auto input_option = InputOption::Default();
    input_option.multiline = false;
    input_option.on_change = [&]
    {   prc_table = nullptr;
        prc_scroll.offset = 0;
    };
    input_option.on_enter = [&]
    {   editing_filter = false;
        filter_button->TakeFocus();
    };
    filter_input = CatchEvent(Input(&prc_sort.filter, "PID, USER or COMMAND", input_option), [&](Event e)
    {   if (e != Event::Escape)
            return false;
        prc_sort.filter = filter_before_edit;
        prc_table = nullptr;
        prc_scroll.offset = 0;
        editing_filter = false;
        filter_button->TakeFocus();
        return true;
    });
    auto controls = Container::Horizontal
    (   {per_core_button, tree_button, terminate_button, kill_button, filter_button,
         Maybe(filter_input, &editing_filter)}
    );
    auto yes_button = Button("yes", [&]
    {   const auto error = detail::send_process_action(target_pid, target_start, target_action);
        if (error.empty())
            show_process_dialog = false;
        else
        {   process_message = "Process action failed: " + error;
            process_error = true;
            no_button->TakeFocus();
        }
    }, ButtonOption::Ascii());
    no_button = Button(&no_button_label, [&] { show_process_dialog = false; }, ButtonOption::Ascii());
    auto dialog_buttons = Container::Horizontal
    (   {Maybe(yes_button, [&] { return !process_error; }), no_button}
    );
    auto dialog = Renderer(dialog_buttons, [&]
    {   return hbox
        (   {text("   ")
            , vbox
              (   {text(" "), text(process_message), text(" ")
                  , process_error ? no_button->Render()
                                  : hbox({yes_button->Render(), text(" | ") | color(detail::active_theme().button_separator), no_button->Render()})
                  , text(" ")
                  }
              )
            , text("   ")
            }
        ) | border;
    });
    auto prc_renderer = Renderer
    (   controls, [&]
        {   if (!prc_table || prc_generation != monitors.snapshot_generation()
                || prc_width != screen.dimx())
        {   prc_sort.selected_pid = monitors.selected_process_pid();
            const auto total_memory_bytes = monitors().memory
                ? monitors().memory->total.value
                : 0;
            prc_table = detail::prc_content
            (   monitors().processes, screen.dimx(), total_memory_bytes, &prc_sort
            ,   monitors().cpu ? monitors().cpu->per_thread.size() : 0
            ,   has_gpus && sysproc::gpu_process_usage_supported()
                ?   std::optional<uint64_t>(monitors.gpu_memory_total())
                :   std::nullopt
            );
                if (prc_sort.selected_pid
                    && prc_sort.selected_pid != monitors.selected_process_pid())
                    monitors.select_process(*prc_sort.selected_pid);
                prc_generation = monitors.snapshot_generation();
                prc_width = screen.dimx();
            }
            std::optional<double> process_cpu;
            std::optional<double> process_ram;
            if (prc_sort.selected_pid)
            {   for (const auto& process : monitors().processes)
                {   if (process.pid != *prc_sort.selected_pid)
                        continue;
                    process_cpu = sysproc::process_cpu_load
                    (   process.cpu_percent, !prc_sort.per_core
                    ,   monitors().cpu ? monitors().cpu->per_thread.size() : 0
                    );
                    if (monitors().memory
                        && monitors().memory->total.value > 0)
                        process_ram = static_cast<double>(process.memory_bytes)
                            / static_cast<double>(monitors().memory->total.value);
                    break;
                }
            }
            Elements plots;
            plots.push_back
            (   detail::process_usage_plot
                (   prc_sort.selected_pid
                ,   process_cpu
                ,   process_ram
                ,   !prc_sort.selected_pid ? empty_history
                    : prc_sort.per_core ? monitors.process_cpu_history()
                                        : monitors.process_system_cpu_history()
                ,   prc_sort.selected_pid ? monitors.process_ram_history() : empty_history
                ,   monitors.interval_seconds()
                )
            );
            // One plot for every GPU that the process uses
            for (const auto& use : prc_sort.selected_pid
                 ? monitors.selected_process_gpus() : decltype(monitors.selected_process_gpus()){})
                plots.push_back
                (   detail::process_gpu_plot
                    (   prc_sort.selected_pid
                    ,   monitors.gpu_count() > 1
                        ?   std::optional<std::size_t>(use.gpu)
                        :   std::nullopt
                    ,   use.load
                    ,   use.vram
                    ,   monitors.process_gpu_history(use.gpu)
                    ,   monitors.process_vram_history(use.gpu)
                    ,   monitors.interval_seconds()
                    )
                );
            auto first_controls = hbox
            (   {text(" "), per_core_button->Render(), text(" | ") | color(detail::active_theme().button_separator), tree_button->Render()}
            );
            auto action_controls = hbox
            (   {terminate_button->Render(), text(" | ") | color(detail::active_theme().button_separator), kill_button->Render()}
            );
            auto filter_control = filter_button->Render();
            if (editing_filter)
                filter_control = hbox
                (   {std::move(filter_control), text(": "), filter_input->Render() | xflex}
                ) | xflex;
            Element toolbar;
            if (editing_filter && screen.dimx() < 55)
                toolbar = vbox
                (   {std::move(first_controls), std::move(action_controls), std::move(filter_control)}
                );
            else
            {   auto last_controls = hbox
                (   {std::move(action_controls), text(" | ") | color(detail::active_theme().button_separator), std::move(filter_control)}
                );
                toolbar = screen.dimx() < (editing_filter ? 80 : 65)
                    ? vbox({std::move(first_controls), std::move(last_controls)})
                    : hbox({std::move(first_controls), text(" | ") | color(detail::active_theme().button_separator), std::move(last_controls)});
            }
            return vbox
            (   {   detail::process_plot_grid(std::move(plots), screen.dimx())
                ,   std::move(toolbar) | borderStyled(ROUNDED, detail::active_theme().info_border)
                ,   prc_table
                    | scroll_view(prc_scroll, true, detail::prc_header_lines)
                    | flex
                }
            ) | flex;
        }
    );
    auto prc_tab = Modal(prc_renderer, dialog, &show_process_dialog);

// -----------------------------------------------------------------------------
// Main container
// -----------------------------------------------------------------------------

    constexpr int prc_tab_index = 0;
    constexpr int cpu_tab_index = 1;
    constexpr int gpu_tab_index = 2;
    const bool has_gpu_tab = !(gpus && gpus->empty());
    const int ram_tab_index = has_gpu_tab ? 3 : 2;
    const int sys_tab_index = has_gpu_tab ? 4 : 3;
    int tab_index = prc_tab_index;
    std::vector<std::string> tab_entries =
    {   "  TOP  "
    ,   "  CPU  "
    ,   "  GPU  "
    ,   "  RAM  "
    ,   "  SYS  "
    };
    // The underline colors are fixed on construction, so the menu has to be
    // rebuilt to follow a theme change.
    auto make_tab_selection = [&]
    {   auto option = MenuOption::HorizontalAnimated();
        option.underline.color_inactive = detail::active_theme().frame;
        option.underline.color_active = detail::active_theme().accent;
        return Menu(&tab_entries, &tab_index, option);
    };
    auto tab_selection = make_tab_selection();
    auto tab_container = Container::Tab
    (   {   prc_tab,
            cpu_tab,
            gpu_tab,
            ram_tab,
            sys_tab,
        }
    ,   &tab_index
    );
    auto tab_content = tab_container;
    auto exit_button = Button
    (   "x"
    ,   request_exit
    ,   ButtonOption::Ascii()
    );
    auto tab_bar = Container::Horizontal({tab_selection, exit_button});
    auto main_container = Container::Vertical({tab_bar, tab_content});
    // remove GPU tab if no GPUs are detected
    if (!has_gpu_tab)
    {   tab_entries.erase(tab_entries.begin() + gpu_tab_index);
        tab_container->ChildAt(gpu_tab_index)->Detach();
    }
    auto main_renderer = Renderer
    (   main_container
    ,   [&]
        {   const auto& theme = detail::active_theme();
            const auto uptime = hwinfo::uptime();
            const auto host_info
            =   virtualization && virtualization->vm
                ?   text(hwinfo::to_string(*virtualization))
                :   computer.has_value()
                    ?   text(hwinfo::to_string(*computer))
                    :   text("Unknown host");
            Element uptime_info;
            if (uptime)
            {   const auto uptime_duration = *uptime;
                const auto days = std::chrono::duration_cast<std::chrono::days>(uptime_duration);
                const std::chrono::hh_mm_ss time_of_day(uptime_duration - days);
                uptime_info = text(std::format("Uptime: {} days, {:02}:{:02}:{:02}", days.count(), time_of_day.hours().count(), time_of_day.minutes().count(), time_of_day.seconds().count()));
            }
            else
            {   uptime_info = text(std::format("Uptime unavailable: {}", uptime.error()));
            }
            const auto current_time
            =   std::chrono::system_clock::to_time_t
                (std::chrono::system_clock::now());
            const auto local_time = std::localtime(&current_time);
            char time_buffer[9]{};
            const auto formatted_time = local_time
            ?   std::strftime(time_buffer, sizeof(time_buffer), "%H:%M:%S", local_time)
            :   0;
            const auto system_time_info = formatted_time
            ?   text(std::format("{}", time_buffer))
            :   text("hh:mm:ss");
            return vbox
            (   {   detail::center_between
                    (   hbox({text(" "), host_info | ftxui::bold | color(theme.accent)})
                    ,   hbox
                        (   {   uptime_info | color(theme.text)
                            ,   text(" | ") | color(theme.button_separator)
                            ,   system_time_info | color(theme.text)
                            ,   text(" | ") | color(theme.button_separator)
                            ,   text(std::format("FPS: {:.0f}", fps)) | color(theme.text)
                            }
                        )
                    ,   exit_button->Render()
                    )
                    |   borderRounded
                    |   bgcolor(theme.background)
                    |   color(theme.frame)
                ,   hbox
                    (   {   tab_selection->Render() | color(theme.text) | flex
                        }
                    )
                ,   tab_content->Render() | color(theme.text) | flex
                }
            )
            |   bgcolor(theme.background)
            |   color(theme.frame);
        }
    );

    auto scrollable = CatchEvent
    (   main_renderer
    ,   [&](Event e)
        {   if (terminal_exit.waiting())
            {   if (terminal_exit.acknowledge(e))
                    screen.Exit();
                return true;
            }
            if (e == Event::Character('t'))
            {   if (tab_index == prc_tab_index && (editing_filter || show_process_dialog))
                    return false;
                detail::next_theme();
                tab_selection = make_tab_selection();
                tab_bar->DetachAllChildren();
                tab_bar->Add(tab_selection);
                tab_bar->Add(exit_button);
                return true;
            }
            if (tab_index < 0
                || tab_index >= static_cast<int>(tab_entries.size()))
                return false;
            if (tab_index == prc_tab_index && (editing_filter || show_process_dialog))
                return false;
            if (tab_index == ram_tab_index
                && detail::ram_module_navigation(e, modules, tab_selection))
                return true;
            if (tab_index == sys_tab_index
                && detail::sys_navigation
                   (   e, system, tab_selection, system_state, sys_scroll
                   ))
                return true;
            auto& scroll = tab_index == sys_tab_index
            ?   sys_scroll
            :   tab_index == cpu_tab_index
                ?   cpu_scroll
                :   tab_index == gpu_tab_index && has_gpu_tab
                ?   gpu_scroll
                :   tab_index == prc_tab_index
                ?   prc_scroll
                :   ram_scroll
            ;
            const int view_h = scroll.view_height;
            if (e.is_mouse())
            {   if (tab_index == prc_tab_index
                    && detail::prc_sort_click(e, prc_scroll, prc_sort))
                {   prc_table = nullptr;
                    return true;
                }
                if (tab_index == prc_tab_index
                    && detail::prc_row_click
                        (e, prc_scroll, monitors().processes, prc_sort))
                {   if (prc_sort.selected_pid)
                        monitors.select_process(*prc_sort.selected_pid);
                    prc_table = nullptr;
                    return true;
                }
                if (!scroll.view.Contain(e.mouse().x, e.mouse().y))
                    return false;
                if (e.mouse().button == Mouse::WheelUp)
                    scroll.offset -= 3;
                else if (e.mouse().button == Mouse::WheelDown)
                    scroll.offset += 3;
                else
                    return false;
                return true;
            }
            if (e == Event::ArrowUp) scroll.offset -= 1;
            else if (e == Event::ArrowDown) scroll.offset += 1;
            else if (e == Event::PageUp) scroll.offset -= view_h;
            else if (e == Event::PageDown) scroll.offset += view_h;
            else if (e == Event::Home) scroll.offset = 0;
            else if (e == Event::End)
                scroll.offset = std::numeric_limits<int>::max() / 2;
            else if (e == Event::Escape || e == Event::Character('q'))
            {   request_exit();
                return true;
            }
            else
                return false;
            return true;
        }
    );

// -----------------------------------------------------------------------------
// Main loop
// -----------------------------------------------------------------------------

    {   Loop loop(&screen, scrollable);
        auto fps_window_start = std::chrono::steady_clock::now();
        int frames_since_update = 0;
        int wait_time_ms = 1000 / target_fps;
        while (!loop.HasQuitted())
        {   // Update the state of the application.
            if (!terminal_exit.waiting())
                monitors.tick();

            // Request a new frame to be drawn.
            screen.RequestAnimationFrame();

            // Execute events, and draw the next frame.
            loop.RunOnce();

            if (terminal_exit.expire(std::chrono::steady_clock::now()))
                screen.Exit();
            if (terminal_exit.waiting())
            {   std::this_thread::sleep_for(1ms);
                continue;
            }

            ++frames_since_update;
            const auto now = std::chrono::steady_clock::now();
            const auto elapsed = now - fps_window_start;
            if (elapsed >= 1s)
            {   fps = frames_since_update / std::chrono::duration<double>(elapsed).count();
                frames_since_update = 0;
                fps_window_start = now;
                // Adjust wait_time_ms based on the actual FPS to maintain the target FPS.
                if (fps < target_fps)
                    wait_time_ms--;
                else if (fps > target_fps)
                    wait_time_ms++;
                wait_time_ms = std::clamp<int>(wait_time_ms, 1, 1000);
            }

            // Sleep for a short duration to control the frame rate.
            std::this_thread::sleep_for(std::chrono::milliseconds(wait_time_ms));
        }
    }

    if (terminal_exit.failure() == detail::terminal_exit::error::timeout)
        std::cerr << "Warning: terminal did not acknowledge mouse shutdown; input may remain queued.\n";
    else if (terminal_exit.failure() == detail::terminal_exit::error::write)
        std::cerr << "Warning: could not request terminal mouse shutdown; input may remain queued.\n";

    return 0;
}