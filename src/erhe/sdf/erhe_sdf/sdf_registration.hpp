#pragma once

#include <vector>

namespace erhe::sdf {

class Sdf_function_descriptor;

// One registration function per descriptor source file; each appends its descriptors.
void register_sdf_exemplars (std::vector<Sdf_function_descriptor>& table);
void register_sdf_primitives(std::vector<Sdf_function_descriptor>& table);
void register_sdf_operations(std::vector<Sdf_function_descriptor>& table);
void register_sdf_repeat    (std::vector<Sdf_function_descriptor>& table);
void register_sdf_profiles  (std::vector<Sdf_function_descriptor>& table);
void register_sdf_from_curve(std::vector<Sdf_function_descriptor>& table);

} // namespace erhe::sdf
