// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <limits>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <vector>

#include "detail/terminal_exit.hpp"
#include "detail/terminal_theme.hpp"

#include "monitor.hpp"
#include "cpu_elements.hpp"
#include "gpu_elements.hpp"
#include "npu_elements.hpp"
#include "ram_elements.hpp"
#include "prc_elements.hpp"
#include "sys_elements.hpp"
#include "nfo_elements.hpp"
#include "scroll_view.hpp"
#include "commons.hpp"

#if defined(_WIN32)
#   include <io.h>
#else
#   include <unistd.h>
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
    const auto npus = hwinfo::npus();
    const auto disks = hwinfo::disks();
    const auto networks = hwinfo::network_interfaces();
    double fps = 0.0, target_fps = 6.0;
    bool show_fps = false;
    monitor monitors;
    monitors.sample_in_background();
    auto screen = App::Fullscreen();

#if defined(_WIN32)
    const bool terminal_shutdown_handshake =
        _isatty(_fileno(stdin)) && _isatty(_fileno(stdout));
#else
    const bool terminal_shutdown_handshake = isatty(STDOUT_FILENO);
#endif
    const bool terminal_theme_interactive =
#if defined(_WIN32)
        terminal_shutdown_handshake;
#else
        isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
#endif
    detail::terminal_theme terminal_theme;
    bool terminal_theme_io_error = false;
    bool terminal_theme_stopped = false;
    const auto stop_terminal_theme = [&]
    {   if (!terminal_theme_stopped)
        {   if (!terminal_theme.stop(terminal_theme_interactive, std::cout))
                terminal_theme_io_error = true;
            terminal_theme_stopped = true;
        }
    };
    detail::terminal_exit terminal_exit(terminal_shutdown_handshake, std::cout);
    const auto request_exit = [&]
    {   stop_terminal_theme();
        if (terminal_exit.begin(std::chrono::steady_clock::now()))
            screen.Exit();
    };

    scroll_state cpu_scroll;
    scroll_state gpu_scroll;
    scroll_state npu_scroll;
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
// NPU tab
// -----------------------------------------------------------------------------

    auto npu_tab = Renderer
    (   [&screen, &npus, &monitors, &npu_scroll]
        {   if (!npus)
                return text(std::format("Error: {}", npus.error())) | flex;
            if (npus->empty())
                return text("No NPUs were detected") | flex;

            Elements devices;
            for (std::size_t i = 0; i < npus->size(); ++i)
                devices.push_back(detail::npu_content(screen, (*npus)[i], i, monitors));
            const int term_width = screen.dimx() > 6 ? screen.dimx() - 6 : 40;
            auto content = detail::npu_grid
            (   term_width, npu_scroll.view_height, std::move(devices)
            )
            |   size(WIDTH, LESS_THAN, term_width)
            |   color(detail::active_theme().frame);
            return content | scroll_view(npu_scroll) | flex;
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
// NFO tab
// -----------------------------------------------------------------------------

    auto nfo_tab = Renderer([] { return detail::nfo_content(); });

// -----------------------------------------------------------------------------
// PRC tab
// -----------------------------------------------------------------------------

    detail::prc_tab_state process_state;
    auto prc_tab = detail::prc_tab_content(screen, monitors, prc_scroll, process_state);

// -----------------------------------------------------------------------------
// Main container
// -----------------------------------------------------------------------------

    constexpr int prc_tab_index = 0;
    constexpr int cpu_tab_index = 1;
    const bool has_gpu_tab = gpus && !gpus->empty();
    const bool has_npu_tab = npus && !npus->empty();
    int next_tab_index = cpu_tab_index + 1;
    const int gpu_tab_index = has_gpu_tab ? next_tab_index++ : -1;
    const int npu_tab_index = has_npu_tab ? next_tab_index++ : -1;
    const int ram_tab_index = next_tab_index++;
    const int sys_tab_index = next_tab_index++;
    const int nfo_tab_index = next_tab_index++;
    int tab_index = prc_tab_index;
    std::vector<std::string> tab_entries{"  TOP  ", "  CPU  "};
    std::vector<ftxui::Component> tab_components{prc_tab, cpu_tab};
    if (has_gpu_tab)
    {   tab_entries.emplace_back("  GPU  ");
        tab_components.push_back(gpu_tab);
    }
    if (has_npu_tab)
    {   tab_entries.emplace_back("  NPU  ");
        tab_components.push_back(npu_tab);
    }
    tab_entries.emplace_back("  RAM  ");
    tab_components.push_back(ram_tab);
    tab_entries.emplace_back("  SYS  ");
    tab_components.push_back(sys_tab);
    tab_entries.emplace_back("  NFO  ");
    tab_components.push_back(nfo_tab);
    // The underline colors are fixed on construction, so the menu has to be
    // rebuilt to follow a theme change.
    auto make_tab_selection = [&]
    {   auto option = MenuOption::HorizontalAnimated();
        option.underline.color_inactive = detail::active_theme().frame;
        option.underline.color_active = detail::active_theme().accent;
        return Menu(&tab_entries, &tab_index, option);
    };
    auto tab_selection = make_tab_selection();
    auto tab_container = Container::Tab(tab_components, &tab_index);
    auto tab_content = tab_container;
    auto exit_button = Button
    (   "x"
    ,   request_exit
    ,   ButtonOption::Ascii()
    );
    int theme_selection = 0;
    std::vector<std::string> theme_entries = {"Auto"};
    for (const auto& theme : detail::themes())
        theme_entries.emplace_back(theme.name);
    bool theme_dropdown_open = false;
    Element theme_popup;
    DropdownOption theme_option;
    theme_option.radiobox.entries = &theme_entries;
    theme_option.radiobox.selected = &theme_selection;
    theme_option.checkbox.checked = &theme_dropdown_open;
    theme_option.checkbox.transform = [](const EntryState& state)
    {   auto label = text(state.label + (state.state ? " ▴" : " ▾"));
        return state.focused ? label | inverted : label;
    };
    theme_option.transform = [&](bool open, Element checkbox, Element radiobox)
    {   theme_popup = open ? std::move(radiobox) : nullptr;
        return checkbox;
    };
    auto theme_dropdown = Dropdown(theme_option);
    auto tab_bar = Container::Horizontal({tab_selection, theme_dropdown, exit_button});
    auto main_container = Container::Vertical({tab_bar, tab_content});
    std::string_view displayed_theme = detail::active_theme().name;
    auto apply_theme = [&]
    {   const auto name = theme_selection == 0
        ?   (terminal_theme.dark() ? std::string_view("Dark") : std::string_view("Light"))
        :   detail::themes()[static_cast<std::size_t>(theme_selection - 1)].name;
        theme_entries[0] = terminal_theme.dark() ? "Auto ☾" : "Auto ☼";
        detail::set_theme(name);
        if (displayed_theme == name)
            return;
        displayed_theme = name;
        const bool dropdown_focused = theme_dropdown->Focused();
        const bool exit_focused = exit_button->Focused();
        tab_selection = make_tab_selection();
        tab_bar->DetachAllChildren();
        tab_bar->Add(tab_selection);
        tab_bar->Add(theme_dropdown);
        tab_bar->Add(exit_button);
        if (dropdown_focused)
            theme_dropdown->TakeFocus();
        else if (exit_focused)
            exit_button->TakeFocus();
    };
    apply_theme();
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
            std::vector<Element> status_info
            {   uptime_info | color(theme.text)
            ,   text(" | ") | color(theme.button_separator)
            ,   system_time_info | color(theme.text)
            };
            if (show_fps)
            {   status_info.push_back
                (   text(" | ") | color(theme.button_separator)
                );
                status_info.push_back
                (   text(std::format("FPS: {:.0f}", fps)) | color(theme.text)
                );
            }
            auto document = vbox
            (   {   detail::center_between
                    (   hbox({text(" "), host_info | ftxui::bold | color(theme.accent)})
                    ,   hbox(std::move(status_info))
                    ,   hbox
                        (   {   theme_dropdown->Render() | color(theme.text)
                            ,   text(" | ") | color(theme.button_separator)
                            ,   exit_button->Render()
                            }
                        )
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
            if (theme_dropdown_open && theme_popup)
                return dbox
                (   {   std::move(document)
                    ,   vbox
                        (   {   text("")
                            ,   text("")
                            ,   hbox
                                (   {   filler()
                                    ,   theme_popup | borderRounded
                                        | color(theme.text) | bgcolor(theme.background)
                                        | clear_under
                                    ,   text("    ")
                                    }
                                )
                            ,   filler()
                            }
                        )
                    }
                );
            return document;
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
            if (terminal_theme.handle(e.input()))
            {   apply_theme();
                return true;
            }
            if (theme_dropdown_open)
            {   theme_dropdown->OnEvent(e);
                apply_theme();
                return true;
            }
            if (e == Event::Character('t'))
            {   if (tab_index == prc_tab_index && process_state.captures_input())
                    return false;
                detail::next_theme();
                theme_selection = static_cast<int>(detail::theme_index()) + 1;
                apply_theme();
                return true;
            }
            if (e == Event::Character('f'))
            {   if (tab_index == prc_tab_index && process_state.captures_input())
                    return false;
                show_fps = !show_fps;
                return true;
            }
            if (tab_index < 0
                || tab_index >= static_cast<int>(tab_entries.size()))
                return false;
            if (tab_index == prc_tab_index && process_state.captures_input())
                return false;
            if (tab_index == ram_tab_index
                && detail::ram_module_navigation(e, modules, tab_selection))
                return true;
            if (tab_index == sys_tab_index
                && detail::sys_navigation
                   (   e, system, tab_selection, system_state, sys_scroll
                   ))
                return true;
            if (tab_index == nfo_tab_index)
                return false;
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
                    && detail::prc_tab_click(e, prc_scroll, monitors, process_state))
                    return true;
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
        if (!terminal_theme.start(terminal_theme_interactive, std::cout))
            terminal_theme_io_error = true;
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
            apply_theme();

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
        stop_terminal_theme();
    }

    if (terminal_exit.failure() == detail::terminal_exit::error::timeout)
        std::cerr << "Warning: terminal did not acknowledge mouse shutdown; input may remain queued.\n";
    else if (terminal_exit.failure() == detail::terminal_exit::error::write)
        std::cerr << "Warning: could not request terminal mouse shutdown; input may remain queued.\n";
    if (terminal_theme_io_error)
        std::cerr << "Warning: could not update terminal theme detection.\n";

    return 0;
}