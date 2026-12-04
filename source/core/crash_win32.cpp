#include "core/crash_log.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// clang-format off
#include <windows.h>
// clang-format on

#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <mutex>
#include <string>

namespace n8v::detail {
namespace {

std::mutex &lock() {
  static std::mutex m;
  return m;
}

std::string &logPath() {
  static std::string path = [] {
    char dir[MAX_PATH] = {};
    const DWORD length = GetTempPathA(MAX_PATH, dir);
    return std::string(dir, length) + "n8v-crash.log";
  }();
  return path;
}

void write(FILE *file, const char *format, ...) {
  va_list args;
  va_start(args, format);
  std::vfprintf(file, format, args);
  va_end(args);
}

void describeFrame(FILE *file, void *address) {
  HMODULE module = nullptr;
  char path[MAX_PATH] = "?";
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)address, &module) && module) {
    GetModuleFileNameA(module, path, sizeof path);
    const char *name = path;
    for (const char *p = path; *p; ++p)
      if (*p == '\\' || *p == '/') name = p + 1;
    write(file, "    %s+0x%llx\n", name, (unsigned long long)((uintptr_t)address - (uintptr_t)module));
  } else {
    write(file, "    ?+0x%llx\n", (unsigned long long)(uintptr_t)address);
  }
}

void report(const char *what, const EXCEPTION_POINTERS *info) {
  std::lock_guard<std::mutex> guard(lock());
  FILE *targets[2] = {stderr, std::fopen(logPath().c_str(), "ab")};
  for (FILE *file : targets) {
    if (!file) continue;
    const time_t now = time(nullptr);
    char stamp[32] = {};
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    write(file, "[n8v] %s: %s (process %lu, thread %lu)\n", stamp, what, GetCurrentProcessId(), GetCurrentThreadId());
    if (info && info->ExceptionRecord) {
      write(file, "  exception 0x%08lx at\n", (unsigned long)info->ExceptionRecord->ExceptionCode);
      describeFrame(file, info->ExceptionRecord->ExceptionAddress);
      if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2)
        write(file, "  %s address 0x%llx\n", info->ExceptionRecord->ExceptionInformation[0] ? "writing to" : "reading from", (unsigned long long)info->ExceptionRecord->ExceptionInformation[1]);
    }
    void *frames[48] = {};
    const USHORT count = CaptureStackBackTrace(0, 48, frames, nullptr);
    write(file, "  stack:\n");
    for (USHORT i = 0; i < count; ++i) describeFrame(file, frames[i]);
    std::fflush(file);
    if (file != stderr) std::fclose(file);
  }
}

LPTOP_LEVEL_EXCEPTION_FILTER previousFilter = nullptr;

LONG WINAPI onException(EXCEPTION_POINTERS *info) {
  report("unhandled exception", info);
  return previousFilter ? previousFilter(info) : EXCEPTION_CONTINUE_SEARCH;
}

std::terminate_handler previousTerminate = nullptr;

void onTerminate() {
  std::string what = "terminate called";
  if (const std::exception_ptr pending = std::current_exception()) {
    try {
      std::rethrow_exception(pending);
    } catch (const std::exception &e) {
      what += std::string(" after an uncaught exception: ") + e.what();
    } catch (...) {
      what += " after an uncaught exception of an unknown type";
    }
  } else {
    what += " with no exception pending";
  }
  report(what.c_str(), nullptr);
  if (previousTerminate) previousTerminate();
  std::abort();
}

void onAbort(int) {
  report("abort", nullptr);
  std::signal(SIGABRT, SIG_DFL);
  std::raise(SIGABRT);
}

} // namespace

void installCrashHandlers() {
  static bool done = false;
  if (done) return;
  done = true;
  previousFilter = SetUnhandledExceptionFilter(onException);
  previousTerminate = std::set_terminate(onTerminate);
  std::signal(SIGABRT, onAbort);
}

void logCrash(const char *what) { report(what, nullptr); }

const char *crashLogPath() { return logPath().c_str(); }

} // namespace n8v::detail
