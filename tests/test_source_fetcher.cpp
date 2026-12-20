#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "metis/domain/ports/source_fetcher.hpp"
#include "metis/infrastructure/git_source_fetcher.hpp"
#include "metis/infrastructure/process_shell_executor.hpp"
#include "metis/util.hpp"

namespace {

namespace fs = std::filesystem;

std::string Run(const std::string& cmd) {
  metis::infrastructure::ProcessShellExecutor shell;
  auto res = shell.exec_captured(cmd);
  if (res.exit_code_ != 0) {
    throw std::runtime_error("command failed: " + cmd + "\n" + res.output_);
  }
  return res.output_;
}

std::string Trim(std::string value) {
  const auto begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return "";
  }
  const auto end = value.find_last_not_of(" \t\r\n");
  return value.substr(begin, end - begin + 1);
}

void WriteFile(const fs::path& path, const std::string& content) {
  std::ofstream out(path);
  out << content;
}

std::string ReadFile(const fs::path& path) {
  std::ifstream in(path);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

struct TempDir {
  fs::path path;
  explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / name) {
    fs::remove_all(path);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

struct TempGitRepo {
  TempDir dir;
  std::string commit;

  explicit TempGitRepo(const std::string& name) : dir(name) {
    const std::string q = metis::util::shell_escape(dir.path.string());
    Run("git init -q " + q);
    WriteFile(dir.path / "a.txt", "hello\n");
    Run("git -C " + q + " add .");
    Run("git -C " + q +
        " -c user.email=test@example.com -c user.name=Test -c commit.gpgsign=false "
        "commit -qm init");
    commit = Trim(Run("git -C " + q + " rev-parse HEAD"));
    Run("git -C " + q + " tag v1");
    Run("git -C " + q + " branch feature");
  }
};

struct Fixture {
  metis::infrastructure::ProcessShellExecutor shell;
  metis::infrastructure::GitSourceFetcher fetcher{shell};
};

}  // namespace

TEST(SourceFetcherTest, ResolvesTagBranchAndCommit) {
  TempGitRepo repo("metis_fetcher_resolve");
  Fixture f;
  EXPECT_EQ(f.fetcher.resolve_git_commit(repo.dir.path.string(), "v1"), repo.commit);
  EXPECT_EQ(f.fetcher.resolve_git_commit(repo.dir.path.string(), "feature"), repo.commit);
  EXPECT_EQ(f.fetcher.resolve_git_commit(repo.dir.path.string(), repo.commit), repo.commit);
}

TEST(SourceFetcherTest, ResolvesUnknownRefThrows) {
  TempGitRepo repo("metis_fetcher_unknown");
  Fixture f;
  EXPECT_THROW((void)f.fetcher.resolve_git_commit(repo.dir.path.string(), "nope"),
               std::runtime_error);
}

TEST(SourceFetcherTest, FetchGitChecksOutCommit) {
  TempGitRepo repo("metis_fetcher_fetch");
  TempDir dest("metis_fetcher_fetch_dest");
  Fixture f;
  const auto target = dest.path / "checkout";
  f.fetcher.fetch_git(repo.dir.path.string(), repo.commit, target);
  EXPECT_EQ(f.fetcher.git_head(target), repo.commit);
  EXPECT_EQ(ReadFile(target / "a.txt"), "hello\n");
}

TEST(SourceFetcherTest, HashGitTreeIsStableAcrossClones) {
  TempGitRepo repo("metis_fetcher_hash");
  TempDir dest("metis_fetcher_hash_dest");
  Fixture f;
  const auto first = dest.path / "one";
  const auto second = dest.path / "two";
  f.fetcher.fetch_git(repo.dir.path.string(), repo.commit, first);
  f.fetcher.fetch_git(repo.dir.path.string(), repo.commit, second);
  const auto h1 = f.fetcher.hash_git_tree(first, repo.commit);
  const auto h2 = f.fetcher.hash_git_tree(second, repo.commit);
  EXPECT_EQ(h1, h2);
  EXPECT_EQ(h1.size(), 64u);
}

TEST(SourceFetcherTest, HashFileMatchesKnownSha256) {
  TempDir dir("metis_fetcher_hash_file");
  const auto file = dir.path / "abc.txt";
  WriteFile(file, "abc");
  Fixture f;
  EXPECT_EQ(f.fetcher.hash_file(file),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(SourceFetcherTest, GitIsCleanDetectsUntrackedAndEdits) {
  TempGitRepo repo("metis_fetcher_clean");
  TempDir dest("metis_fetcher_clean_dest");
  Fixture f;
  const auto target = dest.path / "checkout";
  f.fetcher.fetch_git(repo.dir.path.string(), repo.commit, target);
  EXPECT_TRUE(f.fetcher.git_is_clean(target));
  WriteFile(target / "untracked.txt", "x");
  EXPECT_FALSE(f.fetcher.git_is_clean(target));
  fs::remove(target / "untracked.txt");
  EXPECT_TRUE(f.fetcher.git_is_clean(target));
  WriteFile(target / "a.txt", "changed\n");
  EXPECT_FALSE(f.fetcher.git_is_clean(target));
}

TEST(SourceFetcherTest, RemoveTreeDeletesDirectory) {
  TempDir dir("metis_fetcher_remove");
  const auto target = dir.path / "sub";
  fs::create_directories(target / "nested");
  WriteFile(target / "nested" / "file.txt", "x");
  Fixture f;
  f.fetcher.remove_tree(target);
  EXPECT_FALSE(fs::exists(target));
}

TEST(SourceFetcherTest, HandlesRepoPathWithSpaces) {
  TempGitRepo repo("metis fetcher space");
  Fixture f;
  EXPECT_EQ(f.fetcher.resolve_git_commit(repo.dir.path.string(), "v1"), repo.commit);
  const auto hash = f.fetcher.hash_git_tree(repo.dir.path, repo.commit);
  EXPECT_EQ(hash.size(), 64u);
}

TEST(SourceFetcherTest, HandlesRepoPathWithApostrophe) {
  TempGitRepo repo("metis fetcher's quote");
  Fixture f;
  EXPECT_EQ(f.fetcher.resolve_git_commit(repo.dir.path.string(), "v1"), repo.commit);
  const auto hash = f.fetcher.hash_git_tree(repo.dir.path, repo.commit);
  EXPECT_EQ(hash.size(), 64u);
}

TEST(SourceFetcherTest, FetchUrlCopiesLocalFile) {
  TempDir src("metis_fetcher_url_src");
  TempDir dest("metis_fetcher_url_dest");
  const auto source_file = src.path / "archive.tar.gz";
  WriteFile(source_file, "archive-bytes");
  const std::string url = "file://" + source_file.string();
  const auto dest_file = dest.path / "copied.tar.gz";
  Fixture f;
  f.fetcher.fetch_url(url, dest_file);
  EXPECT_EQ(ReadFile(dest_file), "archive-bytes");
}
