#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "metis/application/system_package_install_use_case.hpp"
#include "metis/domain/ports/shell_executor.hpp"
#include "metis/domain/ports/toolchain_provider.hpp"
#include "metis/infrastructure/posix_toolchain_provider.hpp"

namespace {

using namespace metis;

struct MockShellExecutor : domain::ports::IShellExecutor {
  std::vector<std::string> exec_calls_;
  std::vector<std::string> exec_captured_calls_;
  std::vector<std::string> command_exists_calls_;
  std::vector<bool> command_exists_results_;
  int exec_captured_exit_code_ = 0;
  std::string exec_captured_output_;
  // When set, answers each exec_captured call individually instead of the
  // single fixed exit code and output above.
  std::function<domain::ports::CapturedResult(const std::string&)> exec_captured_handler_;

  [[nodiscard]] std::string exec(const std::string& cmd) override {
    exec_calls_.push_back(cmd);
    return {};
  }

  [[nodiscard]] domain::ports::CapturedResult exec_captured(const std::string& cmd) override {
    exec_captured_calls_.push_back(cmd);
    if (exec_captured_handler_) {
      return exec_captured_handler_(cmd);
    }
    return {.exit_code_ = exec_captured_exit_code_, .output_ = exec_captured_output_};
  }

  [[nodiscard]] bool command_exists(const std::string& cmd) override {
    command_exists_calls_.push_back(cmd);
    if (!command_exists_results_.empty()) {
      bool result = command_exists_results_.front();
      command_exists_results_.erase(command_exists_results_.begin());
      return result;
    }
    return false;
  }
};

TEST(PosixToolchainProviderTest, InstallSkipsSudoWhenRoot) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};   // apt present, sudo lookup absent
  shell->exec_captured_output_ = "0\n";      // id -u, then the install command
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  auto result = provider.install();

  EXPECT_TRUE(result.success_);
  for (const auto& call : shell->exec_captured_calls_) {
    EXPECT_EQ(call.find("sudo"), std::string::npos);
  }
}

TEST(PosixToolchainProviderTest, InstallKeepsSudoErrorWhenNeitherSudoNorRoot) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true, false};  // apt present, sudo absent
  shell->exec_captured_output_ = "1000\n";         // id -u
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  auto result = provider.install();

  EXPECT_FALSE(result.success_);
  EXPECT_NE(result.error_message_.find("sudo not found"), std::string::npos);
}

TEST(PosixToolchainProviderTest, SystemInstallCommandBuildsAptCommand) {
  auto shell = std::make_unique<MockShellExecutor>();
  // detect() -> has("apt-get") -> true
  shell->command_exists_results_ = {true};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  auto cmd = provider.system_install_command();

  EXPECT_FALSE(cmd.empty());
  EXPECT_NE(cmd.find("apt-get"), std::string::npos);
  EXPECT_NE(cmd.find("g++-13"), std::string::npos);
}

TEST(PosixToolchainProviderTest, SystemInstallCommandEscapesPackageName) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "weird;name", "");

  auto cmd = provider.system_install_command();

  EXPECT_NE(cmd.find("'weird;name'"), std::string::npos);
}

TEST(PosixToolchainProviderTest, SystemInstallCommandReturnsEmptyWhenNoPkgMgr) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {false, false, false, false, false, false};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "");

  auto cmd = provider.system_install_command();

  EXPECT_TRUE(cmd.empty());
}

TEST(PosixToolchainProviderTest, InstallRunsCommandAndReturnsSuccess) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true, true};  // apt found, sudo found
  shell->exec_captured_exit_code_ = 0;
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  auto result = provider.install();

  EXPECT_TRUE(result.success_);
  EXPECT_EQ(shell->exec_captured_calls_.size(), 1u);
}

TEST(PosixToolchainProviderTest, InstallReturnsErrorWhenSudoMissing) {
  auto shell = std::make_unique<MockShellExecutor>();
  // detect -> apt, then install() checks sudo -> false
  shell->command_exists_results_ = {true, false};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "");

  auto result = provider.install();

  EXPECT_FALSE(result.success_);
  EXPECT_NE(result.error_message_.find("sudo not found"), std::string::npos);
}

TEST(PosixToolchainProviderTest, InstallReturnsPasswordErrorWhenSudoNeedsPassword) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true, true};  // apt found, sudo found
  shell->exec_captured_exit_code_ = 1;
  shell->exec_captured_output_ = "sudo: a password is required";
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "");

  auto result = provider.install();

  EXPECT_FALSE(result.success_);
  EXPECT_NE(result.error_message_.find("password"), std::string::npos);
}

TEST(PosixToolchainProviderTest, InstallReturnsErrorWhenNoPkgMgr) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {false, false, false, false, false, false};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "");

  auto result = provider.install();

  EXPECT_FALSE(result.success_);
  EXPECT_NE(result.error_message_.find("no supported package manager"), std::string::npos);
}

TEST(PosixToolchainProviderTest, VersionedAptInstallIgnoresPlainCompiler) {
  auto shell = std::make_unique<MockShellExecutor>();
  // detect() -> has("apt-get") -> true, then gcc-13 probe -> false
  shell->command_exists_results_ = {true, false};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  EXPECT_FALSE(provider.is_installed());
}

TEST(PosixToolchainProviderTest, VersionedAptInstallSeesVersionedBinary) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true, true};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  EXPECT_TRUE(provider.is_installed());
}

TEST(PosixToolchainProviderTest, UnversionedInstallChecksPlainCompilerOnly) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "");

  EXPECT_TRUE(provider.is_installed());
}

TEST(PosixToolchainProviderTest, GetVersionProbesVersionedBinaryWhenPinned) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true, true};
  shell->exec_captured_output_ = "gcc (GCC) 13.2.1\n";
  // Full version on purpose: the probe must normalise 13.2.1 down to g++-13.
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13.2.1");

  auto version = provider.get_version();

  ASSERT_TRUE(version.has_value());
  ASSERT_EQ(shell->exec_captured_calls_.size(), 1u);
  EXPECT_EQ(shell->exec_captured_calls_.front(), "g++-13 --version");
  EXPECT_NE(version->find("13.2.1"), std::string::npos);
}

TEST(PosixToolchainProviderTest, SystemInstallCommandEscapesSingleQuote) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "weird'name", "");

  auto cmd = provider.system_install_command();

  EXPECT_NE(cmd.find("'weird'\\''name'"), std::string::npos);
}

TEST(PosixToolchainProviderTest, SystemInstallCommandFollowsDistroPackageManager) {
  auto shell = std::make_unique<MockShellExecutor>();
  // no apt-get, no dnf, pacman present
  shell->command_exists_results_ = {false, false, true};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "");

  auto cmd = provider.system_install_command();

  EXPECT_NE(cmd.find("pacman -S --noconfirm"), std::string::npos);
  EXPECT_NE(cmd.find("gcc"), std::string::npos);
}

TEST(PosixToolchainProviderTest, AptInstallRequestsCppPackage) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  auto cmd = provider.system_install_command();

  EXPECT_NE(cmd.find("g++-13"), std::string::npos);
  EXPECT_EQ(cmd.find("gcc-13"), std::string::npos);
}

TEST(PosixToolchainProviderTest, AptInstallNormalizesVersionToMajor) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13.2.1");

  EXPECT_NE(provider.system_install_command().find("g++-13"), std::string::npos);
}

TEST(PosixToolchainProviderTest, DnfInstallRequestsCppMetaPackage) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {false, true};  // no apt-get, dnf present
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  EXPECT_NE(provider.system_install_command().find("gcc-c++"), std::string::npos);
}

TEST(PosixToolchainProviderTest, PacmanInstallKeepsPlainPackage) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {false, false, true};  // apt, dnf absent, pacman
  auto provider = infrastructure::PosixToolchainProvider(shell.get(), "gcc", "13");

  auto cmd = provider.system_install_command();
  EXPECT_NE(cmd.find("pacman"), std::string::npos);
  EXPECT_EQ(cmd.find("gcc@13"), std::string::npos);
}

}  // namespace

namespace {

using namespace metis;

struct MockProvider : domain::ports::IToolchainProvider {
  bool installed_ = false;
  std::string install_cmd_ = "sudo apt-get install -y gcc";
  bool install_succeeds_ = true;
  std::string install_error_;
  int install_call_count_ = 0;

  [[nodiscard]] bool is_installed() const override { return installed_; }
  [[nodiscard]] std::optional<std::string> get_version() const override {
    return installed_ ? std::optional<std::string>("13.2.0") : std::nullopt;
  }
  [[nodiscard]] domain::ports::ToolchainInstallResult install() override {
    ++install_call_count_;
    if (install_succeeds_) {
      installed_ = true;
      return {.success_ = true, .version_ = "13.2.0"};
    }
    return {.success_ = false, .error_message_ = install_error_};
  }
  [[nodiscard]] std::string description() const override { return "mock"; }
  [[nodiscard]] std::string system_install_command() const override { return install_cmd_; }
};

TEST(SystemPackageInstallUseCaseTest, AlreadyInstalledReturnsNoOp) {
  auto provider = std::make_unique<MockProvider>();
  provider->installed_ = true;
  application::SystemPackageInstallUseCase use_case(std::move(provider));

  application::SystemInstallOptions opts;
  opts.compiler_ = "gcc";
  auto result = use_case.execute(opts);

  EXPECT_TRUE(result.success_);
  EXPECT_TRUE(result.was_already_installed_);
  EXPECT_NE(result.message_.find("already installed"), std::string::npos);
}

TEST(SystemPackageInstallUseCaseTest, DryRunPrintsCommandWithoutExecuting) {
  auto provider = std::make_unique<MockProvider>();
  auto* provider_ptr = provider.get();
  application::SystemPackageInstallUseCase use_case(std::move(provider));

  application::SystemInstallOptions opts;
  opts.compiler_ = "gcc";
  opts.dry_run_ = true;
  auto result = use_case.execute(opts);

  EXPECT_TRUE(result.success_);
  EXPECT_NE(result.message_.find("[DRY-RUN]"), std::string::npos);
  EXPECT_NE(result.message_.find("apt-get"), std::string::npos);
  EXPECT_EQ(provider_ptr->install_call_count_, 0);
}

TEST(SystemPackageInstallUseCaseTest, InstallSucceedsAndReports) {
  auto provider = std::make_unique<MockProvider>();
  application::SystemPackageInstallUseCase use_case(std::move(provider));

  application::SystemInstallOptions opts;
  opts.compiler_ = "gcc";
  auto result = use_case.execute(opts);

  EXPECT_TRUE(result.success_);
  EXPECT_FALSE(result.was_already_installed_);
}

TEST(SystemPackageInstallUseCaseTest, InstallFailureReturnsError) {
  auto provider = std::make_unique<MockProvider>();
  provider->install_succeeds_ = false;
  provider->install_error_ = "sudo not found";
  application::SystemPackageInstallUseCase use_case(std::move(provider));

  application::SystemInstallOptions opts;
  opts.compiler_ = "gcc";
  auto result = use_case.execute(opts);

  EXPECT_FALSE(result.success_);
  EXPECT_NE(result.message_.find("sudo not found"), std::string::npos);
}

TEST(SystemPackageInstallUseCaseTest, EmptyCommandReturnsNotSupported) {
  auto provider = std::make_unique<MockProvider>();
  provider->install_cmd_ = "";
  application::SystemPackageInstallUseCase use_case(std::move(provider));

  application::SystemInstallOptions opts;
  opts.compiler_ = "gcc";
  auto result = use_case.execute(opts);

  EXPECT_FALSE(result.success_);
  EXPECT_NE(result.message_.find("not supported"), std::string::npos);
}

TEST(SystemPackageInstallUseCaseTest, InstalledWithDryRunReportsNoOpAndSkipsInstall) {
  auto provider = std::make_unique<MockProvider>();
  provider->installed_ = true;
  auto* provider_ptr = provider.get();
  application::SystemPackageInstallUseCase use_case(std::move(provider));

  application::SystemInstallOptions opts;
  opts.compiler_ = "gcc";
  opts.dry_run_ = true;
  auto result = use_case.execute(opts);

  EXPECT_TRUE(result.success_);
  EXPECT_TRUE(result.was_already_installed_);
  EXPECT_NE(result.message_.find("already installed"), std::string::npos);
  EXPECT_EQ(result.message_.find("[DRY-RUN]"), std::string::npos);
  EXPECT_EQ(provider_ptr->install_call_count_, 0);
}

TEST(SystemPackageInstallUseCaseTest, NoOpNotesRequestedVersionMismatch) {
  auto provider = std::make_unique<MockProvider>();
  provider->installed_ = true;
  application::SystemPackageInstallUseCase use_case(std::move(provider));

  application::SystemInstallOptions opts;
  opts.compiler_ = "gcc";
  opts.version_ = "14";
  auto result = use_case.execute(opts);

  EXPECT_TRUE(result.success_);
  EXPECT_TRUE(result.was_already_installed_);
  EXPECT_NE(result.message_.find("gcc@14"), std::string::npos);
}

TEST(SystemPackageInstallUseCaseTest, NoOpSaysNothingWhenVersionsMatch) {
  auto provider = std::make_unique<MockProvider>();
  provider->installed_ = true;
  application::SystemPackageInstallUseCase use_case(std::move(provider));

  application::SystemInstallOptions opts;
  opts.compiler_ = "gcc";
  opts.version_ = "13";
  auto result = use_case.execute(opts);

  EXPECT_TRUE(result.success_);
  EXPECT_TRUE(result.was_already_installed_);
  EXPECT_NE(result.message_.find("already installed"), std::string::npos);
  EXPECT_EQ(result.message_.find("requested"), std::string::npos);
}

// Pretends to run on macOS so the brew branches can be exercised on Linux.
struct MacPosixProvider : infrastructure::PosixToolchainProvider {
  using infrastructure::PosixToolchainProvider::PosixToolchainProvider;
  [[nodiscard]] bool is_macos() const override { return true; }
};

TEST(PosixToolchainProviderTest, BrewInstallSeesInstalledFormula) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};        // brew present
  shell->exec_captured_output_ = "gcc 14.2.0\n";  // brew list --versions gcc@14
  MacPosixProvider provider(shell.get(), "gcc", "14");

  EXPECT_TRUE(provider.is_installed());
}

TEST(PosixToolchainProviderTest, BrewInstallMissesAbsentFormula) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};
  shell->exec_captured_output_ = "";  // formula not installed
  MacPosixProvider provider(shell.get(), "gcc", "14");

  EXPECT_FALSE(provider.is_installed());
}

TEST(PosixToolchainProviderTest, BrewInstallReportsKegPath) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};      // brew present
  shell->exec_captured_exit_code_ = 0;
  shell->exec_captured_output_ = "/custom/brew";  // brew --prefix
  MacPosixProvider provider(shell.get(), "gcc", "14");

  auto result = provider.install();

  EXPECT_TRUE(result.success_);
  EXPECT_EQ(result.installed_path_, "/custom/brew/opt/gcc@14/bin/g++-14");
}

TEST(PosixToolchainProviderTest, BrewGetVersionRunsKegBinary) {
  auto shell = std::make_unique<MockShellExecutor>();
  shell->command_exists_results_ = {true};  // brew present
  shell->exec_captured_handler_ = [](const std::string& cmd) {
    if (cmd.find("--prefix") != std::string::npos) {
      return domain::ports::CapturedResult{.exit_code_ = 0, .output_ = "/custom/brew\n"};
    }
    return domain::ports::CapturedResult{
        .exit_code_ = 0, .output_ = "g++-14 (Homebrew GCC 14.2.0) 14.2.0\n"};
  };
  MacPosixProvider provider(shell.get(), "gcc", "14");

  auto version = provider.get_version();

  ASSERT_TRUE(version.has_value());
  EXPECT_NE(version->find("14.2.0"), std::string::npos);
  EXPECT_NE(shell->exec_captured_calls_.back().find(
                "/custom/brew/opt/gcc@14/bin/g++-14 --version"),
            std::string::npos);
}

}  // namespace
