#include "level/kit_rock_face.hpp"
#include "level/kit_part_blocks.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace editor {

namespace {

[[nodiscard]] auto get_patch_count(const Kit_rock_face& face) -> std::size_t // of a patch row
{
    return static_cast<std::size_t>((face.columns / face.patch_width) + 1);
}

} // anonymous namespace

auto check_kit_rock_face(const Kit_rock_face& face) -> std::string
{
    if ((face.rows.size() < 2) || (face.columns < 2) || (face.columns >= static_cast<int>(c_max_kit_points))) {
        return fmt::format("The rock face has {} rows and {} columns; it takes 2 or more of each", face.rows.size(), face.columns);
    }
    if ((face.rows.size() * static_cast<std::size_t>(face.columns + 1)) > c_max_kit_points) {
        return fmt::format("The rock face has {} points; a list takes {}", face.rows.size() * static_cast<std::size_t>(face.columns + 1), c_max_kit_points);
    }
    // Neighbours move toward each other by at most the jitter of both.
    if (!(face.length > 0.0f) || (face.side_jitter < 0.0f) || ((2.0f * face.side_jitter) >= (face.length / static_cast<float>(face.columns)))) {
        return fmt::format("The side jitter is {}; it takes 0 to less than half of a column", face.side_jitter);
    }
    if ((face.relief < 0.0f) || (face.noise < 0.0f) || (face.rim < 0.0f)) {
        return "Relief, noise and rim are 0 or more";
    }
    for (std::size_t r = 0; r < face.rows.size(); ++r) {
        const Kit_rock_face_row& row = face.rows[r];
        if (!(row.jitter >= 0.0f) || ((r > 0) && !((row.y - face.rows[r - 1].y) > (row.jitter + face.rows[r - 1].jitter)))) {
            return fmt::format("The row {} at {} with the jitter {} can meet the one below it", r + 1, row.y, row.jitter);
        }
        if (!face.patches.empty() && ((row.patch_row < 0) || (((static_cast<std::size_t>(row.patch_row) + 1) * get_patch_count(face)) > face.patches.size()))) {
            return fmt::format("The row {} is of the patch row {}; there are {} patches, {} to a row", r + 1, row.patch_row, face.patches.size(), get_patch_count(face));
        }
    }
    for (std::size_t k = 0; k < face.bulges.size(); ++k) {
        if (!(face.bulges[k].radius > 0.0f)) {
            return fmt::format("The bulge {} has the radius {}", k + 1, face.bulges[k].radius);
        }
    }
    if (!face.features.empty() && (face.features.size() != static_cast<std::size_t>(face.columns + 1))) {
        return fmt::format("{} features for {} columns of points", face.features.size(), face.columns + 1);
    }
    return {};
}

auto get_kit_rock_face_draw_count(const Kit_rock_face& face) -> int
{
    int count = 0;
    for (const Kit_rock_face_row& row : face.rows) {
        count += (face.columns + 1) * ((row.jitter > 0.0f) ? 3 : 2);
    }
    return count;
}

void make_kit_rock_face(Kit_random& random, const Kit_rock_face& face, std::vector<glm::vec3>& out_points)
{
    const int   columns = face.columns;
    const float cell_x  = face.length / static_cast<float>(columns);
    out_points.clear();
    for (std::size_t r = 0; r < face.rows.size(); ++r) {
        const Kit_rock_face_row& row     = face.rows[r];
        const bool               is_last = (r + 1) == face.rows.size();
        for (int i = 0; i <= columns; ++i) {
            const bool  end_column = (i == 0) || (i == columns);
            const float fade       = end_column ? 0.0f : (((i == 1) || (i == columns - 1)) ? 0.5f : 1.0f);
            const float x = (-0.5f * face.length) + (cell_x * static_cast<float>(i)) + (fade * face.side_jitter * random.next_range(-1.0f, 1.0f));
            const float y = (row.jitter > 0.0f) ? (row.y + (fade * row.jitter * random.next_range(-1.0f, 1.0f))) : row.y;
            float bulge_sum = 0.0f;
            for (const Kit_rock_bulge& bulge : face.bulges) {
                const float dx = x - bulge.x;
                const float dy = y - bulge.y;
                bulge_sum += bulge.amount * std::exp(-((dx * dx) + (dy * dy)) / (bulge.radius * bulge.radius));
            }
            const float patch   = face.patches.empty()  ? 0.0f : face.patches[(static_cast<std::size_t>(row.patch_row) * get_patch_count(face)) + static_cast<std::size_t>(i / face.patch_width)];
            const float feature = face.features.empty() ? 0.0f : face.features[static_cast<std::size_t>(i)];
            const float noise   = face.noise * random.next_range(-1.0f, 1.0f);
            const float offset  = fade * ((face.relief * (std::clamp(face.bulge_weight * bulge_sum, -1.2f, 1.2f) + patch + feature)) + noise);
            const float limited = is_last ? std::clamp(offset, -face.rim, face.rim) : offset;
            out_points.push_back(glm::vec3{x, y, std::max(face.least_z, row.z + limited)});
        }
    }
}

} // namespace editor
