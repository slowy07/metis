#ifndef METIS_INFRASTRUCTURE_GIT_SOURCE_FETCHER_HPP
#define METIS_INFRASTRUCTURE_GIT_SOURCE_FETCHER_HPP

#include <filesystem>
#include <string>

#include "metis/domain/ports/shell_executor.hpp"
#include "metis/domain/ports/source_fetcher.hpp"

namespace metis::infrastructure {

class GitSourceFetcher final : public domain::ports::ISourceFetcher {
 public:
  explicit GitSourceFetcher(domain::ports::IShellExecutor& shell);

  std::string resolve_git_commit(const std::string& url, const std::string& ref) override;
  void fetch_git(const std::string& url, const std::string& commit,
                 const std::filesystem::path& dest) override;
  void fetch_url(const std::string& url, const std::filesystem::path& dest_file) override;
  std::string hash_git_tree(const std::filesystem::path& repo, const std::string& commit) override;
  std::string hash_file(const std::filesystem::path& file) override;
  std::string git_head(const std::filesystem::path& repo) override;
  bool git_is_clean(const std::filesystem::path& repo) override;
  void remove_tree(const std::filesystem::path& path) override;

 private:
  domain::ports::IShellExecutor& shell_;
};

}  // namespace metis::infrastructure

#endif  // METIS_INFRASTRUCTURE_GIT_SOURCE_FETCHER_HPP
