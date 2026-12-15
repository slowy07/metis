#ifndef METIS_APPLICATION_SYSTEM_PACKAGE_INSTALL_USE_CASE_HPP
#define METIS_APPLICATION_SYSTEM_PACKAGE_INSTALL_USE_CASE_HPP

#include <memory>
#include <string>

#include "metis/domain/ports/toolchain_provider.hpp"

namespace metis::application {

struct SystemInstallOptions {
  std::string compiler_;
  std::string version_;
  bool dry_run_ = false;
};

struct SystemInstallResult {
  bool success_ = false;
  bool was_already_installed_ = false;
  std::string command_;
  std::string message_;
};

class SystemPackageInstallUseCase {
 public:
  explicit SystemPackageInstallUseCase(
      std::unique_ptr<domain::ports::IToolchainProvider> provider);

  [[nodiscard]] SystemInstallResult execute(const SystemInstallOptions& opts);

 private:
  std::unique_ptr<domain::ports::IToolchainProvider> provider_;
};

}  // namespace metis::application

#endif  // !METIS_APPLICATION_SYSTEM_PACKAGE_INSTALL_USE_CASE_HPP
