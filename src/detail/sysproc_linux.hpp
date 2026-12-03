// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <charconv>
#include <dirent.h>
#include <dlfcn.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <istream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

#include <hwinfo/computer.h>

#include "sysproc_posix.hpp"

namespace sysproc {
namespace detail {

// NVIDIA GPUs through NVML (libnvidia-ml.so.1), which is loaded at run time and
// kept open between samples.
class nvml_sampler
{
public:
    nvml_sampler()
    {   library_ = dlopen("libnvidia-ml.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (!library_) return;

        const auto init = symbol<int(*)()>("nvmlInit_v2");
        shutdown_ = symbol<int(*)()>("nvmlShutdown");
        const auto count = symbol<int(*)(unsigned int*)>("nvmlDeviceGetCount_v2");
        const auto handle = symbol<int(*)(unsigned int, device*)>
        (   "nvmlDeviceGetHandleByIndex_v2"
        );
        const auto pci = symbol<int(*)(device, pci_info*)>
        (   "nvmlDeviceGetPciInfo_v3"
        );
        compute_ = symbol<processes_fn>("nvmlDeviceGetComputeRunningProcesses_v3");
        graphics_ = symbol<processes_fn>("nvmlDeviceGetGraphicsRunningProcesses_v3");
        utilization_ = symbol<utilization_fn>("nvmlDeviceGetProcessUtilization");

        unsigned int devices = 0;
        if
        (   !init || !shutdown_ || !count || !handle || init() != 0
        )
        {   shutdown_ = nullptr;
            close();
            return;
        }
        if (count(&devices) == 0)
            for (unsigned int i = 0; i < devices; ++i)
            {   device_state state;
                pci_info info{};
                if (handle(i, &state.handle) != 0) continue;
                state.id = pci && pci(state.handle, &info) == 0
                    ? std::format("{:04x}:{:02x}:{:02x}.0", info.domain, info.bus, info.device)
                    : std::format("nvml:{}", i);
                devices_.push_back(std::move(state));
            }
    }

    ~nvml_sampler()
    {   close();
    }

    nvml_sampler(const nvml_sampler&) = delete;
    nvml_sampler& operator=(const nvml_sampler&) = delete;

    void sample(gpu_snapshot& out)
    {   for (auto& state : devices_)
        {   out.devices.insert(state.id);

            // A process with both compute and graphics contexts is listed twice
            std::unordered_map<uint32_t, uint64_t> memory;
            read_processes(compute_, state.handle, memory);
            read_processes(graphics_, state.handle, memory);
            for (const auto& [pid, bytes] : memory)
            {   auto& usage = out.processes[pid];
                usage.active = true;
                add_device_vram(usage, state.id, bytes);
            }
            read_utilization(state, out);
        }
    }

private:
    using device = void*;
    struct process_entry
    {   unsigned int pid;
        unsigned long long used_memory;
        unsigned int gpu_instance;
        unsigned int compute_instance;
    };
    struct utilization_entry
    {   unsigned int pid;
        unsigned long long timestamp;
        unsigned int sm;
        unsigned int memory;
        unsigned int encoder;
        unsigned int decoder;
    };
    struct pci_info
    {   char legacy_bus_id[16];
        unsigned int domain;
        unsigned int bus;
        unsigned int device;
        unsigned int pci_device_id;
        unsigned int pci_subsystem_id;
        char bus_id[32];
    };
    using processes_fn = int(*)(device, unsigned int*, process_entry*);
    using utilization_fn = int(*)
    (   device, utilization_entry*, unsigned int*, unsigned long long
    );
    struct device_state
    {   device handle = nullptr;
        std::string id;
        unsigned long long last_seen = 0;
    };

    static constexpr int insufficient_size = 7;
    static constexpr unsigned long long unavailable = ~0ULL;

    template <typename Function>
    Function symbol(const char* name) const
    {   return reinterpret_cast<Function>(dlsym(library_, name));
    }

    void close()
    {   if (!library_) return;
        if (shutdown_) shutdown_();
        dlclose(library_);
        library_ = nullptr;
        devices_.clear();
    }

    static void read_processes
    (   processes_fn function
    ,   device handle
    ,   std::unordered_map<uint32_t, uint64_t>& memory
    )
    {   if (!function) return;
        std::vector<process_entry> list;
        unsigned int count = 0;
        int result = function(handle, &count, nullptr);
        // The list may grow between the size query and the actual call
        for (int attempt = 0; result == insufficient_size && attempt < 4; ++attempt)
        {   list.resize(count + 8);
            count = static_cast<unsigned int>(list.size());
            result = function(handle, &count, list.data());
        }
        if (result != 0) return;
        for (std::size_t i = 0; i < std::min<std::size_t>(count, list.size()); ++i)
        {   auto& bytes = memory[list[i].pid];
            if (list[i].used_memory != unavailable)
                bytes = std::max<uint64_t>(bytes, list[i].used_memory);
        }
    }

    // Mean utilization of the samples that the driver took since the last call
    void read_utilization(device_state& state, gpu_snapshot& out)
    {   if (!utilization_) return;
        unsigned int count = 0;
        if
        (   utilization_(state.handle, nullptr, &count, state.last_seen)
        !=  insufficient_size
        ||  count == 0
        )   return;
        std::vector<utilization_entry> samples(count + 8);
        count = static_cast<unsigned int>(samples.size());
        if (utilization_(state.handle, samples.data(), &count, state.last_seen) != 0)
            return;

        std::unordered_map<uint32_t, std::pair<double, unsigned int>> sums;
        for (std::size_t i = 0; i < std::min<std::size_t>(count, samples.size()); ++i)
        {   const auto& sample = samples[i];
            state.last_seen = std::max(state.last_seen, sample.timestamp);
            if (sample.pid == 0) continue;
            auto& [sum, n] = sums[sample.pid];
            sum += std::min<unsigned int>
            (   std::max({sample.sm, sample.encoder, sample.decoder}), 100
            );
            ++n;
        }
        for (const auto& [pid, sum] : sums)
        {   auto& usage = out.processes[pid];
            usage.active = true;
            set_device_percent(usage, state.id, sum.first / sum.second);
        }
    }

    void* library_ = nullptr;
    int(*shutdown_)() = nullptr;
    processes_fn compute_ = nullptr;
    processes_fn graphics_ = nullptr;
    utilization_fn utilization_ = nullptr;
    std::vector<device_state> devices_;
};

// One open DRM file (/proc/<pid>/fdinfo/<fd>) as described by the kernel
struct drm_client
{   std::string device;                   // PCI address of the GPU
    std::string id;                       // Shared by duplicated file descriptors
    std::unordered_map<std::string, uint64_t> resident;   // Bytes per memory region
    std::unordered_map<std::string, uint64_t> memory;     // Older spelling of resident
    std::unordered_map<std::string, uint64_t> engine_ns;
    std::unordered_map<std::string, uint64_t> engine_capacity;
    bool valid = false;
};

inline
std::string_view trim(std::string_view text)
{   while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
        text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
        text.remove_suffix(1);
    return text;
}

// "<number> [unit]" with the units used by the DRM fdinfo specification
inline
std::optional<uint64_t> parse_drm_number
(   std::string_view value
,   bool as_bytes
)
{   value = trim(value);
    uint64_t number = 0;
    const auto [end, error] = std::from_chars
    (   value.data(), value.data() + value.size(), number
    );
    if (error != std::errc{}) return std::nullopt;
    const auto unit = trim(value.substr(static_cast<std::size_t>(end - value.data())));
    if (as_bytes)
    {   if (unit == "KiB") return number << 10;
        if (unit == "MiB") return number << 20;
        if (unit == "GiB") return number << 30;
        return unit.empty() || unit == "B" ? std::optional(number) : std::nullopt;
    }
    return unit.empty() || unit == "ns" ? std::optional(number) : std::nullopt;
}

inline
drm_client parse_drm_fdinfo(std::istream& input)
{   drm_client client;
    std::string line;
    while (std::getline(input, line))
    {   const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string_view key(line.data(), colon);
        const std::string_view value(line.data() + colon + 1, line.size() - colon - 1);
        if (key == "drm-driver")
        {   client.valid = true;
            if (client.device.empty())
                client.device = std::string(trim(value));
        }
        else if (key == "drm-pdev")
            client.device = std::string(trim(value));
        else if (key == "drm-client-id")
            client.id = std::string(trim(value));
        // amdgpu kernels before the DRM core printed drm-driver only have
        // pasid, which is as unique per open file as a client id
        else if (key == "pasid")
        {   client.valid = true;
            if (client.id.empty())
                client.id = "pasid" + std::string(trim(value));
        }
        else if (key.starts_with("drm-resident-"))
        {   if (const auto bytes = parse_drm_number(value, true))
                client.resident[std::string(key.substr(13))] = *bytes;
        }
        else if (key.starts_with("drm-memory-"))
        {   if (const auto bytes = parse_drm_number(value, true))
                client.memory[std::string(key.substr(11))] = *bytes;
        }
        else if (key.starts_with("drm-engine-capacity-"))
        {   if (const auto capacity = parse_drm_number(value, false))
                client.engine_capacity[std::string(key.substr(20))] = *capacity;
        }
        else if (key.starts_with("drm-engine-"))
        {   if (const auto ns = parse_drm_number(value, false))
                client.engine_ns[std::string(key.substr(11))] = *ns;
        }
    }
    return client;
}

// Dedicated memory if the GPU has any (vram/local regions); otherwise the
// system memory regions of integrated GPUs.
inline
uint64_t drm_vram_bytes(const drm_client& client)
{   std::unordered_map<std::string, uint64_t> regions = client.memory;
    for (const auto& [region, bytes] : client.resident)
        regions[region] = bytes;
    const auto sum = [&](auto&& match, bool& found)
    {   uint64_t total = 0;
        for (const auto& [region, bytes] : regions)
            if (match(std::string_view(region)))
            {   found = true;
                total += bytes;
            }
        return total;
    };
    bool dedicated = false;
    const auto vram = sum
    (   [](std::string_view region)
        {   return region.starts_with("vram") || region.starts_with("local");
        }
    ,   dedicated
    );
    if (dedicated) return vram;
    return sum
    (   [](std::string_view region) { return region.starts_with("system"); }
    ,   dedicated
    );
}

// Adds the memory and engine time of the DRM clients (AMD, Intel and other
// open-source drivers) that a process has open.
inline
void collect_drm_usage
(   const std::filesystem::path& proc_dir
,   const std::unordered_set<std::string>& skipped_devices
,   gpu_usage& usage
)
{   const auto fd_dir = proc_dir / "fd";
    DIR* dir = opendir(fd_dir.c_str());
    if (!dir) return;

    std::unordered_map<std::string, drm_client> clients;
    while (const dirent* entry = readdir(dir))
    {   if (entry->d_name[0] == '.') continue;
        char target[32]{};
        const auto length = readlinkat(dirfd(dir), entry->d_name, target, sizeof(target) - 1);
        if (length <= 0 || !std::string_view(target, static_cast<std::size_t>(length)).starts_with("/dev/dri/"))
            continue;
        std::ifstream info(proc_dir / "fdinfo" / entry->d_name);
        auto client = parse_drm_fdinfo(info);
        if (!client.valid || skipped_devices.contains(client.device)) continue;
        // Duplicated descriptors of one client report identical values
        auto key = client.device + '#' + client.id;
        clients.insert_or_assign(std::move(key), std::move(client));
    }
    closedir(dir);

    std::unordered_map<std::string, uint64_t> vram;
    for (const auto& [key, client] : clients)
    {   usage.active = true;
        vram[client.device] += drm_vram_bytes(client);
        for (const auto& [name, ns] : client.engine_ns)
        {   const auto capacity = client.engine_capacity.find(name);
            const double engines
            =   capacity != client.engine_capacity.end() && capacity->second > 0
            ?   static_cast<double>(capacity->second)
            :   1.0;
            const auto id = client.device + '/' + name;
            const double seconds = static_cast<double>(ns) * 1e-9 / engines;
            const auto existing = std::find_if
            (   usage.engines.begin(), usage.engines.end()
            ,   [&](const auto& engine) { return engine.id == id; }
            );
            if (existing != usage.engines.end())
                existing->seconds += seconds;
            else
                usage.engines.push_back({id, seconds, client.device});
        }
    }
    for (const auto& [device, bytes] : vram)
        add_device_vram(usage, device, bytes);
}

// AMD compute workloads (ROCm/HIP) are managed by the KFD driver, which reports
// what they use per process in sysfs; the DRM clients of such a process show
// little or nothing. Everything here is world-readable, so it also covers the
// processes of other users, which fdinfo does not.
//
//   <root>/topology/nodes/<n>/{gpu_id,properties}     the GPUs of the system
//   <root>/proc/<pid>/vram_<gpu_id>                   VRAM in bytes
//   <root>/proc/<pid>/stats_<gpu_id>/cu_occupancy     compute units busy now
class kfd_sampler
{
public:
    explicit kfd_sampler(std::filesystem::path root = "/sys/class/kfd/kfd")
    :   root_(std::move(root))
    {}

    void sample(gpu_snapshot& out)
    {   namespace fs = std::filesystem;
        if (nodes_.empty())
            scan_topology();
        if (nodes_.empty())
            return;

        std::error_code ec;
        for
        (   fs::directory_iterator it(root_ / "proc", ec), end
        ;   !ec && it != end
        ;   it.increment(ec)
        )
        {   const auto name = it->path().filename().string();
            uint32_t pid = 0;
            const auto [last, error] = std::from_chars
            (   name.data(), name.data() + name.size(), pid
            );
            if (error != std::errc{} || last != name.data() + name.size())
                continue;
            sample_process(it->path(), out.processes[pid]);
        }
    }

private:
    struct node
    {   std::string id;                   // gpu_id: names the files of a process
        std::string device;               // PCI address, as in DRM fdinfo
        uint64_t compute_units = 0;
    };

    template <typename Number>
    static std::optional<Number> read_number(const std::filesystem::path& path)
    {   std::ifstream file(path);
        Number value{};
        if (file >> value)
            return value;
        return std::nullopt;
    }

    void scan_topology()
    {   namespace fs = std::filesystem;
        std::error_code ec;
        for
        (   fs::directory_iterator it(root_ / "topology" / "nodes", ec), end
        ;   !ec && it != end
        ;   it.increment(ec)
        )
        {   const auto gpu_id = read_number<uint64_t>(it->path() / "gpu_id");
            if (!gpu_id || *gpu_id == 0)    // CPU nodes have no gpu_id
                continue;

            std::unordered_map<std::string, uint64_t> properties;
            std::ifstream file(it->path() / "properties");
            std::string key;
            uint64_t value = 0;
            while (file >> key >> value)
                properties[key] = value;

            // The same layout as the bus address that DRM reports
            const auto location = properties["location_id"];
            node state;
            state.id = std::to_string(*gpu_id);
            state.device = std::format
            (   "{:04x}:{:02x}:{:02x}.{}"
            ,   properties["domain"], (location >> 8) & 0xff
            ,   (location >> 3) & 0x1f, location & 0x7
            );
            if (properties["simd_per_cu"] > 0)
                state.compute_units = properties["simd_count"] / properties["simd_per_cu"];
            nodes_.push_back(std::move(state));
        }
    }

    void sample_process(const std::filesystem::path& dir, gpu_usage& usage) const
    {   // A GPU can be split into several nodes (partition modes)
        struct device_load
        {   uint64_t vram = 0;
            uint64_t occupied = 0;
            uint64_t total = 0;
        };
        std::unordered_map<std::string, device_load> devices;
        for (const auto& node : nodes_)
        {   const auto vram = read_number<uint64_t>(dir / ("vram_" + node.id));
            if (!vram) continue;            // This process does not use the node
            auto& load = devices[node.device];
            load.vram += *vram;
            const auto occupied = read_number<int64_t>
            (   dir / ("stats_" + node.id) / "cu_occupancy"
            );
            if (occupied && node.compute_units > 0)
            {   load.occupied += static_cast<uint64_t>(std::max<int64_t>(*occupied, 0));
                load.total += node.compute_units;
            }
        }

        usage.active = true;            // The process has a compute context
        for (const auto& [device, load] : devices)
        {   add_device_vram(usage, device, load.vram);
            if (load.total > 0)
                set_device_percent
                (   usage, device
                ,   100.0 * static_cast<double>(load.occupied)
                    / static_cast<double>(load.total)
                );
        }
    }

    std::filesystem::path root_;
    std::vector<node> nodes_;
};

class gpu_sampler
{
public:
    gpu_snapshot sample()
    {   gpu_snapshot snapshot;
        nvml_.sample(snapshot);
        kfd_.sample(snapshot);
        return snapshot;
    }

private:
    nvml_sampler nvml_;
    kfd_sampler kfd_;
};

// WSL2 reaches the GPU through /dev/dxg and the Windows driver, which does not
// tell the Linux side which processes use it.
inline
bool gpu_process_usage_supported()
{   static const bool supported = []
    {   std::error_code ec;
        return !std::filesystem::exists("/dev/dxg", ec);
    }();
    return supported;
}

inline
process_state map_linux_state(char s)
{   switch (s)
    {   case 'R': return process_state::running;
        case 'S': return process_state::sleeping;
        case 'D': return process_state::disk_sleep;
        case 'T':
        case 't': return process_state::stopped;
        case 'Z': return process_state::zombie;
        case 'I': return process_state::idle;
        default:  return process_state::unknown;
    }
}

inline
std::vector<std::string> parse_linux_cmdline
(   const std::filesystem::path& cmdline_path
)
{   std::vector<std::string> args;
    std::ifstream file(cmdline_path, std::ios::binary);
    if (!file) return args;

    std::string raw
    (   (std::istreambuf_iterator<char>(file))
    ,   std::istreambuf_iterator<char>()
    );
    if (raw.empty()) return args;

    size_t start = 0;
    while (start < raw.size())
    {   size_t end = raw.find('\0', start);
        if (end == std::string::npos)
        {   args.emplace_back(raw.substr(start));
            break;
        }
        args.emplace_back(raw.substr(start, end - start));
        start = end + 1;
    }
    return args;
}

inline
void parse_linux_io
(   const std::filesystem::path& io_path
,   uint64_t& read_bytes
,   uint64_t& write_bytes
)
{   std::ifstream file(io_path);
    if (!file) return;

    std::string key;
    uint64_t val = 0;
    while (file >> key >> val)
    {   if (key == "read_bytes:")
            read_bytes = val;
        else if (key == "write_bytes:")
            write_bytes = val;
    }
}

} // namespace detail

inline
std::vector<process_info> list_processes(const gpu_snapshot& gpu = {})
{   std::vector<process_info> result;
    namespace fs = std::filesystem;

    static const long clk_tck = sysconf(_SC_CLK_TCK);
    static const long page_size = sysconf(_SC_PAGESIZE);
    const auto computer = hwinfo::computer();
    std::unordered_map<uid_t, std::string> uid_cache;

    for (const auto& entry : fs::directory_iterator("/proc"))
    {   std::error_code ec;
        if (!entry.is_directory(ec)) continue;

        const std::string dir_name = entry.path().filename().string();
        if
        (   dir_name.empty()
        ||  !std::all_of(dir_name.begin(), dir_name.end(), [](unsigned char c)
            { return std::isdigit(c); })
        )
        {   continue;
        }

        uint32_t pid = 0;
        const auto [end, error]
        =   std::from_chars
            (   dir_name.data()
            ,   dir_name.data() + dir_name.size()
            ,   pid
            );
        if
        (   error != std::errc{}
        ||  end != dir_name.data() + dir_name.size()
        )
        {   continue;
        }

        const fs::path proc_dir = entry.path();

        struct stat st{};
        std::string username;
        if (stat(proc_dir.c_str(), &st) == 0)
        {   username = detail::uid_to_username(st.st_uid, uid_cache);
        }

        std::ifstream stat_file(proc_dir / "stat");
        std::string line;
        if (!std::getline(stat_file, line)) continue;

        const size_t open_paren = line.find('(');
        const size_t close_paren = line.rfind(')');
        if
        (open_paren == std::string::npos
        ||  close_paren == std::string::npos
        ||  close_paren <= open_paren
        )
        {   continue;
        }

        process_info info;
        info.pid = pid;
        info.name = line.substr(open_paren + 1, close_paren - open_paren - 1);
        info.username = std::move(username);

        std::error_code link_ec;
        fs::path exe = fs::read_symlink(proc_dir / "exe", link_ec);
        if (!link_ec)
        {   info.exe_path = exe.string();
        }

        info.args = detail::parse_linux_cmdline(proc_dir / "cmdline");
        detail::parse_linux_io
        (   proc_dir / "io"
        ,   info.io_read_bytes
        ,   info.io_write_bytes
        );

        if (const auto it = gpu.processes.find(pid); it != gpu.processes.end())
            info.gpu = it->second;
        detail::collect_drm_usage(proc_dir, gpu.devices, info.gpu);

        if (close_paren + 2 < line.size())
        {   std::istringstream iss(line.substr(close_paren + 2));
            std::string state_str;
            uint64_t ppid = 0, pgrp = 0, session = 0, flags = 0;
            int64_t tty_nr = 0, tpgid = 0;
            uint64_t minflt = 0, cminflt = 0, majflt = 0, cmajflt = 0;
            uint64_t utime = 0, stime = 0;
            int64_t cutime = 0, cstime = 0, priority = 0, nice = 0, num_threads = 0, itrealvalue = 0;
            uint64_t starttime = 0, vsize = 0;
            int64_t rss = 0;

            if
            (   iss >> state_str >> ppid >> pgrp >> session >> tty_nr >> tpgid >> flags
                    >> minflt >> cminflt >> majflt >> cmajflt
                    >> utime >> stime >> cutime >> cstime
                    >> priority >> nice >> num_threads >> itrealvalue
                    >> starttime >> vsize >> rss
            )
            {   if (!state_str.empty())
                    info.state = detail::map_linux_state(state_str[0]);
                info.ppid = static_cast<uint32_t>(ppid);
                if (num_threads > 0)
                {   info.thread_count = static_cast<uint32_t>(num_threads);
                }
                info.start_time_raw = starttime;
                if (clk_tck > 0)
                {   info.cpu_time_sec =
                    (   static_cast<double>(utime)
                    +   static_cast<double>(stime)
                    )
                    /   static_cast<double>(clk_tck)
                    ;
                    if (computer && computer->boot_time)
                    {   int64_t offset_us =
                        static_cast<int64_t>
                        (   (   static_cast<double>(starttime)
                            /   static_cast<double>(clk_tck)
                            )
                        *   1e6
                        );
                        info.start_time
                        =   *computer->boot_time
                        +   std::chrono::microseconds(offset_us)
                        ;
                    }
                }
                if (rss > 0 && page_size > 0)
                {   info.memory_bytes
                =   static_cast<uint64_t>(rss)
                *   static_cast<uint64_t>(page_size)
                ;
                }
            }
        }

        result.push_back(std::move(info));
    }

    return result;
}

}   // namespace sysproc