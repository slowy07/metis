#include "metis/application/init_use_case.hpp"

#include <fmt/format.h>

#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

#include "metis/domain/config.hpp"
#include "metis/domain/lockfile.hpp"
#include "metis/generators/clang_format_generator.hpp"
#include "metis/generators/clang_tidy_generator.hpp"
#include "metis/generators/cmake_generator.hpp"
#include "metis/generators/conan_generator.hpp"
#include "metis/infrastructure/toml_lockfile_repository.hpp"

namespace metis::application {

// Creates an InitUseCase with ownership of its dependencies.
// config_repo is used for find_git_root() to resolve relative paths.
// file_system is used for all file writes (config, .clang-format, etc.)
InitUseCase::InitUseCase(std::unique_ptr<infrastructure::TomlConfigRepository> config_repo,
                         std::unique_ptr<domain::ports::IFileSystem> file_system,
                         std::unique_ptr<domain::ports::ITripletDetector> detector)
    : config_repo_(std::move(config_repo)),
      file_system_(std::move(file_system)),
      detector_(std::move(detector)) {}

// Main entry point for project initialization.
//
// Generates configuration files based on InitOptions:
//   1. .metis.toml  - always (main config)
//   2. .clang-format        - always (formatter config)
//   3. .clang-tidy          - if --enable-clang-tidy
//   4. src/main.cpp         - if --generate-src (default with --enable-cmake)
//   5. CMakeLists.txt       - if --enable-cmake
//   6. conanfile.py         - if --enable-conan (requires --enable-cmake)
//
// Each file write is independent; failure on one doesn't prevent others.
// The result struct accumulates paths and any error messages.
namespace {

// Writes content to path; on failure fills result.error_message.
bool write_or_fail(metis::domain::ports::IFileSystem& fs, InitResult& result,
                   const std::filesystem::path& path, const std::string& content) {
  if (fs.write_file(path, content)) {
    return true;
  }
  result.error_message = "Failed to create " + path.string();
  return false;
}

// Generates content via make_content and writes it; generator exceptions and
// write failures both land in result.error_message.
template <typename Make>
bool generate_and_write(metis::domain::ports::IFileSystem& fs, InitResult& result,
                        const std::filesystem::path& path, const char* what,
                        const Make& make_content) {
  try {
    return write_or_fail(fs, result, path, make_content());
  } catch (const std::exception& e) {
    result.error_message = std::string("Failed to generate ") + what + ": " + e.what();
    return false;
  }
}

std::string build_project_config(const InitOptions& opts, const std::string& project_name,
                                 const std::filesystem::path& repo_root, std::string& language,
                                 std::string& c_standard) {
  const std::string normalized_language = domain::config::normalize_language(opts.language);
  language = normalized_language.empty() ? "cpp" : normalized_language;
  const std::string normalized_c_standard =
      domain::config::normalize_c_standard(opts.cmake_c_standard);
  c_standard = normalized_c_standard.empty() ? "17" : normalized_c_standard;
  const std::string normalized_compiler_c_standard =
      domain::config::normalize_c_standard(opts.compiler_c_standard);
  const std::string compiler_c_standard =
      normalized_compiler_c_standard.empty() ? "17" : normalized_compiler_c_standard;

  std::string config_content;
  if (opts.enable_clang_tidy) {
    config_content = domain::config::generate_default_config_with_tidy(
        project_name, opts.style, opts.tidy_preset, repo_root, "20", language, c_standard);
  } else {
    config_content = domain::config::generate_default_config(project_name, opts.style, repo_root,
                                                             "20", language, c_standard);
  }
  if (opts.enable_compiler_checks) {
    config_content += domain::config::generate_compiler_checks(
        opts.compiler, opts.compiler_cpp_standard, opts.compiler_warnings, opts.compiler_werror,
        opts.compiler_debug_and_release, language, compiler_c_standard);
  }
  if (opts.enable_security_checks) {
    config_content += domain::config::generate_security_checks_config();
  }
  return config_content;
}

bool scaffold_lockfile(metis::domain::ports::IFileSystem& fs,
                       metis::domain::ports::ITripletDetector& detector,
                       const std::filesystem::path& cwd, const std::string& language, bool is_c,
                       const std::string& c_standard, const std::string& cmake_cpp_standard,
                       InitResult& result) {
  try {
    const auto normalized = domain::config::normalize_cxx_standard(cmake_cpp_standard);
    const std::string cxx_standard = normalized.empty() ? "20" : normalized;
    domain::Lockfile lock;
    lock.version = 1;
    lock.target = detector.detect(language, is_c ? c_standard : cxx_standard);
    const auto lock_path = cwd / ".metis.lock";
    infrastructure::TomlLockfileRepository lock_repo(fs);
    if (!lock_repo.save(lock_path, lock)) {
      result.error_message = "Failed to create " + lock_path.string();
      return false;
    }
    result.lockfile_path = lock_path.string();

    const auto cache_dir = cwd / ".metis" / "cache";
    const auto sources_dir = cache_dir / "sources";
    if (!fs.create_directories(sources_dir)) {
      result.error_message = "Failed to create " + sources_dir.string();
      return false;
    }
    return write_or_fail(fs, result, cache_dir / ".gitignore", "*\n!.gitignore\n");
  } catch (const std::exception& e) {
    result.error_message = std::string("Failed to scaffold dependency lock: ") + e.what();
    return false;
  }
}

bool write_source_file(metis::domain::ports::IFileSystem& fs, InitResult& result,
                       const std::filesystem::path& cwd, bool is_c) {
  const auto src_dir = cwd / "src";
  try {
    if (!fs.exists(src_dir) && !fs.create_directories(src_dir)) {
      result.error_message = "Failed to create src/ directory";
      return false;
    }
  } catch (const std::exception& e) {
    result.error_message = std::string("Failed to create src/ directory: ") + e.what();
    return false;
  }

  const auto main_path = src_dir / (is_c ? "main.c" : "main.cpp");
  constexpr std::string_view main_cpp_content = R"(#include <iostream>

int main() {
    std::cout << "metis says wello" << std::endl;
    return 0;
}
  )";
  constexpr std::string_view main_c_content = R"(#include <stdio.h>

int main(void) {
    puts("metis says wello");
    return 0;
}
)";
  const std::string main_content(is_c ? main_c_content : main_cpp_content);
  if (!write_or_fail(fs, result, main_path, main_content)) {
    return false;
  }
  result.src_path = main_path.string();
  return true;
}

}  // namespace

InitResult InitUseCase::execute(const std::filesystem::path& cwd, const InitOptions& opts) {
  InitResult result;
  std::string project_name =
      opts.project_name.empty() ? cwd.filename().string() : opts.project_name;

  // Resolve repo root for relative path references in config.
  // e.g. .clang-tidy path in the clang-tidy check args.
  // Falls back to cwd if not in a git repo.
  std::filesystem::path repo_root = cwd;
  try {
    repo_root = config_repo_->find_git_root();
  } catch (const std::exception&) {  // NOLINT: fallback to cwd if not in a git repo
  }

  std::string language;
  std::string c_standard;
  const auto config_path = cwd / ".metis.toml";
  const std::string config_content =
      build_project_config(opts, project_name, repo_root, language, c_standard);
  if (!write_or_fail(*file_system_, result, config_path, config_content)) {
    return result;
  }
  result.project_config_path = config_path.string();

  const bool is_c = language == "c";
  if (!scaffold_lockfile(*file_system_, *detector_, cwd, language, is_c, c_standard,
                         opts.cmake_cpp_standard, result)) {
    return result;
  }

  const auto clang_path = cwd / ".clang-format";
  if (!generate_and_write(*file_system_, result, clang_path, ".clang-format", [&] {
        return generators::generate_clang_format(opts.style, opts.indent_width, opts.column_limit,
                                                 opts.pointer_alignment, opts.brace_style);
      })) {
    return result;
  }
  result.tooling_config_path = clang_path.string();

  if (opts.enable_clang_tidy) {
    const auto tidy_path = cwd / ".clang-tidy";
    if (!generate_and_write(*file_system_, result, tidy_path, ".clang-tidy", [&] {
          return generators::generate_clang_tidy(opts.tidy_preset, opts.tidy_severity,
                                                 opts.tidy_header_filter);
        })) {
      return result;
    }
  }

  if (opts.generate_source && !write_source_file(*file_system_, result, cwd, is_c)) {
    return result;
  }

  if (opts.enable_cmake) {
    const auto cmake_path = cwd / "CMakeLists.txt";
    if (!generate_and_write(*file_system_, result, cmake_path, "CMakeLists.txt", [&] {
          return generators::generate_cmake_lists(
              project_name, is_c ? c_standard : opts.cmake_cpp_standard, opts.cmake_target_type,
              opts.cmake_enable_testing, opts.cmake_enable_sanitizers, opts.cmake_enable_warnings,
              opts.enable_clang_tidy, opts.enable_conan, opts.dependencies, language);
        })) {
      return result;
    }
    result.cmake_config_path = cmake_path.string();
  }

  if (opts.enable_conan) {
    const auto conan_path = cwd / "conanfile.py";
    if (!generate_and_write(*file_system_, result, conan_path, "conanfile.py", [&] {
          return generators::generate_conanfile(project_name, opts.cmake_enable_testing,
                                                opts.dependencies);
        })) {
      return result;
    }
    result.conan_config_path = conan_path.string();
  }

  result.success = true;
  return result;
}

}  // namespace metis::application
