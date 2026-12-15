#ifndef METIS_INFRASTRUCTURE_POSIX_TOOLCHAIN_PROVIDER_HPP
#define METIS_INFRASTRUCTURE_POSIX_TOOLCHAIN_PROVIDER_HPP

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "metis/domain/ports/shell_executor.hpp"
#include "metis/domain/ports/toolchain_provider.hpp"

namespace metis::infrastructure {

class PosixToolchainProvider : public domain::ports::IToolchainProvider {
 public:
  PosixToolchainProvider(domain::ports::IShellExecutor* shell, std::string compiler,
                         std::string version = "");

  [[nodiscard]] bool is_installed() const override;
  [[nodiscard]] std::optional<std::string> get_version() const override;
  [[nodiscard]] domain::ports::ToolchainInstallResult install() override;
  [[nodiscard]] std::string description() const override;
  [[nodiscard]] std::string system_install_command() const override;

 protected:
  // Test subclasses override this to exercise the macOS branches on Linux.
  [[nodiscard]] virtual bool is_macos() const;

 private:
  domain::ports::IShellExecutor* shell_;
  std::string compiler_;
  std::string version_;

  [[nodiscard]] bool has(std::string_view cmd) const;

  // RPM-based (dnf, zypper), Arch (pacman), macOS (brew, port).
  // Enough for the >95% case; exotic distros go in the Unknown branch.
  enum class PkgMgr : std::uint8_t { Unknown, Apt, Dnf, Pacman, Zypper, Brew, Port };
  [[nodiscard]] PkgMgr detect() const;
  [[nodiscard]] std::string probe_binary() const;
  [[nodiscard]] std::string install_cmd(PkgMgr pm, bool use_sudo) const;
  [[nodiscard]] std::string pkg_name(PkgMgr pm) const;
  [[nodiscard]] std::string bin_path_for(PkgMgr pm) const;

  // Homebrew formula name (gcc@14, llvm) and the driver binary it ships
  // (g++-14, clang++).
  [[nodiscard]] std::string formula() const;
  [[nodiscard]] std::string driver() const;
};

}  // namespace metis::infrastructure

#endif
