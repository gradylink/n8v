#pragma once

#include "core/backend.hpp"

#include <memory>

namespace n8v::detail {

bool cocoaAvailable();

std::unique_ptr<Backend> makeCocoaTreeBackend();

} // namespace n8v::detail
