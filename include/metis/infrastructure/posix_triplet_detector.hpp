#ifndef METIS_INFRASTRUCTURE_POSIX_TRIPLET_DETECTOR_HPP
#define METIS_INFRASTRUCTURE_POSIX_TRIPLET_DETECTOR_HPP

#include <string_view>

#include "metis/domain/ports/shell_executor.hpp"
#include "metis/domain/ports/triplet_detector.hpp"

namespace metis::infrastructure {

class PosixTripletDetector final : public domain::ports::ITripletDetector {
 public:
  explicit PosixTripletDetector(domain::ports::IShellExecutor& shell);

  [[nodiscard]] domain::Triplet detect(std::string_view language,
                                       std::string_view standard) const override;

 private:
  domain::ports::IShellExecutor& shell_;
};

}  // namespace metis::infrastructure

#endif  // METIS_INFRASTRUCTURE_POSIX_TRIPLET_DETECTOR_HPP
