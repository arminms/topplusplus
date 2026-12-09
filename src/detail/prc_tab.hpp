// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include "process_control.hpp"
#include "../monitor.hpp"

namespace detail {

struct prc_tab_state
{   prc_tab_state() = default;
    prc_tab_state(const prc_tab_state&) = delete;
    prc_tab_state& operator=(const prc_tab_state&) = delete;
    prc_tab_state(prc_tab_state&&) = delete;
    prc_tab_state& operator=(prc_tab_state&&) = delete;

    ftxui::Element prc_table;
    prc_sort_state prc_sort;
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
    process_action target_action = process_action::terminate;
    ftxui::Component filter_button, filter_input, no_button;
    ftxui::Component per_core_button, tree_button, terminate_button, kill_button, yes_button;

    bool captures_input() const
    {   return editing_filter || show_process_dialog;
    }
};

inline bool prc_tab_click
(   ftxui::Event event, scroll_state& scroll, monitor& monitors, prc_tab_state& state
)
{   if (prc_sort_click(event, scroll, state.prc_sort))
    {   state.prc_table = nullptr;
        return true;
    }
    if (!prc_row_click(event, scroll, monitors().processes, state.prc_sort))
        return false;
    if (state.prc_sort.selected_pid)
        monitors.select_process(*state.prc_sort.selected_pid);
    state.prc_table = nullptr;
    return true;
}

// The screen, monitor, scroll state and tab state must outlive the component.
inline ftxui::Component prc_tab_content
(   decltype(ftxui::App::Fullscreen()) const& screen
,   monitor& monitors
,   scroll_state& prc_scroll
,   prc_tab_state& state
)
{   using namespace ftxui;
    auto& prc_table = state.prc_table;
    auto& prc_sort = state.prc_sort;
    auto& prc_generation = state.prc_generation;
    auto& prc_width = state.prc_width;
    auto& empty_history = state.empty_history;
    auto& editing_filter = state.editing_filter;
    auto& show_process_dialog = state.show_process_dialog;
    auto& process_error = state.process_error;
    auto& filter_before_edit = state.filter_before_edit;
    auto& process_message = state.process_message;
    auto& no_button_label = state.no_button_label;
    auto& target_pid = state.target_pid;
    auto& target_start = state.target_start;
    auto& target_action = state.target_action;
    auto& filter_button = state.filter_button;
    auto& filter_input = state.filter_input;
    auto& no_button = state.no_button;
    auto& per_core_button = state.per_core_button;
    auto& tree_button = state.tree_button;
    auto& terminate_button = state.terminate_button;
    auto& kill_button = state.kill_button;
    auto& yes_button = state.yes_button;
    const bool has_gpus = monitors.gpu_count() > 0;
    auto toggle_option = [](const bool& enabled)
    {   auto option = ButtonOption::Ascii();
        const auto transform = option.transform;
        option.transform = [&enabled, transform](const EntryState& entry)
        {   auto element = transform(entry);
            return enabled ? std::move(element) | inverted : std::move(element);
        };
        return option;
    };
    per_core_button = Button("per-core", [&]
    {   prc_sort.per_core = !prc_sort.per_core;
        prc_table = nullptr;
    }, toggle_option(prc_sort.per_core));
    tree_button = Button("tree", [&]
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
    terminate_button = Button("terminate", [request_action]
    {   request_action(detail::process_action::terminate); }, ButtonOption::Ascii());
    kill_button = Button("kill", [request_action]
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
    yes_button = Button("yes", [&]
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
    (   controls, [&, has_gpus]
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
    return Modal(prc_renderer, dialog, &show_process_dialog);
}

} // namespace detail
