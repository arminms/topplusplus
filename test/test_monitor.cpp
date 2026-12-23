// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <catch2/catch_test_macros.hpp>

#include <system_error>
#include <algorithm>

#include "monitor.hpp"

using namespace std::chrono_literals;
constexpr monitor::clock::time_point start{};

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

TEST_CASE("Monitor samples processes on its refresh cycle")
{   monitor monitors{1s, start};
#ifdef _WIN32
    const auto pid = static_cast<uint32_t>(GetCurrentProcessId());
#else
    const auto pid = static_cast<uint32_t>(getpid());
#endif
    const auto find_self = [pid](const auto& processes)
    {   return std::find_if(processes.begin(), processes.end(),
            [pid](const auto& process) { return process.pid == pid; });
    };
    const auto& initial = monitors().processes;
    REQUIRE(find_self(initial) != initial.end());
    const auto generation = monitors.snapshot_generation();
    monitors.tick(start + 500ms);
    REQUIRE(monitors.snapshot_generation() == generation);
    monitors.tick(start + 1s);
    REQUIRE(monitors.snapshot_generation() == generation + 1);
    const auto& refreshed = monitors().processes;
    REQUIRE(find_self(refreshed) != refreshed.end());
    REQUIRE(std::is_sorted(refreshed.begin(), refreshed.end(), [](const auto& a, const auto& b)
    {   return a.cpu_percent > b.cpu_percent;
    }));
}

TEST_CASE("Monitor records process CPU history in both scaling modes")
{   monitor monitors{1s, start};
#ifdef _WIN32
    const auto pid = static_cast<uint32_t>(GetCurrentProcessId());
#else
    const auto pid = static_cast<uint32_t>(getpid());
#endif
    monitors.select_process(pid);
    monitors.tick(start + 1s);
    const auto& raw = monitors.process_cpu_history();
    const auto& scaled = monitors.process_system_cpu_history();
    REQUIRE(raw.size() == scaled.size());
    REQUIRE(raw.size() == 2);
    const auto cpus = monitors().cpu ? monitors().cpu->per_thread.size() : 0;
    if (raw[1] && cpus)
    {   REQUIRE(scaled[1].has_value());
        REQUIRE(*scaled[1] == *raw[1] / static_cast<double>(cpus));
    }
    else
        REQUIRE_FALSE(scaled[1].has_value());
    monitors.tick(start + 4s);
    REQUIRE(monitors.process_cpu_history().size() == 1);
    REQUIRE(monitors.process_system_cpu_history().size() == 1);
}

TEST_CASE("Monitor records process GPU history for each GPU")
{   monitor monitors{1s, start};
    monitors.select_process(static_cast<uint32_t>
#ifdef _WIN32
        (GetCurrentProcessId())
#else
        (getpid())
#endif
    );
    monitors.tick(start + 1s);
    for (std::size_t i = 0; i < monitors.gpu_count(); ++i)
    {   const auto& gpu = monitors.process_gpu_history(i);
        const auto& vram = monitors.process_vram_history(i);
        REQUIRE(gpu.size() == monitors.process_cpu_history().size());
        REQUIRE(vram.size() == gpu.size());
        for (std::size_t k = 0; k < gpu.size(); ++k)
        {   REQUIRE(gpu[k].has_value());
            REQUIRE(*gpu[k] >= 0.0);
            REQUIRE(*gpu[k] <= 1.0);
            // Without any known GPU memory there is no share to report
            if (monitors.gpu_memory_total(i) == 0)
                REQUIRE_FALSE(vram[k].has_value());
        }
    }
    // This test process uses no GPU, so there is nothing to plot for it
    for (const auto& use : monitors.selected_process_gpus())
        REQUIRE(use.gpu < monitors.gpu_count());
    REQUIRE(monitors.process_gpu_history(monitors.gpu_count()).empty());
    REQUIRE(monitors.process_vram_history(monitors.gpu_count()).empty());
    monitors.tick(start + 4s);
    for (std::size_t i = 0; i < monitors.gpu_count(); ++i)
    {   REQUIRE(monitors.process_gpu_history(i).size() == 1);
        REQUIRE(monitors.process_vram_history(i).size() == 1);
    }
}

TEST_CASE("Monitor captures CPU load and frequencies")
{   monitor monitors{1s, start};
    const auto& snapshot = monitors();

    REQUIRE((snapshot.cpu.has_value() || snapshot.cpu.error().code() != std::error_code{}));
    REQUIRE((snapshot.frequencies.has_value() || snapshot.frequencies.error().code() != std::error_code{}));

    if (snapshot.cpu)
    {   REQUIRE(snapshot.cpu->total >= 0.0);
        REQUIRE(snapshot.cpu->total <= 1.0);
        for (const auto load : snapshot.cpu->per_thread)
        {   REQUIRE(load >= 0.0);
            REQUIRE(load <= 1.0);
        }
    }

    monitors.tick(start + 1s);

    REQUIRE(&monitors() == &snapshot);
    REQUIRE((snapshot.cpu.has_value() || snapshot.cpu.error().code() != std::error_code{}));
    REQUIRE((snapshot.frequencies.has_value() || snapshot.frequencies.error().code() != std::error_code{}));
}

TEST_CASE("Monitor saves per-thread CPU load history")
{   monitor monitors{1s, start};
    const auto& snapshot = monitors();

    if (!snapshot.cpu)
        SUCCEED("CPU load unavailable on this system");
    else
    {   const auto threads = snapshot.cpu->per_thread.size();
        REQUIRE(monitors.cpu_history().size() == threads);
        REQUIRE(monitors.cpu_total_history().size() == 1);
        REQUIRE(monitors.cpu_total_history()[0] == snapshot.cpu->total);
        for (const auto& history : monitors.cpu_history())
            REQUIRE(history.size() == 1);

        monitors.tick(start + 1s);
        monitors.tick(start + 2s);
        for (std::size_t i = 0; i < threads; ++i)
        {   const auto& history = monitors.cpu_history()[i];
            REQUIRE(history.size() == 3);
            REQUIRE(history[2] == monitors().cpu->per_thread[i]);
        }
        REQUIRE(monitors.cpu_total_history().size() == 3);
        REQUIRE(monitors.cpu_total_history()[2] == monitors().cpu->total);
    }
}

TEST_CASE("Monitor saves per-NPU status history")
{   monitor monitors{1s, start};
    REQUIRE(monitors.npu_history().size() == monitors().npus.size());
    for (const auto& history : monitors.npu_history())
        REQUIRE(history.size() == 1);

    monitors.tick(start + 300ms);
    monitors.tick(start + 600ms);
    for (const auto& history : monitors.npu_history())
        REQUIRE(history.size() == 1);

    monitors.tick(start + 1s);
    REQUIRE(monitors.npu_history().size() == monitors().npus.size());
    for (std::size_t i = 0; i < monitors.npu_history().size(); ++i)
    {   const auto& history = monitors.npu_history()[i];
        REQUIRE(history.size() == 2);
        REQUIRE(history[1].has_value() == monitors().npus[i].has_value());
    }
}

TEST_CASE("Monitor saves per-GPU status history")
{   monitor monitors{1s, start};
    REQUIRE(monitors.gpu_history().size() == monitors().gpus.size());
    for (const auto& history : monitors.gpu_history())
        REQUIRE(history.size() == 1);

    monitors.tick(start + 300ms);
    monitors.tick(start + 600ms);
    for (const auto& history : monitors.gpu_history())
        REQUIRE(history.size() == 1);

    monitors.tick(start + 1s);
    REQUIRE(monitors.gpu_history().size() == monitors().gpus.size());
    for (std::size_t i = 0; i < monitors.gpu_history().size(); ++i)
    {   const auto& history = monitors.gpu_history()[i];
        REQUIRE(history.size() == 2);
        REQUIRE(history[1].has_value() == monitors().gpus[i].has_value());
    }
}

TEST_CASE("Monitor captures memory usage")
{   monitor monitors{1s, start};
    const auto& memory = monitors().memory;

    REQUIRE((memory.has_value() || memory.error().code() != std::error_code{}));
    if (memory)
    {   REQUIRE(memory->total.value > 0);
        REQUIRE(memory->available.value <= memory->total.value);
    }
}

TEST_CASE("Monitor captures physical memory information")
{   monitor monitors{1s, start};
    const auto& memory = monitors.memory_info();

    REQUIRE((memory.has_value() || memory.error().code() != std::error_code{}));
    if (memory)
    {   REQUIRE(memory->total.value > 0);
        if (memory->modules)
            for (const auto& module : *memory->modules)
                if (module.size)
                    REQUIRE(module.size->value > 0);
    }
}

TEST_CASE("Monitor saves memory usage history")
{   monitor monitors{1s, start};
    REQUIRE(monitors.memory_history().size() == 1);

    monitors.tick(start + 300ms);
    monitors.tick(start + 600ms);
    REQUIRE(monitors.memory_history().size() == 1);

    monitors.tick(start + 1s);
    const auto& history = monitors.memory_history();
    REQUIRE(history.size() == 2);
    REQUIRE(history[1].has_value() == monitors().memory.has_value());
    if (history[1])
        REQUIRE(history[1]->total == monitors().memory->total);
}

TEST_CASE("Monitor memory history is capped at the buffer capacity")
{   monitor monitors{1s, start};
    for (int i = 1; i <= 100; ++i)
        monitors.tick(start + std::chrono::seconds{i});

    REQUIRE(monitors.memory_history().full());
    REQUIRE(monitors.memory_history().size() == monitors.memory_history().capacity());
}

TEST_CASE("Monitor history does not grow before one second")
{   monitor monitors{1s, start};
    const auto before = monitors.cpu_history();

    monitors.tick(start + 200ms);
    monitors.tick(start + 999ms);

    REQUIRE(monitors.cpu_history().size() == before.size());
    for (std::size_t i = 0; i < before.size(); ++i)
        REQUIRE(monitors.cpu_history()[i].size() == before[i].size());
}

TEST_CASE("Monitor history is capped at the buffer capacity")
{   monitor monitors{1s, start};
    for (int i = 1; i <= 100; ++i)
        monitors.tick(start + std::chrono::seconds{i});

    for (const auto& history : monitors.cpu_history())
    {   REQUIRE(history.size() == history.capacity());
        REQUIRE(history.full());
    }
}

TEST_CASE("Monitor records one minute independently of frame rate")
{   monitor monitors{1s, start};
#ifdef _WIN32
    const auto pid = static_cast<uint32_t>(GetCurrentProcessId());
#else
    const auto pid = static_cast<uint32_t>(getpid());
#endif
    monitors.select_process(pid);
    REQUIRE(monitors.selected_process_pid() == pid);
    for (int frame = 1; frame <= 30 * 60; ++frame)
        monitors.tick(start + std::chrono::nanoseconds{frame * 1'000'000'000LL / 60});
    REQUIRE(monitors.snapshot_generation() == 30);
    REQUIRE(monitors.memory_history().size() == 31);
    for (int frame = 1; frame <= 35 * 6; ++frame)
        monitors.tick(start + 30s + std::chrono::nanoseconds{frame * 1'000'000'000LL / 6});

    REQUIRE(monitors.snapshot_generation() == 65);
    REQUIRE(monitors.cpu_total_history().size() == 64);
    REQUIRE(monitors.memory_history().size() == 64);
    for (const auto& history : monitors.cpu_history())
        REQUIRE(history.size() == 64);
    for (const auto& history : monitors.gpu_history())
        REQUIRE(history.size() == 64);
    REQUIRE(monitors.selected_process_pid() == pid);
    REQUIRE(monitors.process_cpu_history().size() == 64);
    REQUIRE(monitors.process_ram_history().size() == 64);
}

TEST_CASE("Monitor keeps its sampling schedule despite late frames")
{   monitor monitors{1s, start};
    monitors.tick(start + 1100ms);
    monitors.tick(start + 1999ms);
    REQUIRE(monitors.snapshot_generation() == 1);
    monitors.tick(start + 2100ms);
    REQUIRE(monitors.snapshot_generation() == 2);
}

TEST_CASE("Monitor discards stale history after missed intervals")
{   monitor monitors{1s, start};
    monitors.tick(start + 1s);
    monitors.tick(start + 4s);
    REQUIRE(monitors.snapshot_generation() == 2);
    REQUIRE(monitors.cpu_total_history().size() == 1);
    REQUIRE(monitors.memory_history().size() == 1);
    for (const auto& history : monitors.cpu_history())
        REQUIRE(history.size() == 1);
    for (const auto& history : monitors.gpu_history())
        REQUIRE(history.size() == 1);
    if (monitors.selected_process_pid())
    {   REQUIRE(monitors.process_cpu_history().size() == 1);
        REQUIRE(monitors.process_ram_history().size() == 1);
    }
}

TEST_CASE("Monitor updates every 2 seconds by default")
{   monitor monitors{monitor::default_interval, start};
    REQUIRE(monitors.interval() == 2000ms);
    monitors.tick(start + 1999ms);
    REQUIRE(monitors.snapshot_generation() == 0);
    monitors.tick(start + 2s);
    REQUIRE(monitors.snapshot_generation() == 1);
    monitors.tick(start + 3999ms);
    REQUIRE(monitors.snapshot_generation() == 1);
    monitors.tick(start + 4s);
    REQUIRE(monitors.snapshot_generation() == 2);
    REQUIRE(monitor{}.interval() == 2000ms);
}

TEST_CASE("Monitor clamps its update interval")
{   REQUIRE(monitor{0ms}.interval() == 1000ms);
    REQUIRE(monitor{999ms}.interval() == 1000ms);
    REQUIRE(monitor{1s}.interval() == 1000ms);
    REQUIRE(monitor{15s}.interval() == 15000ms);
    REQUIRE(monitor{16s}.interval() == 15000ms);
    REQUIRE(monitor{5s}.interval_seconds() == 5.0);
}

TEST_CASE("Monitor histories never exceed their capacity at any interval")
{   for (const auto interval : {1000ms, 2000ms, 15000ms})
    {   monitor monitors{interval, start};
        for (int i = 1; i <= 200; ++i)
            monitors.tick(start + i * interval);
        REQUIRE(monitors.snapshot_generation() == 200);
        REQUIRE(monitors.memory_history().size() == 64);
        REQUIRE(monitors.cpu_total_history().size() == 64);
    }
}

TEST_CASE("Monitor discards stale history after missed intervals of 2 seconds")
{   monitor monitors{2s, start};
    monitors.tick(start + 2s);
    monitors.tick(start + 3s);
    REQUIRE(monitors.memory_history().size() == 2);
    monitors.tick(start + 10s);
    REQUIRE(monitors.memory_history().size() == 1);
}
