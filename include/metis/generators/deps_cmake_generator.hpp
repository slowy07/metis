#ifndef METIS_GENERATORS_DEPS_CMAKE_GENERATOR_HPP
#define METIS_GENERATORS_DEPS_CMAKE_GENERATOR_HPP

#include <string>

#include "metis/domain/lockfile.hpp"

namespace metis::generators {

[[nodiscard]] std::string generate_deps_cmake(const domain::Lockfile& lock);

}  // namespace metis::generators

#endif  // METIS_GENERATORS_DEPS_CMAKE_GENERATOR_HPP
