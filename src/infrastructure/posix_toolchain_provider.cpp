#include "metis/infrastructure/posix_toolchain_provider.hpp"

#include <fmt/format.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

#include "metis/domain/ports/shell_executor.hpp"
#include "metis/util.hpp"

namespace metis::infrastructure {

namespace {
std::string trim_copy(const std::string& value) {
  const auto begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return {};
  }
  const auto end = value.find_last_not_of(" \t\r\n");
  return value.substr(begin, end - begin + 1);
}
}  // namespace

PosixToolchainProvider::PosixToolchainProvider(domain::ports::IShellExecutor* shell,
                                               std::string compiler, std::string version)
    : shell_(shell), compiler_(std::move(compiler)), version_(std::move(version)) {}

// Name of the binary that stands for the requested install. apt ships
// versioned packages as versioned binaries (g++-13), so a plain g++-11 must
// not satisfy a g++-13 request. Other managers ship only the plain name.
std::string PosixToolchainProvider::probe_binary() const {
  const std::string driver =
      compiler_ == "gcc" ? "g++" : (compiler_ == "clang" ? "clang++" : compiler_);
  if (version_.empty() || version_ == "latest") {
    return driver;
  }
  if (detect() == PkgMgr::Apt) {
    return fmt::format("{}-{}", driver, util::major_version(version_));
  }
  return driver;
}

bool PosixToolchainProvider::is_installed() const {
  // Apple ships /usr/bin/gcc and /usr/bin/clang++ shims that always exist, so
  // a PATH probe reports every compiler as installed on macOS.
  if (is_macos() && detect() == PkgMgr::Brew) {
    return !shell_->exec_captured("brew list --versions " + formula()).output_.empty();
  }
  return shell_->command_exists(probe_binary());
}

std::optional<std::string> PosixToolchainProvider::get_version() const {
  std::string binary;
  if (is_macos() && detect() == PkgMgr::Brew) {
    binary = bin_path_for(PkgMgr::Brew);
  } else {
    binary = probe_binary();
    if (!shell_->command_exists(binary)) {
      return std::nullopt;
    }
  }
  auto result = shell_->exec_captured(binary + " --version");
  if (result.exit_code_ != 0 || result.output_.empty()) {
    return std::nullopt;
  }
  size_t pos = result.output_.find('\n');
  return (pos != std::string::npos) ? result.output_.substr(0, pos) : result.output_;
}

std::string PosixToolchainProvider::description() const {
  return fmt::format("{} (POSIX)", compiler_);
}

bool PosixToolchainProvider::is_macos() const {
#ifdef __APPLE__
  return true;
#else
  return false;
#endif
}

bool PosixToolchainProvider::has(std::string_view cmd) const {
  return shell_->command_exists(std::string(cmd));
}

PosixToolchainProvider::PkgMgr PosixToolchainProvider::detect() const {
  if (is_macos()) {
    if (has("brew")) {
      return PkgMgr::Brew;
    }
    if (has("port")) {
      return PkgMgr::Port;
    }
    return PkgMgr::Unknown;
  }
  if (has("apt-get")) {
    return PkgMgr::Apt;
  }
  if (has("dnf")) {
    return PkgMgr::Dnf;
  }
  if (has("pacman")) {
    return PkgMgr::Pacman;
  }
  if (has("zypper")) {
    return PkgMgr::Zypper;
  }
  return PkgMgr::Unknown;
}

// use_sudo only shapes the prefix; brew never takes one, port takes it like
// the Linux managers so the root fallback can drop it.
std::string PosixToolchainProvider::install_cmd(PkgMgr pm, bool use_sudo) const {
  const std::string prefix = use_sudo ? "sudo " : "";
  switch (pm) {
    case PkgMgr::Apt:
      return fmt::format("{}apt-get update && {}apt-get install -y {}", prefix, prefix,
                         pkg_name(pm));
    case PkgMgr::Dnf:
      return fmt::format("{}dnf install -y {}", prefix, pkg_name(pm));
    case PkgMgr::Pacman:
      return fmt::format("{}pacman -S --noconfirm {}", prefix, pkg_name(pm));
    case PkgMgr::Zypper:
      return fmt::format("{}zypper install -y {}", prefix, pkg_name(pm));
    case PkgMgr::Brew:
      return fmt::format("brew install {}", pkg_name(pm));
    case PkgMgr::Port:
      return fmt::format("{}port install {}", prefix, pkg_name(pm));
    default:
      return {};
  }
}

std::string PosixToolchainProvider::pkg_name(PkgMgr pm) const {
  std::string base;
  if (compiler_ == "clang") {
    base = (pm == PkgMgr::Brew) ? "llvm" : "clang";
  } else if (compiler_ == "gcc") {
    if (pm == PkgMgr::Apt) {
      base = "g++";
    } else if (pm == PkgMgr::Dnf || pm == PkgMgr::Zypper) {
      // ponytail: no versioned dnf/zypper names mapped (gcc13 on both);
      // add a per-manager table when a user reports a real need.
      base = "gcc-c++";
    } else {
      base = "gcc";
    }
  } else {
    base = compiler_;
  }

  const int major = util::major_version(version_);
  const bool versioned = major > 0 && !version_.empty() && version_ != "latest";
  if (versioned) {
    switch (pm) {
      case PkgMgr::Apt:
        base = fmt::format("{}-{}", base, major);
        break;
      case PkgMgr::Port:
        base = fmt::format("{}{}", base, major);
        break;
      case PkgMgr::Brew:
        if (base != "llvm") {
          base = fmt::format("{}@{}", base, major);
        }
        break;
      default:
        // Dnf, Zypper and Pacman carry no version suffix here.
        break;
    }
  }
  return util::shell_escape(base);
}

std::string PosixToolchainProvider::formula() const {
  if (compiler_ == "clang") {
    return "llvm";
  }
  if (compiler_ == "gcc") {
    const int major = util::major_version(version_);
    return major > 0 ? fmt::format("gcc@{}", major) : "gcc";
  }
  return compiler_;
}

std::string PosixToolchainProvider::driver() const {
  if (compiler_ == "gcc") {
    const int major = util::major_version(version_);
    return major > 0 ? fmt::format("g++-{}", major) : "g++";
  }
  if (compiler_ == "clang") {
    return "clang++";
  }
  return compiler_;
}

std::string PosixToolchainProvider::bin_path_for(PkgMgr pm) const {
  switch (pm) {
    case PkgMgr::Brew: {
      const std::string keg = fmt::format("opt/{}/bin/{}", formula(), driver());
      const auto prefix = shell_->exec_captured("brew --prefix");
      const std::string root = trim_copy(prefix.output_);
      if (!root.empty()) {
        return root + "/" + keg;
      }
      // ponytail: brew root guessed from the two standard install locations;
      // probe `brew --prefix` directly if that ever matters.
      for (const std::string_view candidate : {"/opt/homebrew", "/usr/local"}) {
        const auto path = fmt::format("{}/{}", candidate, keg);
        if (std::filesystem::exists(path)) {
          return path;
        }
      }
      return fmt::format("/opt/homebrew/{}", keg);
    }
    case PkgMgr::Port:
      return "/opt/local/bin/" + driver();
    default:
      // Same binary probe_binary() checks, so install() reports the path that
      // is_installed() later finds: apt versions the driver, dnf/pacman do not.
      return "/usr/bin/" + probe_binary();
  }
}

domain::ports::ToolchainInstallResult PosixToolchainProvider::install() {
  domain::ports::ToolchainInstallResult result;

  auto pm = detect();
  auto cmd = install_cmd(pm, true);
  if (cmd.empty()) {
    result.error_message_ = "no supported package manager found. "
                            "Install apt, dnf, pacman, zypper, brew, or port.";
    return result;
  }

  // CI containers run as root with no sudo binary; they do not need one.
  bool use_sudo = (pm != PkgMgr::Brew);
  if (use_sudo && !shell_->command_exists("sudo")) {
    const auto uid = shell_->exec_captured("id -u");
    if (trim_copy(uid.output_) != "0") {
      result.error_message_ =
          fmt::format("sudo not found. Install sudo or run as root: {}", cmd);
      return result;
    }
    use_sudo = false;
    cmd = install_cmd(pm, false);
  }

  auto exec_result = shell_->exec_captured(cmd);
  if (exec_result.exit_code_ == 0) {
    result.success_ = true;
    result.installed_path_ = bin_path_for(pm);
    result.version_ = version_.empty() ? "latest" : version_;
    return result;
  }

  const auto& out = exec_result.output_;
  if (out.find("password is required") != std::string::npos ||
      out.find("a terminal is required") != std::string::npos ||
      out.find("no tty") != std::string::npos) {
    result.error_message_ =
        fmt::format("sudo requires a password, run manually: {}", cmd);
  } else {
    result.error_message_ = out.empty() ? fmt::format("install failed: {}", cmd) : out;
  }
  return result;
}

std::string PosixToolchainProvider::system_install_command() const {
  return install_cmd(detect(), true);
}

}  // namespace metis::infrastructure
