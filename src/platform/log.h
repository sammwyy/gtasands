#pragma once

namespace logging {

void message(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

}
