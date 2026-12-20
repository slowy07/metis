#ifndef METIS_DOMAIN_PORTS_TRIPLET_DETECTOR_HPP
#define METIS_DOMAIN_PORTS_TRIPLET_DETECTOR_HPP

#include <string_view>

#include "metis/domain/triplet.hpp"

namespace metis::domain::ports {

struct ITripletDetector {
  virtual ~ITripletDetector() = default;

  [[nodiscard]] virtual Triplet detect(std::string_view language,
                                       std::string_view standard) const = 0;
};

}  // namespace metis::domain::ports

#endif  // METIS_DOMAIN_PORTS_TRIPLET_DETECTOR_HPP
