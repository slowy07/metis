#include "metis/infrastructure/toml_lockfile_repository.hpp"

#include <stdexcept>
#include <string>
#include <toml++/toml.hpp>

namespace metis::infrastructure {

namespace {

std::string get_string(const toml::table& tbl, std::string_view key) {
  if (const auto* node = tbl.get(key)) {
    if (const auto* val = node->as_string()) {
      return std::string(val->get());
    }
  }
  return "";
}

}  // namespace

TomlLockfileRepository::TomlLockfileRepository(domain::ports::IFileSystem& fs) : fs_(fs) {}

domain::Lockfile TomlLockfileRepository::load(const std::filesystem::path& path) const {
  if (!fs_.exists(path)) {
    throw std::runtime_error("lock file not found: " + path.string());
  }

  toml::table tbl;
  try {
    tbl = toml::parse(fs_.read_file(path), path.string());
  } catch (const toml::parse_error& error_parsing) {
    throw std::runtime_error("lockfile parse error at line " +
                             std::to_string(error_parsing.source().begin.line) + ": " +
                             std::string(error_parsing.description()));
  }

  const auto version = tbl["version"].value_or(0);
  if (version != 1) {
    throw std::runtime_error("unsupported lockfile version: " + std::to_string(version));
  }

  const auto* target_tbl = tbl["target"].as_table();
  if (target_tbl == nullptr) {
    throw std::runtime_error("lockfile missing [target]");
  }

  domain::Lockfile lock;
  lock.version = static_cast<int>(version);
  lock.target.os = get_string(*target_tbl, "os");
  lock.target.arch = get_string(*target_tbl, "arch");
  lock.target.libc = get_string(*target_tbl, "libc");
  lock.target.crt = get_string(*target_tbl, "crt");
  lock.target.language = get_string(*target_tbl, "language");
  if (lock.target.language.empty()) {
    lock.target.language = "cpp";
  }
  if (lock.target.language == "c") {
    lock.target.standard = get_string(*target_tbl, "c_standard");
  } else {
    lock.target.standard = get_string(*target_tbl, "cxx_standard");
  }

  if (const auto* packages = tbl["package"].as_array()) {
    for (const auto& item : *packages) {
      const auto* pkg_tbl = item.as_table();
      if (pkg_tbl == nullptr) {
        continue;
      }
      domain::LockedPackage pkg;
      pkg.name = get_string(*pkg_tbl, "name");
      pkg.source = get_string(*pkg_tbl, "source");
      pkg.url = get_string(*pkg_tbl, "url");
      pkg.ref = get_string(*pkg_tbl, "ref");
      pkg.commit = get_string(*pkg_tbl, "commit");
      pkg.sha256 = get_string(*pkg_tbl, "sha256");
      pkg.path = get_string(*pkg_tbl, "path");
      lock.packages.push_back(std::move(pkg));
    }
  }

  return lock;
}

bool TomlLockfileRepository::save(const std::filesystem::path& path,
                                  const domain::Lockfile& lock) const {
  return fs_.write_file(path, lock.to_toml());
}

}  // namespace metis::infrastructure
