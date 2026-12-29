#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "metis/application/build_use_case.hpp"
#include "metis/domain/ports/file_system.hpp"
#include "metis/domain/ports/shell_executor.hpp"

namespace {

namespace fs = std::filesystem;
using namespace metis;

struct FakeShell : domain::ports::IShellExecutor {
  std::vector<int> exits{0, 0};
  std::set<std::string> available{"ninja", "ccache"};
  std::vector<std::string> commands;
  size_t call = 0;

  std::string exec(const std::string& cmd) override {
    commands.push_back(cmd);
    return {};
  }
  domain::ports::CapturedResult exec_captured(const std::string& cmd) override {
    commands.push_back(cmd);
    const int code = call < exits.size() ? exits.at(call) : 0;
    ++call;
    return {.exit_code_ = code, .output_ = ""};
  }
  bool command_exists(const std::string& cmd) override { return available.contains(cmd); }
};

struct FakeFileSystem : domain::ports::IFileSystem {
  std::map<fs::path, std::string> files_;
  std::set<fs::path> dirs_;

  bool exists(const fs::path& path) override {
    return files_.contains(path) || dirs_.contains(path);
  }
  bool create_directories(const fs::path& path) override {
    dirs_.insert(path);
    return true;
  }
  bool write_file(const fs::path& path, const std::string& content) override {
    files_[path] = content;
    return true;
  }
  std::string read_file(const fs::path& path) override {
    auto found = files_.find(path);
    return found != files_.end() ? found->second : "";
  }
  bool set_permissions(const fs::path&, fs::perms, fs::perm_options) override { return true; }
  fs::path current_path() override { return "/proj"; }
  fs::path absolute(const fs::path& path) override { return path; }
};

struct Harness {
  FakeShell* shell;
  FakeFileSystem* fs;
  std::unique_ptr<application::BuildUseCase> use_case;
};

Harness MakeHarness(std::vector<int> exits = {0, 0}) {
  auto shell = std::make_unique<FakeShell>();
  shell->exits = std::move(exits);
  auto* shell_ptr = shell.get();
  auto fs = std::make_unique<FakeFileSystem>();
  fs->files_[fs::path("/proj") / "CMakeLists.txt"] = "project(x)\n";
  auto* fs_ptr = fs.get();
  auto use_case = std::make_unique<application::BuildUseCase>(std::move(shell), std::move(fs));
  return Harness{shell_ptr, fs_ptr, std::move(use_case)};
}

}  // namespace

TEST(BuildUseCaseTest, CopiesCompileCommandsToRepoRoot) {
  Harness h = MakeHarness();
  h.fs->files_[fs::path("/proj") / "build" / "compile_commands.json"] = "[{\"file\":\"a.cpp\"}]";

  auto result = h.use_case->execute("/proj", "build", false, false, 4);

  ASSERT_TRUE(result.success);
  EXPECT_EQ(result.compile_commands_path, (fs::path("/proj") / "compile_commands.json").string());
  ASSERT_TRUE(h.fs->files_.contains(fs::path("/proj") / "compile_commands.json"));
  EXPECT_EQ(h.fs->files_.at(fs::path("/proj") / "compile_commands.json"), "[{\"file\":\"a.cpp\"}]");
}

TEST(BuildUseCaseTest, NoCompileCommandsLeavesPathEmpty) {
  Harness h = MakeHarness();

  auto result = h.use_case->execute("/proj", "build", false, false, 4);

  ASSERT_TRUE(result.success);
  EXPECT_TRUE(result.compile_commands_path.empty());
  EXPECT_FALSE(h.fs->files_.contains(fs::path("/proj") / "compile_commands.json"));
}

TEST(BuildUseCaseTest, FailedBuildCopiesNothing) {
  Harness h = MakeHarness({0, 1});
  h.fs->files_[fs::path("/proj") / "build" / "compile_commands.json"] = "[]";

  auto result = h.use_case->execute("/proj", "build", false, false, 4);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(result.compile_commands_path.empty());
  EXPECT_FALSE(h.fs->files_.contains(fs::path("/proj") / "compile_commands.json"));
}

TEST(BuildUseCaseTest, UsesNinjaAndCompilerCacheByDefault) {
  Harness h = MakeHarness();

  auto result = h.use_case->execute("/proj", "build", false, false, 4);

  ASSERT_TRUE(result.success);
  ASSERT_EQ(h.shell->commands.size(), 2u);
  EXPECT_NE(h.shell->commands.at(0).find("cmake -G Ninja -B '/proj/build' -S '/proj'"),
            std::string::npos);
  EXPECT_NE(h.shell->commands.at(0).find("-DCMAKE_C_COMPILER_LAUNCHER=ccache"), std::string::npos);
  EXPECT_NE(h.shell->commands.at(0).find("-DCMAKE_CXX_COMPILER_LAUNCHER=ccache"),
            std::string::npos);
  EXPECT_EQ(h.shell->commands.at(1), "cmake --build '/proj/build' --parallel 4");
}

TEST(BuildUseCaseTest, FallsBackWhenNinjaAndCacheAreMissing) {
  Harness h = MakeHarness();
  h.shell->available.clear();

  auto result = h.use_case->execute("/proj", "build", false, false, 4);

  ASSERT_TRUE(result.success);
  ASSERT_EQ(h.shell->commands.size(), 2u);
  EXPECT_EQ(h.shell->commands.at(0).find("-G "), std::string::npos);
  EXPECT_EQ(h.shell->commands.at(0).find("COMPILER_LAUNCHER"), std::string::npos);
}

TEST(BuildUseCaseTest, UsesSccacheWhenCcacheIsMissing) {
  Harness h = MakeHarness();
  h.shell->available = {"sccache"};

  auto result = h.use_case->execute("/proj", "build", false, false, 4);

  ASSERT_TRUE(result.success);
  ASSERT_EQ(h.shell->commands.size(), 2u);
  EXPECT_EQ(h.shell->commands.at(0).find("-G "), std::string::npos);
  EXPECT_NE(h.shell->commands.at(0).find("-DCMAKE_C_COMPILER_LAUNCHER=sccache"), std::string::npos);
}

TEST(BuildUseCaseTest, PreservesExistingCmakeGenerator) {
  Harness h = MakeHarness();
  h.fs->files_[fs::path("/proj") / "build" / "CMakeCache.txt"] =
      "CMAKE_GENERATOR:INTERNAL=Unix Makefiles\n";

  auto result = h.use_case->execute("/proj", "build", false, false, 4);

  ASSERT_TRUE(result.success);
  ASSERT_EQ(h.shell->commands.size(), 2u);
  EXPECT_EQ(h.shell->commands.at(0).find("-G Ninja"), std::string::npos);
  EXPECT_NE(h.shell->commands.at(0).find("-DCMAKE_CXX_COMPILER_LAUNCHER=ccache"),
            std::string::npos);
}
