// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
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

TEST_CASE("Process GPU utilization is tracked for each GPU")
{   sysproc::detail::prev_sample previous;
    previous.start_time_raw = 42;
    previous.gpu_engines = {{"a/gfx", 0.0}, {"a/compute", 0.0}, {"b/gfx", 0.0}};
    sysproc::process_info process;
    process.start_time_raw = 42;
    process.gpu.engines = {{"a/gfx", 0.25, "a"}, {"a/compute", 0.5, "a"}, {"b/gfx", 0.125, "b"}};
    sysproc::detail::update_rates(process, previous, 1.0);
    REQUIRE(process.gpu.percent_by_device.at("a") == 50.0);
    REQUIRE(process.gpu.percent_by_device.at("b") == 12.5);
    REQUIRE(process.gpu.percent == 50.0);

    sysproc::gpu_usage direct;
    sysproc::set_device_percent(direct, "x", 30.0);
    sysproc::set_device_percent(direct, "y", 250.0);
    sysproc::set_device_percent(direct, "x", 10.0);
    REQUIRE(direct.percent_by_device.at("x") == 30.0);
    REQUIRE(direct.percent_by_device.at("y") == 100.0);
    REQUIRE(direct.percent == 100.0);
}

TEST_CASE("GPU devices are matched to the GPUs that hwinfo enumerates")
{   REQUIRE(sysproc::parse_device_luid("luid_0x00000001_0x0000F5D3_phys_0")
            == (1ull << 32 | 0xF5D3));
    REQUIRE(sysproc::parse_device_luid("luid_0x00000000_0x0000f5d3") == 0xF5D3);
    REQUIRE_FALSE(sysproc::parse_device_luid("0000:03:00.0"));
    REQUIRE_FALSE(sysproc::parse_device_luid("luid_0x1"));
    REQUIRE_FALSE(sysproc::parse_device_luid("luid_0x100000000_0x1"));

    const std::vector<sysproc::gpu_identity> gpus
    {   {"0000:03:00.0", std::nullopt}
    ,   {"0000:44:00.0", std::nullopt}
    ,   {"", 0xF5D3}
    };
    REQUIRE(sysproc::match_gpu("0000:44:00.0", gpus) == 1);
    REQUIRE(sysproc::match_gpu("luid_0x00000000_0x0000F5D3_phys_0", gpus) == 2);
    REQUIRE_FALSE(sysproc::match_gpu("0000:99:00.0", gpus));
    // Only one GPU can be meant when there is only one, whatever it is called
    REQUIRE(sysproc::match_gpu("4294969345/gpu", {{"", std::nullopt}}) == 0);
}

TEST_CASE("A process uses the GPUs where it has memory or load")
{   const std::vector<sysproc::gpu_identity> gpus
    {   {"0000:03:00.0", std::nullopt}, {"0000:44:00.0", std::nullopt}
    ,   {"0000:81:00.0", std::nullopt}
    };
    sysproc::gpu_usage usage;
    sysproc::add_device_vram(usage, "0000:81:00.0", 300);
    sysproc::add_device_vram(usage, "0000:44:00.0", 0);     // A context, nothing else
    sysproc::set_device_percent(usage, "0000:03:00.0", 40.0);
    sysproc::set_device_percent(usage, "0000:81:00.0", 5.0);
    sysproc::add_device_vram(usage, "0000:99:00.0", 10);    // Not a known GPU

    const auto use = sysproc::per_gpu_usage(usage, gpus);
    REQUIRE(use.size() == 2);
    REQUIRE(use[0].gpu == 0);
    REQUIRE(use[0].vram_bytes == 0);
    REQUIRE(use[0].percent == 40.0);
    REQUIRE(use[1].gpu == 2);
    REQUIRE(use[1].vram_bytes == 300);
    REQUIRE(use[1].percent == 5.0);
    REQUIRE(sysproc::per_gpu_usage({}, gpus).empty());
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
TEST_CASE("Sources that see the same GPU memory are not added up")
{   sysproc::gpu_usage usage;
    sysproc::add_device_vram(usage, "0000:03:00.0", 100);
    sysproc::add_device_vram(usage, "0000:03:00.0", 80);
    REQUIRE(usage.vram_bytes == 100);
    sysproc::add_device_vram(usage, "0000:03:00.0", 150);
    sysproc::add_device_vram(usage, "0000:44:00.0", 10);
    REQUIRE(usage.vram_bytes == 160);
}

TEST_CASE("DRM fdinfo without drm-driver still identifies an amdgpu client")
{   // Kernels before the DRM core printed drm-driver, drm-pdev and drm-client-id
    std::istringstream old
    (   "pasid:\t32770\n"
        "drm-memory-vram:\t4096 KiB\n"
        "drm-memory-gtt: \t1 KiB\n"
        "drm-engine-gfx:\t7 ns\n"
    );
    auto client = sysproc::detail::parse_drm_fdinfo(old);
    REQUIRE(client.valid);
    REQUIRE(client.id == "pasid32770");
    REQUIRE(sysproc::detail::drm_vram_bytes(client) == 4ull << 20);

    // A real client id takes precedence wherever pasid is printed
    std::istringstream current("drm-client-id:\t9\npasid:\t5\n");
    REQUIRE(sysproc::detail::parse_drm_fdinfo(current).id == "9");
}

namespace {

struct kfd_tree
{   std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("toppp_kfd_" + std::to_string(::getpid()));

    kfd_tree()
    {   std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "proc");
    }
    ~kfd_tree()
    {   std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
    void write(const std::filesystem::path& file, const std::string& text) const
    {   std::filesystem::create_directories((root / file).parent_path());
        std::ofstream(root / file) << text;
    }
    // simd_count / simd_per_cu compute units on the PCI function domain:bus:slot.0
    void gpu(int node, unsigned gpu_id, unsigned bus, unsigned simds) const
    {   const auto dir = std::filesystem::path("topology/nodes") / std::to_string(node);
        write(dir / "gpu_id", std::to_string(gpu_id) + "\n");
        write
        (   dir / "properties"
        ,   "simd_count " + std::to_string(simds) + "\nsimd_per_cu 4\n"
            "location_id " + std::to_string(bus << 8) + "\ndomain 0\n"
        );
    }
};

}

TEST_CASE("KFD sysfs reports compute processes of any user")
{   kfd_tree tree;
    tree.write("topology/nodes/0/gpu_id", "0\n");     // The CPU
    tree.gpu(1, 4242, 0x03, 912);                      // 228 compute units
    tree.gpu(2, 5353, 0x44, 912);
    tree.write("proc/100/vram_4242", "1048576\n");
    tree.write("proc/100/stats_4242/cu_occupancy", "57\n");
    tree.write("proc/100/vram_5353", "2097152\n");
    tree.write("proc/100/stats_5353/cu_occupancy", "0\n");
    tree.write("proc/200/vram_4242", "0\n");         // Context without queues or memory
    tree.write("proc/200/stats_4242/cu_occupancy", "0\n");
    tree.write("proc/300/vram_4242", "512\n");        // cu_occupancy is unsupported
    tree.write("proc/not-a-pid/vram_4242", "1\n");

    sysproc::gpu_snapshot snapshot;
    sysproc::detail::kfd_sampler(tree.root).sample(snapshot);
    REQUIRE(snapshot.processes.size() == 3);

    const auto& busy = snapshot.processes.at(100);
    REQUIRE(busy.active);
    REQUIRE(busy.vram_bytes == 1048576 + 2097152);
    REQUIRE(busy.vram_by_device.at("0000:03:00.0") == 1048576);
    REQUIRE(busy.vram_by_device.at("0000:44:00.0") == 2097152);
    REQUIRE(busy.percent == 25.0);
    REQUIRE(busy.percent_by_device.at("0000:03:00.0") == 25.0);
    REQUIRE(busy.percent_by_device.at("0000:44:00.0") == 0.0);

    const auto& idle = snapshot.processes.at(200);
    REQUIRE(idle.active);
    REQUIRE(idle.vram_bytes == 0);
    REQUIRE(idle.percent == 0.0);

    const auto& unsupported = snapshot.processes.at(300);
    REQUIRE(unsupported.active);
    REQUIRE(unsupported.vram_bytes == 512);
    REQUIRE(unsupported.percent == 0.0);
}

TEST_CASE("KFD partitions of one GPU share its device")
{   kfd_tree tree;
    tree.gpu(1, 11, 0x03, 400);   // 100 compute units each
    tree.gpu(2, 12, 0x03, 400);
    tree.write("proc/7/vram_11", "100\n");
    tree.write("proc/7/vram_12", "50\n");
    tree.write("proc/7/stats_11/cu_occupancy", "50\n");
    tree.write("proc/7/stats_12/cu_occupancy", "0\n");

    sysproc::gpu_snapshot snapshot;
    sysproc::detail::kfd_sampler(tree.root).sample(snapshot);
    auto usage = snapshot.processes.at(7);
    REQUIRE(usage.vram_bytes == 150);
    REQUIRE(usage.vram_by_device.size() == 1);
    REQUIRE(usage.percent == 25.0);

    // The DRM client of the same process sees the same memory
    sysproc::add_device_vram(usage, "0000:03:00.0", 140);
    REQUIRE(usage.vram_bytes == 150);
}

TEST_CASE("KFD sampling does nothing on systems without AMD compute")
{   sysproc::gpu_snapshot snapshot;
    sysproc::detail::kfd_sampler(std::filesystem::temp_directory_path() / "toppp_no_kfd")
        .sample(snapshot);
    REQUIRE(snapshot.processes.empty());
}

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
