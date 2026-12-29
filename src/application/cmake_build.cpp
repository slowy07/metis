#include "metis/application/cmake_build.hpp"

#include "metis/util.hpp"

namespace metis::application {

CmakeBuildTools detect_cmake_build_tools(domain::ports::IShellExecutor& shell) {
  CmakeBuildTools tools;

  if (shell.command_exists("ninja")) {
    tools.generator = "Ninja";
  }

  if (shell.command_exists("ccache")) {
    tools.compiler_launcher = "ccache";
  } else if (shell.command_exists("sccache")) {
    tools.compiler_launcher = "sccache";
  }

  return tools;
}

std::string cmake_configure_command(bool preserve_existing_generator,
                                    const std::filesystem::path& repo_root,
                                    const std::filesystem::path& build_dir,
                                    const CmakeBuildTools& tools) {
  std::string cmd = "cmake";
  if (!tools.generator.empty() && !preserve_existing_generator) {
    cmd += " -G " + tools.generator;
  }

  cmd += " -B " + util::shell_escape(build_dir.string()) + " -S " +
         util::shell_escape(repo_root.string());

  if (!tools.compiler_launcher.empty()) {
    cmd += " -DCMAKE_C_COMPILER_LAUNCHER=" + tools.compiler_launcher;
    cmd += " -DCMAKE_CXX_COMPILER_LAUNCHER=" + tools.compiler_launcher;
  }

  return cmd;
}

std::string cmake_build_command(const std::filesystem::path& build_dir, bool clean, int jobs) {
  std::string cmd = "cmake --build " + util::shell_escape(build_dir.string());

  if (clean) {
    cmd += " --clean-first";
  }

  if (jobs > 0) {
    cmd += " --parallel " + std::to_string(jobs);
  }

  return cmd;
}

}  // namespace metis::application
