#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "metis/application/lock_dependencies_use_case.hpp"
#include "metis/domain/config.hpp"
#include "metis/domain/lockfile.hpp"
#include "metis/domain/ports/file_system.hpp"
#include "metis/domain/ports/source_fetcher.hpp"
#include "metis/domain/ports/triplet_detector.hpp"

namespace {

namespace fs = std::filesystem;
using namespace metis;

constexpr const char* kCommit = "e69e5f977d458f2650bb346dadf2ad30c5320281";
constexpr const char* kTreeSha = "1111111111111111111111111111111111111111111111111111111111111111";
constexpr const char* kFileSha = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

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
  fs::path current_path() override { return "/mock"; }
  fs::path absolute(const fs::path& path) override { return path; }
};

struct FakeTripletDetector : domain::ports::ITripletDetector {
  domain::Triplet triplet{
      .os = "linux", .arch = "x86_64", .libc = "glibc", .crt = "dynamic", .standard = "20"};
  mutable std::string last_language;
  mutable std::string last_standard;
  domain::Triplet detect(std::string_view language, std::string_view standard) const override {
    last_language = std::string(language);
    last_standard = std::string(standard);
    return triplet;
  }
};

struct FakeSourceFetcher : domain::ports::ISourceFetcher {
  std::string commit = kCommit;
  std::string tree_sha = kTreeSha;
  std::string file_sha = kFileSha;
  std::string head;
  bool clean = true;
  bool fail_fetch_git = false;
  bool throw_on_probe = false;
  std::vector<std::string> calls;

  std::string resolve_git_commit(const std::string&, const std::string&) override {
    calls.push_back("resolve");
    return commit;
  }
  void fetch_git(const std::string&, const std::string&, const fs::path&) override {
    calls.push_back("fetch_git");
    if (fail_fetch_git) {
      throw std::runtime_error("network down");
    }
  }
  void fetch_url(const std::string&, const fs::path&) override { calls.push_back("fetch_url"); }
  std::string hash_git_tree(const fs::path&, const std::string&) override {
    calls.push_back("hash_git_tree");
    return tree_sha;
  }
  std::string hash_file(const fs::path&) override {
    calls.push_back("hash_file");
    return file_sha;
  }
  std::string git_head(const fs::path&) override {
    calls.push_back("git_head");
    if (throw_on_probe) {
      throw std::runtime_error("not a git repository");
    }
    return head.empty() ? commit : head;
  }
  bool git_is_clean(const fs::path&) override {
    calls.push_back("git_is_clean");
    if (throw_on_probe) {
      throw std::runtime_error("not a git repository");
    }
    return clean;
  }
  void remove_tree(const fs::path&) override { calls.push_back("remove_tree"); }
};

struct Harness {
  FakeSourceFetcher* fetcher;
  FakeFileSystem* fs;
  FakeTripletDetector* detector;
  std::unique_ptr<application::LockDependenciesUseCase> use_case;
};

Harness MakeHarness(FakeSourceFetcher** out_fetcher = nullptr) {
  auto fetcher = std::make_unique<FakeSourceFetcher>();
  auto detector = std::make_unique<FakeTripletDetector>();
  auto fs = std::make_unique<FakeFileSystem>();
  auto* fetcher_ptr = fetcher.get();
  auto* detector_ptr = detector.get();
  auto* fs_ptr = fs.get();
  if (out_fetcher != nullptr) {
    *out_fetcher = fetcher_ptr;
  }
  auto use_case = std::make_unique<application::LockDependenciesUseCase>(
      std::move(fetcher), std::move(detector), std::move(fs));
  return Harness{fetcher_ptr, fs_ptr, detector_ptr, std::move(use_case)};
}

domain::config::ProjectConfig BaseConfig() {
  domain::config::ProjectConfig cfg;
  cfg.project_name = "p";
  cfg.cxx_standard = "20";
  cfg.checks.push_back(domain::config::Check{.name = "fmt", .command = "clang-format"});
  return cfg;
}

domain::config::DependencySpec GitDep() {
  return {
      .name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"};
}

domain::config::DependencySpec UrlDep() {
  return {.name = "zlib",
          .source = "url",
          .url = "https://zlib.net/zlib-1.3.1.tar.gz",
          .sha256 = kFileSha};
}

bool HasCall(const FakeSourceFetcher& fetcher, const std::string& name) {
  for (const auto& call : fetcher.calls) {
    if (call == name) {
      return true;
    }
  }
  return false;
}

const fs::path kRoot = "/project";

}  // namespace

TEST(LockDependenciesTest, WritesLockWithTripletAndPackage) {
  Harness h = MakeHarness();
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(GitDep());

  auto result = h.use_case->execute(cfg, kRoot);

  ASSERT_TRUE(result.success) << result.error_message;
  ASSERT_EQ(result.messages.size(), 1u);
  EXPECT_NE(result.messages.at(0).find("fmt"), std::string::npos);
  EXPECT_NE(result.messages.at(0).find("e69e5f977d45"), std::string::npos);
  const auto lock_path = kRoot / ".metis.lock";
  ASSERT_TRUE(h.fs->files_.contains(lock_path));
  const auto& text = h.fs->files_.at(lock_path);
  EXPECT_NE(text.find("triplet = \"linux-x86_64-glibc-dynamic-cxx20\""), std::string::npos);
  EXPECT_NE(text.find("name = \"fmt\""), std::string::npos);
  EXPECT_NE(text.find("commit = \"e69e5f977d458f2650bb346dadf2ad30c5320281\""), std::string::npos);
  EXPECT_TRUE(h.fs->files_.contains(kRoot / ".metis" / "deps.cmake"));
}

TEST(LockDependenciesTest, SortsPackagesByName) {
  Harness h = MakeHarness();
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(UrlDep());
  cfg.dependencies.push_back(GitDep());

  auto result = h.use_case->execute(cfg, kRoot);

  ASSERT_TRUE(result.success) << result.error_message;
  const auto& text = h.fs->files_.at(kRoot / ".metis.lock");
  EXPECT_LT(text.find("name = \"fmt\""), text.find("name = \"zlib\""));
  EXPECT_EQ(result.messages.size(), 2u);
}

TEST(LockDependenciesTest, ReusesValidCacheWithoutFetch) {
  Harness h = MakeHarness();
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(GitDep());
  const auto cache_dir = kRoot / ".metis" / "cache" / "sources" / "fmt-e69e5f977d45";
  h.fs->dirs_.insert(cache_dir);
  domain::Lockfile previous;
  previous.target = FakeTripletDetector{}.triplet;
  previous.packages.push_back({.name = "fmt",
                               .source = "git",
                               .url = "https://github.com/fmtlib/fmt.git",
                               .ref = "11.0.2",
                               .commit = kCommit,
                               .sha256 = kTreeSha,
                               .path = ".metis/cache/sources/fmt-e69e5f977d45"});
  h.fs->files_[kRoot / ".metis.lock"] = previous.to_toml();

  auto result = h.use_case->execute(cfg, kRoot);

  ASSERT_TRUE(result.success) << result.error_message;
  EXPECT_FALSE(HasCall(*h.fetcher, "fetch_git"));
  EXPECT_FALSE(HasCall(*h.fetcher, "remove_tree"));
}

TEST(LockDependenciesTest, RefetchesDirtyCache) {
  Harness h = MakeHarness();
  h.fetcher->clean = false;
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(GitDep());
  h.fs->dirs_.insert(kRoot / ".metis" / "cache" / "sources" / "fmt-e69e5f977d45");

  auto result = h.use_case->execute(cfg, kRoot);

  ASSERT_TRUE(result.success) << result.error_message;
  EXPECT_TRUE(HasCall(*h.fetcher, "remove_tree"));
  EXPECT_TRUE(HasCall(*h.fetcher, "fetch_git"));
}

TEST(LockDependenciesTest, RefetchesWhenNoPreviousLock) {
  Harness h = MakeHarness();
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(GitDep());
  h.fs->dirs_.insert(kRoot / ".metis" / "cache" / "sources" / "fmt-e69e5f977d45");

  auto result = h.use_case->execute(cfg, kRoot);

  ASSERT_TRUE(result.success) << result.error_message;
  EXPECT_TRUE(HasCall(*h.fetcher, "fetch_git"));
}

TEST(LockDependenciesTest, RefetchesWhenCacheProbeThrows) {
  Harness h = MakeHarness();
  h.fetcher->throw_on_probe = true;
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(GitDep());
  h.fs->dirs_.insert(kRoot / ".metis" / "cache" / "sources" / "fmt-e69e5f977d45");

  auto result = h.use_case->execute(cfg, kRoot);

  ASSERT_TRUE(result.success) << result.error_message;
  EXPECT_TRUE(HasCall(*h.fetcher, "remove_tree"));
  EXPECT_TRUE(HasCall(*h.fetcher, "fetch_git"));
}

TEST(LockDependenciesTest, CorruptPreviousLockFailsWithoutWriting) {
  Harness h = MakeHarness();
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(GitDep());
  const auto lock_path = kRoot / ".metis.lock";
  h.fs->files_[lock_path] = "version = 1\n[target\n";

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_NE(result.error_message.find("lockfile"), std::string::npos);
  EXPECT_EQ(h.fs->files_.at(lock_path), "version = 1\n[target\n");
  EXPECT_FALSE(h.fs->files_.contains(kRoot / ".metis" / "deps.cmake"));
}

TEST(LockDependenciesTest, UrlHashMismatchFailsWithoutWriting) {
  Harness h = MakeHarness();
  h.fetcher->file_sha = std::string(64, 'b');
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(UrlDep());

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_FALSE(h.fs->files_.contains(kRoot / ".metis.lock"));
  EXPECT_FALSE(h.fs->files_.contains(kRoot / ".metis" / "deps.cmake"));
}

TEST(LockDependenciesTest, FetchFailureWritesNothing) {
  Harness h = MakeHarness();
  h.fetcher->fail_fetch_git = true;
  auto cfg = BaseConfig();
  cfg.dependencies.push_back(GitDep());

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_NE(result.error_message.find("network down"), std::string::npos);
  EXPECT_FALSE(h.fs->files_.contains(kRoot / ".metis.lock"));
  EXPECT_FALSE(h.fs->files_.contains(kRoot / ".metis" / "deps.cmake"));
}

TEST(LockDependenciesTest, ZeroDependenciesWritesTripletOnlyLock) {
  Harness h = MakeHarness();
  auto cfg = BaseConfig();

  auto result = h.use_case->execute(cfg, kRoot);

  ASSERT_TRUE(result.success) << result.error_message;
  const auto& text = h.fs->files_.at(kRoot / ".metis.lock");
  EXPECT_NE(text.find("[target]"), std::string::npos);
  EXPECT_EQ(text.find("[[package]]"), std::string::npos);
  EXPECT_TRUE(result.messages.empty());
}

TEST(LockDependenciesTest, CProjectUsesCStandardTriplet) {
  Harness h = MakeHarness();
  h.detector->triplet = {.os = "linux",
                         .arch = "x86_64",
                         .libc = "glibc",
                         .crt = "dynamic",
                         .language = "c",
                         .standard = "17"};
  auto cfg = BaseConfig();
  cfg.language = "c";
  cfg.c_standard = "17";

  auto result = h.use_case->execute(cfg, kRoot);

  ASSERT_TRUE(result.success) << result.error_message;
  EXPECT_EQ(h.detector->last_language, "c");
  EXPECT_EQ(h.detector->last_standard, "17");
  const auto& text = h.fs->files_.at(kRoot / ".metis.lock");
  EXPECT_NE(text.find("triplet = \"linux-x86_64-glibc-dynamic-c17\""), std::string::npos);
  EXPECT_NE(text.find("language = \"c\""), std::string::npos);
  EXPECT_NE(text.find("c_standard = \"17\""), std::string::npos);
}
