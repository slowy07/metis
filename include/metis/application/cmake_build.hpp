#ifndef METIS_APPLICATION_CMAKE_BUILD_HPP
#define METIS_APPLICATION_CMAKE_BUILD_HPP

#include <filesystem>
#include <string>

#include "metis/domain/ports/shell_executor.hpp"

namespace metis::application {

struct CmakeBuildTools {
  std::string generator;
  std::string compiler_launcher;
};

[[nodiscard]] CmakeBuildTools detect_cmake_build_tools(domain::ports::IShellExecutor& shell);

[[nodiscard]] std::string cmake_configure_command(bool preserve_existing_generator,
                                                  const std::filesystem::path& repo_root,
                                                  const std::filesystem::path& build_dir,
                                                  const CmakeBuildTools& tools);

[[nodiscard]] std::string cmake_build_command(const std::filesystem::path& build_dir, bool clean,
                                              int jobs);

}  // namespace metis::application

#endif  // !METIS_APPLICATION_CMAKE_BUILD_HPP
