#pragma once

namespace n8v::detail {

void installCrashHandlers();

void logCrash(const char *what);

const char *crashLogPath();

} // namespace n8v::detail
