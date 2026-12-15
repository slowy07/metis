#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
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
  const std::string cmd =
      "cd " + dir.string() + " && " + METIS_BINARY_PATH + " " + std::string(args) +
      " > /dev/null 2>&1";
  return std::system(cmd.c_str());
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
  EXPECT_EQ(std::system(METIS_BINARY_PATH " toolchain install gcc --dry-run > /dev/null 2>&1"),
            0);
}

TEST(BinaryRuntimeTest, ToolchainInstallRejectsUnknownFlags) {
  EXPECT_NE(std::system(METIS_BINARY_PATH " toolchain install gcc --dryrun > /dev/null 2>&1"),
            0);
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
