#ifndef METIS_DOMAIN_TRIPLET_HPP
#define METIS_DOMAIN_TRIPLET_HPP

#include <fmt/format.h>

#include <string>

namespace metis::domain {

// Target description of a build: OS, architecture, libc, C runtime, C++ standard.
struct Triplet {
  std::string os;
  std::string arch;
  std::string libc;
  std::string crt;
  std::string cxx_standard;

  [[nodiscard]] std::string render() const {
    return fmt::format("{}-{}-{}-{}-cxx{}", os, arch, libc, crt, cxx_standard);
  }
};

}  // namespace metis::domain

#endif  // METIS_DOMAIN_TRIPLET_HPP
