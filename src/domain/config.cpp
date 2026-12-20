#include "metis/domain/config.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>

namespace metis::domain::config {

// Validates a single check definition.
// Returns empty string if valid, error message if not.
std::string Check::validate() const noexcept {
  if (name.empty()) {
    return "Check name cannot be empty";
  }
  if (command.empty()) {
    return fmt::format("Check `{}` missing require `command`", name);
  }
  if (timeout < 0) {
    return fmt::format("Check `{}` timeout cannot be negative", name);
  }
  if (severity != "error" && severity != "warning" && severity != "info") {
    return fmt::format("Check `{}` severity must be 'error', 'warning', or 'info'", name);
  }
  return "";
}

namespace {
std::string lower_ascii(std::string_view value) {
  std::string out;
  out.reserve(value.size());
  for (char chr : value) {
    out += static_cast<char>(std::tolower(static_cast<unsigned char>(chr)));
  }
  return out;
}
}  // namespace

std::string normalize_cxx_standard(std::string_view value) {
  if (value.starts_with("c++")) {
    value.remove_prefix(3);
  }
  if (value == "17" || value == "20" || value == "23") {
    return std::string(value);
  }
  return "";
}

std::string normalize_language(std::string_view value) {
  const std::string lower = lower_ascii(value);
  if (lower == "cpp" || lower == "c++" || lower == "cxx") {
    return "cpp";
  }
  if (lower == "c") {
    return "c";
  }
  return "";
}

std::string normalize_c_standard(std::string_view value) {
  std::string lower = lower_ascii(value);
  if (lower.starts_with("c")) {
    lower.erase(0, 1);
  }
  if (lower == "99" || lower == "11" || lower == "17" || lower == "23") {
    return lower;
  }
  return "";
}

std::string DependencySpec::validate() const noexcept {
  if (name.empty()) {
    return "Dependency name cannot be empty";
  }
  const auto is_name_start = [](char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
  };
  const auto is_name_char = [&](char c) {
    return is_name_start(c) || (c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-';
  };
  if (!is_name_start(name.front()) || !std::all_of(name.begin() + 1, name.end(), is_name_char)) {
    return fmt::format(
        "Dependency name `{}`: must start with a letter or underscore and contain only letters, "
        "digits, `_`, `.`, `+`, `-`",
        name);
  }
  if (source != "git" && source != "url") {
    return fmt::format("Dependency `{}`: source must be `git` or `url`", name);
  }
  if (url.empty()) {
    return fmt::format("Dependency `{}`: url cannot be empty", name);
  }
  if (source == "git" && ref.empty()) {
    return fmt::format("Dependency `{}`: git dependency requires ref", name);
  }
  if (source == "url") {
    const bool valid_sha =
        sha256.size() == 64 && std::all_of(sha256.begin(), sha256.end(), [](char c) {
          return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        });
    if (!valid_sha) {
      return fmt::format(
          "Dependency `{}`: url dependency requires a 64-character lowercase hex sha256", name);
    }
  }
  return "";
}

// Validates the entire project config.
// Checks: non-empty project name, supported language/standard, at least one check,
// valid checks, no duplicate check names, and valid unique dependencies.
std::string ProjectConfig::validate() const noexcept {
  if (project_name.empty()) {
    return "Project name cannot be empty";
  }
  const std::string normalized_language = normalize_language(language);
  if (normalized_language.empty()) {
    return fmt::format("Invalid language: `{}` (expected c or cpp)", language);
  }
  if (normalized_language == "c") {
    if (normalize_c_standard(c_standard).empty()) {
      return fmt::format("Invalid c_standard: `{}` (expected 99, 11, 17, or 23)", c_standard);
    }
  } else if (normalize_cxx_standard(cxx_standard).empty()) {
    return fmt::format("Invalid cxx_standard: `{}` (expected 17, 20, or 23)", cxx_standard);
  }
  if (checks.empty()) {
    return "Config must contain at least one [[checks]] entry";
  }
  for (const auto& check : checks) {
    if (auto err = check.validate(); !err.empty()) {
      return err;
    }
  }
  for (size_t i = 0; i < checks.size(); ++i) {
    for (size_t j = i + 1; j < checks.size(); ++j) {
      if (checks.at(i).name == checks.at(j).name) {
        return fmt::format("Duplicate check name: `{}`", checks.at(i).name);
      }
    }
  }
  for (const auto& dependency : dependencies) {
    if (auto err = dependency.validate(); !err.empty()) {
      return err;
    }
  }
  for (size_t i = 0; i < dependencies.size(); ++i) {
    for (size_t j = i + 1; j < dependencies.size(); ++j) {
      if (dependencies.at(i).name == dependencies.at(j).name) {
        return fmt::format("Duplicate dependency name: `{}`", dependencies.at(i).name);
      }
    }
  }
  return "";
}

// Checks if any check in the config uses the given command.
// Used to determine if clang-format/clang-tidy checks are configured.
bool ProjectConfig::has_command(std::string_view cmd) const noexcept {
  return std::ranges::any_of(checks, [cmd](const auto& check) { return check.command == cmd; });
}

// Builds a --config-file=... argument for a tool, using an absolute path.
// Used by generate_default_config_with_tidy to embed the .clang-tidy path.
static std::string make_config_file_arg(const std::filesystem::path& repo_root,
                                        const std::string& filename) {
  auto abs_path = std::filesystem::absolute(repo_root / filename);
  return "--config-file=" + abs_path.string();
}

std::string generate_compiler_checks(const std::string& compiler, const std::string& cpp_standard,
                                     const std::vector<std::string>& warnings, bool werror,
                                     bool debug_and_release, std::string_view language,
                                     std::string_view c_standard) {
  const bool is_c = normalize_language(language) == "c";
  const std::string standard = is_c ? std::string(c_standard) : cpp_standard;
  const std::string std_flag = (is_c ? "-std=c" : "-std=c++") + standard;
  const std::string pattern_list =
      is_c ? R"("*.c", "*.h")" : R"("*.cpp", "*.hpp", "*.h", "*.cc", "*.c")";

  auto build_args = [&](const std::string& build_type) -> std::string {
    std::string args;
    args += fmt::format("    \"{}\",\n", std_flag);

    if (build_type == "debug") {
      args += "    \"-O0\",\n    \"-g\",\n    \"-D_DEBUG\",\n";
    } else if (build_type == "release") {
      args += "    \"-O2\",\n    \"-DNDEBUG\",\n";
    }

    for (const auto& warn : warnings) {
      args += fmt::format("    \"-{}\",\n", warn);
    }
    if (werror) {
      args += "    \"-Werror\",\n";
    }
    return args;
  };

  auto make_check = [&](const std::string& name_suffix, const std::string& description,
                        const std::string& build_type) -> std::string {
    return fmt::format(
        R"([[checks]]
name = "compiler-{}-{}"
description = "{}"
enabled = true
command = "{}"
args = [
{}
]
patterns = [{}]
timeout = 0
severity = "error"

)",
        compiler, name_suffix, description, compiler, build_args(build_type), pattern_list);
  };

  std::string result;
  if (debug_and_release) {
    result += make_check("debug", "Compiler syntax check (debug configuration)", "debug");
    result += make_check("release", "Compiler syntax check (release configuration)", "release");
  } else {
    const std::string label = is_c ? "C" : "C++";
    result += make_check(
        standard, fmt::format("Compiler syntax check ({}{}, strict warnings)", label, standard),
        "");
  }

  return result;
}

// Generates a basic .metis.toml with clang-format and trailing-whitespace checks.
// This is the default config when no special options are enabled.
std::string generate_default_config(const std::string& project_name,
                                    const std::string& fallback_style,
                                    const std::filesystem::path& repo_root,
                                    std::string_view cxx_standard, std::string_view language,
                                    std::string_view c_standard) {
  (void)repo_root;
  const bool is_c = normalize_language(language) == "c";
  std::string standard;
  std::string project_section;
  if (is_c) {
    standard = normalize_c_standard(c_standard).empty() ? std::string(c_standard)
                                                        : normalize_c_standard(c_standard);
    project_section = fmt::format("language = \"c\"\nc_standard = \"{}\"", standard);
  } else {
    standard = normalize_cxx_standard(cxx_standard).empty() ? std::string(cxx_standard)
                                                            : normalize_cxx_standard(cxx_standard);
    project_section = fmt::format("cxx_standard = \"{}\"", standard);
  }
  const std::string pattern_list = is_c ? R"("*.c", "*.h")" : R"("*.cpp", "*.hpp", "*.h", "*.cc")";
  return fmt::format(
      R"([project]
name = "{}"
{}

# Deterministic dependencies (see `metis deps lock`):
# [[dependencies]]
# name = "fmt"
# source = "git"
# url = "https://github.com/fmtlib/fmt.git"
# ref = "11.0.2"

[[checks]]
name = "clang-format"
command = "clang-format"
args = [
  "-i",
  "--fallback-style={}",
  "-style=file"
]
patterns = [{}]

[[checks]]
name = "trailing-whitespace"
command = "grep"
args = ["-E", "--text", "[[:space:]]+$"]
patterns = ["*"]

[exclude]
paths = ["build/", "third_party/", ".git/"]

[output]
local_hook = true
github_actions = false

[execution]
parallel = true
)",
      project_name, project_section, fallback_style, pattern_list);
}

// Like generate_default_config(), but adds a clang-tidy check.
// The tidy config path is embedded as an absolute path in the check args.
std::string generate_default_config_with_tidy(
    const std::string& project_name, const std::string& fallback_style,
    const std::string& tidy_preset, const std::filesystem::path& repo_root,
    std::string_view cxx_standard, std::string_view language, std::string_view c_standard) {
  (void)tidy_preset;
  std::string tidy_config_arg = make_config_file_arg(repo_root, ".clang-tidy");
  const bool is_c = normalize_language(language) == "c";
  std::string standard;
  std::string project_section;
  if (is_c) {
    standard = normalize_c_standard(c_standard).empty() ? std::string(c_standard)
                                                        : normalize_c_standard(c_standard);
    project_section = fmt::format("language = \"c\"\nc_standard = \"{}\"", standard);
  } else {
    standard = normalize_cxx_standard(cxx_standard).empty() ? std::string(cxx_standard)
                                                            : normalize_cxx_standard(cxx_standard);
    project_section = fmt::format("cxx_standard = \"{}\"", standard);
  }
  const std::string pattern_list = is_c ? R"("*.c", "*.h")" : R"("*.cpp", "*.hpp", "*.h", "*.cc")";
  return fmt::format(
      R"([project]
name = "{}"
{}

# Deterministic dependencies (see `metis deps lock`):
# [[dependencies]]
# name = "fmt"
# source = "git"
# url = "https://github.com/fmtlib/fmt.git"
# ref = "11.0.2"

[[checks]]
name = "clang-format"
command = "clang-format"
args = ["-i", "--fallback-style={}", "-style=file"]
patterns = [{}]

[[checks]]
name = "clang-tidy"
command = "clang-tidy"
args = [
  "{}",
  "--quiet"
]

patterns = [{}]

[[checks]]
name = "trailing-whitespace"
command = "grep"
args = ["-E", "--text", "[[:space:]]+$"]
patterns = ["*"]

[exclude]
paths = ["build/", "third_party/", ".git/"]

[output]
local_hook = true
github_actions = false

[execution]
parallel = true
)",
      project_name, project_section, fallback_style, pattern_list, tidy_config_arg, pattern_list);
}

// Generates config with clang-format + cmake-format checks.
// lazy: never called - dead code. The cmake format check was added
// speculatively but init_use_case.cpp doesn't use this variant.
std::string generate_default_config_with_cmake(const std::string& project_name,
                                               const std::string& fallback_style) {
  return fmt::format(
      R"([project]
name = "{}"

[[checks]]
name = "clang-format"
command = "clang-format"
args = ["-i", "--fallback-style={}", "-style=file"]
patterns = ["*.cpp", "*.hpp", "*.h", "*.cc"]

[[checks]]
name = "cmake-format"
command = "cmake-format"
args = ["-i"]
patterns = ["CMakeLists.txt", "*.cmake"]

[[checks]]
name = "trailing-whitespace"
command = "grep"
args = ["-E", "--text", "[[:space:]]+$"]
patterns = ["*"]

[exclude]
paths = ["build/", "third_party/", ".git/"]

[output]
local_hook = true
github_actions = false

[execution]
parallel = true
)",
      project_name, fallback_style);
}

std::string generate_sanitizer_config(const std::vector<std::string>& types,
                                      const std::string& build_dir, int timeout) {
  std::string types_str;
  for (size_t i = 0; i < types.size(); ++i) {
    if (i > 0) {
      types_str += ", ";
    }
    types_str += "\"" + types[i] + "\"";
  }

  return fmt::format(
      R"([sanitizers]
enabled = true
types = [{}]
build_dir = "{}"
timeout = {}
)",
      types_str, build_dir, timeout);
}

std::string generate_security_checks_config() {
  return R"CONFIG(
[[checks]]
name = "security-scan"
description = "Source security scan (dangerous functions, secrets, syscalls)"
enabled = true
command = "metis-security"
args = []
patterns = ["*.cpp", "*.hpp", "*.h", "*.cc", "*.c"]
timeout = 0
severity = "error"

[[checks]]
name = "dependency-security"
description = "Dependency CVE scan and SBOM generation"
enabled = true
command = "metis-dep-security"
args = []
patterns = ["*"]
timeout = 300
severity = "warning"
)CONFIG";
}

std::string generate_perf_config(const std::string& build_dir, std::size_t max_binary_size_mb,
                                 std::size_t max_build_time_sec,
                                 const std::string& benchmark_regex) {
  std::string result = R"([perf]
enabled = true
build_dir = ")" + build_dir +
                       "\"\n";

  if (max_binary_size_mb > 0) {
    result += "max_binary_size_mb = " + std::to_string(max_binary_size_mb) + "\n";
  }
  if (max_build_time_sec > 0) {
    result += "max_build_time_sec = " + std::to_string(max_build_time_sec) + "\n";
  }
  if (!benchmark_regex.empty()) {
    result += "benchmark_regex = \"" + benchmark_regex + "\"\n";
  }
  return result;
}

}  // namespace metis::domain::config
