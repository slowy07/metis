#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

// A scratch directory outside any git repo, removed on destruction.
class ScratchDir {
 public:
  ScratchDir() {
    auto base = std::filesystem::temp_directory_path();
#ifdef _WIN32
    const auto pid = static_cast<long long>(_getpid());
#else
    const auto pid = static_cast<long long>(::getpid());
#endif
    path_ = base / ("metis-gen-test-" + std::to_string(pid));
    std::filesystem::remove_all(path_);
    std::filesystem::create_directories(path_);
  }
  ~ScratchDir() { std::filesystem::remove_all(path_); }

  [[nodiscard]] const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

int RunIn(const std::filesystem::path& dir, std::string_view args) {
  const std::string cmd = "cd " + dir.string() + " && " + METIS_BINARY_PATH + " " +
                          std::string(args) + " > /dev/null 2>&1";
  return std::system(cmd.c_str());
}

// Captures combined stdout/stderr of `metis <args>` run inside dir.
std::string Capture(const std::filesystem::path& dir, std::string_view args) {
  const auto out = dir / "capture.txt";
  const std::string cmd = "cd " + dir.string() + " && " + METIS_BINARY_PATH + " " +
                          std::string(args) + " > " + out.string() + " 2>&1";
  (void)std::system(cmd.c_str());
  std::ifstream in(out);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

// and parses CLI args. Output content assertions add complexity without
// catching more integration bugs: if --help silently became --hel, the
// exit code would change or the parser would crash.
TEST(BinaryRuntimeTest, HelpExitsZero) {
  EXPECT_EQ(std::system(METIS_BINARY_PATH " --help > /dev/null 2>&1"), 0);
}

TEST(BinaryRuntimeTest, VersionExitsZero) {
  EXPECT_EQ(std::system(METIS_BINARY_PATH " --version > /dev/null 2>&1"), 0);
}

TEST(BinaryRuntimeTest, ToolchainInstallWithoutSpecExitsNonZero) {
  EXPECT_NE(std::system(METIS_BINARY_PATH " toolchain install > /dev/null 2>&1"), 0);
}

TEST(BinaryRuntimeTest, ToolchainInstallDryRunExitsZero) {
  EXPECT_EQ(std::system(METIS_BINARY_PATH " toolchain install gcc --dry-run > /dev/null 2>&1"), 0);
}

TEST(BinaryRuntimeTest, ToolchainInstallRejectsUnknownFlags) {
  EXPECT_NE(std::system(METIS_BINARY_PATH " toolchain install gcc --dryrun > /dev/null 2>&1"), 0);
}

TEST(BinaryRuntimeTest, GenerateGhaWritesWorkflow) {
  ScratchDir scratch;

  EXPECT_EQ(RunIn(scratch.path(), "generate-gha"), 0);
  EXPECT_TRUE(std::filesystem::exists(scratch.path() / ".github" / "workflows" / "metis.yml"));
}

TEST(BinaryRuntimeTest, GenerateGitlabWritesPipeline) {
  ScratchDir scratch;

  EXPECT_EQ(RunIn(scratch.path(), "generate-gitlab"), 0);
  EXPECT_TRUE(std::filesystem::exists(scratch.path() / ".gitlab-ci.yml"));
}

TEST(BinaryRuntimeTest, GenerateGhaUnknownFlagExitsNonZero) {
  ScratchDir scratch;

  EXPECT_NE(RunIn(scratch.path(), "generate-gha --nope"), 0);
}

// Every core workflow subcommand must be registered: --help has to return
// that subcommand's own usage block instead of falling back to the global
// help. The registration once vanished when main.cpp was replaced wholesale,
// taking init/run/test/build and friends with it.
TEST(BinaryRuntimeTest, CoreSubcommandsShowTheirOwnHelp) {
  ScratchDir scratch;
  constexpr std::string_view kCoreCommands[] = {"init",      "install", "sync",  "run", "test",
                                                "sanitizer", "deps",    "build", "perf"};

  for (const auto cmd : kCoreCommands) {
    const std::string out = Capture(scratch.path(), std::string(cmd) + " --help");
    EXPECT_EQ(out.find("Core Workflow"), std::string::npos)
        << cmd << " fell back to the global help, so it is not registered";
    EXPECT_NE(out.find("  metis " + std::string(cmd)), std::string::npos)
        << cmd << " help is missing its usage line";
  }
}

// init must dispatch for real: the unregistered variant exited 0 while
// writing nothing, so the exit code alone proves nothing here.
TEST(BinaryRuntimeTest, InitCreatesConfigFile) {
  ScratchDir scratch;

  EXPECT_EQ(RunIn(scratch.path(), "init --style google"), 0);
  EXPECT_TRUE(std::filesystem::exists(scratch.path() / ".metis.toml"));
}
