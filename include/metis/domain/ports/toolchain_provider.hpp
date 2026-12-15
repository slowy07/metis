#ifndef METIS_DOMAIN_PORTS_TOOLCHAIN_PROVIDER_HPP
#define METIS_DOMAIN_PORTS_TOOLCHAIN_PROVIDER_HPP

#include <optional>
#include <string>

namespace metis::domain::ports {

struct ToolchainInstallResult {
  bool success_ = false;
  std::string installed_path_;
  std::string version_;
  std::string error_message_;
};

struct IToolchainProvider {
  virtual ~IToolchainProvider() = default;

  [[nodiscard]] virtual bool is_installed() const = 0;
  [[nodiscard]] virtual std::optional<std::string> get_version() const = 0;
  [[nodiscard]] virtual ToolchainInstallResult install() = 0;
  [[nodiscard]] virtual std::string description() const = 0;

  // Returns the full shell command to install via the system package manager.
  // Returns empty string when system package install is not supported.
  [[nodiscard]] virtual std::string system_install_command() const { return {}; }
};
}  // namespace metis::domain::ports

#endif  // !METIS_DOMAIN_PORTS_TOOLCHAIN_PROVIDER_HPP
