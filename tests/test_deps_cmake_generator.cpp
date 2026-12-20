#include <gtest/gtest.h>

#include <string>

#include "metis/domain/lockfile.hpp"
#include "metis/generators/deps_cmake_generator.hpp"

namespace {

metis::domain::Lockfile SampleLock() {
  metis::domain::Lockfile lock;
  lock.target = {
      .os = "linux", .arch = "x86_64", .libc = "glibc", .crt = "dynamic", .cxx_standard = "20"};
  lock.packages = {{.name = "zlib",
                    .source = "url",
                    .url = "https://zlib.net/zlib-1.3.1.tar.gz",
                    .sha256 = "9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23",
                    .path = ".metis/cache/sources/zlib-9a93b2b7dfda"},
                   {.name = "fmt",
                    .source = "git",
                    .url = "https://github.com/fmtlib/fmt.git",
                    .ref = "11.0.2",
                    .commit = "e69e5f977d458f2650bb346dadf2ad30c5320281",
                    .sha256 = "1111111111111111111111111111111111111111111111111111111111111111",
                    .path = ".metis/cache/sources/fmt-e69e5f977d45"}};
  return lock;
}

}  // namespace

TEST(DepsCmakeTest, GitPackageUsesSourceDir) {
  const auto text = metis::generators::generate_deps_cmake(SampleLock());
  EXPECT_NE(text.find("include(FetchContent)"), std::string::npos);
  EXPECT_NE(text.find("FetchContent_Declare(fmt SOURCE_DIR "
                      "\"${CMAKE_SOURCE_DIR}/.metis/cache/sources/fmt-e69e5f977d45\")"),
            std::string::npos);
  EXPECT_NE(text.find("FetchContent_MakeAvailable(fmt)"), std::string::npos);
}

TEST(DepsCmakeTest, UrlPackageUsesCachedArchiveWithHash) {
  const auto text = metis::generators::generate_deps_cmake(SampleLock());
  EXPECT_NE(
      text.find(
          "FetchContent_Declare(zlib URL "
          "\"${CMAKE_SOURCE_DIR}/.metis/cache/sources/zlib-9a93b2b7dfda/"
          "zlib-1.3.1.tar.gz\" "
          "URL_HASH SHA256=9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23)"),
      std::string::npos);
  EXPECT_NE(text.find("FetchContent_MakeAvailable(zlib)"), std::string::npos);
  EXPECT_LT(text.find("fmt"), text.find("zlib"));
}

TEST(DepsCmakeTest, EscapesSpecialCharactersInUrlFilename) {
  auto lock = SampleLock();
  lock.packages.at(0).url = "https://example.com/weird\"name.tar.gz";
  const auto text = metis::generators::generate_deps_cmake(lock);
  EXPECT_NE(text.find("weird\\\"name.tar.gz"), std::string::npos);
}
