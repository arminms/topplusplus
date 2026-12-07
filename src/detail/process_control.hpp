// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Armin Sobhani
//
#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <system_error>

#if defined(_WIN32)
#   ifndef WIN32_LEAN_AND_MEAN
#       define WIN32_LEAN_AND_MEAN
#   endif
#   ifndef NOMINMAX
#       define NOMINMAX
#   endif
#   include <windows.h>
#elif defined(__APPLE__)
#   include <cerrno>
#   include <csignal>
#   include <libproc.h>
#   include <sys/proc_info.h>
#else
#   include <cerrno>
#   include <csignal>
#   include <fstream>
#   include <sstream>
#   include <sys/syscall.h>
#   include <unistd.h>
#endif

namespace detail {

enum class process_action { terminate, kill };

// An empty result means success; all failures have a message for the user.
inline std::string send_process_action(uint32_t pid, uint64_t start, process_action action)
{   if (pid == 0 || start == 0)
        return "Process identity is unavailable.";
#if defined(_WIN32)
    if (action == process_action::terminate)
        return "Graceful termination is not generally available on Windows.";
    HANDLE process = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return std::system_category().message(static_cast<int>(GetLastError()));
    FILETIME created{}, exited{}, kernel{}, user{};
    std::string error;
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user))
        error = std::system_category().message(static_cast<int>(GetLastError()));
    else if ((static_cast<uint64_t>(created.dwHighDateTime) << 32 | created.dwLowDateTime) != start)
        error = "Process has exited or its PID has been reused.";
    else if (!TerminateProcess(process, 1))
        error = std::system_category().message(static_cast<int>(GetLastError()));
    CloseHandle(process);
    return error;
#elif defined(__APPLE__)
    if (pid > static_cast<uint32_t>(std::numeric_limits<pid_t>::max()))
        return "Invalid process ID.";
    proc_bsdinfo info{};
    if (proc_pidinfo(static_cast<int>(pid), PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info))
        return "Unable to verify process identity.";
    if (static_cast<uint64_t>(info.pbi_start_tvsec) * 1'000'000ULL + info.pbi_start_tvusec != start)
        return "Process has exited or its PID has been reused.";
    if (::kill(static_cast<pid_t>(pid), action == process_action::terminate ? SIGTERM : SIGKILL) != 0)
        return std::generic_category().message(errno);
    return {};
#elif defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    if (pid > static_cast<uint32_t>(std::numeric_limits<pid_t>::max()))
        return "Invalid process ID.";
    const int fd = static_cast<int>(::syscall(SYS_pidfd_open, static_cast<pid_t>(pid), 0));
    if (fd < 0)
        return std::generic_category().message(errno);
    std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
    std::string line;
    std::getline(stat, line);
    const auto end = line.rfind(')');
    uint64_t actual_start = 0;
    if (end != std::string::npos)
    {   std::istringstream fields(line.substr(end + 1));
        std::string field;
        for (int i = 3; i <= 22 && fields >> field; ++i)
            if (i == 22)
            {   std::istringstream value(field);
                value >> actual_start;
            }
    }
    std::string error;
    if (actual_start != start)
        error = "Process has exited or its PID has been reused.";
    else if (::syscall(SYS_pidfd_send_signal, fd,
                       action == process_action::terminate ? SIGTERM : SIGKILL, nullptr, 0) != 0)
        error = std::generic_category().message(errno);
    ::close(fd);
    return error;
#else
    (void)action;
    return "Process signals are unavailable on this system.";
#endif
}

} // namespace detail
