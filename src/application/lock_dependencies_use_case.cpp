#include "metis/application/lock_dependencies_use_case.hpp"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "metis/domain/lockfile.hpp"
#include "metis/generators/deps_cmake_generator.hpp"
#include "metis/infrastructure/toml_lockfile_repository.hpp"

namespace metis::application {

namespace {

std::string url_filename(const std::string& url) {
  const auto slash = url.rfind('/');
  return slash == std::string::npos ? url : url.substr(slash + 1);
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
      domain::LockedPackage pkg;
      pkg.name = dep.name;
      pkg.source = dep.source;
      pkg.url = dep.url;

      if (dep.source == "git") {
        const std::string commit = fetcher_->resolve_git_commit(dep.url, dep.ref);
        const auto dir = cache_root / (dep.name + "-" + commit.substr(0, 12));
        pkg.ref = dep.ref;
        pkg.commit = commit;

        bool reuse = false;
        if (file_system_->exists(dir)) {
          try {
            if (fetcher_->git_head(dir) == commit && fetcher_->git_is_clean(dir)) {
              const std::string current_hash = fetcher_->hash_git_tree(dir, commit);
              if (previous.has_value()) {
                for (const auto& old_pkg : previous->packages) {
                  if (old_pkg.name == dep.name && old_pkg.commit == commit &&
                      old_pkg.sha256 == current_hash) {
                    reuse = true;
                    break;
                  }
                }
              }
            }
          } catch (const std::exception&) {
            reuse = false;
          }
        }
        if (!reuse) {
          if (file_system_->exists(dir)) {
            fetcher_->remove_tree(dir);
          }
          fetcher_->fetch_git(dep.url, commit, dir);
        }
        pkg.sha256 = fetcher_->hash_git_tree(dir, commit);
        pkg.path = ".metis/cache/sources/" + dir.filename().string();
        result.messages.push_back(dep.name + " " + commit.substr(0, 12));
      } else {
        const auto dir = cache_root / (dep.name + "-" + dep.sha256.substr(0, 12));
        const auto file = dir / url_filename(dep.url);
        pkg.sha256 = dep.sha256;
        pkg.path = ".metis/cache/sources/" + dir.filename().string();

        bool reuse = false;
        if (file_system_->exists(file)) {
          try {
            reuse = fetcher_->hash_file(file) == dep.sha256;
          } catch (const std::exception&) {
            reuse = false;
          }
        }
        if (!reuse) {
          if (file_system_->exists(dir)) {
            fetcher_->remove_tree(dir);
          }
          if (!file_system_->create_directories(dir)) {
            throw std::runtime_error("failed to create " + dir.string());
          }
          fetcher_->fetch_url(dep.url, file);
          const std::string actual = fetcher_->hash_file(file);
          if (actual != dep.sha256) {
            throw std::runtime_error("sha256 mismatch for " + dep.name + ": expected " +
                                     dep.sha256 + ", got " + actual);
          }
        }
        result.messages.push_back(dep.name + " " + dep.sha256.substr(0, 12));
      }
      lock.packages.push_back(std::move(pkg));
    }

    std::stable_sort(lock.packages.begin(), lock.packages.end(),
                     [](const auto& a, const auto& b) { return a.name < b.name; });

    if (!repo.save(lock_path, lock)) {
      throw std::runtime_error("failed to write " + lock_path.string());
    }
    if (!file_system_->create_directories(project_root / ".metis") ||
        !file_system_->write_file(cmake_path, generators::generate_deps_cmake(lock))) {
      throw std::runtime_error("failed to write " + cmake_path.string());
    }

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
