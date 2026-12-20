#ifndef METIS_DOMAIN_LOCKFILE_HPP
#define METIS_DOMAIN_LOCKFILE_HPP

#include <string>
#include <vector>

#include "metis/domain/triplet.hpp"

namespace metis::domain {

struct LockedPackage {
  std::string name;
  std::string source;
  std::string url;
  std::string ref;
  std::string commit;
  std::string sha256;
  std::string path;
};

// Deterministic lockfile written by `metis deps lock`.
struct Lockfile {
  int version = 1;
  Triplet target;
  std::vector<LockedPackage> packages;

  [[nodiscard]] std::string to_toml() const;
};

}  // namespace metis::domain

#endif  // METIS_DOMAIN_LOCKFILE_HPP
