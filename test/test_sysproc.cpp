// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "sysproc.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

TEST_CASE("Process sorting and name filtering")
{   std::vector<sysproc::process_info> processes(3);
    processes[0].pid = 3;
    processes[0].name = "worker";
    processes[0].cpu_percent = 15;
    processes[1].pid = 1;
    processes[1].name = "Alpha";
    processes[1].cpu_percent = 5;
    processes[2].pid = 2;
    processes[2].name = "alpha";
    processes[2].cpu_percent = 10;

    sysproc::sort_processes(processes, sysproc::sort_by::cpu_percent);
    REQUIRE(processes[0].pid == 3);
    REQUIRE(processes[1].pid == 2);
    REQUIRE(processes[2].pid == 1);
    sysproc::sort_processes(processes, sysproc::sort_by::name, false);
    REQUIRE(processes[0].pid == 1);
    REQUIRE(processes[1].pid == 2);
    REQUIRE(processes[2].pid == 3);

    REQUIRE(sysproc::find_by_name(processes, "ALP").size() == 2);
    REQUIRE(sysproc::find_by_name(processes, "Alp", true).size() == 1);
    REQUIRE(sysproc::find_by_name(processes, "").size() == processes.size());
    REQUIRE(sysproc::filter_processes(processes, [](const auto& p) { return p.pid > 1; }).size() == 2);
}

TEST_CASE("Process tree handles orphans recycled parents and cycles")
{   std::vector<sysproc::process_info> processes(6);
    processes[0].pid = 1;
    processes[0].start_time_raw = 10;
    processes[1].pid = 2;
    processes[1].ppid = 1;
    processes[1].start_time_raw = 20;
    processes[2].pid = 3;
    processes[2].ppid = 1;
    processes[2].start_time_raw = 5;
    processes[3].pid = 4;
    processes[3].ppid = 99;
    processes[4].pid = 5;
    processes[4].ppid = 6;
    processes[5].pid = 6;
    processes[5].ppid = 5;

    const auto roots = sysproc::build_process_tree(processes);
    std::vector<std::pair<uint32_t, std::size_t>> visited;
    sysproc::walk_process_tree(processes, roots, [&](const auto& p, std::size_t depth)
    {   visited.emplace_back(p.pid, depth);
    });
    const std::vector<std::pair<uint32_t, std::size_t>> expected
    {   {1, 0}, {2, 1}, {3, 0}, {4, 0}, {5, 0}, {6, 1}
    };
    REQUIRE(visited == expected);
}

TEST_CASE("Process rates require matching creation times and monotonic counters")
{   const sysproc::detail::prev_sample previous{42, 2.0, 100, 200};
    sysproc::process_info process;
    process.start_time_raw = 42;
    process.cpu_time_sec = 3.0;
    process.io_read_bytes = 400;
    process.io_write_bytes = 100;
    sysproc::detail::update_rates(process, previous, 2.0);
    REQUIRE(process.cpu_percent == 50.0);
    REQUIRE(process.io_read_bytes_per_sec == 150.0);
    REQUIRE(process.io_write_bytes_per_sec == 0.0);

    process.cpu_percent = 0;
    process.io_read_bytes_per_sec = 0;
    process.start_time_raw = 43;
    sysproc::detail::update_rates(process, previous, 2.0);
    REQUIRE(process.cpu_percent == 0.0);
    REQUIRE(process.io_read_bytes_per_sec == 0.0);
    process.start_time_raw = 0;
    sysproc::detail::update_rates(process, {}, 2.0);
    REQUIRE(process.cpu_percent == 0.0);
    REQUIRE(process.io_read_bytes_per_sec == 0.0);
    process.start_time_raw = 42;
    sysproc::detail::update_rates(process, previous, 0.0);
    REQUIRE(process.cpu_percent == 0.0);
}

TEST_CASE("Process GPU utilization is the busiest engine and never exceeds 100%")
{   sysproc::detail::prev_sample previous;
    previous.start_time_raw = 42;
    previous.gpu_engines = {{"0/gfx", 1.0}, {"0/compute", 0.0}, {"1/gfx", 5.0}};
    sysproc::process_info process;
    process.start_time_raw = 42;
    // The new engine has nothing to compare with and the counter that went
    // backwards belongs to a recycled context.
    process.gpu.engines = {{"0/gfx", 1.5}, {"0/compute", 0.1}, {"0/video", 9.0}, {"1/gfx", 4.0}};
    sysproc::detail::update_rates(process, previous, 1.0);
    REQUIRE(process.gpu.percent == 50.0);

    process.gpu.percent = 70.0;
    sysproc::detail::update_rates(process, previous, 1.0);
    REQUIRE(process.gpu.percent == 70.0);

    process.gpu.percent = 0.0;
    process.gpu.engines = {{"0/gfx", 9.0}};
    sysproc::detail::update_rates(process, previous, 1.0);
    REQUIRE(process.gpu.percent == 100.0);

    process.gpu.percent = 0.0;
    process.start_time_raw = 43;
    sysproc::detail::update_rates(process, previous, 1.0);
    REQUIRE(process.gpu.percent == 0.0);
}

TEST_CASE("Process VRAM load is relative to the total GPU memory")
{   REQUIRE(sysproc::process_vram_load(256, 1024) == 0.25);
    REQUIRE(sysproc::process_vram_load(2048, 1024) == 1.0);
    REQUIRE_FALSE(sysproc::process_vram_load(256, 0));
}

TEST_CASE("Process CPU load scales across available logical CPUs")
{   REQUIRE(sysproc::process_cpu_load(200.0, false, 0) == 2.0);
    REQUIRE(sysproc::process_cpu_load(200.0, true, 4) == 0.5);
    REQUIRE(sysproc::process_cpu_load(200.0, true, 1) == 2.0);
    REQUIRE_FALSE(sysproc::process_cpu_load(200.0, true, 0));
    REQUIRE_FALSE(sysproc::process_cpu_load(std::numeric_limits<double>::quiet_NaN(), true, 4));
}

TEST_CASE("Process monitor captures the current process")
{   sysproc::process_monitor monitor;
    const auto initial = monitor.sample();
#ifdef _WIN32
    const auto pid = static_cast<uint32_t>(GetCurrentProcessId());
#else
    const auto pid = static_cast<uint32_t>(getpid());
#endif
    const auto find_self = [pid](const auto& processes)
    {   return std::find_if(processes.begin(), processes.end(),
            [pid](const auto& p) { return p.pid == pid; });
    };
    const auto first = find_self(initial);
    REQUIRE(first != initial.end());
    REQUIRE_FALSE(first->name.empty());
    REQUIRE(first->start_time_raw != 0);
    REQUIRE(first->thread_count > 0);
    REQUIRE(first->memory_bytes > 0);
    REQUIRE(first->cpu_percent == 0.0);
    REQUIRE(first->start_time.time_since_epoch() > std::chrono::microseconds::zero());
    REQUIRE(first->start_time <= std::chrono::system_clock::now());
#if defined(__linux__)
    REQUIRE(first->ppid == static_cast<uint32_t>(getppid()));
    REQUIRE_FALSE(first->exe_path.empty());
    REQUIRE_FALSE(first->args.empty());
#endif

    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (std::chrono::steady_clock::now() < until)
    {   // Keep this process busy to exercise CPU rate calculation.
    }

    const auto next = monitor.sample();
    const auto second = find_self(next);
    REQUIRE(second != next.end());
    REQUIRE(second->start_time_raw == first->start_time_raw);
    REQUIRE(second->cpu_time_sec >= first->cpu_time_sec);
    REQUIRE(second->cpu_percent > 0.0);
    REQUIRE(second->io_read_bytes_per_sec >= 0.0);
    REQUIRE(second->io_write_bytes_per_sec >= 0.0);
}

#if defined(__linux__)
TEST_CASE("DRM fdinfo reports memory and engine time of one client")
{   std::istringstream amd
    (   "pos:\t0\n"
        "drm-driver:\tamdgpu\n"
        "drm-pdev:\t0000:03:00.0\n"
        "drm-client-id:\t42\n"
        "drm-memory-vram:\t1024 KiB\n"
        "drm-resident-vram:\t2 MiB\n"
        "drm-memory-gtt:\t512 KiB\n"
        "drm-engine-gfx:\t2000000000 ns\n"
        "drm-engine-capacity-video:\t2\n"
        "drm-engine-video:\t1000000000 ns\n"
        "drm-cycles-rcs:\t5\n"
        "drm-engine-compute:\t5 cycles\n"
    );
    const auto client = sysproc::detail::parse_drm_fdinfo(amd);
    REQUIRE(client.valid);
    REQUIRE(client.device == "0000:03:00.0");
    REQUIRE(client.id == "42");
    // Resident takes precedence over the older memory spelling and gtt is not VRAM
    REQUIRE(sysproc::detail::drm_vram_bytes(client) == 2ull << 20);
    REQUIRE(client.engine_ns.size() == 2);
    REQUIRE(client.engine_ns.at("gfx") == 2000000000ull);
    REQUIRE(client.engine_capacity.at("video") == 2);

    std::istringstream integrated
    (   "drm-driver:\ti915\n"
        "drm-pdev:\t0000:00:02.0\n"
        "drm-total-system0:\t8 MiB\n"
        "drm-resident-system0:\t4096 KiB\n"
    );
    REQUIRE(sysproc::detail::drm_vram_bytes(sysproc::detail::parse_drm_fdinfo(integrated)) == 4ull << 20);

    std::istringstream unrelated("pos:\t0\nflags:\t02\n");
    REQUIRE_FALSE(sysproc::detail::parse_drm_fdinfo(unrelated).valid);
}
#endif

#ifdef _WIN32
TEST_CASE("Windows GPU counter instances identify process device and engine")
{   const auto engine = sysproc::detail::parse_pdh_gpu_instance
    (   L"pid_1234_luid_0x00000000_0x0000F5D3_phys_0_eng_3_engtype_3D"
    );
    REQUIRE(engine);
    REQUIRE(engine->pid == 1234);
    REQUIRE(engine->device == "luid_0x00000000_0x0000F5D3_phys_0");
    REQUIRE(engine->engine_type == "3D");

    const auto memory = sysproc::detail::parse_pdh_gpu_instance
    (   L"pid_7_luid_0x00000000_0x0000F5D3_phys_0"
    );
    REQUIRE(memory);
    REQUIRE(memory->pid == 7);
    REQUIRE(memory->engine_type.empty());
    REQUIRE_FALSE(sysproc::detail::parse_pdh_gpu_instance(L"_Total"));
    REQUIRE_FALSE(sysproc::detail::parse_pdh_gpu_instance(L"pid_x_luid_0"));
}

TEST_CASE("Windows process strings convert UTF-16 to UTF-8")
{   REQUIRE(sysproc::detail::wide_to_utf8(L"hello") == "hello");
    REQUIRE(sysproc::detail::wide_to_utf8(L"\u00e9") == "\xc3\xa9");
    REQUIRE(sysproc::detail::wide_to_utf8(L"hello", 3) == "hel");
}
#endif
