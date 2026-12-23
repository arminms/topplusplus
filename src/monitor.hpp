// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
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
        std::vector<hwinfo::result<hwinfo::NpuStatus>> npus;
        hwinfo::result<hwinfo::MemoryUsage> memory;
        std::vector<sysproc::process_info> processes;
        // std::vector<std::pair<std::filesystem::path, hwinfo::result<hwinfo::DiskSpace>>> disks;
    };

    using milliseconds = std::chrono::milliseconds;

    static constexpr milliseconds min_interval{1000};
    static constexpr milliseconds default_interval{2000};
    static constexpr milliseconds max_interval{15000};

    // The update interval is clamped to [min_interval, max_interval]. Plots
    // show the last 60 seconds whatever the interval is, and the histories
    // never hold more than their capacity of samples.
    explicit monitor
    (   milliseconds interval = default_interval
    ,   std::optional<clock::time_point> start = std::nullopt
    )
    :   interval_(std::clamp(interval, min_interval, max_interval))
    ,   cpu_sampler_(std::make_unique<hwinfo::CpuSampler>())
    ,   memory_info_(hwinfo::memory())
    {   const auto gpus = hwinfo::gpus();
        if (gpus)
            for (const auto& gpu : *gpus)
            {   gpu_samplers_.emplace_back(gpu);
                gpu_types_.push_back(gpu.type);
                gpu_identities_.push_back
                (   {   gpu.pci && gpu.pci->address ? *gpu.pci->address : std::string{}
                    ,   gpu.luid
                    }
                );
            }
        const auto npus = hwinfo::npus();
        if (npus)
            for (const auto& npu : *npus)
                npu_samplers_.emplace_back(npu);
        last_snapshot_ = take_snapshot();
        record_history();
        last_interval_ = start.value_or(clock::now());
    }

    milliseconds interval() const
    {   return interval_;
    }

    // Time between two samples, as plots place them on their 60 s time axis
    double interval_seconds() const
    {   return std::chrono::duration<double>(interval_).count();
    }

    // Sampling can take hundreds of milliseconds, which freezes animations
    // when done on the UI thread; with this on, tick() samples on a worker
    // thread and publishes the result from a later call.
    void sample_in_background(bool enable = true)
    {   background_sampling_ = enable;
    }

    void tick(clock::time_point now = clock::now())
    {   if (pending_.valid())
        {   if (pending_.wait_for(std::chrono::seconds(0))
                != std::future_status::ready)
                return;
            publish(pending_.get());
        }
        const auto intervals = (now - last_interval_) / interval_;
        if (intervals >= 1)
        {   // Keep the cadence anchored instead of accumulating frame delays.
            last_interval_ += intervals * interval_;
            if (intervals > 1)
                clear_history();
            if (background_sampling_)
                pending_ = std::async
                (   std::launch::async, [this] { return take_snapshot(); }
                );
            else
                publish(take_snapshot());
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

    // NPU status history (one buffer per NPU), oldest sample first.
    const std::vector<circular_buffer_64<hwinfo::result<hwinfo::NpuStatus>>>& npu_history() const
    {   return npu_history_;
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

    // GPU utilization and VRAM share of the selected process on each GPU, in
    // [0, 1], oldest sample first. They are empty for an unknown GPU.
    const circular_buffer_64<std::optional<double>>& process_gpu_history(std::size_t gpu) const
    {   return gpu < process_gpu_history_.size() ? process_gpu_history_[gpu] : no_history_;
    }

    const circular_buffer_64<std::optional<double>>& process_vram_history(std::size_t gpu) const
    {   return gpu < process_vram_history_.size() ? process_vram_history_[gpu] : no_history_;
    }

    // A GPU that the selected process uses, with its latest values in [0, 1]
    struct process_gpu
    {   std::size_t gpu = 0;              // Same index as in snapshot::gpus
        double load = 0.0;
        std::optional<double> vram;       // Share of the memory of that GPU, if known
        bool in_use = false;              // Otherwise it is only in the history
    };

    // The GPUs to show for the selected process: the ones it uses now and the
    // ones it used during the last minute, so that a plot does not vanish
    // while its history is still on screen.
    std::vector<process_gpu> selected_process_gpus() const
    {   std::vector<process_gpu> result;
        const auto* process = selected_process();
        if (!process)
            return result;
        for (auto& values : process_gpu_values(*process))
        {   const auto positive = [](const auto& history)
            {   for (std::size_t i = 0; i < history.size(); ++i)
                    if (history[i] && *history[i] > 0.0)
                        return true;
                return false;
            };
            if
            (   values.in_use
            ||  positive(process_gpu_history(values.gpu))
            ||  positive(process_vram_history(values.gpu))
            )   result.push_back(std::move(values));
        }
        return result;
    }

    const circular_buffer_64<std::optional<double>>& selected_process_cpu_history() const
    {   return process_cpu_history_; }

    const circular_buffer_64<std::optional<double>>& selected_process_ram_history() const
    {   return process_ram_history_; }

    // Number of GPUs detected on this system
    std::size_t gpu_count() const
    {   return gpu_samplers_.size();
    }

    // Memory of one GPU that processes can occupy: its dedicated memory or, for
    // the GPUs that share the system memory, that. Zero while it is unknown.
    uint64_t gpu_memory_total(std::size_t gpu) const
    {   if (gpu >= last_snapshot_.gpus.size())
            return 0;
        const auto& status = last_snapshot_.gpus[gpu];
        return status && status->memory_total ? status->memory_total->value : 0;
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
        for (auto& sampler : npu_samplers_)
            current.npus.push_back(sampler.sample());
        return current;
    }

private:
    void publish(snapshot&& current)
    {   last_snapshot_ = std::move(current);
        record_history();
        ++snapshot_generation_;
    }

    void clear_history()
    {   cpu_history_.clear();
        cpu_total_history_ = {};
        gpu_history_.clear();
        npu_history_.clear();
        memory_history_ = {};
        reset_process_history();
    }

    void reset_process_history()
    {   process_cpu_history_ = {};
        process_system_cpu_history_ = {};
        process_ram_history_ = {};
        process_gpu_history_ = std::vector<circular_buffer_64<std::optional<double>>>
            (gpu_samplers_.size());
        process_vram_history_ = std::vector<circular_buffer_64<std::optional<double>>>
            (gpu_samplers_.size());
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

        if (npu_history_.size() < last_snapshot_.npus.size())
            npu_history_.resize(last_snapshot_.npus.size());
        for (std::size_t i = 0; i < last_snapshot_.npus.size(); ++i)
            npu_history_[i].push(last_snapshot_.npus[i]);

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
            const auto values = process_gpu_values(process);
            process_gpu_history_.resize(values.size());
            process_vram_history_.resize(values.size());
            for (std::size_t i = 0; i < values.size(); ++i)
            {   process_gpu_history_[i].push(values[i].load);
                process_vram_history_[i].push(values[i].vram);
            }
            return;
        }
    }

    const sysproc::process_info* selected_process() const
    {   if (!selected_process_pid_)
            return nullptr;
        for (const auto& process : last_snapshot_.processes)
            if (process.pid == *selected_process_pid_)
                return &process;
        return nullptr;
    }

    // The latest values on every GPU, whether the process uses it or not
    std::vector<process_gpu> process_gpu_values(const sysproc::process_info& process) const
    {   std::vector<process_gpu> values(gpu_count());
        for (std::size_t i = 0; i < values.size(); ++i)
        {   values[i].gpu = i;
            values[i].vram = sysproc::process_vram_load(0, gpu_memory_total(i));
        }
        for (const auto& use : sysproc::per_gpu_usage(process.gpu, gpu_identities_))
        {   auto& value = values[use.gpu];
            value.in_use = true;
            value.load = std::clamp(use.percent / 100.0, 0.0, 1.0);
            value.vram = sysproc::process_vram_load(use.vram_bytes, gpu_memory_total(use.gpu));
        }
        return values;
    }

    inline static const circular_buffer_64<std::optional<double>> no_history_{};
    milliseconds interval_;
    clock::time_point last_interval_;
    std::size_t snapshot_generation_ = 0;
    std::unique_ptr<hwinfo::CpuSampler> cpu_sampler_;
    sysproc::process_monitor process_sampler_;
    hwinfo::result<hwinfo::Memory> memory_info_;
    std::vector<hwinfo::GpuSampler> gpu_samplers_;
    std::vector<hwinfo::GpuType> gpu_types_;
    std::vector<sysproc::gpu_identity> gpu_identities_;
    std::vector<hwinfo::NpuSampler> npu_samplers_;
    snapshot last_snapshot_;
    bool background_sampling_ = false;
    std::future<snapshot> pending_;
    std::vector<circular_buffer_64<double>> cpu_history_;
    circular_buffer_64<std::optional<double>> cpu_total_history_;
    std::vector<circular_buffer_64<hwinfo::result<hwinfo::GpuStatus>>> gpu_history_;
    std::vector<circular_buffer_64<hwinfo::result<hwinfo::NpuStatus>>> npu_history_;
    circular_buffer_64<hwinfo::result<hwinfo::MemoryUsage>> memory_history_;
    std::optional<uint32_t> selected_process_pid_;
    uint64_t selected_process_start_time_raw_ = 0;
    circular_buffer_64<std::optional<double>> process_cpu_history_;
    circular_buffer_64<std::optional<double>> process_system_cpu_history_;
    circular_buffer_64<std::optional<double>> process_ram_history_;
    std::vector<circular_buffer_64<std::optional<double>>> process_gpu_history_;
    std::vector<circular_buffer_64<std::optional<double>>> process_vram_history_;
};
