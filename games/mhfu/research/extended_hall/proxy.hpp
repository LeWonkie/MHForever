#pragma once

#include "presence.hpp"
#include "backend.hpp"

#include <cmath>

namespace hall_lab {
using Draw = mhf::psp::gpu::DrawInfo;
using Point = std::array<float, 3>;
using Rig = std::array<Point, 11>;

inline Point affine(const std::array<float, 12> &m, Point p) {
    Point result{};
    for (unsigned i = 0; i < 3; ++i)
        result[i] = m[i] * p[0] + m[i+3] * p[1] + m[i+6] * p[2] + m[i+9];
    return result;
}

// The caller must supply a calibrated hall-to-eye reference, never an arbitrary model draw.
// Diagnostic geometry only. All joints must fit to avoid sending unbounded coordinates to the sink.
inline std::optional<Rig> project(const Pose &pose, const Draw &reference) {
    if (reference.through || reference.clear || reference.projection[15] != 0 ||
        reference.viewport[0] == 0 || reference.viewport[1] == 0) return {};
    const float step = pose.animation == 1 ? 0.23f : 0.f;
    Rig rig{{{0,1.72f,0}, {0,1.49f,0}, {0,.91f,0},
             {-.24f,1.44f,0}, {-.34f,.93f,step}, {.24f,1.44f,0}, {.34f,.93f,-step},
             {-.14f,.48f,-step}, {-.16f,0,-step}, {.14f,.48f,step}, {.16f,0,step}}};
    const float angle = static_cast<float>(pose.yaw) * (3.14159265f / 18000.f);
    const float c = std::cos(angle), s = std::sin(angle);
    const auto &m = reference.projection;
    const auto &v = reference.viewport;
    for (auto &p : rig) {
        p = {c*p[0]+s*p[2], p[1], -s*p[0]+c*p[2]};
        for (unsigned i = 0; i < 3; ++i)
            p[i] += (static_cast<float>(pose.position[i]) - 1000000.f) * .001f;
        const Point eye = affine(reference.view, affine(reference.world, p));
        auto clip = [&](unsigned i) { return m[i]*eye[0]+m[i+4]*eye[1]+m[i+8]*eye[2]+m[i+12]; };
        const float w = clip(3);
        if (!std::isfinite(w) || w <= 0.0001f) return {};
        for (unsigned i = 0; i < 3; ++i) {
            const float ndc = clip(i) / w;
            if (!std::isfinite(ndc) || std::abs(ndc) > 1.f) return {};
            p[i] = ndc*v[i]+v[i+3] - (i < 2 ? v[i+6] : 0.f);
            if (!std::isfinite(p[i]) || std::abs(p[i]) > 65535.f) return {};
        }
    }
    return rig;
}

// Explicit native membership avoids duplicating a hunter after a departure or reorder.
inline std::optional<Rig> fifth(const Scene &scene, const std::array<Member, 4> &native,
                               Member extra, const Draw &reference, bool confirmed_hall) {
    if (!confirmed_hall || !scene.can_depart(native) ||
        std::find(native.begin(), native.end(), extra) != native.end()) return {};
    for (const auto &a : scene.actors())
        if (a.member == extra && a.last) return project(a.last->pose, reference);
    return {};
}
} // namespace hall_lab
