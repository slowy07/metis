#include "metis/application/verify_dependencies_use_case.hpp"

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "metis/domain/lockfile.hpp"
#include "metis/infrastructure/toml_lockfile_repository.hpp"

namespace metis::application {

namespace {

std::string url_filename(const std::string& url) {
  const auto slash = url.rfind('/');
  return slash == std::string::npos ? url : url.substr(slash + 1);
}

}  // namespace

VerifyDependenciesUseCase::VerifyDependenciesUseCase(
    std::unique_ptr<domain::ports::ISourceFetcher> fetcher,
    std::unique_ptr<domain::ports::ITripletDetector> detector,
    std::unique_ptr<domain::ports::IFileSystem> file_system)
    : fetcher_(std::move(fetcher)),
      detector_(std::move(detector)),
      file_system_(std::move(file_system)) {}

VerifyDependenciesResult VerifyDependenciesUseCase::execute(
    const domain::config::ProjectConfig& cfg, const std::filesystem::path& project_root) {
  VerifyDependenciesResult result;
  const auto lock_path = project_root / ".metis.lock";

  domain::Lockfile lock;
  try {
    infrastructure::TomlLockfileRepository repo(*file_system_);
    lock = repo.load(lock_path);
  } catch (const std::exception& e) {
    result.issues.push_back("cannot read lockfile: " + std::string(e.what()) +
                            " (run `metis deps lock`)");
    result.success = false;
    return result;
  }

  try {
    const std::string expected_triplet = lock.target.render();
    const bool is_c = cfg.language == "c";
    const std::string actual_triplet =
        detector_->detect(cfg.language, is_c ? cfg.c_standard : cfg.cxx_standard).render();
    if (expected_triplet != actual_triplet) {
      result.issues.push_back("target triplet mismatch: lock has " + expected_triplet +
                              ", current is " + actual_triplet);
    }
  } catch (const std::exception& e) {
    result.issues.push_back(std::string("cannot detect target triplet: ") + e.what());
  }

  std::map<std::string, const domain::config::DependencySpec*> manifest_by_name;
  std::set<std::string> manifest_names;
  for (const auto& dep : cfg.dependencies) {
    manifest_names.insert(dep.name);
    manifest_by_name[dep.name] = &dep;
  }
  std::set<std::string> lock_names;
  for (const auto& pkg : lock.packages) {
    lock_names.insert(pkg.name);
  }
  for (const auto& name : manifest_names) {
    if (!lock_names.contains(name)) {
      result.issues.push_back("dependency `" + name +
                              "` is declared in manifest but missing from lock (run `metis deps "
                              "lock`)");
    }
  }
  for (const auto& name : lock_names) {
    if (!manifest_names.contains(name)) {
      result.issues.push_back("package `" + name + "` is locked but not declared in manifest");
    }
  }

  for (const auto& pkg : lock.packages) {
    if (auto found = manifest_by_name.find(pkg.name); found != manifest_by_name.end()) {
      const auto& dep = *found->second;
      if (pkg.source != dep.source) {
        result.issues.push_back("package `" + pkg.name + "`: source in lock `" + pkg.source +
                                "` does not match manifest `" + dep.source + "`");
      }
      if (pkg.url != dep.url) {
        result.issues.push_back("package `" + pkg.name + "`: url in lock `" + pkg.url +
                                "` does not match manifest `" + dep.url + "`");
      }
      if (dep.source == "git" && pkg.ref != dep.ref) {
        result.issues.push_back("package `" + pkg.name + "`: ref in lock `" + pkg.ref +
                                "` does not match manifest `" + dep.ref + "`");
      }
      if (dep.source == "url" && pkg.sha256 != dep.sha256) {
        result.issues.push_back("package `" + pkg.name + "`: sha256 in lock `" + pkg.sha256 +
                                "` does not match manifest `" + dep.sha256 + "`");
      }
    }
  }

  for (const auto& pkg : lock.packages) {
    const auto cache_path = project_root / pkg.path;
    if (!file_system_->exists(cache_path)) {
      result.issues.push_back("package `" + pkg.name + "`: missing cache entry at " + pkg.path);
      continue;
    }
    try {
      if (pkg.source == "git") {
        const std::string head = fetcher_->git_head(cache_path);
        if (head != pkg.commit) {
          result.issues.push_back("package `" + pkg.name + "`: cache is at commit " + head +
                                  ", expected " + pkg.commit);
        }
        if (!fetcher_->git_is_clean(cache_path)) {
          result.issues.push_back("package `" + pkg.name + "`: cache worktree is dirty at " +
                                  pkg.path);
        }
        const std::string actual = fetcher_->hash_git_tree(cache_path, pkg.commit);
        if (actual != pkg.sha256) {
          result.issues.push_back("package `" + pkg.name + "`: sha256 mismatch: expected " +
                                  pkg.sha256 + ", got " + actual);
        }
      } else {
        const auto file = cache_path / url_filename(pkg.url);
        if (!file_system_->exists(file)) {
          result.issues.push_back("package `" + pkg.name + "`: missing cached file " +
                                  file.string());
          continue;
        }
        const std::string actual = fetcher_->hash_file(file);
        if (actual != pkg.sha256) {
          result.issues.push_back("package `" + pkg.name + "`: sha256 mismatch: expected " +
                                  pkg.sha256 + ", got " + actual);
        }
      }
    } catch (const std::exception& e) {
      result.issues.push_back("package `" + pkg.name + "`: " + e.what());
    }
  }

  result.success = result.issues.empty();
  return result;
}

}  // namespace metis::application
