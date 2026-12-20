#ifndef METIS_APPLICATION_VERIFY_DEPENDENCIES_USE_CASE_HPP
#define METIS_APPLICATION_VERIFY_DEPENDENCIES_USE_CASE_HPP

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "metis/domain/config.hpp"
#include "metis/domain/ports/file_system.hpp"
#include "metis/domain/ports/source_fetcher.hpp"
#include "metis/domain/ports/triplet_detector.hpp"

namespace metis::application {

struct VerifyDependenciesResult {
  bool success = false;
  std::vector<std::string> issues;
};

class VerifyDependenciesUseCase {
 public:
  VerifyDependenciesUseCase(std::unique_ptr<domain::ports::ISourceFetcher> fetcher,
                            std::unique_ptr<domain::ports::ITripletDetector> detector,
                            std::unique_ptr<domain::ports::IFileSystem> file_system);

  [[nodiscard]] VerifyDependenciesResult execute(const domain::config::ProjectConfig& cfg,
                                                 const std::filesystem::path& project_root);

 private:
  std::unique_ptr<domain::ports::ISourceFetcher> fetcher_;
  std::unique_ptr<domain::ports::ITripletDetector> detector_;
  std::unique_ptr<domain::ports::IFileSystem> file_system_;
};

}  // namespace metis::application

#endif  // METIS_APPLICATION_VERIFY_DEPENDENCIES_USE_CASE_HPP
