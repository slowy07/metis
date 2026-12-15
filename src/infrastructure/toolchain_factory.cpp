#include "metis/infrastructure/toolchain_factory.hpp"

#include <cctype>
#include <memory>

#include "metis/domain/ports/file_system.hpp"
#include "metis/domain/ports/shell_executor.hpp"
#include "metis/domain/ports/toolchain_provider.hpp"
#include "metis/infrastructure/posix_toolchain_provider.hpp"

// Both Windows providers are declared unconditionally: the _WIN32 branch
// below constructs each of them, and the headers are portable declarations.
#include "metis/infrastructure/windows_clang_provider.hpp"
#include "metis/infrastructure/windows_gcc_provider.hpp"

namespace metis::infrastructure {

std::unique_ptr<domain::ports::IToolchainProvider> ToolchainFactory::create(
    const std::string& compiler, const std::string& version, domain::ports::IShellExecutor* shell,
    [[maybe_unused]] domain::ports::IFileSystem* fs) {
  std::string comp = compiler;

  for (char& chr : comp) {
    chr = static_cast<char>(std::tolower(static_cast<unsigned char>(chr)));
  }

#ifdef _WIN32
  if (comp == "gcc") {
    return std::make_unique<WindowsGccProvider>(shell, version);
  }
  if (comp == "clang") {
    return std::make_unique<WindowsClangProvider>(shell, version);
  }
#else
  if (comp == "gcc" || comp == "clang") {
    return std::make_unique<PosixToolchainProvider>(shell, comp, version);
  }
#endif
  return nullptr;
}
}  // namespace metis::infrastructure
