#include <gtest/gtest.h>

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "metis/application/test_checks_use_case.hpp"
#include "metis/domain/config.hpp"
#include "metis/domain/ports/file_system.hpp"
#include "metis/domain/ports/shell_executor.hpp"

namespace {

using namespace metis;

struct MockShell : domain::ports::IShellExecutor {
  std::vector<std::string> commands;
  std::vector<int> exits;
  std::set<std::string> available{"ninja", "ccache"};
  size_t call = 0;

  std::string exec(const std::string&) override { return {}; }
  domain::ports::CapturedResult exec_captured(const std::string& cmd) override {
    commands.push_back(cmd);
    const int code = call < exits.size() ? exits.at(call) : 0;
    ++call;
    return {code, ""};
  }
  bool command_exists(const std::string& cmd) override { return available.contains(cmd); }
};

struct MockFs : domain::ports::IFileSystem {
  std::set<std::filesystem::path> paths{"/mock/CMakeLists.txt"};
  bool exists(const std::filesystem::path& path) override { return paths.contains(path); }
  bool create_directories(const std::filesystem::path&) override { return true; }
  bool write_file(const std::filesystem::path&, const std::string&) override { return true; }
  std::string read_file(const std::filesystem::path&) override { return {}; }
  bool set_permissions(const std::filesystem::path&, std::filesystem::perms,
                       std::filesystem::perm_options) override {
    return true;
  }
  std::filesystem::path current_path() override { return "/mock"; }
  std::filesystem::path absolute(const std::filesystem::path& path) override {
    return std::filesystem::absolute(path);
  }
};

TEST(TestChecksUseCaseTest, MissingCmakeListsReturnsError) {
  MockFs fs;
  fs.paths.clear();
  domain::config::ProjectConfig cfg;

  application::TestChecksUseCase use_case(std::make_unique<MockShell>(),
                                          std::make_unique<MockFs>(fs));
  auto result = use_case.execute(cfg, "/mock", false, false);

  EXPECT_FALSE(result.success);
  EXPECT_NE(result.output.find("No CMakeLists.txt found"), std::string::npos);
}

TEST(TestChecksUseCaseTest, ConfiguresBuildsWithNinjaAndCacheThenRunsCtest) {
  domain::config::ProjectConfig cfg;
  cfg.test.build_dir = "build";
  auto shell = std::make_unique<MockShell>();
  auto* shell_ptr = shell.get();

  application::TestChecksUseCase use_case(std::move(shell), std::make_unique<MockFs>());
  auto result = use_case.execute(cfg, "/mock", false, false);

  EXPECT_TRUE(result.success);
  ASSERT_EQ(shell_ptr->commands.size(), 3u);
  EXPECT_NE(shell_ptr->commands.at(0).find("cmake -G Ninja -B '/mock/build' -S '/mock'"),
            std::string::npos);
  EXPECT_NE(shell_ptr->commands.at(0).find("-DCMAKE_CXX_COMPILER_LAUNCHER=ccache"),
            std::string::npos);
  EXPECT_EQ(shell_ptr->commands.at(1), "cmake --build '/mock/build'");
  EXPECT_EQ(shell_ptr->commands.at(2), "ctest --test-dir /mock/build --output-on-failure");
}

TEST(TestChecksUseCaseTest, FallsBackWithoutBuildTools) {
  domain::config::ProjectConfig cfg;
  auto shell = std::make_unique<MockShell>();
  shell->available.clear();
  auto* shell_ptr = shell.get();

  application::TestChecksUseCase use_case(std::move(shell), std::make_unique<MockFs>());
  auto result = use_case.execute(cfg, "/mock", false, false);

  EXPECT_TRUE(result.success);
  ASSERT_EQ(shell_ptr->commands.size(), 3u);
  EXPECT_EQ(shell_ptr->commands.at(0).find("-G "), std::string::npos);
  EXPECT_EQ(shell_ptr->commands.at(0).find("COMPILER_LAUNCHER"), std::string::npos);
}

TEST(TestChecksUseCaseTest, ConfigureFailureStopsBeforeCtest) {
  domain::config::ProjectConfig cfg;
  auto shell = std::make_unique<MockShell>();
  shell->exits = {1, 0, 0};
  auto* shell_ptr = shell.get();

  application::TestChecksUseCase use_case(std::move(shell), std::make_unique<MockFs>());
  auto result = use_case.execute(cfg, "/mock", false, false);

  EXPECT_FALSE(result.success);
  ASSERT_EQ(shell_ptr->commands.size(), 1u);
  EXPECT_NE(result.output.find("CMake configuration failed"), std::string::npos);
}

}  // namespace
