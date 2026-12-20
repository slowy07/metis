#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <process.h>
#else
#include <sys/wait.h>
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

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream in(path);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void WriteFile(const std::filesystem::path& path, const std::string& content) {
  std::ofstream out(path);
  out << content;
}

std::string RunShell(const std::string& cmd) {
  FILE* pipe = popen((cmd + " 2>&1").c_str(), "r");
  if (pipe == nullptr) {
    return "";
  }
  std::string out;
  char buffer[256];
  while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
    out += buffer;
  }
  (void)pclose(pipe);
  return out;
}

std::string Trim(std::string value) {
  const auto begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return "";
  }
  const auto end = value.find_last_not_of(" \t\r\n");
  return value.substr(begin, end - begin + 1);
}

std::string GitInitCommit(const std::filesystem::path& dir) {
  const std::string q = "'" + dir.string() + "'";
  (void)RunShell("git init -q " + q);
  (void)RunShell("git -C " + q + " config user.email test@example.com");
  (void)RunShell("git -C " + q + " config user.name Test");
  (void)RunShell("git -C " + q + " config commit.gpgsign false");
  (void)RunShell("git -C " + q + " add .");
  (void)RunShell("git -C " + q + " commit -qm init");
  return Trim(RunShell("git -C " + q + " rev-parse HEAD"));
}

int ExitCode(int status) {
#ifdef _WIN32
  return status;
#else
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

std::string SetupLocalGitDependency(const std::filesystem::path& proj,
                                    const std::filesystem::path& dep) {
  std::filesystem::create_directories(dep);
  WriteFile(dep / "a.txt", "hello\n");
  const auto commit = GitInitCommit(dep);
  std::filesystem::create_directories(proj);
  WriteFile(proj / ".metis.toml",
            "[project]\n"
            "name = \"p\"\n"
            "cxx_standard = \"20\"\n\n"
            "[[checks]]\n"
            "name = \"fmt\"\n"
            "command = \"clang-format\"\n"
            "patterns = [\"*.cpp\"]\n\n"
            "[[dependencies]]\n"
            "name = \"dep\"\n"
            "source = \"git\"\n"
            "url = \"" +
                dep.string() +
                "\"\n"
                "ref = \"" +
                commit + "\"\n");
  (void)GitInitCommit(proj);
  return commit;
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

TEST(BinaryRuntimeTest, InitWritesLockAndCacheSkeleton) {
  ScratchDir scratch;

  ASSERT_EQ(RunIn(scratch.path(), "init --style google"), 0);
  const auto lock = scratch.path() / ".metis.lock";
  ASSERT_TRUE(std::filesystem::exists(lock));
  const auto text = ReadFile(lock);
  EXPECT_NE(text.find("[target]"), std::string::npos);
  EXPECT_NE(text.find("triplet = \""), std::string::npos);
  EXPECT_TRUE(std::filesystem::is_directory(scratch.path() / ".metis" / "cache" / "sources"));
  EXPECT_NE(ReadFile(scratch.path() / ".metis" / "cache" / ".gitignore").find("!.gitignore"),
            std::string::npos);
}

TEST(BinaryRuntimeTest, DepsVerifyPassesOnFreshInit) {
  ScratchDir scratch;

  ASSERT_EQ(RunIn(scratch.path(), "init --style google"), 0);
  ASSERT_FALSE(GitInitCommit(scratch.path()).empty());
  EXPECT_EQ(ExitCode(RunIn(scratch.path(), "deps verify")), 0);
}

TEST(BinaryRuntimeTest, DepsVerifyFailsWithoutLock) {
  ScratchDir scratch;

  ASSERT_EQ(RunIn(scratch.path(), "init --style google"), 0);
  ASSERT_FALSE(GitInitCommit(scratch.path()).empty());
  std::filesystem::remove(scratch.path() / ".metis.lock");
  EXPECT_EQ(ExitCode(RunIn(scratch.path(), "deps verify")), 6);
}

TEST(BinaryRuntimeTest, DepsLockResolvesLocalGitDependency) {
  ScratchDir scratch;
  const auto proj = scratch.path() / "proj";
  const auto dep = scratch.path() / "dep";
  const auto commit = SetupLocalGitDependency(proj, dep);

  ASSERT_EQ(ExitCode(RunIn(proj, "deps lock")), 0);
  const auto lock_text = ReadFile(proj / ".metis.lock");
  EXPECT_NE(lock_text.find(commit), std::string::npos);
  EXPECT_TRUE(std::filesystem::exists(proj / ".metis" / "deps.cmake"));
  const auto cache_dir = proj / ".metis" / "cache" / "sources" / ("dep-" + commit.substr(0, 12));
  ASSERT_TRUE(std::filesystem::is_directory(cache_dir));
  EXPECT_EQ(Trim(RunShell("git -C '" + cache_dir.string() + "' rev-parse HEAD")), commit);
}

TEST(BinaryRuntimeTest, DepsVerifyDetectsTamperedCache) {
  ScratchDir scratch;
  const auto proj = scratch.path() / "proj";
  const auto dep = scratch.path() / "dep";
  const auto commit = SetupLocalGitDependency(proj, dep);
  ASSERT_EQ(ExitCode(RunIn(proj, "deps lock")), 0);
  const auto cache_dir = proj / ".metis" / "cache" / "sources" / ("dep-" + commit.substr(0, 12));
  WriteFile(cache_dir / "a.txt", "hello\ntampered\n");

  EXPECT_EQ(ExitCode(RunIn(proj, "deps verify")), 6);
}

TEST(BinaryRuntimeTest, InitCProjectScaffoldsCArtifacts) {
  ScratchDir scratch;

  ASSERT_EQ(RunIn(scratch.path(),
                  "init --style google --language c --enable-cmake --enable-compiler-checks"),
            0);
  const auto manifest = ReadFile(scratch.path() / ".metis.toml");
  EXPECT_NE(manifest.find("language = \"c\""), std::string::npos);
  EXPECT_NE(manifest.find("c_standard = \"17\""), std::string::npos);
  EXPECT_NE(manifest.find("-std=c17"), std::string::npos);
  EXPECT_NE(manifest.find("compiler-gcc-17"), std::string::npos);
  EXPECT_TRUE(std::filesystem::exists(scratch.path() / "src" / "main.c"));
  EXPECT_FALSE(std::filesystem::exists(scratch.path() / "src" / "main.cpp"));
  const auto cmake = ReadFile(scratch.path() / "CMakeLists.txt");
  EXPECT_NE(cmake.find("LANGUAGES C)"), std::string::npos);
  EXPECT_NE(cmake.find("CMAKE_C_STANDARD 17"), std::string::npos);
  const auto lock = ReadFile(scratch.path() / ".metis.lock");
  EXPECT_NE(lock.find("-c17\""), std::string::npos);
  EXPECT_NE(lock.find("c_standard = \"17\""), std::string::npos);
}

TEST(BinaryRuntimeTest, InitCProjectRespectsExplicitCompilerAndCStandard) {
  ScratchDir scratch;

  ASSERT_EQ(RunIn(scratch.path(),
                  "init --style google --language c --compiler clang "
                  "--cmake-c-standard 23 --compiler-c-standard 11 "
                  "--enable-compiler-checks --enable-cmake"),
            0);
  const auto manifest = ReadFile(scratch.path() / ".metis.toml");
  EXPECT_NE(manifest.find("-std=c11"), std::string::npos);
  EXPECT_NE(manifest.find("compiler-clang-11"), std::string::npos);
  const auto cmake = ReadFile(scratch.path() / "CMakeLists.txt");
  EXPECT_NE(cmake.find("CMAKE_C_STANDARD 23"), std::string::npos);
  EXPECT_NE(cmake.find("cmake_minimum_required(VERSION 3.21)"), std::string::npos);
  const auto lock = ReadFile(scratch.path() / ".metis.lock");
  EXPECT_NE(lock.find("-c23\""), std::string::npos);
}

TEST(BinaryRuntimeTest, InitRejectsInvalidLanguageAndCStandard) {
  ScratchDir scratch;

  EXPECT_NE(RunIn(scratch.path(), "init --style google --language rust"), 0);
  EXPECT_FALSE(std::filesystem::exists(scratch.path() / ".metis.toml"));
  EXPECT_NE(RunIn(scratch.path(), "init --style google --language c --cmake-c-standard banana"), 0);
  EXPECT_FALSE(std::filesystem::exists(scratch.path() / ".metis.toml"));
}

TEST(BinaryRuntimeTest, CProjectDepsVerifyPassesOnFreshInit) {
  ScratchDir scratch;

  ASSERT_EQ(RunIn(scratch.path(), "init --style google --language c"), 0);
  ASSERT_FALSE(GitInitCommit(scratch.path()).empty());
  EXPECT_EQ(ExitCode(RunIn(scratch.path(), "deps verify")), 0);
}

TEST(BinaryRuntimeTest, CProjectDepsLockResolvesLocalGitDependency) {
  ScratchDir scratch;
  const auto proj = scratch.path() / "proj";
  const auto dep = scratch.path() / "dep";
  std::filesystem::create_directories(dep);
  WriteFile(dep / "a.txt", "hello\n");
  const auto commit = GitInitCommit(dep);
  std::filesystem::create_directories(proj);
  WriteFile(proj / ".metis.toml",
            "[project]\n"
            "name = \"p\"\n"
            "language = \"c\"\n"
            "c_standard = \"17\"\n\n"
            "[[checks]]\n"
            "name = \"fmt\"\n"
            "command = \"clang-format\"\n"
            "patterns = [\"*.c\"]\n\n"
            "[[dependencies]]\n"
            "name = \"dep\"\n"
            "source = \"git\"\n"
            "url = \"" +
                dep.string() +
                "\"\n"
                "ref = \"" +
                commit + "\"\n");
  (void)GitInitCommit(proj);

  ASSERT_EQ(ExitCode(RunIn(proj, "deps lock")), 0);
  const auto lock = ReadFile(proj / ".metis.lock");
  EXPECT_NE(lock.find("-c17\""), std::string::npos);
  EXPECT_NE(lock.find("language = \"c\""), std::string::npos);
  EXPECT_EQ(ExitCode(RunIn(proj, "deps verify")), 0);
}
