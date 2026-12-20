#include <gtest/gtest.h>

#include <map>
#include <set>
#include <stdexcept>
#include <string>

#include "metis/domain/ports/shell_executor.hpp"
#include "metis/domain/triplet.hpp"
#include "metis/infrastructure/posix_triplet_detector.hpp"

namespace {

using metis::domain::ports::CapturedResult;
using metis::domain::ports::IShellExecutor;

struct FakeShell : IShellExecutor {
  std::map<std::string, CapturedResult> results_;

  std::string exec(const std::string& command) override {
    auto found = results_.find(command);
    return found != results_.end() ? found->second.output_ : "";
  }
  CapturedResult exec_captured(const std::string& command) override {
    auto found = results_.find(command);
    if (found != results_.end()) {
      return found->second;
    }
    return {.exit_code_ = 127, .output_ = ""};
  }
  bool command_exists(const std::string& command) override { return results_.contains(command); }
};

FakeShell MakeLinuxShell(std::string ldd_output, int ldd_exit = 0) {
  FakeShell shell;
  shell.results_["uname -s"] = {.exit_code_ = 0, .output_ = "Linux\n"};
  shell.results_["uname -m"] = {.exit_code_ = 0, .output_ = "x86_64\n"};
  shell.results_["ldd --version"] = {.exit_code_ = ldd_exit, .output_ = std::move(ldd_output)};
  return shell;
}

TEST(TripletTest, RenderJoinsFields) {
  metis::domain::Triplet t{
      .os = "linux", .arch = "x86_64", .libc = "glibc", .crt = "dynamic", .standard = "20"};
  EXPECT_EQ(t.render(), "linux-x86_64-glibc-dynamic-cxx20");
}

TEST(TripletTest, RenderCStandard) {
  metis::domain::Triplet t{.os = "linux",
                           .arch = "x86_64",
                           .libc = "glibc",
                           .crt = "dynamic",
                           .language = "c",
                           .standard = "17"};
  EXPECT_EQ(t.render(), "linux-x86_64-glibc-dynamic-c17");
}

TEST(PosixTripletDetectorTest, DetectsGlibcOnLinux) {
  FakeShell shell = MakeLinuxShell("ldd (GNU libc) 2.39\n");
  metis::infrastructure::PosixTripletDetector detector(shell);
  const auto t = detector.detect("cpp", "20");
  EXPECT_EQ(t.os, "linux");
  EXPECT_EQ(t.arch, "x86_64");
  EXPECT_EQ(t.libc, "glibc");
  EXPECT_EQ(t.crt, "dynamic");
  EXPECT_EQ(t.standard, "20");
}

TEST(PosixTripletDetectorTest, DetectsMuslAsStatic) {
  FakeShell shell = MakeLinuxShell("musl libc (x86_64)\n");
  metis::infrastructure::PosixTripletDetector detector(shell);
  const auto t = detector.detect("cpp", "17");
  EXPECT_EQ(t.libc, "musl");
  EXPECT_EQ(t.crt, "static");
  EXPECT_EQ(t.standard, "17");
}

TEST(PosixTripletDetectorTest, DetectsDarwin) {
  FakeShell shell;
  shell.results_["uname -s"] = {.exit_code_ = 0, .output_ = "Darwin\n"};
  shell.results_["uname -m"] = {.exit_code_ = 0, .output_ = "arm64\n"};
  metis::infrastructure::PosixTripletDetector detector(shell);
  const auto t = detector.detect("cpp", "20");
  EXPECT_EQ(t.os, "macos");
  EXPECT_EQ(t.arch, "arm64");
  EXPECT_EQ(t.libc, "darwin");
  EXPECT_EQ(t.crt, "dynamic");
}

TEST(PosixTripletDetectorTest, FallsBackToMuslLoaderWhenLddMissing) {
  FakeShell shell = MakeLinuxShell("", 127);
  shell.results_["ls /lib/ld-musl-*.so.1 2>/dev/null"] = {.exit_code_ = 0,
                                                          .output_ = "/lib/ld-musl-x86_64.so.1\n"};
  metis::infrastructure::PosixTripletDetector detector(shell);
  const auto t = detector.detect("cpp", "20");
  EXPECT_EQ(t.libc, "musl");
  EXPECT_EQ(t.crt, "static");
}

TEST(PosixTripletDetectorTest, DetectsCStandard) {
  FakeShell shell = MakeLinuxShell("ldd (GNU libc) 2.39\n");
  metis::infrastructure::PosixTripletDetector detector(shell);
  const auto t = detector.detect("c", "17");
  EXPECT_EQ(t.language, "c");
  EXPECT_EQ(t.standard, "17");
  EXPECT_EQ(t.render(), "linux-x86_64-glibc-dynamic-c17");
}

TEST(PosixTripletDetectorTest, RejectsUnsupportedLanguage) {
  FakeShell shell = MakeLinuxShell("ldd (GNU libc) 2.39\n");
  metis::infrastructure::PosixTripletDetector detector(shell);
  EXPECT_THROW((void)detector.detect("rust", "17"), std::runtime_error);
}

TEST(PosixTripletDetectorTest, RejectsUnsupportedPlatform) {
  FakeShell shell;
  shell.results_["uname -s"] = {.exit_code_ = 0, .output_ = "FreeBSD\n"};
  shell.results_["uname -m"] = {.exit_code_ = 0, .output_ = "amd64\n"};
  metis::infrastructure::PosixTripletDetector detector(shell);
  EXPECT_THROW((void)detector.detect("cpp", "20"), std::runtime_error);
}

}  // namespace
