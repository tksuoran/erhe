#pragma once

#include <glm/glm.hpp>

#include <memory>

namespace erhe::primitive {
    class Material;
}

namespace editor {

class Make_mesh_config
{
public:
    std::shared_ptr<erhe::primitive::Material> material      {};
    int                                        instance_count{1};
    float                                      instance_gap  {0.5f};
    float                                      object_scale  {1.0f};
    int                                        detail        {4};
    float                                      mass_scale    {0.0f};
    // Texture coordinate 0 scale of the Curved Shapes sphere; 4 x 2 is Material Maker's preview sphere.
    glm::vec2                                  sphere_uv_scale{4.0f, 2.0f};
};

}
