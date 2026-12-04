#pragma once

#include "clipforge/core/result.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace clipforge::media::detail {

using Arguments = std::vector<std::filesystem::path::string_type>;
using LineCallback = std::function<void(std::string_view)>;

[[nodiscard]] std::wstring quote_windows_argument(std::wstring_view arg);
[[nodiscard]] std::filesystem::path find_program(const std::filesystem::path& name);
[[nodiscard]] Status run_process(const std::filesystem::path& executable, const Arguments& args,
                                 const LineCallback& on_line = {});

} // namespace clipforge::media::detail
