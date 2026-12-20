#ifndef METIS_DOMAIN_TRIPLET_HPP
#define METIS_DOMAIN_TRIPLET_HPP

#include <string>

namespace metis::domain {

// Target description of a build: OS, architecture, libc, C runtime, language, standard.
struct Triplet {
  std::string os;
  std::string arch;
  std::string libc;
  std::string crt;
  std::string language = "cpp";
  std::string standard;

  [[nodiscard]] std::string render() const {
    return os + "-" + arch + "-" + libc + "-" + crt + "-" + (language == "c" ? "c" : "cxx") +
           standard;
  }
};

}  // namespace metis::domain

#endif  // METIS_DOMAIN_TRIPLET_HPP
