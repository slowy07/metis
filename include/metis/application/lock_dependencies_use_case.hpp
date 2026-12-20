#ifndef METIS_APPLICATION_LOCK_DEPENDENCIES_USE_CASE_HPP
#define METIS_APPLICATION_LOCK_DEPENDENCIES_USE_CASE_HPP

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "metis/domain/config.hpp"
#include "metis/domain/ports/file_system.hpp"
#include "metis/domain/ports/source_fetcher.hpp"
#include "metis/domain/ports/triplet_detector.hpp"

namespace metis::application {

struct LockDependenciesResult {
  bool success = false;
  std::string error_message;
  std::vector<std::string> messages;
  std::string lock_path;
};

class LockDependenciesUseCase {
 public:
  LockDependenciesUseCase(std::unique_ptr<domain::ports::ISourceFetcher> fetcher,
                          std::unique_ptr<domain::ports::ITripletDetector> detector,
                          std::unique_ptr<domain::ports::IFileSystem> file_system);

  [[nodiscard]] LockDependenciesResult execute(const domain::config::ProjectConfig& cfg,
                                               const std::filesystem::path& project_root);

 private:
  std::unique_ptr<domain::ports::ISourceFetcher> fetcher_;
  std::unique_ptr<domain::ports::ITripletDetector> detector_;
  std::unique_ptr<domain::ports::IFileSystem> file_system_;
};

}  // namespace metis::application

#endif  // METIS_APPLICATION_LOCK_DEPENDENCIES_USE_CASE_HPP
