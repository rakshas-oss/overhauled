// SPDX-License-Identifier: MIT
#include "wasm_worker_supervisor.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <limits>
#include <thread>
#include <utility>

#if defined(_WIN32)
#define OVERHAULED_WORKER_UNSUPPORTED 1
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif
#endif

namespace nvlink::broker::wasm_handoff {
namespace {

WasmWorkerResult failure(WasmWorkerError error, const char* message) {
    WasmWorkerResult result;
    result.error = error;
    result.message = message;
    return result;
}

#if !defined(OVERHAULED_WORKER_UNSUPPORTED)

bool set_nonblocking(int fd) {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

void close_fd(int* fd) {
    if (*fd >= 0) {
        ::close(*fd);
        *fd = -1;
    }
}

void terminate_and_reap(pid_t pid) {
    if (pid <= 0) return;
    // Kill the process group so descendants cannot outlive the supervised job.
    if (::kill(-pid, SIGKILL) != 0) (void)::kill(pid, SIGKILL);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
}

class WorkerSlot {
public:
    explicit WorkerSlot(std::atomic<std::size_t>& active) : active_(active) {}
    ~WorkerSlot() { active_.fetch_sub(1, std::memory_order_release); }
private:
    std::atomic<std::size_t>& active_;
};

#endif

} // namespace

WasmWorkerSupervisor::WasmWorkerSupervisor(
    std::string executable, std::vector<std::string> arguments,
    WasmWorkerLimits limits)
    : executable_(std::move(executable)),
      arguments_(std::move(arguments)),
      limits_(limits) {
    if (executable_.empty() || limits_.maximum_concurrent_workers == 0 ||
        limits_.maximum_input_bytes == 0 || limits_.maximum_output_bytes == 0 ||
        limits_.address_space_bytes == 0 || limits_.cpu_time_seconds == 0 ||
        limits_.wall_time.count() <= 0) {
        throw std::invalid_argument("invalid WASM worker supervisor configuration");
    }
    if (executable_.find('\0') != std::string::npos) {
        throw std::invalid_argument("worker executable contains a NUL byte");
    }
    for (const auto& argument : arguments_) {
        if (argument.find('\0') != std::string::npos) {
            throw std::invalid_argument("worker argument contains a NUL byte");
        }
    }
}

std::size_t WasmWorkerSupervisor::active_workers() const noexcept {
    return active_.load(std::memory_order_acquire);
}

WasmWorkerResult WasmWorkerSupervisor::execute(
    const std::vector<std::uint8_t>& input) {
    if (input.size() > limits_.maximum_input_bytes) {
        return failure(WasmWorkerError::input_limit, "worker input exceeds configured limit");
    }

    std::size_t observed = active_.load(std::memory_order_relaxed);
    do {
        if (observed >= limits_.maximum_concurrent_workers) {
            return failure(WasmWorkerError::busy, "WASM worker capacity is exhausted");
        }
    } while (!active_.compare_exchange_weak(
        observed, observed + 1, std::memory_order_acq_rel, std::memory_order_relaxed));
#if defined(OVERHAULED_WORKER_UNSUPPORTED)
    active_.fetch_sub(1, std::memory_order_release);
    return failure(WasmWorkerError::unsupported_platform,
                   "supervised WASM workers are not implemented on this platform");
#else
    WorkerSlot slot(active_);

    int input_pair[2] = {-1, -1};
    int output_pipe[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, input_pair) != 0 ||
        ::pipe(output_pipe) != 0) {
        close_fd(&input_pair[0]); close_fd(&input_pair[1]);
        close_fd(&output_pipe[0]); close_fd(&output_pipe[1]);
        return failure(WasmWorkerError::spawn_failed, "failed to create worker IPC");
    }

#if !defined(MSG_NOSIGNAL)
    const int no_sigpipe = 1;
    (void)::setsockopt(input_pair[0], SOL_SOCKET, SO_NOSIGPIPE,
                       &no_sigpipe, sizeof(no_sigpipe));
#endif

    // Build argv before fork: the child of a multi-threaded process must
    // avoid allocator activity before exec.
    std::vector<char*> child_argv;
    child_argv.reserve(arguments_.size() + 2);
    child_argv.push_back(const_cast<char*>(executable_.c_str()));
    for (const auto& argument : arguments_)
        child_argv.push_back(const_cast<char*>(argument.c_str()));
    child_argv.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        close_fd(&input_pair[0]); close_fd(&input_pair[1]);
        close_fd(&output_pipe[0]); close_fd(&output_pipe[1]);
        return failure(WasmWorkerError::spawn_failed, "failed to fork WASM worker");
    }
    if (pid == 0) {
        (void)::setpgid(0, 0);
        (void)::dup2(input_pair[1], STDIN_FILENO);
        (void)::dup2(output_pipe[1], STDOUT_FILENO);
        const int null_fd = ::open("/dev/null", O_WRONLY);
        if (null_fd >= 0) {
            (void)::dup2(null_fd, STDERR_FILENO);
            if (null_fd > STDERR_FILENO) ::close(null_fd);
        }
        ::close(input_pair[0]); ::close(input_pair[1]);
        ::close(output_pipe[0]); ::close(output_pipe[1]);

        struct rlimit memory_limit {};
        memory_limit.rlim_cur = static_cast<rlim_t>(limits_.address_space_bytes);
        memory_limit.rlim_max = memory_limit.rlim_cur;
        if (::setrlimit(RLIMIT_AS, &memory_limit) != 0) _exit(126);
        struct rlimit cpu_limit {};
        cpu_limit.rlim_cur = static_cast<rlim_t>(limits_.cpu_time_seconds);
        cpu_limit.rlim_max = cpu_limit.rlim_cur + 1;
        if (::setrlimit(RLIMIT_CPU, &cpu_limit) != 0) _exit(126);
        struct rlimit file_limit {};
        file_limit.rlim_cur = 16;
        file_limit.rlim_max = 16;
        (void)::setrlimit(RLIMIT_NOFILE, &file_limit);
        struct rlimit core_limit {};
        core_limit.rlim_cur = 0;
        core_limit.rlim_max = 0;
        (void)::setrlimit(RLIMIT_CORE, &core_limit);
#if defined(__linux__)
        (void)::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
#endif

        ::execv(executable_.c_str(), child_argv.data());
        _exit(127);
    }

    (void)::setpgid(pid, pid);
    close_fd(&input_pair[1]);
    close_fd(&output_pipe[1]);
    if (!set_nonblocking(input_pair[0]) || !set_nonblocking(output_pipe[0])) {
        terminate_and_reap(pid);
        close_fd(&input_pair[0]); close_fd(&output_pipe[0]);
        return failure(WasmWorkerError::io_failed, "failed to configure non-blocking worker IPC");
    }

    WasmWorkerResult result;
    result.output.reserve(std::min(limits_.maximum_output_bytes, std::size_t{65536}));
    const auto deadline = std::chrono::steady_clock::now() + limits_.wall_time;
    std::size_t input_offset = 0;
    bool input_shutdown = false;
    bool output_eof = false;
    bool child_exited = false;
    int child_status = 0;
    bool must_kill = false;

    while (!(output_eof && child_exited)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            result = failure(WasmWorkerError::timeout, "WASM worker exceeded wall-clock deadline");
            must_kill = true;
            break;
        }

        if (!input_shutdown && input_offset == input.size()) {
            (void)::shutdown(input_pair[0], SHUT_WR);
            input_shutdown = true;
        }

        pollfd descriptors[2]{};
        nfds_t count = 0;
        int input_index = -1;
        int output_index = -1;
        if (!input_shutdown && input_pair[0] >= 0) {
            input_index = static_cast<int>(count);
            descriptors[count++] = pollfd{input_pair[0], POLLOUT, 0};
        }
        if (!output_eof && output_pipe[0] >= 0) {
            output_index = static_cast<int>(count);
            descriptors[count++] = pollfd{output_pipe[0], POLLIN | POLLHUP, 0};
        }

        const int poll_result = ::poll(descriptors, count, 20);
        if (poll_result < 0 && errno != EINTR) {
            result = failure(WasmWorkerError::io_failed, "worker IPC poll failed");
            must_kill = true;
            break;
        }

        if (input_index >= 0 &&
            (descriptors[input_index].revents & (POLLOUT | POLLERR | POLLHUP))) {
            const auto remaining = input.size() - input_offset;
            const ssize_t written = ::send(input_pair[0], input.data() + input_offset,
                                           remaining,
#if defined(MSG_NOSIGNAL)
                                           MSG_NOSIGNAL
#else
                                           0
#endif
                                           );
            if (written > 0) input_offset += static_cast<std::size_t>(written);
            else if (written < 0 && errno != EAGAIN && errno != EWOULDBLOCK &&
                     errno != EINTR) {
                (void)::shutdown(input_pair[0], SHUT_WR);
                input_shutdown = true;
            }
        }

        if (output_index >= 0 &&
            (descriptors[output_index].revents & (POLLIN | POLLHUP | POLLERR))) {
            std::uint8_t buffer[16384];
            for (;;) {
                const ssize_t received = ::read(output_pipe[0], buffer, sizeof(buffer));
                if (received > 0) {
                    const auto size = static_cast<std::size_t>(received);
                    if (size > limits_.maximum_output_bytes - result.output.size()) {
                        result = failure(WasmWorkerError::output_limit,
                                         "WASM worker output exceeds configured limit");
                        must_kill = true;
                        break;
                    }
                    result.output.insert(result.output.end(), buffer, buffer + size);
                } else if (received == 0) {
                    output_eof = true;
                    close_fd(&output_pipe[0]);
                    break;
                } else if (errno == EINTR) {
                    continue;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                } else {
                    result = failure(WasmWorkerError::io_failed, "worker output read failed");
                    must_kill = true;
                    break;
                }
            }
            if (must_kill) break;
        }

        if (!child_exited) {
            const pid_t waited = ::waitpid(pid, &child_status, WNOHANG);
            if (waited == pid) child_exited = true;
            else if (waited < 0 && errno != EINTR) {
                result = failure(WasmWorkerError::io_failed, "waitpid failed for WASM worker");
                must_kill = true;
                break;
            }
        }
    }

    close_fd(&input_pair[0]);
    close_fd(&output_pipe[0]);
    if (must_kill) {
        terminate_and_reap(pid);
        return result;
    }
    if (!child_exited) {
        while (::waitpid(pid, &child_status, 0) < 0 && errno == EINTR) {}
    }
    if (!WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0) {
        result.error = WasmWorkerError::worker_failed;
        result.message = "WASM worker exited unsuccessfully";
        result.exit_code = WIFEXITED(child_status) ? WEXITSTATUS(child_status) : -1;
        result.output.clear();
        return result;
    }
    result.exit_code = 0;
    return result;
#endif
}

} // namespace nvlink::broker::wasm_handoff
