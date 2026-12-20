#ifndef METIS_GENERATORS_CMAKE_GENERATOR_HPP
#define METIS_GENERATORS_CMAKE_GENERATOR_HPP

#include <string>
#include <string_view>
#include <vector>

namespace metis::generators {

[[nodiscard]] std::string generate_cmake_lists(std::string_view project_name,
                                               std::string_view standard,
                                               std::string_view target_type, bool enable_testing,
                                               bool enable_sanitizers, bool enable_warnings,
                                               bool enable_clang_tidy, bool use_conan,
                                               const std::vector<std::string>& dependencies,
                                               std::string_view language = "cpp");

}  // namespace metis::generators

#endif
