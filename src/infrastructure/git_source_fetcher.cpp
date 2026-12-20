#include "metis/infrastructure/git_source_fetcher.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <stdexcept>
#include <string>

#include "metis/util.hpp"

namespace metis::infrastructure {

namespace {

std::string trim(const std::string& value) {
  const auto begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return "";
  }
  const auto end = value.find_last_not_of(" \t\r\n");
  return value.substr(begin, end - begin + 1);
}

bool is_hex_char(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }

bool is_sha40(const std::string& value) {
  return value.size() == 40 && std::all_of(value.begin(), value.end(), is_hex_char);
}

std::string first_sha256(const std::string& output) {
  std::string current;
  for (char c : output) {
    if (is_hex_char(c)) {
      current += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if (current.size() == 64) {
        return current;
      }
    } else {
      current.clear();
    }
  }
  throw std::runtime_error("no SHA-256 digest in command output");
}

std::string hasher(domain::ports::IShellExecutor& shell) {
  if (shell.command_exists("sha256sum")) {
    return "sha256sum";
  }
  if (shell.command_exists("shasum")) {
    return "shasum -a 256";
  }
  throw std::runtime_error("no SHA-256 tool found (need sha256sum or shasum)");
}

std::map<std::string, std::string> parse_ls_remote(const std::string& output) {
  std::map<std::string, std::string> refs;
  size_t pos = 0;
  while (pos < output.size()) {
    auto end = output.find('\n', pos);
    if (end == std::string::npos) {
      end = output.size();
    }
    const std::string line = trim(output.substr(pos, end - pos));
    pos = end + 1;
    const auto tab = line.find('\t');
    if (tab == std::string::npos) {
      continue;
    }
    refs[line.substr(tab + 1)] = line.substr(0, tab);
  }
  return refs;
}

}  // namespace

GitSourceFetcher::GitSourceFetcher(domain::ports::IShellExecutor& shell) : shell_(shell) {}

std::string GitSourceFetcher::resolve_git_commit(const std::string& url, const std::string& ref) {
  if (is_sha40(ref)) {
    return ref;
  }
  const auto result = shell_.exec_captured("git ls-remote " + util::shell_escape(url));
  if (result.exit_code_ != 0) {
    throw std::runtime_error("git ls-remote failed for " + url + ": " + result.output_);
  }
  const auto refs = parse_ls_remote(result.output_);
  const std::string candidates[] = {"refs/tags/" + ref + "^{}", "refs/tags/" + ref,
                                    "refs/heads/" + ref};
  for (const auto& candidate : candidates) {
    if (auto found = refs.find(candidate); found != refs.end()) {
      return found->second;
    }
  }
  throw std::runtime_error("cannot resolve ref '" + ref + "' in " + url);
}

void GitSourceFetcher::fetch_git(const std::string& url, const std::string& commit,
                                 const std::filesystem::path& dest) {
  const auto clone = shell_.exec_captured("git clone --quiet " + util::shell_escape(url) + " " +
                                          util::shell_escape(dest.string()));
  if (clone.exit_code_ != 0) {
    throw std::runtime_error("git clone failed for " + url + ": " + clone.output_);
  }
  const auto checkout = shell_.exec_captured("git -C " + util::shell_escape(dest.string()) +
                                             " checkout --quiet " + util::shell_escape(commit));
  if (checkout.exit_code_ != 0) {
    throw std::runtime_error("git checkout failed for " + commit + ": " + checkout.output_);
  }
}

void GitSourceFetcher::fetch_url(const std::string& url, const std::filesystem::path& dest_file) {
  const auto result = shell_.exec_captured("curl -fsSL " + util::shell_escape(url) + " -o " +
                                           util::shell_escape(dest_file.string()));
  if (result.exit_code_ != 0) {
    throw std::runtime_error("download failed for " + url + ": " + result.output_);
  }
}

std::string GitSourceFetcher::hash_git_tree(const std::filesystem::path& repo,
                                            const std::string& commit) {
  const auto result =
      shell_.exec_captured("git -C " + util::shell_escape(repo.string()) + " archive " +
                           util::shell_escape(commit) + " | " + hasher(shell_));
  if (result.exit_code_ != 0) {
    throw std::runtime_error("git archive failed for " + commit + ": " + result.output_);
  }
  return first_sha256(result.output_);
}

std::string GitSourceFetcher::hash_file(const std::filesystem::path& file) {
  const auto result =
      shell_.exec_captured(hasher(shell_) + " " + util::shell_escape(file.string()));
  if (result.exit_code_ != 0) {
    throw std::runtime_error("hashing failed for " + file.string() + ": " + result.output_);
  }
  return first_sha256(result.output_);
}

std::string GitSourceFetcher::git_head(const std::filesystem::path& repo) {
  const auto result =
      shell_.exec_captured("git -C " + util::shell_escape(repo.string()) + " rev-parse HEAD");
  if (result.exit_code_ != 0) {
    throw std::runtime_error("git rev-parse failed in " + repo.string() + ": " + result.output_);
  }
  return trim(result.output_);
}

bool GitSourceFetcher::git_is_clean(const std::filesystem::path& repo) {
  const auto result =
      shell_.exec_captured("git -C " + util::shell_escape(repo.string()) + " status --porcelain");
  return result.exit_code_ == 0 && trim(result.output_).empty();
}

void GitSourceFetcher::remove_tree(const std::filesystem::path& path) {
  const auto result = shell_.exec_captured("rm -rf " + util::shell_escape(path.string()));
  if (result.exit_code_ != 0) {
    throw std::runtime_error("failed to remove " + path.string() + ": " + result.output_);
  }
}

}  // namespace metis::infrastructure
