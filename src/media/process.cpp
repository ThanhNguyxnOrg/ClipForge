#include "process.hpp"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace clipforge::media::detail {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kDiagnosticLimit = 4096;

class ProcessOutput {
public:
    explicit ProcessOutput(const LineCallback& on_line) : on_line_(on_line) {}

    void add(std::string_view bytes) {
        tail_.append(bytes);
        if (tail_.size() > kDiagnosticLimit) {
            tail_.erase(0, tail_.size() - kDiagnosticLimit);
        }
        if (!on_line_ || exception_) return;
        for (const char c : bytes) {
            if (c == '\n') {
                finish_line();
            } else if (line_.size() < kDiagnosticLimit) {
                line_.push_back(c);
            }
        }
    }

    Status finish(const fs::path& executable, bool success, std::error_code ec = {}) {
        if (!line_.empty()) finish_line();
        if (exception_) std::rethrow_exception(exception_);
        if (ec) return make_error(ErrorCode::IoError, executable.string() + ": " + ec.message());
        if (!success) {
            return make_error(ErrorCode::IoError, executable.string() + " failed:\n" + tail_);
        }
        return {};
    }

private:
    void finish_line() {
        if (!line_.empty() && line_.back() == '\r') line_.pop_back();
        if (!exception_) {
            try {
                on_line_(line_);
            } catch (...) {
                exception_ = std::current_exception();
            }
        }
        line_.clear();
    }

    const LineCallback& on_line_;
    std::string tail_;
    std::string line_;
    std::exception_ptr exception_;
};

#ifdef _WIN32
struct Handle {
    HANDLE value = nullptr;
    ~Handle() { close(); }
    void close() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

struct HandleList {
    LPPROC_THREAD_ATTRIBUTE_LIST value = nullptr;
    ~HandleList() {
        if (value) DeleteProcThreadAttributeList(value);
    }
};
#endif

} // namespace

std::wstring quote_windows_argument(std::wstring_view arg) {
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (const auto ch : arg) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        result.append(ch == L'"' ? (slashes * 2 + 1) : slashes, L'\\');
        slashes = 0;
        result.push_back(ch);
    }
    result.append(slashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

fs::path find_program(const fs::path& name) {
#ifdef _WIN32
    const auto* env = _wgetenv(L"PATH");
    constexpr wchar_t separator = L';';
#else
    const auto* env = std::getenv("PATH");
    constexpr char separator = ':';
#endif
    if (!env) return {};
    const std::basic_string_view entries(env);
    std::size_t first = 0;
    while (first < entries.size()) {
        const auto last = entries.find(separator, first);
        auto entry = entries.substr(first, last == entries.npos ? last : last - first);
#ifdef _WIN32
        if (entry.size() >= 2 && entry.front() == L'"' && entry.back() == L'"') {
            entry.remove_prefix(1);
            entry.remove_suffix(1);
        }
#endif
        if (!entry.empty()) {
            std::error_code ec;
            const auto candidate = fs::absolute(fs::path(entry) / name, ec);
            if (!ec && fs::is_regular_file(candidate, ec)
#ifndef _WIN32
                && access(candidate.c_str(), X_OK) == 0
#endif
            ) return candidate;
        }
        if (last == entries.npos) break;
        first = last + 1;
    }
    return {};
}

Status run_process(const fs::path& executable, const Arguments& args, const LineCallback& on_line) {
    std::array<char, 4096> buffer{};
    ProcessOutput output(on_line);
#ifdef _WIN32
    const auto failed = [&] {
        return output.finish(executable, false, {static_cast<int>(GetLastError()), std::system_category()});
    };
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle read, write;
    if (!CreatePipe(&read.value, &write.value, &attributes, 0) ||
        !SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0)) return failed();
    Handle input{CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &attributes, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (input.value == INVALID_HANDLE_VALUE) return failed();

    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<std::byte> storage(bytes);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &bytes)) return failed();
    HandleList handle_list{list};
    HANDLE inherited[]{input.value, write.value};
    if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   inherited, sizeof(inherited), nullptr, nullptr)) return failed();

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.value;
    startup.StartupInfo.hStdOutput = write.value;
    startup.StartupInfo.hStdError = write.value;
    startup.lpAttributeList = list;
    PROCESS_INFORMATION info{};
    auto command_line = quote_windows_argument(executable.native());
    for (const auto& arg : args) {
        command_line += L' ';
        command_line += quote_windows_argument(arg);
    }
    if (!CreateProcessW(executable.c_str(), command_line.data(), nullptr, nullptr, TRUE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup.StartupInfo, &info)) return failed();
    Handle process{info.hProcess}, thread{info.hThread};
    write.close();
    DWORD count = 0;
    while (ReadFile(read.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) && count) {
        output.add({buffer.data(), count});
    }
    if (WaitForSingleObject(process.value, INFINITE) != WAIT_OBJECT_0) return failed();
    DWORD exit_code = 0;
    if (!GetExitCodeProcess(process.value, &exit_code)) return failed();
    return output.finish(executable, exit_code == 0);
#else
    const auto failed = [&](int err) {
        return output.finish(executable, false, {err, std::generic_category()});
    };
    auto argv_storage = args;
    argv_storage.insert(argv_storage.begin(), executable.native());
    std::vector<char*> argv;
    for (auto& arg : argv_storage) argv.push_back(arg.data());
    argv.push_back(nullptr);

    int fds[2];
#ifdef __linux__
    if (pipe2(fds, O_CLOEXEC) != 0) return failed(errno);
#else
    if (pipe(fds) != 0) return failed(errno);
#endif
    int error = 0;
    for (auto& fd : fds) {
        if (fd <= STDERR_FILENO) {
            const int replacement = fcntl(fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
            if (replacement == -1) {
                error = errno;
                break;
            }
            close(fd);
            fd = replacement;
        }
#ifndef __linux__
        if (fcntl(fd, F_SETFD, FD_CLOEXEC) == -1) {
            error = errno;
            break;
        }
#endif
    }
    posix_spawn_file_actions_t actions;
    if (!error) error = posix_spawn_file_actions_init(&actions);
    pid_t pid{};
    if (!error) {
        error = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        if (!error) error = posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
        if (!error) error = posix_spawn_file_actions_adddup2(&actions, fds[1], STDERR_FILENO);
        if (!error) error = posix_spawn(&pid, executable.c_str(), &actions, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
    }
    close(fds[1]);
    if (error) {
        close(fds[0]);
        return failed(error);
    }

    for (;;) {
        const auto count = read(fds[0], buffer.data(), buffer.size());
        if (count > 0) {
            output.add({buffer.data(), static_cast<std::size_t>(count)});
        } else if (count == 0) {
            break;
        } else if (errno != EINTR) {
            error = errno;
            break;
        }
    }
    close(fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR) return failed(errno);
    }
    if (error) return failed(error);
    return output.finish(executable, WIFEXITED(status) && WEXITSTATUS(status) == 0);
#endif
}

} // namespace clipforge::media::detail
