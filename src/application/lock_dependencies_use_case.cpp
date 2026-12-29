#include "metis/application/lock_dependencies_use_case.hpp"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "metis/domain/lockfile.hpp"
#include "metis/generators/deps_cmake_generator.hpp"
#include "metis/infrastructure/toml_lockfile_repository.hpp"

namespace metis::application {

namespace {

std::string url_filename(const std::string& url) {
  const auto slash = url.rfind('/');
  return slash == std::string::npos ? url : url.substr(slash + 1);
}

bool matches_previous(const domain::Lockfile& previous, const domain::config::DependencySpec& dep,
                      std::string_view commit, std::string_view sha256) {
  return std::ranges::any_of(previous.packages, [&](const auto& pkg) {
    return pkg.name == dep.name && pkg.commit == commit && pkg.sha256 == sha256;
  });
}

bool git_cache_reusable(domain::ports::ISourceFetcher& fetcher,
                        domain::ports::IFileSystem& file_system, const std::filesystem::path& dir,
                        const domain::config::DependencySpec& dep, const std::string& commit,
                        const std::optional<domain::Lockfile>& previous) {
  if (!file_system.exists(dir)) {
    return false;
  }
  try {
    if (fetcher.git_head(dir) != commit || !fetcher.git_is_clean(dir)) {
      return false;
    }
    const std::string current_hash = fetcher.hash_git_tree(dir, commit);
    return previous.has_value() && matches_previous(*previous, dep, commit, current_hash);
  } catch (const std::exception&) {
    return false;
  }
}

domain::LockedPackage lock_git_package(domain::ports::ISourceFetcher& fetcher,
                                       domain::ports::IFileSystem& file_system,
                                       const std::filesystem::path& cache_root,
                                       const domain::config::DependencySpec& dep,
                                       const std::optional<domain::Lockfile>& previous,
                                       std::vector<std::string>& messages) {
  domain::LockedPackage pkg;
  pkg.name = dep.name;
  pkg.source = dep.source;
  pkg.url = dep.url;

  const std::string commit = fetcher.resolve_git_commit(dep.url, dep.ref);
  const auto dir = cache_root / (dep.name + "-" + commit.substr(0, 12));
  pkg.ref = dep.ref;
  pkg.commit = commit;

  if (!git_cache_reusable(fetcher, file_system, dir, dep, commit, previous)) {
    if (file_system.exists(dir)) {
      fetcher.remove_tree(dir);
    }
    fetcher.fetch_git(dep.url, commit, dir);
  }
  pkg.sha256 = fetcher.hash_git_tree(dir, commit);
  pkg.path = ".metis/cache/sources/" + dir.filename().string();
  messages.push_back(dep.name + " " + commit.substr(0, 12));
  return pkg;
}

bool url_cache_reusable(domain::ports::ISourceFetcher& fetcher,
                        domain::ports::IFileSystem& file_system, const std::filesystem::path& file,
                        std::string_view expected_sha256) {
  if (!file_system.exists(file)) {
    return false;
  }
  try {
    return fetcher.hash_file(file) == expected_sha256;
  } catch (const std::exception&) {
    return false;
  }
}

domain::LockedPackage lock_url_package(domain::ports::ISourceFetcher& fetcher,
                                       domain::ports::IFileSystem& file_system,
                                       const std::filesystem::path& cache_root,
                                       const domain::config::DependencySpec& dep,
                                       std::vector<std::string>& messages) {
  domain::LockedPackage pkg;
  pkg.name = dep.name;
  pkg.source = dep.source;
  pkg.url = dep.url;

  const auto dir = cache_root / (dep.name + "-" + dep.sha256.substr(0, 12));
  const auto file = dir / url_filename(dep.url);
  pkg.sha256 = dep.sha256;
  pkg.path = ".metis/cache/sources/" + dir.filename().string();

  if (!url_cache_reusable(fetcher, file_system, file, dep.sha256)) {
    if (file_system.exists(dir)) {
      fetcher.remove_tree(dir);
    }
    if (!file_system.create_directories(dir)) {
      throw std::runtime_error("failed to create " + dir.string());
    }
    fetcher.fetch_url(dep.url, file);
    const std::string actual = fetcher.hash_file(file);
    if (actual != dep.sha256) {
      throw std::runtime_error("sha256 mismatch for " + dep.name + ": expected " + dep.sha256 +
                               ", got " + actual);
    }
  }
  messages.push_back(dep.name + " " + dep.sha256.substr(0, 12));
  return pkg;
}

void write_lock_outputs(infrastructure::TomlLockfileRepository& repo,
                        domain::ports::IFileSystem& file_system,
                        const std::filesystem::path& project_root,
                        const std::filesystem::path& lock_path,
                        const std::filesystem::path& cmake_path, const domain::Lockfile& lock) {
  if (!repo.save(lock_path, lock)) {
    throw std::runtime_error("failed to write " + lock_path.string());
  }
  if (!file_system.create_directories(project_root / ".metis") ||
      !file_system.write_file(cmake_path, generators::generate_deps_cmake(lock))) {
    throw std::runtime_error("failed to write " + cmake_path.string());
  }
}

}  // namespace

LockDependenciesUseCase::LockDependenciesUseCase(
    std::unique_ptr<domain::ports::ISourceFetcher> fetcher,
    std::unique_ptr<domain::ports::ITripletDetector> detector,
    std::unique_ptr<domain::ports::IFileSystem> file_system)
    : fetcher_(std::move(fetcher)),
      detector_(std::move(detector)),
      file_system_(std::move(file_system)) {}

LockDependenciesResult LockDependenciesUseCase::execute(const domain::config::ProjectConfig& cfg,
                                                        const std::filesystem::path& project_root) {
  LockDependenciesResult result;
  const auto lock_path = project_root / ".metis.lock";
  const auto cache_root = project_root / ".metis" / "cache" / "sources";
  const auto cmake_path = project_root / ".metis" / "deps.cmake";

  try {
    domain::Lockfile lock;
    lock.version = 1;
    const bool is_c = cfg.language == "c";
    lock.target = detector_->detect(cfg.language, is_c ? cfg.c_standard : cfg.cxx_standard);

    infrastructure::TomlLockfileRepository repo(*file_system_);
    std::optional<domain::Lockfile> previous;
    if (file_system_->exists(lock_path)) {
      previous = repo.load(lock_path);
    }

    if (!file_system_->create_directories(cache_root)) {
      throw std::runtime_error("failed to create " + cache_root.string());
    }

    for (const auto& dep : cfg.dependencies) {
      domain::LockedPackage pkg =
          dep.source == "git"
              ? lock_git_package(*fetcher_, *file_system_, cache_root, dep, previous,
                                 result.messages)
              : lock_url_package(*fetcher_, *file_system_, cache_root, dep, result.messages);
      lock.packages.push_back(std::move(pkg));
    }

    std::ranges::stable_sort(lock.packages,
                             [](const auto& a, const auto& b) { return a.name < b.name; });
    write_lock_outputs(repo, *file_system_, project_root, lock_path, cmake_path, lock);

    result.success = true;
    result.lock_path = lock_path.string();
  } catch (const std::exception& e) {
    result.success = false;
    result.error_message = e.what();
    result.messages.clear();
    result.lock_path.clear();
  }

  return result;
}

}  // namespace metis::application
