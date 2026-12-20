#ifndef METIS_DOMAIN_PORTS_SOURCE_FETCHER_HPP
#define METIS_DOMAIN_PORTS_SOURCE_FETCHER_HPP

#include <filesystem>
#include <string>

namespace metis::domain::ports {

// Fetches and verifies dependency sources (git repositories and URLs).
struct ISourceFetcher {
  virtual ~ISourceFetcher() = default;

  virtual std::string resolve_git_commit(const std::string& url, const std::string& ref) = 0;
  virtual void fetch_git(const std::string& url, const std::string& commit,
                         const std::filesystem::path& dest) = 0;
  virtual void fetch_url(const std::string& url, const std::filesystem::path& dest_file) = 0;
  virtual std::string hash_git_tree(const std::filesystem::path& repo,
                                    const std::string& commit) = 0;
  virtual std::string hash_file(const std::filesystem::path& file) = 0;
  virtual std::string git_head(const std::filesystem::path& repo) = 0;
  virtual bool git_is_clean(const std::filesystem::path& repo) = 0;
  virtual void remove_tree(const std::filesystem::path& path) = 0;
};

}  // namespace metis::domain::ports

#endif  // METIS_DOMAIN_PORTS_SOURCE_FETCHER_HPP
