#include "metis/infrastructure/posix_triplet_detector.hpp"

#include <stdexcept>
#include <string>

#include "metis/domain/triplet.hpp"

namespace metis::infrastructure {

namespace {

std::string trim(std::string value) {
  const auto begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return "";
  }
  const auto end = value.find_last_not_of(" \t\r\n");
  return value.substr(begin, end - begin + 1);
}

}  // namespace

PosixTripletDetector::PosixTripletDetector(domain::ports::IShellExecutor& shell) : shell_(shell) {}

domain::Triplet PosixTripletDetector::detect(std::string_view language,
                                             std::string_view standard) const {
  if (language != "c" && language != "cpp") {
    throw std::runtime_error("unsupported language: " + std::string(language));
  }
  domain::Triplet triplet;
  triplet.language = std::string(language);
  triplet.standard = std::string(standard);

  const std::string system = trim(shell_.exec_captured("uname -s").output_);
  triplet.arch = trim(shell_.exec_captured("uname -m").output_);

  if (system == "Linux") {
    triplet.os = "linux";
    const auto ldd = shell_.exec_captured("ldd --version");
    if (ldd.exit_code_ != 0) {
      const auto loader = shell_.exec_captured("ls /lib/ld-musl-*.so.1 2>/dev/null");
      const bool musl = loader.exit_code_ == 0 && !trim(loader.output_).empty();
      triplet.libc = musl ? "musl" : "glibc";
      triplet.crt = musl ? "static" : "dynamic";
    } else if (ldd.output_.find("musl") != std::string::npos) {
      triplet.libc = "musl";
      triplet.crt = "static";
    } else {
      triplet.libc = "glibc";
      triplet.crt = "dynamic";
    }
    return triplet;
  }

  if (system == "Darwin") {
    triplet.os = "macos";
    triplet.libc = "darwin";
    triplet.crt = "dynamic";
    return triplet;
  }

  throw std::runtime_error("unsupported platform: " + system);
}

}  // namespace metis::infrastructure
