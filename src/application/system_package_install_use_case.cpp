#include "metis/application/system_package_install_use_case.hpp"

#include <utility>

#include <fmt/format.h>

#include "metis/util.hpp"

namespace metis::application {

SystemPackageInstallUseCase::SystemPackageInstallUseCase(
    std::unique_ptr<domain::ports::IToolchainProvider> provider)
    : provider_(std::move(provider)) {}

SystemInstallResult SystemPackageInstallUseCase::execute(const SystemInstallOptions& opts) {
  SystemInstallResult result;

  if (provider_->is_installed()) {
    auto ver = provider_->get_version();
    result.success_ = true;
    result.was_already_installed_ = true;
    result.message_ = fmt::format("{} is already installed (version: {}), nothing to do",
                                  provider_->description(), ver.value_or("unknown"));
    const int requested_major = util::major_version(opts.version_);
    const int installed_major = util::major_version(ver.value_or(""));
    if (requested_major > 0 && installed_major > 0 && requested_major != installed_major) {
      result.message_ += fmt::format(
          "; requested {}@{} but {} is installed, version-pinned installs are not supported",
          opts.compiler_, opts.version_, ver.value_or("unknown"));
    }
    return result;
  }

  auto cmd = provider_->system_install_command();
  if (cmd.empty()) {
    result.message_ =
        "system package install is not supported on this platform. "
        "No supported package manager found (apt, dnf, pacman, zypper, brew, port).";
    return result;
  }
  result.command_ = cmd;

  if (opts.dry_run_) {
    result.success_ = true;
    result.message_ = fmt::format("[DRY-RUN] Would run: {}", cmd);
    return result;
  }

  auto install_result = provider_->install();
  if (!install_result.success_) {
    result.message_ = install_result.error_message_;
    return result;
  }

  result.success_ = true;
  result.message_ =
      fmt::format("Successfully installed {} {}", opts.compiler_,
                  install_result.version_.empty() ? "latest" : install_result.version_);
  return result;
}

}  // namespace metis::application
