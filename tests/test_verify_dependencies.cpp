#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "metis/application/verify_dependencies_use_case.hpp"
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
  std::string head = kCommit;
  std::string tree_sha = kTreeSha;
  std::string file_sha = kFileSha;
  bool clean = true;
  std::vector<std::string> calls;

  std::string resolve_git_commit(const std::string&, const std::string&) override {
    calls.push_back("resolve");
    return head;
  }
  void fetch_git(const std::string&, const std::string&, const fs::path&) override {
    calls.push_back("fetch_git");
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
    return head;
  }
  bool git_is_clean(const fs::path&) override {
    calls.push_back("git_is_clean");
    return clean;
  }
  void remove_tree(const fs::path&) override { calls.push_back("remove_tree"); }
};

const fs::path kRoot = "/project";

struct Harness {
  FakeSourceFetcher* fetcher;
  FakeFileSystem* fs;
  FakeTripletDetector* detector;
  std::unique_ptr<application::VerifyDependenciesUseCase> use_case;
};

Harness MakeHarness() {
  auto fetcher = std::make_unique<FakeSourceFetcher>();
  auto detector = std::make_unique<FakeTripletDetector>();
  auto fs = std::make_unique<FakeFileSystem>();
  auto* fetcher_ptr = fetcher.get();
  auto* detector_ptr = detector.get();
  auto* fs_ptr = fs.get();
  auto use_case = std::make_unique<application::VerifyDependenciesUseCase>(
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

domain::Triplet FixedTriplet() {
  return {.os = "linux", .arch = "x86_64", .libc = "glibc", .crt = "dynamic", .standard = "20"};
}

domain::LockedPackage GitPkg() {
  return {.name = "fmt",
          .source = "git",
          .url = "https://github.com/fmtlib/fmt.git",
          .ref = "11.0.2",
          .commit = kCommit,
          .sha256 = kTreeSha,
          .path = ".metis/cache/sources/fmt-e69e5f977d45"};
}

domain::LockedPackage UrlPkg() {
  return {.name = "zlib",
          .source = "url",
          .url = "https://zlib.net/zlib-1.3.1.tar.gz",
          .sha256 = kFileSha,
          .path = ".metis/cache/sources/zlib-aaaaaaaaaaaa"};
}

void SeedConsistent(Harness& h) {
  domain::Lockfile lock;
  lock.target = FixedTriplet();
  lock.packages = {GitPkg(), UrlPkg()};
  h.fs->files_[kRoot / ".metis.lock"] = lock.to_toml();
  h.fs->dirs_.insert(kRoot / ".metis" / "cache" / "sources" / "fmt-e69e5f977d45");
  h.fs->dirs_.insert(kRoot / ".metis" / "cache" / "sources" / "zlib-aaaaaaaaaaaa");
  h.fs->files_[kRoot / ".metis" / "cache" / "sources" / "zlib-aaaaaaaaaaaa" / "zlib-1.3.1.tar.gz"] =
      "bytes";
}

bool AnyIssueContains(const application::VerifyDependenciesResult& result,
                      const std::string& needle) {
  for (const auto& issue : result.issues) {
    if (issue.find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

}  // namespace

TEST(VerifyDependenciesTest, PassesForConsistentLockAndCache) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_TRUE(result.success) << (result.issues.empty() ? "" : result.issues.at(0));
  EXPECT_TRUE(result.issues.empty());
}

TEST(VerifyDependenciesTest, ReportsMissingLockFile) {
  Harness h = MakeHarness();
  auto cfg = BaseConfig();

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "metis deps lock"));
}

TEST(VerifyDependenciesTest, ReportsTripletMismatch) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  domain::Lockfile lock;
  lock.target = FixedTriplet();
  lock.target.arch = "aarch64";
  lock.packages = {GitPkg(), UrlPkg()};
  h.fs->files_[kRoot / ".metis.lock"] = lock.to_toml();
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "linux-aarch64-glibc-dynamic-cxx20"));
  EXPECT_TRUE(AnyIssueContains(result, "linux-x86_64-glibc-dynamic-cxx20"));
}

TEST(VerifyDependenciesTest, ReportsManifestDependencyMissingFromLock) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha},
      {.name = "extra", .source = "git", .url = "https://example.com/extra.git", .ref = "1.0"}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "extra"));
}

TEST(VerifyDependenciesTest, ReportsLockedPackageNotInManifest) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  auto cfg = BaseConfig();
  cfg.dependencies = {{
      .name = "fmt",
      .source = "git",
      .url = "https://github.com/fmtlib/fmt.git",
      .ref = "11.0.2",
  }};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "zlib"));
}

TEST(VerifyDependenciesTest, ReportsMissingCacheEntry) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  h.fs->dirs_.erase(kRoot / ".metis" / "cache" / "sources" / "fmt-e69e5f977d45");
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "fmt"));
}

TEST(VerifyDependenciesTest, ReportsDirtyCacheWorktree) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  h.fetcher->clean = false;
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "fmt"));
}

TEST(VerifyDependenciesTest, ReportsCacheAtWrongCommit) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  h.fetcher->head = "0000000000000000000000000000000000000000";
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "fmt"));
}

TEST(VerifyDependenciesTest, ReportsSha256Mismatch) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  h.fetcher->tree_sha = std::string(64, 'b');
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, kTreeSha));
  EXPECT_TRUE(AnyIssueContains(result, std::string(64, 'b')));
}

TEST(VerifyDependenciesTest, ReportsManifestRefDriftForSameName) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.3"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "fmt"));
  EXPECT_TRUE(AnyIssueContains(result, "ref"));
}

TEST(VerifyDependenciesTest, ReportsManifestUrlDriftForSameName) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.2.tar.gz",
       .sha256 = kFileSha}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "zlib"));
  EXPECT_TRUE(AnyIssueContains(result, "url"));
}

TEST(VerifyDependenciesTest, ReportsManifestShaDriftForSameName) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = std::string(64, 'c')}};

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "zlib"));
  EXPECT_TRUE(AnyIssueContains(result, "sha256"));
}

TEST(VerifyDependenciesTest, CProjectUsesCStandardTriplet) {
  Harness h = MakeHarness();
  h.detector->triplet = {.os = "linux",
                         .arch = "x86_64",
                         .libc = "glibc",
                         .crt = "dynamic",
                         .language = "c",
                         .standard = "17"};
  domain::Lockfile lock;
  lock.target = h.detector->triplet;
  h.fs->files_[kRoot / ".metis.lock"] = lock.to_toml();
  auto cfg = BaseConfig();
  cfg.language = "c";
  cfg.c_standard = "17";

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_TRUE(result.success) << (result.issues.empty() ? "" : result.issues.at(0));
  EXPECT_EQ(h.detector->last_language, "c");
  EXPECT_EQ(h.detector->last_standard, "17");
}

TEST(VerifyDependenciesTest, ReportsCMismatchAgainstCxxLock) {
  Harness h = MakeHarness();
  h.detector->triplet = {.os = "linux",
                         .arch = "x86_64",
                         .libc = "glibc",
                         .crt = "dynamic",
                         .language = "c",
                         .standard = "17"};
  domain::Lockfile lock;
  lock.target = FixedTriplet();
  h.fs->files_[kRoot / ".metis.lock"] = lock.to_toml();
  auto cfg = BaseConfig();
  cfg.language = "c";
  cfg.c_standard = "17";

  auto result = h.use_case->execute(cfg, kRoot);

  EXPECT_FALSE(result.success);
  EXPECT_TRUE(AnyIssueContains(result, "linux-x86_64-glibc-dynamic-cxx20"));
  EXPECT_TRUE(AnyIssueContains(result, "linux-x86_64-glibc-dynamic-c17"));
}

TEST(VerifyDependenciesTest, NeverFetches) {
  Harness h = MakeHarness();
  SeedConsistent(h);
  auto cfg = BaseConfig();
  cfg.dependencies = {
      {.name = "fmt", .source = "git", .url = "https://github.com/fmtlib/fmt.git", .ref = "11.0.2"},
      {.name = "zlib",
       .source = "url",
       .url = "https://zlib.net/zlib-1.3.1.tar.gz",
       .sha256 = kFileSha}};

  (void)h.use_case->execute(cfg, kRoot);

  for (const auto& call : h.fetcher->calls) {
    EXPECT_NE(call, "fetch_git");
    EXPECT_NE(call, "fetch_url");
    EXPECT_NE(call, "resolve");
    EXPECT_NE(call, "remove_tree");
  }
}
