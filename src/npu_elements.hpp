// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include <ftxui/ftxui.hpp>
#include <hwinfo/hwinfo.h>

#include "monitor.hpp"
#include "commons.hpp"
#include "gpu_elements.hpp"

namespace detail {

constexpr int npu_min_width = 80;
constexpr int npu_max_width = 120;
constexpr int npu_min_height = 24;
constexpr int npu_max_height = 32;

inline ftxui::Element npu_content
(   decltype(ftxui::App::Fullscreen()) const& screen
,   hwinfo::Npu const& npu
,   std::size_t npu_position
,   monitor const& mon
)
{   using namespace ftxui;
    const auto& snap = mon();
    const hwinfo::NpuStatus* status
    =   npu_position < snap.npus.size() && snap.npus[npu_position]
    ?   &*snap.npus[npu_position]
    :   nullptr
    ;
    static const circular_buffer_64<hwinfo::result<hwinfo::NpuStatus>> empty_history;
    const auto& history = npu_position < mon.npu_history().size()
    ?   mon.npu_history()[npu_position]
    :   empty_history
    ;
    const auto load = [](hwinfo::NpuStatus const& sample)
    {   return sample.utilization;
    };
    const bool has_load = std::any_of
    (   history.begin(), history.end()
    ,   [&](const auto& sample)
        {   return sample && load(*sample).has_value();
        }
    );
    const std::string load_name = std::format("NPU{}", npu.index);
    const std::string uuid = hwinfo::to_string(npu.uuid);
    const std::string luid = npu.luid
    ?   std::format("0x{:016x}", *npu.luid)
    :   "Unavailable";

    Elements content
    (   {   text(std::format("Device {} - {}", npu.index, hwinfo::to_string(npu)))
            |   ftxui::bold
            |   hcenter
        ,   info_separator()
        ,   vbox
            (   {   new_info_row(" Vendor", npu.vendor.empty() ? "Unavailable" : npu.vendor)
                ,   new_info_row(" Device ID", std::format("0x{:04x}", npu.device_id))
                ,   new_info_row(" UUID", std::all_of
                    (   npu.uuid.bytes.begin(), npu.uuid.bytes.end()
                    ,   [](std::uint8_t byte) { return byte == 0; }
                    )
                    ? "Unavailable" : uuid)
                ,   new_info_row(" LUID", luid)
            }
            )
    }
    );
    if (has_load)
    {   content.push_back(info_separator());
        content.push_back
        (   gpu_plot_legend
            (   load_name
            ,   status ? status->utilization : std::nullopt
            ,   history, load, false, 15, mon.interval_seconds()
            )
        );
    }

    return vbox(std::move(content))
    |   borderStyled(active_theme().info_border)
    |   color(active_theme().text)
    |   flex
    ;
}

inline ftxui::Element npu_grid
(   int available_width
,   int available_height
,   ftxui::Elements devices
)
{   using namespace ftxui;
    const int count = static_cast<int>(devices.size());
    const int columns = std::max
    (   1, std::min(available_width / npu_min_width, count)
    );
    const int row_count = (count + columns - 1) / columns;
    const int width = std::min(npu_max_width, available_width / columns);
    const int height = std::clamp
    (   available_height / std::max(1, row_count)
    ,   npu_min_height, npu_max_height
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
