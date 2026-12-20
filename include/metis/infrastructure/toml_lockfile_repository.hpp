#ifndef METIS_INFRASTRUCTURE_TOML_LOCKFILE_REPOSITORY_HPP
#define METIS_INFRASTRUCTURE_TOML_LOCKFILE_REPOSITORY_HPP

#include <filesystem>

#include "metis/domain/lockfile.hpp"
#include "metis/domain/ports/file_system.hpp"

namespace metis::infrastructure {

class TomlLockfileRepository {
 public:
  explicit TomlLockfileRepository(domain::ports::IFileSystem& fs);

  [[nodiscard]] domain::Lockfile load(const std::filesystem::path& path) const;
  [[nodiscard]] bool save(const std::filesystem::path& path, const domain::Lockfile& lock) const;

 private:
  domain::ports::IFileSystem& fs_;
};

}  // namespace metis::infrastructure

#endif  // METIS_INFRASTRUCTURE_TOML_LOCKFILE_REPOSITORY_HPP
