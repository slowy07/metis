#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "metis/application/build_use_case.hpp"
#include "metis/application/dependency_check_use_case.hpp"
#include "metis/application/dependency_manage_use_case.hpp"
#include "metis/application/emit_env_use_case.hpp"
#include "metis/application/generate_workflow_use_case.hpp"
#include "metis/application/init_use_case.hpp"
#include "metis/application/install_use_case.hpp"
#include "metis/application/list_compilers_use_case.hpp"
#include "metis/application/lock_dependencies_use_case.hpp"
#include "metis/application/perf_checks_use_case.hpp"
#include "metis/application/resolve_toolchain_use_case.hpp"
#include "metis/application/run_checks_use_case.hpp"
#include "metis/application/sanitizer_checks_use_case.hpp"
#include "metis/application/switch_toolchain_use_case.hpp"
#include "metis/application/system_package_install_use_case.hpp"
#include "metis/application/test_checks_use_case.hpp"
#include "metis/application/verify_dependencies_use_case.hpp"
#include "metis/argparse.hpp"
#include "metis/domain/compiler/compiler.hpp"
#include "metis/domain/config.hpp"
#include "metis/domain/error_codes.hpp"
#include "metis/generators/clang_format_generator.hpp"
#include "metis/generators/clang_tidy_generator.hpp"
#include "metis/infrastructure/check_cache.hpp"
#include "metis/infrastructure/cli_git_repository.hpp"
#include "metis/infrastructure/cmake_dependency_provider.hpp"
#include "metis/infrastructure/compiler/env_manager.hpp"
#include "metis/infrastructure/compiler/path_compiler_detector.hpp"
#include "metis/infrastructure/compiler/process_compiler_prober.hpp"
#include "metis/infrastructure/compiler/toml_compiler_registry.hpp"
#include "metis/infrastructure/compiler/toml_toolchain_config_repository.hpp"
#include "metis/infrastructure/conan_dependency_provider.hpp"
#include "metis/infrastructure/git_source_fetcher.hpp"
#include "metis/infrastructure/os_file_system.hpp"
#include "metis/infrastructure/posix_triplet_detector.hpp"
#include "metis/infrastructure/process_shell_executor.hpp"
#include "metis/infrastructure/toml_config_repository.hpp"
#include "metis/infrastructure/toolchain_factory.hpp"
#include "metis/infrastructure/vcpkg_dependency_provider.hpp"
#include "metis/presentation/console.hpp"
#include "metis/presentation/interactive_init.hpp"
#include "metis/presentation/summary_reporter.hpp"

namespace {

using namespace metis;
using metis::presentation::Console;
using metis::presentation::SummaryReporter;

// The config path must be known before ArgParser runs: parse() stops at the
// matched subcommand, so -c/--config after it is never stored by the parser.
std::string preparse_config_path(std::span<char*> args) {
  std::string config_path = ".metis.toml";
  for (size_t i = 1; i + 1 < args.size(); ++i) {
    std::string_view arg = args[i];
    if ((arg == "-c" || arg == "--config") && i + 1 < args.size()) {
      config_path = args[i + 1];
      break;
    }
  }
  return config_path;
}

std::string to_lower(std::string value) {
  for (char& chr : value) {
    chr = static_cast<char>(std::tolower(static_cast<unsigned char>(chr)));
  }
  return value;
}

bool parse_int(const char* str, int& out) {
  try {
    size_t pos = 0;
    int val = std::stoi(str, &pos);
    if (pos != std::strlen(str)) {
      return false;
    }
    out = val;
    return true;
  } catch (...) {
    return false;
  }
}

bool parse_format_init_flags(std::span<char*> args, metis::application::InitOptions& opts) {
  for (size_t i = 1; i < args.size(); ++i) {
    std::string arg = args[i];
    if (arg == "--style" && i + 1 < args.size()) {
      opts.style = to_lower(args[++i]);
    } else if (arg == "--name" && i + 1 < args.size()) {
      opts.project_name = args[++i];
    } else if (arg == "--indent-width" && i + 1 < args.size()) {
      parse_int(args[++i], opts.indent_width);
    } else if (arg == "--column-limit" && i + 1 < args.size()) {
      parse_int(args[++i], opts.column_limit);
    } else if (arg == "--pointer-alignment" && i + 1 < args.size()) {
      opts.pointer_alignment = args[++i];
    } else if (arg == "--brace-style" && i + 1 < args.size()) {
      opts.brace_style = args[++i];
    }
  }
  return true;
}

bool parse_tidy_init_flags(std::span<char*> args, metis::application::InitOptions& opts) {
  for (size_t i = 1; i < args.size(); ++i) {
    std::string arg = args[i];
    if (arg == "--enable-clang-tidy" || arg == "--tidy") {
      opts.enable_clang_tidy = true;
    } else if (arg == "--tidy-preset" && i + 1 < args.size()) {
      opts.tidy_preset = to_lower(args[++i]);
    } else if (arg == "--tidy-severity" && i + 1 < args.size()) {
      opts.tidy_severity = to_lower(args[++i]);
    } else if (arg == "--tidy-header-filter" && i + 1 < args.size()) {
      parse_int(args[++i], opts.tidy_header_filter);
    }
  }
  return true;
}

bool parse_cmake_init_flags(std::span<char*> args, metis::application::InitOptions& opts) {
  for (size_t i = 1; i < args.size(); ++i) {
    std::string arg = args[i];
    if (arg == "--enable-cmake" || arg == "--cmake") {
      opts.enable_cmake = true;
      opts.generate_source = true;
    } else if (arg == "--enable-conan") {
      opts.enable_conan = true;
    } else if (arg == "--language" && i + 1 < args.size()) {
      const auto normalized = metis::domain::config::normalize_language(args[++i]);
      if (normalized.empty()) {
        return false;
      }
      opts.language = normalized;
    } else if (arg == "--add-dep" && i + 1 < args.size()) {
      opts.dependencies.emplace_back(args[++i]);
    } else if (arg == "--generate-src") {
      opts.generate_source = true;
    }
  }
  return true;
}

bool parse_cmake_detail_init_flags(std::span<char*> args, metis::application::InitOptions& opts) {
  for (size_t i = 1; i < args.size(); ++i) {
    std::string arg = args[i];
    if (arg == "--cmake-cpp-standard" && i + 1 < args.size()) {
      opts.cmake_cpp_standard = to_lower(args[++i]);
    } else if (arg == "--cmake-c-standard" && i + 1 < args.size()) {
      const auto normalized = metis::domain::config::normalize_c_standard(args[++i]);
      if (normalized.empty()) {
        return false;
      }
      opts.cmake_c_standard = normalized;
    } else if (arg == "--cmake-target-type" && i + 1 < args.size()) {
      opts.cmake_target_type = to_lower(args[++i]);
    } else if (arg == "--cmake-enable-testing") {
      opts.cmake_enable_testing = true;
    } else if (arg == "--cmake-enable-sanitizers") {
      opts.cmake_enable_sanitizers = true;
    }
  }
  return true;
}

bool parse_compiler_init_flags(std::span<char*> args, metis::application::InitOptions& opts,
                               bool& compiler_explicit) {
  for (size_t i = 1; i < args.size(); ++i) {
    std::string arg = args[i];
    if (arg == "--enable-compiler-checks" || arg == "--compiler-checks") {
      opts.enable_compiler_checks = true;
    } else if (arg == "--compiler" && i + 1 < args.size()) {
      opts.compiler = args[++i];
      compiler_explicit = true;
    } else if (arg == "--compiler-cpp-standard" && i + 1 < args.size()) {
      opts.compiler_cpp_standard = to_lower(args[++i]);
    } else if (arg == "--compiler-c-standard" && i + 1 < args.size()) {
      const auto normalized = metis::domain::config::normalize_c_standard(args[++i]);
      if (normalized.empty()) {
        return false;
      }
      opts.compiler_c_standard = normalized;
    } else if (arg == "--enable-security-checks" || arg == "--security-checks") {
      opts.enable_security_checks = true;
    }
  }
  return true;
}

bool parse_compiler_toggle_init_flags(std::span<char*> args,
                                      metis::application::InitOptions& opts) {
  for (size_t i = 1; i < args.size(); ++i) {
    std::string arg = args[i];
    if (arg == "--compiler-werror") {
      opts.compiler_werror = true;
    } else if (arg == "--compiler-no-werror") {
      opts.compiler_werror = false;
    } else if (arg == "--compiler-debug-and-release") {
      opts.compiler_debug_and_release = true;
    }
  }
  return true;
}

bool parse_init_flags(std::span<char*> args, metis::application::InitOptions& opts) {
  bool compiler_explicit = false;
  if (!parse_format_init_flags(args, opts) || !parse_tidy_init_flags(args, opts) ||
      !parse_cmake_init_flags(args, opts) || !parse_cmake_detail_init_flags(args, opts) ||
      !parse_compiler_init_flags(args, opts, compiler_explicit) ||
      !parse_compiler_toggle_init_flags(args, opts)) {
    return false;
  }
  if (opts.language == "c" && !compiler_explicit) {
    opts.compiler = "gcc";
  }
  return true;
}

std::string_view family_name(metis::domain::compiler::CompilerFamily family) {
  switch (family) {
    case metis::domain::compiler::CompilerFamily::kGcc:
      return "gcc";
    case metis::domain::compiler::CompilerFamily::kClang:
      return "clang";
    case metis::domain::compiler::CompilerFamily::kAppleClang:
      return "appleclang";
    case metis::domain::compiler::CompilerFamily::kMsvc:
      return "msvc";
    case metis::domain::compiler::CompilerFamily::kMingw:
      return "mingw";
    case metis::domain::compiler::CompilerFamily::kUnknown:
      return "unknown";
  }
  return "unknown";
}

std::filesystem::path registry_path() {
  if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && *xdg != '\0') {
    return std::filesystem::path(xdg) / "metis" / "registry.toml";
  }
  if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
    return std::filesystem::path(home) / ".local" / "share" / "metis" / "registry.toml";
  }
  return std::filesystem::temp_directory_path() / "metis-registry.toml";
}

int toolchain_list_command(application::ListCompilersUseCase& list, int argc, char** argv) {
  using namespace metis;
  bool installed_only = false;
  for (int i = 3; i < argc; ++i) {
    if (std::string_view(argv[i]) == "--installed") {
      installed_only = true;
    }
  }
  for (const auto& c : list.execute(installed_only)) {
    std::cout << c.id << "\t" << c.source << "\t" << c.cxx.string() << "\n";
  }
  return 0;
}

int toolchain_which_command(application::ListCompilersUseCase& list,
                            infrastructure::compiler::TomlToolchainConfigRepository& project_config,
                            infrastructure::compiler::TomlToolchainConfigRepository& global_config,
                            int argc, char** argv) {
  using namespace metis;
  if (argc < 4) {
    std::cerr << "usage: metis toolchain which <command>\n";
    return 1;
  }
  application::ResolveToolchainUseCase use_case(list, project_config, global_config);
  auto resolved = use_case.which(argv[3]);
  if (!resolved) {
    std::cerr << "command not found: " << argv[3] << "\n";
    return 1;
  }
  std::cout << resolved->string() << "\n";
  return 0;
}

int toolchain_use_command(application::ListCompilersUseCase& list,
                          infrastructure::compiler::TomlToolchainConfigRepository& project_config,
                          infrastructure::compiler::TomlToolchainConfigRepository& global_config,
                          int argc, char** argv) {
  using namespace metis;
  if (argc < 4) {
    std::cerr << "usage: metis toolchain use <id> [--global]\n";
    return 1;
  }
  bool global = false;
  for (int i = 4; i < argc; ++i) {
    if (std::string_view(argv[i]) == "--global") {
      global = true;
    }
  }
  auto& target = global ? global_config : project_config;
  application::SwitchToolchainUseCase use_case(list);
  use_case.execute(argv[3], target);
  std::cout << "default toolchain set to '" << argv[3] << "' in " << target.path().string() << "\n";
  return 0;
}

int toolchain_env_command(application::ListCompilersUseCase& list,
                          infrastructure::compiler::TomlToolchainConfigRepository& project_config,
                          infrastructure::compiler::TomlToolchainConfigRepository& global_config,
                          int argc, char** argv) {
  using namespace metis;
  std::optional<std::string_view> id;
  if (argc >= 4) {
    id = argv[3];
  }
  infrastructure::compiler::PosixEnvManager env_manager;
  application::EmitEnvUseCase use_case(list, project_config, global_config, env_manager);
  std::cout << infrastructure::compiler::render_posix_env(use_case.execute(id));
  return 0;
}

int toolchain_install_command(int argc, char** argv) {
  using namespace metis;
  if (argc < 4) {
    std::cerr << "usage: metis toolchain install <compiler[@version]> [--dry-run]\n";
    return 1;
  }

  std::string spec = argv[3];
  bool dry_run = false;
  for (int i = 4; i < argc; ++i) {
    if (std::string_view(argv[i]) == "--dry-run") {
      dry_run = true;
    } else if (std::string_view(argv[i]).starts_with('-')) {
      std::cerr << "Error: unknown option: " << argv[i] << "\n"
                << "usage: metis toolchain install <compiler[@version]> [--dry-run]\n";
      return 1;
    }
  }

  std::string compiler = spec;
  std::string version;
  auto at_pos = spec.find('@');
  if (at_pos != std::string::npos) {
    compiler = spec.substr(0, at_pos);
    version = spec.substr(at_pos + 1);
  }

  infrastructure::ProcessShellExecutor shell;
  infrastructure::OsFileSystem fs;
  auto provider = infrastructure::ToolchainFactory::create(compiler, version, &shell, &fs);
  if (!provider) {
    std::cerr << "Error: unsupported compiler: " << compiler << "\n";
    return 1;
  }

  application::SystemPackageInstallUseCase use_case(std::move(provider));
  application::SystemInstallOptions opts;
  opts.compiler_ = compiler;
  opts.version_ = version;
  opts.dry_run_ = dry_run;

  auto result = use_case.execute(opts);
  if (result.success_) {
    std::cout << result.message_ << "\n";
    return 0;
  }
  std::cerr << "Error: " << result.message_ << "\n";
  return 1;
}

int run_toolchain(int argc, char** argv) {
  using namespace metis;

  if (argc < 3) {
    std::cerr << "usage: metis toolchain {list|which|use|env|install} ...\n";
    return 1;
  }

  try {
    infrastructure::compiler::ProcessCompilerProber prober;
    infrastructure::compiler::PathCompilerDetector detector(prober);
    infrastructure::compiler::TomlCompilerRegistry registry(registry_path());
    application::ListCompilersUseCase list(detector, registry);

    std::string_view sub = argv[2];
    if (sub == "list") {
      return toolchain_list_command(list, argc, argv);
    }

    infrastructure::compiler::TomlToolchainConfigRepository project_config(
        infrastructure::compiler::find_project_config_path(std::filesystem::current_path()));
    infrastructure::compiler::TomlToolchainConfigRepository global_config(
        infrastructure::compiler::find_global_config_path());

    if (sub == "which") {
      return toolchain_which_command(list, project_config, global_config, argc, argv);
    }
    if (sub == "use") {
      return toolchain_use_command(list, project_config, global_config, argc, argv);
    }
    if (sub == "env") {
      return toolchain_env_command(list, project_config, global_config, argc, argv);
    }
    if (sub == "install") {
      return toolchain_install_command(argc, argv);
    }

    std::cerr << "unknown toolchain subcommand: " << sub << "\n";
    return 1;
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }
}

struct CompilerCliArgs {
  std::string action;
  std::string name;
  bool installed_only = false;
  bool help = false;
};

CompilerCliArgs parse_compiler_cli_args(int argc, char** argv) {
  CompilerCliArgs parsed;
  for (int i = 2; i < argc; ++i) {
    std::string_view arg = argv[i];
    if (arg == "list") {
      parsed.action = "list";
    } else if (arg == "which") {
      parsed.action = "which";
      if (i + 1 < argc && !std::string_view(argv[i + 1]).starts_with('-')) {
        parsed.name = argv[++i];
      }
    } else if (arg == "--installed" || arg == "--installed-only") {
      parsed.installed_only = true;
    } else if (arg == "--help" || arg == "-h") {
      parsed.help = true;
      break;
    } else if (!arg.empty() && arg[0] != '-' && parsed.action.empty()) {
      parsed.action = std::string(arg);
    } else if (!arg.empty() && arg[0] != '-' && parsed.action == "which" && parsed.name.empty()) {
      parsed.name = std::string(arg);
    }
  }
  return parsed;
}

int print_compiler_list(application::ListCompilersUseCase& list, bool installed_only) {
  using namespace metis;
  auto compilers = list.execute(installed_only);
  if (compilers.empty()) {
    presentation::Console::print_info_block("No compilers found");
    return 0;
  }
  for (const auto& c : compilers) {
    std::cout << c.id << "\t" << family_name(c.family) << "\t" << c.version.raw << "\t"
              << c.cxx.string() << "\t" << c.source;
    if (c.capabilities.cxx20) {
      std::cout << "\tc++20";
    }
    std::cout << "\n";
  }
  return 0;
}

int run_compiler_command(int argc, char** argv) {
  using namespace metis;
  const CompilerCliArgs cli = parse_compiler_cli_args(argc, argv);
  if (cli.help) {
    std::cout << "Usage:\n"
                 "  metis compiler list [--installed]\n"
                 "  metis compiler which <name>\n";
    return 0;
  }

  infrastructure::compiler::ProcessCompilerProber prober;
  infrastructure::compiler::PathCompilerDetector detector(prober);
  infrastructure::compiler::TomlCompilerRegistry registry(registry_path());
  application::ListCompilersUseCase list(detector, registry);

  if (cli.action.empty() || cli.action == "list") {
    return print_compiler_list(list, cli.installed_only);
  }

  if (cli.action == "which") {
    if (cli.name.empty()) {
      std::cerr << "[ERROR] compiler which requires a command name\n";
      return 1;
    }
    infrastructure::compiler::TomlToolchainConfigRepository project_config(
        infrastructure::compiler::find_project_config_path(std::filesystem::current_path()));
    infrastructure::compiler::TomlToolchainConfigRepository global_config(
        infrastructure::compiler::find_global_config_path());
    application::ResolveToolchainUseCase resolver(list, project_config, global_config);
    auto path = resolver.which(cli.name);
    if (!path) {
      std::cerr << "[ERROR] compiler not found: " << cli.name << "\n";
      return 1;
    }
    std::cout << path->string() << "\n";
    return 0;
  }

  std::cerr << "[ERROR] Unknown compiler action: " << cli.action << "\n";
  return 1;
}

// Generates a CI workflow file for one platform. Both subcommands share this:
// they differ only in the platform enum and the file they end up writing.
int run_generate_workflow(int argc, char** argv, std::string_view subcmd) {
  using namespace metis;

  for (int i = 2; i < argc; ++i) {
    if (std::string_view(argv[i]).starts_with('-')) {
      std::cerr << "Error: unknown flag '" << argv[i] << "'\n"
                << "usage: metis " << subcmd << "\n";
      return 1;
    }
    std::cerr << "Error: unexpected argument '" << argv[i] << "'\n"
              << "usage: metis " << subcmd << "\n";
    return 1;
  }

  const bool gitlab = (subcmd == "generate-gitlab");
  const auto platform =
      gitlab ? domain::workflow::Platform::GitLabCI : domain::workflow::Platform::GithubAction;

  try {
    infrastructure::CliGitRepository git_repo(
        std::make_unique<infrastructure::ProcessShellExecutor>());

    // Not being in a repo is not an error: generate into the current directory.
    std::filesystem::path root = std::filesystem::current_path();
    try {
      root = git_repo.find_repo_root(root);
    } catch (const std::exception&) {
    }

    domain::config::ProjectConfig cfg;
    const auto config_path = root / ".metis.toml";
    if (std::filesystem::exists(config_path)) {
      infrastructure::TomlConfigRepository config_repo(
          std::make_unique<infrastructure::OsFileSystem>(),
          std::make_unique<infrastructure::ProcessShellExecutor>());
      cfg = config_repo.load(config_path);
    }

    const auto pin = infrastructure::compiler::TomlToolchainConfigRepository(
                         infrastructure::compiler::find_project_config_path(root))
                         .default_toolchain()
                         .value_or("");

    application::GenerateWorkflowUseCase use_case(std::make_unique<infrastructure::OsFileSystem>());
    const bool ok = use_case.execute(cfg, root, platform, pin);
    if (!ok) {
      std::cerr << "Error: failed to write workflow\n";
      return 1;
    }

    const auto path =
        gitlab ? root / ".gitlab-ci.yml" : root / ".github" / "workflows" / "metis.yml";
    presentation::Console::print_success_block(gitlab ? "GitLab CI workflow generated"
                                                      : "GitHub Actions workflow generated");
    presentation::Console::print_bullet(path.string());
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  }
}

int run_init(std::span<char*> args) {
  using namespace metis;

  auto fs = std::make_unique<infrastructure::OsFileSystem>();
  auto config_repo = std::make_unique<infrastructure::TomlConfigRepository>(
      std::make_unique<infrastructure::OsFileSystem>(),
      std::make_unique<infrastructure::ProcessShellExecutor>());

  application::InitOptions opts;
  opts.project_name = fs->current_path().filename().string();

  bool interactive = false;
  for (size_t i = 1; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (arg == "--interactive" || arg == "-i") {
      interactive = true;
      break;
    }
  }

  bool has_flags = false;
  for (size_t i = 1; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (arg.starts_with("--") || arg.starts_with('-')) {
      has_flags = true;
      break;
    }
  }

  if (interactive || !has_flags) {
    presentation::run_interactive_init(opts);
  } else {
    if (!parse_init_flags(args, opts)) {
      Console::print_error_block("Invalid arguments", "Run metis init --help for usage");
      return static_cast<int>(domain::ExitCode::INVALID_ARGUMENTS);
    }
  }

  auto cwd = fs->current_path();
  infrastructure::ProcessShellExecutor init_shell;
  application::InitUseCase init_use_case(
      std::move(config_repo), std::move(fs),
      std::make_unique<infrastructure::PosixTripletDetector>(init_shell));
  auto result = init_use_case.execute(cwd, opts);

  if (!result.success) {
    Console::print_error_block(result.error_message, "Check permissions and try again");
    return static_cast<int>(domain::ExitCode::GENERAL_ERROR);
  }

  presentation::print_init_summary(opts, result);
  return static_cast<int>(domain::ExitCode::SUCCESS);
}

// Handles the config-driven commands (install, sync, run, test, sanitizer,
// perf, build, deps): load .metis.toml first, then dispatch on subcmd.
int run_install_command(const domain::config::ProjectConfig& cfg,
                        const std::filesystem::path& repo_root,
                        std::unique_ptr<metis::domain::ports::IFileSystem> fs,
                        std::unique_ptr<metis::domain::ports::IGitRepository> git_repo) {
  using namespace metis;
  application::InstallUseCase install_use_case(std::move(fs), std::move(git_repo));
  auto result = install_use_case.execute(repo_root, cfg);

  if (!result.error_message.empty()) {
    Console::print_error_block(result.error_message);
    return static_cast<int>(domain::ExitCode::HOOK_INSTALL_ERROR);
  }

  if (result.hook_installed) {
    Console::print_success_block("Pre-commit hook installed");
    Console::print_bullet("Location: " + result.hook_path);
  }
  if (result.workflow_installed) {
    Console::print_success_block("CI workflow installed");
    Console::print_bullet("Location: " + result.workflow_path);
  }

  Console::print_next_steps({
      "Stage files: " + Console::bold("git add ."),
      "Commit to trigger checks: " + Console::bold("git commit -m <message>"),
  });
  return static_cast<int>(domain::ExitCode::SUCCESS);
}

int run_sync_command(const domain::config::ProjectConfig& cfg,
                     const std::filesystem::path& repo_root,
                     std::unique_ptr<metis::domain::ports::IFileSystem> fs,
                     std::unique_ptr<metis::domain::ports::IGitRepository> git_repo) {
  using namespace metis;
  // Refresh hooks/workflows per [output] config (idempotent), then
  // validate every enabled check's tool/config presence.
  application::InstallUseCase install_use_case(std::move(fs), std::move(git_repo));
  auto installed = install_use_case.execute(repo_root, cfg);
  if (!installed.error_message.empty()) {
    Console::print_error_block(installed.error_message);
    return static_cast<int>(domain::ExitCode::HOOK_INSTALL_ERROR);
  }
  if (installed.hook_installed) {
    Console::print_success_block("Pre-commit hook synced");
    Console::print_bullet("Location: " + installed.hook_path);
  }
  if (installed.workflow_installed) {
    Console::print_success_block("CI workflow synced");
    Console::print_bullet("Location: " + installed.workflow_path);
  }

  // Self-heal: generate missing tooling configs from init defaults.
  // Never overwrites existing files; those are user-owned by now.
  namespace gen = metis::generators;
  auto sync_fs = std::make_unique<infrastructure::OsFileSystem>();
  const auto ensure_file = [&](const std::filesystem::path& path, const std::string& content) {
    if (sync_fs->exists(path)) {
      return;
    }
    if (!sync_fs->write_file(path, content)) {
      Console::print_error_block("Failed to write " + path.string());
      std::exit(static_cast<int>(domain::ExitCode::GENERAL_ERROR));
    }
    Console::print_success_block("Generated " + path.string());
  };

  int problems = 0;
  for (const auto& check_cfg : cfg.checks) {
    if (!check_cfg.enabled) {
      continue;
    }
    const auto base = std::filesystem::path(check_cfg.command).filename().string();
    if (base == "clang-format") {
      ensure_file(repo_root / ".clang-format",
                  gen::generate_clang_format("Google", 2, 100, "Left", "Attach"));
    } else if (base == "clang-tidy") {
      ensure_file(repo_root / ".clang-tidy", gen::generate_clang_tidy("standard", "error", 1));
    }

    auto impl = application::make_check(check_cfg);
    auto error = impl->validate(repo_root);
    if (!error.empty()) {
      Console::print_warning_block(error);
      ++problems;
    }
  }

  if (problems == 0) {
    Console::print_success_block("Environment is in sync");
    return static_cast<int>(domain::ExitCode::SUCCESS);
  }
  std::cerr << "[ERROR] " << problems << " check(s) need attention\n";
  return static_cast<int>(domain::ExitCode::CONFIG_ERROR);
}

int run_test_command(std::span<char*> args, domain::config::ProjectConfig cfg,
                     const std::filesystem::path& repo_root,
                     std::unique_ptr<metis::domain::ports::IShellExecutor> shell,
                     std::unique_ptr<metis::domain::ports::IFileSystem> fs) {
  using namespace metis;
  bool coverage = false;
  bool verbose = false;
  std::string build_dir_override;

  for (size_t i = 1; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (arg == "test") {
      continue;
    }
    if (arg == "--coverage") {
      coverage = true;
    } else if (arg == "--verbose" || arg == "-V") {
      verbose = true;
    } else if (!arg.starts_with('-')) {
      build_dir_override = std::string(arg);
    }
  }

  if (!build_dir_override.empty()) {
    cfg.test.build_dir = build_dir_override;
  }

  auto test_use_case = application::TestChecksUseCase(std::move(shell), std::move(fs));
  auto result = test_use_case.execute(cfg, repo_root, coverage, verbose);

  if (!result.output.empty()) {
    std::cout << result.output;
  }

  SummaryReporter::TestSummary summary;
  summary.success = result.success;
  summary.total_tests = result.total_count;
  summary.failed_tests = result.failed_count;
  summary.line_coverage = result.line_coverage;
  summary.branch_coverage = result.branch_coverage;
  summary.function_coverage = result.function_coverage;
  summary.coverage_enabled = coverage;
  summary.coverage_ok = result.coverage_ok;
  SummaryReporter::print_test_summary(summary);

  if (!result.success) {
    return static_cast<int>(domain::ExitCode::TEST_FAILURE);
  }
  if (coverage && !result.coverage_ok) {
    return static_cast<int>(domain::ExitCode::COVERAGE_THRESHOLD_NOT_MET);
  }
  return static_cast<int>(domain::ExitCode::SUCCESS);
}

int run_sanitizer_command(std::span<char*> args, const domain::config::ProjectConfig& cfg,
                          const std::filesystem::path& repo_root,
                          std::unique_ptr<metis::domain::ports::IShellExecutor> shell,
                          std::unique_ptr<metis::domain::ports::IFileSystem> fs) {
  using namespace metis;
  bool verbose = false;
  for (size_t i = 1; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (arg == "sanitizer") {
      continue;
    }
    if (arg == "--verbose" || arg == "-V") {
      verbose = true;
    }
  }

  if (!cfg.sanitizer.enabled) {
    Console::print_warning_block("Sanitizers not enabled in config");
    Console::print_hint_block(
        "Add a [sanitizers] section to .metis.toml or run metis init --enable-sanitizers");
    return static_cast<int>(domain::ExitCode::SUCCESS);
  }

  auto sanitizer_use_case = application::SanitizerChecksUseCase(std::move(shell), std::move(fs));
  bool ok = sanitizer_use_case.execute(cfg, repo_root, verbose);

  SummaryReporter::PhaseSummary summary;
  summary.phase_name = "Sanitizer checks";
  summary.success = ok;
  for (const auto& type : cfg.sanitizer.types) {
    summary.details.push_back(type);
  }
  SummaryReporter::print_phase_summary(summary);

  if (!ok) {
    return static_cast<int>(domain::ExitCode::SANITIZER_TEST_FAILURE);
  }
  return static_cast<int>(domain::ExitCode::SUCCESS);
}

int run_perf_command(std::span<char*> args, const domain::config::ProjectConfig& cfg,
                     const std::filesystem::path& repo_root,
                     std::unique_ptr<metis::domain::ports::IShellExecutor> shell,
                     std::unique_ptr<metis::domain::ports::IFileSystem> fs) {
  using namespace metis;
  bool verbose = false;
  auto level = application::PerfLevel::FULL;
  for (size_t i = 1; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (arg == "perf") {
      continue;
    }
    if (arg == "--verbose" || arg == "-V") {
      verbose = true;
    }
    if (arg == "--level" && i + 1 < args.size()) {
      level = std::string_view(args[++i]) == "quick" ? application::PerfLevel::QUICK
                                                     : application::PerfLevel::FULL;
    }
  }

  if (!cfg.perf.enabled) {
    Console::print_warning_block("Performance checks not enabled in config");
    Console::print_hint_block("Add a [perf] section to .metis.toml");
    return static_cast<int>(domain::ExitCode::SUCCESS);
  }

  auto perf_use_case = application::PerfChecksUseCase(std::move(shell), std::move(fs));
  auto result = perf_use_case.execute(cfg, repo_root, verbose, level);

  if (!result.output.empty()) {
    std::cout << result.output;
  }

  SummaryReporter::PhaseSummary summary;
  summary.phase_name = "Performance checks";
  summary.success = result.success;
  if (cfg.perf.max_build_time_sec > 0 && result.build_time_sec > 0) {
    summary.details.push_back(fmt::format("Build time: {:.1f}s", result.build_time_sec));
  }
  if (cfg.perf.max_binary_size_mb > 0) {
    summary.details.push_back(fmt::format("Binary size: {} bytes", result.binary_size_bytes));
  }
  SummaryReporter::print_phase_summary(summary);

  if (!result.success) {
    return static_cast<int>(domain::ExitCode::PERF_CHECK_FAILURE);
  }
  return static_cast<int>(domain::ExitCode::SUCCESS);
}

struct RunCliOptions {
  bool all_files = false;
  bool diff_only = false;
  bool verbose = false;
  bool dry_run = false;
  bool format_mode = false;
  bool no_cache = false;
  std::vector<std::string> files;
};

RunCliOptions parse_run_cli(std::span<char*> args) {
  RunCliOptions cli;
  for (size_t i = 1; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (arg == "run") {
      continue;
    }
    if (arg == "--all-files") {
      cli.all_files = true;
    } else if (arg == "--diff-only") {
      cli.diff_only = true;
    } else if (arg == "--verbose" || arg == "-V" || arg == "--detail") {
      cli.verbose = true;
    } else if (arg == "--dry-run" || arg == "-n") {
      cli.dry_run = true;
    } else if (arg == "--format" || arg == "-f") {
      cli.format_mode = true;
    } else if (arg == "--no-cache") {
      cli.no_cache = true;
    } else if (!arg.starts_with('-')) {
      cli.files.emplace_back(arg);
    }
  }
  return cli;
}

int run_run_command(std::span<char*> args, const domain::config::ProjectConfig& cfg,
                    const std::filesystem::path& repo_root,
                    std::unique_ptr<metis::domain::ports::IShellExecutor> shell,
                    std::unique_ptr<metis::domain::ports::IGitRepository> git_repo,
                    std::unique_ptr<metis::domain::ports::IFileSystem> fs) {
  using namespace metis;
  auto cli = parse_run_cli(args);

  application::RunOptions opts;
  opts.verbose = cli.verbose;
  opts.dry_run = cli.dry_run;
  opts.mode = cli.format_mode ? application::RunMode::FORMAT : application::RunMode::CHECK;

  if (cli.all_files) {
    opts.source = application::FileSource::ALL_REPO;
  } else if (!cli.diff_only && !cli.files.empty()) {
    opts.source = application::FileSource::EXPLICIT;
  } else {
    opts.source = application::FileSource::STAGED;
  }

  if (!cli.files.empty()) {
    opts.explicit_files = std::move(cli.files);
  }

  application::RunChecksUseCase run_use_case(std::move(shell), std::move(git_repo), std::move(fs));

  // The cache is only useful for a diff (staged/explicit files); a
  // full-codebase sweep re-checks everything, so skip the cache there.
  // check_cache must outlive execute() so cache_ isn't dangling.
  std::unique_ptr<infrastructure::CheckCache> check_cache;
  if (opts.source != application::FileSource::ALL_REPO && !cli.no_cache) {
    check_cache = std::make_unique<infrastructure::CheckCache>(repo_root);
    run_use_case.set_cache(check_cache.get());
  }

  auto start = std::chrono::steady_clock::now();
  int exit_code = run_use_case.execute(cfg, opts);
  auto end = std::chrono::steady_clock::now();
  std::chrono::duration<double> elapsed = end - start;

  // RunChecksUseCase handles its own output; this is just the summary footer.
  if (exit_code == 0) {
    Console::print_success_block("All checks passed");
  } else {
    Console::print_error_block(
        "One or more checks failed",
        "Run metis run --verbose for details, or git commit --no-verify to skip");
  }

  if (opts.verbose) {
    Console::print_success_block(
        fmt::format("[metis] [INFO] completed in {:.2f}s\n", elapsed.count()));
  }

  return exit_code;
}

int run_build_command(std::span<char*> args, const std::filesystem::path& repo_root) {
  using namespace metis;
  bool verbose = false;
  bool clean = false;
  std::string build_dir = "build";
  int jobs = 0;

  for (size_t i = 1; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (arg == "build") {
      continue;
    }
    if (arg == "--verbose" || arg == "-V") {
      verbose = true;
    } else if (arg == "--clean") {
      clean = true;
    } else if (arg == "--build-dir" && i + 1 < args.size()) {
      build_dir = args[++i];
    } else if ((arg == "-j" || arg == "--jobs") && i + 1 < args.size()) {
      jobs = std::stoi(args[++i]);
    }
  }

  auto build_uc =
      application::BuildUseCase(std::make_unique<infrastructure::ProcessShellExecutor>(),
                                std::make_unique<infrastructure::OsFileSystem>());
  auto result = build_uc.execute(repo_root, build_dir, clean, verbose, jobs);

  if (!result.output.empty()) {
    std::cout << result.output;
  }

  SummaryReporter::PhaseSummary summary;
  summary.phase_name = "Build";
  summary.success = result.success;
  summary.details.push_back(fmt::format("Configure: {:.1f}s", result.configure_time_sec));
  summary.details.push_back(fmt::format("Build:     {:.1f}s", result.build_time_sec));
  SummaryReporter::print_phase_summary(summary);

  if (!result.success) {
    return static_cast<int>(domain::ExitCode::BUILD_FAILURE);
  }
  if (!result.compile_commands_path.empty()) {
    Console::print_bullet("compile_commands.json: " + result.compile_commands_path);
  }
  return static_cast<int>(domain::ExitCode::SUCCESS);
}

int run_deps_lock_or_verify(const domain::config::ProjectConfig& cfg,
                            const std::string& config_path, std::string_view action) {
  using namespace metis;
  auto action_shell = std::make_unique<infrastructure::ProcessShellExecutor>();
  auto action_fs = std::make_unique<infrastructure::OsFileSystem>();
  const auto parent = std::filesystem::path(config_path).parent_path();
  const auto project_root = parent.empty() ? std::filesystem::path(".") : parent;

  if (action == "lock") {
    application::LockDependenciesUseCase lock_uc(
        std::make_unique<infrastructure::GitSourceFetcher>(*action_shell),
        std::make_unique<infrastructure::PosixTripletDetector>(*action_shell),
        std::move(action_fs));
    auto result = lock_uc.execute(cfg, project_root);
    if (!result.success) {
      std::cerr << "Error: " << result.error_message << "\n";
      return static_cast<int>(domain::ExitCode::GENERAL_ERROR);
    }
    for (const auto& message : result.messages) {
      std::cout << message << "\n";
    }
    std::cout << result.lock_path << "\n";
    return static_cast<int>(domain::ExitCode::SUCCESS);
  }

  application::VerifyDependenciesUseCase verify_uc(
      std::make_unique<infrastructure::GitSourceFetcher>(*action_shell),
      std::make_unique<infrastructure::PosixTripletDetector>(*action_shell), std::move(action_fs));
  auto result = verify_uc.execute(cfg, project_root);
  if (!result.success) {
    for (const auto& issue : result.issues) {
      std::cerr << "Error: " << issue << "\n";
    }
    return static_cast<int>(domain::ExitCode::MISSING_DEPENDENCY);
  }
  std::cout << "Dependencies verified\n";
  return static_cast<int>(domain::ExitCode::SUCCESS);
}

struct DepsCliOptions {
  application::DependencyCheckOptions check;
  application::DependencyManageOptions manage;
  bool do_manage = false;
};

bool take_option_value(std::span<char*> args, size_t& i, std::string& out) {
  if (i + 1 >= args.size() || std::string_view(args[i + 1]).starts_with('-')) {
    return false;
  }
  out = args[++i];
  return true;
}

DepsCliOptions parse_deps_cli(std::span<char*> args) {
  using namespace metis;
  DepsCliOptions cli;
  for (size_t i = 2; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (arg == "--verbose" || arg == "-V") {
      cli.check.verbose = true;
    } else if (arg == "--graph" || arg == "-g") {
      cli.check.generate_graph = true;
    } else if (arg == "--tree" || arg == "-t") {
      cli.check.display_tree = true;
    } else if (arg == "--check-updates" || arg == "-u") {
      cli.check.check_updates = true;
    } else if (arg == "--update") {
      cli.do_manage = true;
      cli.manage.action = application::DependencyManageOptions::Action::UPDATE;
      take_option_value(args, i, cli.manage.dependency_name);
      take_option_value(args, i, cli.manage.version);
    } else if (arg == "--remove") {
      cli.do_manage = true;
      cli.manage.action = application::DependencyManageOptions::Action::REMOVE;
      take_option_value(args, i, cli.manage.dependency_name);
    } else if (arg == "--add") {
      cli.do_manage = true;
      cli.manage.action = application::DependencyManageOptions::Action::ADD;
      take_option_value(args, i, cli.manage.dependency_name);
      take_option_value(args, i, cli.manage.version);
    } else if (arg == "--source" && i + 1 < args.size()) {
      cli.manage.source = args[++i];
    } else if (arg == "--yes" || arg == "-y") {
      cli.manage.yes = true;
    }
  }
  return cli;
}

int run_deps_manage(const std::filesystem::path& repo_root,
                    const application::DependencyManageOptions& opts) {
  using namespace metis;
  if (opts.dependency_name.empty()) {
    Console::print_error_block("Missing dependency name", "Usage: metis deps --remove <name>");
    return static_cast<int>(domain::ExitCode::INVALID_ARGUMENTS);
  }

  auto deps_fs = std::make_unique<infrastructure::OsFileSystem>();
  domain::ports::IFileSystem* fs_ptr = deps_fs.get();
  application::DependencyManageUseCase manage_uc(std::move(deps_fs));
  manage_uc.register_editor(std::make_unique<infrastructure::ConanManifestEditor>(fs_ptr));
  manage_uc.register_editor(std::make_unique<infrastructure::VcpkgManifestEditor>(fs_ptr));
  manage_uc.register_editor(std::make_unique<infrastructure::CMakeManifestEditor>(fs_ptr));

  auto result = manage_uc.execute(repo_root, opts);
  for (const auto& msg : result.messages) {
    if (result.success) {
      Console::print_success_block(msg);
    } else {
      Console::print_error_block(msg);
    }
  }

  if (!result.modified_files.empty()) {
    Console::print_info_block("Modified manifests:");
    for (const auto& f : result.modified_files) {
      Console::print_bullet(f, 4);
    }
  }

  return static_cast<int>(result.success ? domain::ExitCode::SUCCESS
                                         : domain::ExitCode::GENERAL_ERROR);
}

void print_dependency_table(const domain::DependencyCheckResult& result, bool verbose) {
  using namespace metis;
  Console::print_header("Dependencies");
  if (result.validations.empty()) {
    Console::print_info_block(
        "No dependency manifest found (conanfile.py, vcpkg.json, CMakeLists.txt)");
    return;
  }

  size_t name_width = 0;
  for (const auto& validation : result.validations) {
    name_width = std::max(name_width, validation.dep.name.size());
  }

  for (const auto& validation : result.validations) {
    std::cout << "  " << (validation.ok ? Console::green("✓") : Console::red("✖")) << " "
              << validation.dep.name << std::string(name_width - validation.dep.name.size(), ' ');
    if (!validation.dep.version.empty()) {
      std::cout << "  " << Console::dim(validation.dep.version);
    }
    if (validation.dep.has_update && validation.dep.latest_version.has_value()) {
      std::cout << "  " << Console::cyan("→ " + validation.dep.latest_version.value());
    }
    if (!validation.ok) {
      std::cout << "  " << Console::red("[" + validation.message + "]");
    } else if (verbose) {
      std::cout << "  " << Console::dim("(" + validation.dep.source + ")");
    }
    std::cout << "\n";
  }
}

int run_deps_check(const std::filesystem::path& repo_root,
                   const application::DependencyCheckOptions& dep_opts) {
  using namespace metis;
  auto deps_fs = std::make_unique<infrastructure::OsFileSystem>();
  auto deps_shell = std::make_unique<infrastructure::ProcessShellExecutor>();
  domain::ports::IFileSystem* fs_ptr = deps_fs.get();
  domain::ports::IShellExecutor* shell_ptr = deps_shell.get();

  application::DependencyCheckUseCase deps_uc(std::move(deps_shell), std::move(deps_fs));
  deps_uc.register_parser(std::make_unique<infrastructure::ConanDependencyParser>(fs_ptr));
  deps_uc.register_parser(std::make_unique<infrastructure::VcpkgDependencyParser>(fs_ptr));
  deps_uc.register_parser(std::make_unique<infrastructure::CMakeDependencyParser>(fs_ptr));
  deps_uc.register_version_checker(
      std::make_unique<infrastructure::ConanVersionChecker>(shell_ptr));
  deps_uc.register_version_checker(
      std::make_unique<infrastructure::VcpkgVersionChecker>(shell_ptr));
  deps_uc.register_version_checker(std::make_unique<infrastructure::CMakeVersionChecker>());

  auto result = deps_uc.execute(repo_root, dep_opts);
  if (!dep_opts.display_tree) {
    print_dependency_table(result, dep_opts.verbose);
  }

  if (!result.duplicates.empty()) {
    Console::print_warning_block("Duplicate dependencies detected");
    for (const auto& dup : result.duplicates) {
      Console::print_bullet(dup, 4);
    }
  }
  if (!result.lockfile_issues.empty()) {
    Console::print_warning_block("Lockfile issues");
    for (const auto& issue : result.lockfile_issues) {
      Console::print_bullet(issue, 4);
    }
  }
  if (dep_opts.generate_graph && !result.validations.empty()) {
    Console::print_info_block("Dependency graph written to " + dep_opts.graph_output_path);
  }
  if (dep_opts.check_updates) {
    SummaryReporter::DepUpdateSummary update_summary;
    update_summary.outdated = result.outdated;
    SummaryReporter::print_dep_updates(update_summary);
  }

  SummaryReporter::DepSummary summary;
  summary.total = static_cast<int>(result.validations.size());
  summary.valid = static_cast<int>(
      std::ranges::count_if(result.validations, [](const auto& v) { return v.ok; }));
  summary.invalid = summary.total - summary.valid;
  summary.duplicates = static_cast<int>(result.duplicates.size());
  summary.lockfile_issues = static_cast<int>(result.lockfile_issues.size());
  summary.outdated = static_cast<int>(result.outdated.size());
  SummaryReporter::print_dep_summary(summary);

  return static_cast<int>(result.success() ? domain::ExitCode::SUCCESS
                                           : domain::ExitCode::MISSING_DEPENDENCY);
}

int run_deps_command(std::span<char*> args, const domain::config::ProjectConfig& cfg,
                     const std::filesystem::path& repo_root, const std::string& config_path) {
  using namespace metis;
  if (args.size() > 2 &&
      (std::string_view(args[2]) == "lock" || std::string_view(args[2]) == "verify")) {
    return run_deps_lock_or_verify(cfg, config_path, args[2]);
  }

  const auto cli = parse_deps_cli(args);
  if (cli.do_manage) {
    return run_deps_manage(repo_root, cli.manage);
  }
  return run_deps_check(repo_root, cli.check);
}

// Handles the config-driven commands (install, sync, run, test, sanitizer,
// perf, build, deps): load .metis.toml first, then dispatch on subcmd.
int run_config_command(std::span<char*> args, std::string_view subcmd,
                       const std::string& config_path) {
  using namespace metis;

  auto shell = std::make_unique<infrastructure::ProcessShellExecutor>();
  auto fs = std::make_unique<infrastructure::OsFileSystem>();
  auto git_repo = std::make_unique<infrastructure::CliGitRepository>(
      std::make_unique<infrastructure::ProcessShellExecutor>());
  auto config_repo = std::make_unique<infrastructure::TomlConfigRepository>(
      std::make_unique<infrastructure::OsFileSystem>(),
      std::make_unique<infrastructure::ProcessShellExecutor>());

  domain::config::ProjectConfig cfg;
  std::filesystem::path repo_root;
  try {
    cfg = config_repo->load(config_path);
    repo_root = config_repo->find_git_root();
  } catch (const std::exception& e) {
    Console::print_error_block(
        e.what(), "Run \" metis init \" to create a config, or specify one with --config");
    return static_cast<int>(domain::ExitCode::CONFIG_ERROR);
  }

  if (subcmd == "install") {
    return run_install_command(cfg, repo_root, std::move(fs), std::move(git_repo));
  }
  if (subcmd == "sync") {
    return run_sync_command(cfg, repo_root, std::move(fs), std::move(git_repo));
  }
  if (subcmd == "test") {
    return run_test_command(args, std::move(cfg), repo_root, std::move(shell), std::move(fs));
  }
  if (subcmd == "sanitizer") {
    return run_sanitizer_command(args, cfg, repo_root, std::move(shell), std::move(fs));
  }
  if (subcmd == "perf") {
    return run_perf_command(args, cfg, repo_root, std::move(shell), std::move(fs));
  }
  if (subcmd == "run") {
    return run_run_command(args, cfg, repo_root, std::move(shell), std::move(git_repo),
                           std::move(fs));
  }
  if (subcmd == "build") {
    return run_build_command(args, repo_root);
  }
  if (subcmd == "deps") {
    return run_deps_command(args, cfg, repo_root, config_path);
  }

  // Unreachable: argparse rejects unknown subcommands before dispatch.
  return static_cast<int>(domain::ExitCode::INVALID_ARGUMENTS);
}

}  // namespace

int main(int argc, char** argv) {
  using namespace metis;

  auto argc_sz = static_cast<size_t>(argc);
  std::span<char*> args(argv, argc_sz);
  std::string config_path = preparse_config_path(args);

  ArgParser app("metis", "Fast C++20-powered pre-commit & CI generator");
  app.set_version("0.6.0")
      .add_option("-c", "--config", "Config file path", config_path)
      .add_subcommand("init", "Create default .metis.toml")
      .add_subcommand("install", "Generate & install .git/hooks/pre-commit")
      .add_subcommand("sync", "Sync environment: refresh hooks/workflows + validate checks")
      .add_subcommand("generate-gha", "Output GitHub Actions workflow")
      .add_subcommand("generate-gitlab", "Output GitLab CI workflow")
      .add_subcommand("run", "Execute checks on files")
      .add_subcommand("sanitizer", "Run sanitizer checks (ASan, UBSan, TSan, LSan)")
      .add_subcommand("test", "Run test and optional coverage checks")
      .add_subcommand("deps", "Validate project dependencies (conan, vcpkg, cmake)")
      .add_subcommand("build", "Configure and build the project with CMake")
      .add_subcommand("perf",
                      "Run performance checks (build time, binary size, benchmarks); "
                      "--level quick = binary size only [default: full]")
      .add_subcommand("compiler", "Detect, list, and resolve compilers")
      .add_subcommand("toolchain", "Manage and resolve toolchains");

  app.set_subcommand_help(
      "run",
      "Usage:\n"
      "  metis run [OPTIONS] [FILES...]\n\n"
      "Options:\n"
      "  --all-files              Run checks on all tracked files (cache disabled)\n"
      "  --diff-only              Run checks on the diff only (staged files, cache enabled)\n"
      "  --verbose, -V, --detail  Show detailed output\n"
      "  --dry-run, -n            Show what would be run without executing\n"
      "  --format, -f             Run in formatting mode (apply fixes)\n\n"
      "  --no-cache               Bypass check cache, force re-check\n\n"
      "Configuration (.metis.toml):\n"
      "  [[checks]]\n"
      "    name        = \"...\"         # Check identifier\n"
      "    command     = \"...\"         # Executable to run\n"
      "    args        = [...]         # Arguments passed to command\n"
      "    patterns    = [\"*.cpp\"]     # File patterns to match\n"
      "    enabled     = true          # Whether check is active\n"
      "    timeout     = 0             # Timeout in seconds (0 = none)\n"
      "    severity    = \"error\"       # Failure severity level\n\n"
      "  [execution]\n"
      "    parallel    = true          # Run checks concurrently\n\n"
      "  [exclude]\n"
      "    paths       = [\"build/\", \"third_party/\"]\n");

  app.set_subcommand_help("test",
                          "Usage:\n"
                          "  metis test [OPTIONS] [BUILD_DIR]\n\n"
                          "Options:\n"
                          "  --coverage               Enable coverage reporting\n"
                          "  --verbose, -V            Show detailed output\n\n"
                          "Configures and builds with Ninja (when available) and a local\n"
                          "compiler cache (ccache or sccache, when available) before ctest.\n\n"
                          "Configuration (.metis.toml):\n"
                          "  [test]\n"
                          "    build_dir          = \"build\"      # Build directory for tests\n"
                          "    coverage           = false          # Enable coverage by default\n"
                          "    line_threshold     = 80.0           # Minimum line coverage %\n"
                          "    branch_threshold   = 70.0           # Minimum branch coverage %\n"
                          "    function_threshold = 90.0           # Minimum function coverage %\n"
                          "    timeout            = 0              # Test timeout in seconds\n");

  app.set_subcommand_help("build",
                          "Usage:\n"
                          "  metis build [OPTIONS]\n\n"
                          "Options:\n"
                          "  --build-dir <dir>        Build directory [default: build]\n"
                          "  --clean                  Clean before build\n"
                          "  --verbose, -V            Show detailed output\n"
                          "  -j, --jobs <n>           Parallel build jobs\n\n"
                          "Uses Ninja (when available) and a local compiler cache\n"
                          "(ccache or sccache, when available). Existing build directories\n"
                          "keep their configured generator.\n");

  app.set_subcommand_help("sanitizer",
                          "Usage:\n"
                          "  metis sanitizer [OPTIONS]\n\n"
                          "Options:\n"
                          "  --verbose, -V            Show detailed output\n\n"
                          "Configuration (.metis.toml):\n"
                          "  [sanitizer]\n"
                          "    enabled   = false                 # Enable sanitizer checks\n"
                          "    types     = [\"address\", \"undefined\"]  # Sanitizer types to run\n"
                          "    build_dir = \"build\"               # Build directory\n"
                          "    timeout   = 0                     # Timeout in seconds\n");

  app.set_subcommand_help(
      "perf",
      "Usage:\n"
      "  metis perf [OPTIONS]\n\n"
      "Options:\n"
      "  --verbose, -V            Show detailed output\n"
      "  --level <quick|full>     Check level [default: full]\n\n"
      "Configuration (.metis.toml):\n"
      "  [perf]\n"
      "    enabled            = false         # Enable performance checks\n"
      "    build_dir          = \"build\"       # Build directory\n"
      "    binary_path        = \"...\"         # Path to built binary\n"
      "    max_binary_size_mb = 0             # Max binary size in MB (0 = no limit)\n"
      "    max_build_time_sec = 0             # Max build time in seconds (0 = no limit)\n"
      "    benchmark_regex    = \"\"            # Regex to match benchmark names\n");

  app.set_subcommand_help(
      "init",
      "Usage:\n"
      "  metis init [OPTIONS]\n\n"
      "Options:\n"
      "  --style <google|llvm|...>              Clang-format style [default: google]\n"
      "  --name <project-name>                  Project name\n"
      "  --indent-width <n>                     Indentation width\n"
      "  --column-limit <n>                     Maximum column width\n"
      "  --pointer-alignment <Left|Right|Middle>  Pointer alignment\n"
      "  --brace-style <Attach|Allman|...>        Brace style\n"
      "  --enable-clang-tidy, --tidy            Enable clang-tidy checks\n"
      "  --tidy-preset <minimal|standard|strict>  Tidy preset\n"
      "  --tidy-severity <note|warning|error>     Tidy severity\n"
      "  --tidy-header-filter <0|1|2>           Header filter level\n"
      "  --enable-cmake, --cmake                Generate CMakeLists.txt\n"
      "  --enable-conan                         Generate conanfile.py\n"
      "  --language <c|cpp>                     Project language [default: cpp]\n"
      "  --cmake-cpp-standard <17|20|23>        C++ standard for CMake\n"
      "  --cmake-c-standard <99|11|17|23>       C standard for CMake\n"
      "  --cmake-target-type <executable|...>   CMake target type\n"
      "  --cmake-enable-testing                 Enable testing in CMake\n"
      "  --cmake-enable-sanitizers              Enable sanitizers in CMake\n"
      "  --compiler-c-standard <99|11|17|23>    C standard for compiler checks\n"
      "  --generate-src                         Generate src/main.cpp or src/main.c\n"
      "  --interactive, -i                      Run interactive wizard\n");

  app.set_subcommand_help(
      "install",
      "Usage:\n"
      "  metis install\n\n"
      "Installs pre-commit hook and optionally CI workflows based on .metis.toml.\n\n"
      "Configuration (.metis.toml):\n"
      "  [output]\n"
      "    local_hook     = true       # Install .git/hooks/pre-commit\n"
      "    github_actions = false      # Generate GitHub Actions workflow\n"
      "    gitlab_ci      = false      # Generate GitLab CI workflow\n");

  app.set_subcommand_help("deps",
                          "Usage:\n"
                          "  metis deps [lock|verify] [OPTIONS]\n\n"
                          "Lock & verify:\n"
                          "  lock                     Resolve, fetch, and write .metis.lock\n"
                          "  verify                   Check lock, triplet, and cache offline\n\n"
                          "Inspect:\n"
                          "  --verbose, -V            Show detailed output\n"
                          "  --graph, -g              Generate dependency graph\n"
                          "  --tree, -t               Display dependency tree\n"
                          "  --check-updates, -u      Check for newer versions\n\n"
                          "Manage:\n"
                          "  --add <name> <version>   Add a dependency\n"
                          "  --remove <name>          Remove a dependency\n"
                          "  --update <name> <version>  Change a dependency's version\n"
                          "  --source <conan|vcpkg|cmake>  Restrict to one manifest\n"
                          "  --yes, -y                Skip confirmation prompts\n");

  app.set_subcommand_help("sync",
                          "Usage:\n"
                          "  metis sync\n\n"
                          "Refreshes hooks/workflows and validates every enabled check.\n"
                          "Self-heals missing tooling configs without overwriting user files.\n");

  app.set_subcommand_help("toolchain",
                          "Usage:\n"
                          "  metis toolchain list [--installed]\n"
                          "  metis toolchain which <command>\n"
                          "  metis toolchain use <id> [--global]\n"
                          "  metis toolchain env [id]\n"
                          "  metis toolchain install <compiler[@version]> [--dry-run]\n");

  app.set_subcommand_help("generate-gha",
                          "Usage:\n"
                          "  metis generate-gha\n\n"
                          "Writes .github/workflows/metis.yml at the repository root.\n");

  app.set_subcommand_help("generate-gitlab",
                          "Usage:\n"
                          "  metis generate-gitlab\n\n"
                          "Writes .gitlab-ci.yml at the repository root.\n");

  if (!app.parse(argc, argv)) {
    return 0;
  }

  try {
    std::string_view subcmd = app.get_subcommand();

    if (subcmd == "compiler") {
      return run_compiler_command(argc, argv);
    }
    if (subcmd == "toolchain") {
      return run_toolchain(argc, argv);
    }
    if (subcmd == "generate-gha" || subcmd == "generate-gitlab") {
      return run_generate_workflow(argc, argv, subcmd);
    }
    if (subcmd.empty()) {
      app.show_help();
      Console::print_hint_block("Run metis <command> --help for detailed usage");
      return static_cast<int>(domain::ExitCode::INVALID_ARGUMENTS);
    }
    if (subcmd == "init") {
      return run_init(args);
    }
    return run_config_command(args, subcmd, config_path);
  } catch (const std::exception& error) {
    Console::print_error_block(error.what(),
                               "If this persists, file an issue with --verbose output");
    return static_cast<int>(domain::ExitCode::GENERAL_ERROR);
  } catch (...) {
    Console::print_error_block("Unknown fatal error occurred", "Please report this bug");
    return static_cast<int>(domain::ExitCode::GENERAL_ERROR);
  }
}