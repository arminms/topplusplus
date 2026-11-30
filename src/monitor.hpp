// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

#include <hwinfo/hwinfo.h>

#include "circular_buffer.hpp"
#include "sysproc.hpp"

struct monitor
{   using clock = std::chrono::steady_clock;

    struct snapshot
    {   hwinfo::result<hwinfo::CpuLoad> cpu;
        hwinfo::result<std::vector<hwinfo::Hertz>> frequencies;
        std::vector<hwinfo::result<hwinfo::GpuStatus>> gpus;
        hwinfo::result<hwinfo::MemoryUsage> memory;
        std::vector<sysproc::process_info> processes;
        // std::vector<std::pair<std::filesystem::path, hwinfo::result<hwinfo::DiskSpace>>> disks;
    };

    explicit monitor(std::optional<clock::time_point> start = std::nullopt)
    :   cpu_sampler_(std::make_unique<hwinfo::CpuSampler>())
    ,   memory_info_(hwinfo::memory())
    {   const auto gpus = hwinfo::gpus();
        if (gpus)
            for (const auto& gpu : *gpus)
            {   gpu_samplers_.emplace_back(gpu);
                gpu_types_.push_back(gpu.type);
            }
        last_snapshot_ = take_snapshot();
        record_history();
        last_interval_ = start.value_or(clock::now());
    }

    void tick(clock::time_point now = clock::now())
    {   const auto intervals = std::chrono::duration_cast<std::chrono::seconds>
        (now - last_interval_);
        if (intervals >= std::chrono::seconds{1})
        {   // Keep the cadence anchored instead of accumulating frame delays.
            last_interval_ += intervals;
            if (intervals > std::chrono::seconds{1})
                clear_history();
            last_snapshot_ = take_snapshot();
            record_history();
            ++snapshot_generation_;
        }
    }

    const snapshot& operator()() const
    {   return last_snapshot_;
    }

    std::size_t snapshot_generation() const
    {   return snapshot_generation_;
    }

    // Load history (one buffer per CPU thread), oldest sample first.
    const std::vector<circular_buffer_64<double>>& cpu_history() const
    {   return cpu_history_;
    }

    // Total CPU load history, oldest sample first.
    const circular_buffer_64<std::optional<double>>& cpu_total_history() const
    {   return cpu_total_history_;
    }

    // GPU status history (one buffer per GPU), oldest sample first.
    const std::vector<circular_buffer_64<hwinfo::result<hwinfo::GpuStatus>>>& gpu_history() const
    {   return gpu_history_;
    }

    // Memory usage history, oldest sample first.
    const circular_buffer_64<hwinfo::result<hwinfo::MemoryUsage>>& memory_history() const
    {   return memory_history_;
    }

    std::optional<uint32_t> selected_process_pid() const
    {   return selected_process_pid_;
    }

    void select_process(uint32_t pid)
    {   for (const auto& process : last_snapshot_.processes)
    {   if (process.pid != pid)
            continue;
        if (selected_process_pid_ == pid
            && selected_process_start_time_raw_ == process.start_time_raw)
            return;
        if (selected_process_pid_ != pid
            || selected_process_start_time_raw_ != process.start_time_raw)
        {   selected_process_pid_ = pid;
            selected_process_start_time_raw_ = process.start_time_raw;
            reset_process_history();
        }
        record_selected_process_history();
        return;
    }
        if (!last_snapshot_.processes.empty())
        {   selected_process_pid_ = last_snapshot_.processes.front().pid;
            selected_process_start_time_raw_
                = last_snapshot_.processes.front().start_time_raw;
            reset_process_history();
            record_selected_process_history();
        }
    }

    const circular_buffer_64<std::optional<double>>& process_cpu_history() const
    {   return process_cpu_history_; }

    const circular_buffer_64<std::optional<double>>& process_system_cpu_history() const
    {   return process_system_cpu_history_; }

    const circular_buffer_64<std::optional<double>>& process_ram_history() const
    {   return process_ram_history_; }

    // GPU utilization and VRAM share of the selected process, in [0, 1]
    const circular_buffer_64<std::optional<double>>& process_gpu_history() const
    {   return process_gpu_history_; }

    const circular_buffer_64<std::optional<double>>& process_vram_history() const
    {   return process_vram_history_; }

    const circular_buffer_64<std::optional<double>>& selected_process_cpu_history() const
    {   return process_cpu_history_; }

    const circular_buffer_64<std::optional<double>>& selected_process_ram_history() const
    {   return process_ram_history_; }

    // Number of GPUs detected on this system
    std::size_t gpu_count() const
    {   return gpu_samplers_.size();
    }

    // Memory that processes can occupy on the GPUs: the dedicated memory of
    // all discrete GPUs or, without any, the system memory shared by the
    // others. Zero while it is unknown.
    uint64_t gpu_memory_total() const
    {   uint64_t dedicated = 0;
        uint64_t shared = 0;
        for (std::size_t i = 0; i < last_snapshot_.gpus.size() && i < gpu_types_.size(); ++i)
        {   const auto& status = last_snapshot_.gpus[i];
            if (!status || !status->memory_total)
                continue;
            if (gpu_types_[i] == hwinfo::GpuType::discrete)
                dedicated += status->memory_total->value;
            else
                shared = std::max<uint64_t>(shared, status->memory_total->value);
        }
        return dedicated ? dedicated : shared;
    }

    const hwinfo::result<hwinfo::Memory>& memory_info() const
    {   return memory_info_;
    }

    snapshot take_snapshot()
    {   snapshot current
        {   .cpu = cpu_sampler_->sample()
        ,   .frequencies = hwinfo::cpu_frequencies()
        ,   .memory = hwinfo::memory_usage()
        ,   .processes = process_sampler_.sample()
        };
        sysproc::sort_processes(current.processes, sysproc::sort_by::cpu_percent);
        for (std::size_t i = 0; i < gpu_samplers_.size(); ++i)
        {   auto status = gpu_samplers_[i].sample();
            // Non-discrete GPUs use system RAM, so report that instead
            if (status && gpu_types_[i] != hwinfo::GpuType::discrete)
            {   if (current.memory
                    && current.memory->available.value <= current.memory->total.value)
                {   status->memory_total = current.memory->total;
                    status->memory_used = hwinfo::Bytes
                    {   current.memory->total.value - current.memory->available.value
                    };
                }
                else
                {   status->memory_total.reset();
                    status->memory_used.reset();
                }
            }
            current.gpus.push_back(std::move(status));
        }
        return current;
    }

private:
    void clear_history()
    {   cpu_history_.clear();
        cpu_total_history_ = {};
        gpu_history_.clear();
        memory_history_ = {};
        reset_process_history();
    }

    void reset_process_history()
    {   process_cpu_history_ = {};
        process_system_cpu_history_ = {};
        process_ram_history_ = {};
        process_gpu_history_ = {};
        process_vram_history_ = {};
    }

    void record_history()
    {   cpu_total_history_.push
        (   last_snapshot_.cpu
            ?   std::optional<double>(last_snapshot_.cpu->total)
            :   std::nullopt
        );
        if (last_snapshot_.cpu)
        {   const auto& loads = last_snapshot_.cpu->per_thread;
            if (cpu_history_.size() < loads.size())
                cpu_history_.resize(loads.size());
            for (std::size_t i = 0; i < loads.size(); ++i)
                cpu_history_[i].push(loads[i]);
        }
        else
            cpu_history_.clear();

        if (gpu_history_.size() < last_snapshot_.gpus.size())
            gpu_history_.resize(last_snapshot_.gpus.size());
        for (std::size_t i = 0; i < last_snapshot_.gpus.size(); ++i)
            gpu_history_[i].push(last_snapshot_.gpus[i]);

        memory_history_.push(last_snapshot_.memory);

        if (!selected_process_pid_ && !last_snapshot_.processes.empty())
        {   selected_process_pid_ = last_snapshot_.processes.front().pid;
            selected_process_start_time_raw_
                = last_snapshot_.processes.front().start_time_raw;
        }
        if (selected_process_pid_)
        {   bool found = false;
            for (const auto& process : last_snapshot_.processes)
            {   if (process.pid != *selected_process_pid_)
                    continue;
                if (selected_process_start_time_raw_ != process.start_time_raw)
                {   selected_process_start_time_raw_ = process.start_time_raw;
                    reset_process_history();
                }
                found = true;
                break;
            }
            if (!found)
            {   reset_process_history();
                selected_process_pid_.reset();
                selected_process_start_time_raw_ = 0;
            }
        }
        if (!selected_process_pid_ && !last_snapshot_.processes.empty())
        {   selected_process_pid_ = last_snapshot_.processes.front().pid;
            selected_process_start_time_raw_
                = last_snapshot_.processes.front().start_time_raw;
            reset_process_history();
        }
        record_selected_process_history();
    }

    void record_selected_process_history()
    {   if (!selected_process_pid_)
            return;
        for (const auto& process : last_snapshot_.processes)
        {   if (process.pid != *selected_process_pid_)
                continue;
            process_cpu_history_.push
            (   sysproc::process_cpu_load(process.cpu_percent, false, 0) );
            process_system_cpu_history_.push
            (   sysproc::process_cpu_load
                (   process.cpu_percent, true
                ,   last_snapshot_.cpu ? last_snapshot_.cpu->per_thread.size() : 0
                )
            );
            const auto total_memory = last_snapshot_.memory
                    ? last_snapshot_.memory->total.value
                    : 0;
            process_ram_history_.push
            (   total_memory > 0
                    ? std::optional<double>
                        (static_cast<double>(process.memory_bytes)
                         / static_cast<double>(total_memory))
                    : std::nullopt
            );
            process_gpu_history_.push(process.gpu.percent / 100.0);
            process_vram_history_.push
            (   sysproc::process_vram_load(process.gpu.vram_bytes, gpu_memory_total())
            );
            return;
        }
    }

    clock::time_point last_interval_;
    std::size_t snapshot_generation_ = 0;
    std::unique_ptr<hwinfo::CpuSampler> cpu_sampler_;
    sysproc::process_monitor process_sampler_;
    hwinfo::result<hwinfo::Memory> memory_info_;
    std::vector<hwinfo::GpuSampler> gpu_samplers_;
    std::vector<hwinfo::GpuType> gpu_types_;
    snapshot last_snapshot_;
    std::vector<circular_buffer_64<double>> cpu_history_;
    circular_buffer_64<std::optional<double>> cpu_total_history_;
    std::vector<circular_buffer_64<hwinfo::result<hwinfo::GpuStatus>>> gpu_history_;
    circular_buffer_64<hwinfo::result<hwinfo::MemoryUsage>> memory_history_;
    std::optional<uint32_t> selected_process_pid_;
    uint64_t selected_process_start_time_raw_ = 0;
    circular_buffer_64<std::optional<double>> process_cpu_history_;
    circular_buffer_64<std::optional<double>> process_system_cpu_history_;
    circular_buffer_64<std::optional<double>> process_ram_history_;
    circular_buffer_64<std::optional<double>> process_gpu_history_;
    circular_buffer_64<std::optional<double>> process_vram_history_;
};
