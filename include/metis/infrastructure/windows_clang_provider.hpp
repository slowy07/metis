#ifndef METIS_INFRASTRUCTURE_WINDOWS_CLANG_PROVIDER_HPP
#define METIS_INFRASTRUCTURE_WINDOWS_CLANG_PROVIDER_HPP

#include <optional>
#include <string>

#include "metis/domain/ports/shell_executor.hpp"
#include "metis/domain/ports/toolchain_provider.hpp"

namespace metis::infrastructure {
class WindowsClangProvider : public domain::ports::IToolchainProvider {
 public:
  WindowsClangProvider(domain::ports::IShellExecutor* shell, std::string version = "");

  [[nodiscard]] bool is_installed() const override;
  [[nodiscard]] std::optional<std::string> get_version() const override;
  [[nodiscard]] domain::ports::ToolchainInstallResult install() override;
  [[nodiscard]] std::string description() const override;

 private:
  domain::ports::IShellExecutor* shell_;
};
}  // namespace metis::infrastructure

#endif  // !METIS_INFRASTRUCTURE_WINDOWS_CLANG_PROVIDER_HPP
