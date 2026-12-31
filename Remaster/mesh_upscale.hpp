#pragma once
// Remaster: refinement of the flat original models with curved triangles (PN triangles, Vlachos et al. 2001).
// Soft edges follow the smoothed vertex normals (smoothing as LightWave: surface with FLAG bit 4 and SMAN angle);
// hard edges (crease above the smoothing angle, open borders) are rounded along their edge chain as a curve as long as the chain
// bends only slightly at a point, otherwise the point stays a corner. Edge points are computed once per edge, the mesh stays tight.
#include "formats/lwo.hpp"

#include <array>
#include <vector>

namespace sfa::remaster {

struct UpscaleOptions {
    int segments = 4;              // sub pieces per original edge
    float corner_deg = 50.0f;      // edge chain bends more → corner instead of curve
    float max_bulge = 0.15f;       // soft edges: bulge at most this fraction of the edge length (against long faces inflating)
    // protection of flat faces: polygons whose normals deviate by at most flat_deg and that lie in one plane form a region.
    // Protected are regions of at least two polygons or a single n-gon with at least 5 corners (single triangles/quads
    // are mostly facets of a rounding). Edges at a protected region bulge only in its plane. 0 = off.
    float flat_deg = 1.0f;
    // hard edge chains: only round a point if the neighbouring edges are at most length_ratio : 1 long and a neighbouring point bends
    // similarly (polygon as circle substitute); otherwise an intended corner. 0 = off (corner_deg only).
    float length_ratio = 2.0f;
    // soft edges: offset at the end point only as far as a smooth curve through the edge and the one continuing it most straight
    // is demanded from the neighbouring edge (slopes weighted by length); without a continuation (crease above corner_deg) the edge stays straight there.
    // diagonals in the polygon offset at most as far as the border edges. Prevents long straight parts (nacelles) from inflating.
    bool tilt_from_lines = true;
};

struct UpscaleStats {
    int flat_regions = 0;          // protected flat regions
    int flat_polys = 0;            // polygons in it
    float flat_max_dev = 0;        // largest deviation of a new point from the plane of its region (model units)
    float flat_orig_dev = 0;       // the same for the original points (unevenness already in the model)
    int crease_round = 0, crease_corner = 0;   // points of hard edge chains (exactly two hard edges): rounded / left as a corner
};

struct UpscaledMesh {
    formats::Lwo mesh;             // triangles only; surfaces as in the original, part_poly_base matching the new mesh
    std::vector<int> source_poly;  // per triangle: polygon of the source model (for hit zones of the .dmg)
    // per point the position without curvature on the original polygon (linearly subdivided): basis of the texture coordinates, so that the projection
    // hits the same texels as for the original; curved positions would shift the texture (e.g. rings of the ENT dome)
    std::vector<std::array<float, 3>> flat_points;
    UpscaleStats stats;
};

UpscaledMesh upscale_mesh(const formats::Lwo& m, const UpscaleOptions& opt = {});

} // namespace sfa::remaster
