#include "metis/infrastructure/windows_clang_provider.hpp"

#include <string>

#include "metis/domain/ports/shell_executor.hpp"
#include "metis/domain/ports/toolchain_provider.hpp"

namespace metis::infrastructure {
WindowsClangProvider::WindowsClangProvider(domain::ports::IShellExecutor* shell, std::string)
    : shell_(shell) {}

bool WindowsClangProvider::is_installed() const {
  return shell_->command_exists("clang") || shell_->command_exists("clang.exe");
}

std::optional<std::string> WindowsClangProvider::get_version() const {
  if (!is_installed()) {
    return std::nullopt;
  }
  auto result = shell_->exec_captured("clang --version");
  if (result.exit_code_ != 0 || result.output_.empty()) {
    return std::nullopt;
  }
  size_t pos = result.output_.find('\n');
  return (pos != std::string::npos) ? result.output_.substr(0, pos) : result.output_;
}

domain::ports::ToolchainInstallResult WindowsClangProvider::install() {
  // Windows has no system package manager; download and extraction are gone.
  domain::ports::ToolchainInstallResult result;
  result.error_message_ = "system package install is not supported on Windows.";
  return result;
}

std::string WindowsClangProvider::description() const { return "LLVM/Clang (GitHub Releases)"; }
}  // namespace metis::infrastructure
