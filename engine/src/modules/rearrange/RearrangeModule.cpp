#include "engine/modules/rearrange/RearrangeModule.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>

#include <Eigen/Geometry>

#include "engine/modules/physics/PhysicsModule.h"

namespace engine {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool has(const std::string& hay, const std::string& needle) {
    return !needle.empty() && hay.find(needle) != std::string::npos;
}

Eigen::AlignedBox3f worldAabb(const Mesh& m, const Eigen::Isometry3f& T) {
    Eigen::AlignedBox3f b;
    for (const auto& v : m.verts) b.extend(T * v);
    return b;
}

bool overlapsXZ(const Eigen::AlignedBox3f& a, const Eigen::AlignedBox3f& b, float pad) {
    return a.min().x() - pad < b.max().x() && a.max().x() + pad > b.min().x() &&
           a.min().z() - pad < b.max().z() && a.max().z() + pad > b.min().z();
}

enum class Dir { OtherSide, Left, Right, Front, Back, Center };

Dir parseDir(const std::string& p) {
    if (has(p, "other side") || has(p, "across") || has(p, "opposite") || has(p, "far side"))
        return Dir::OtherSide;
    if (has(p, "center") || has(p, "centre") || has(p, "middle")) return Dir::Center;
    if (has(p, "left")) return Dir::Left;
    if (has(p, "right")) return Dir::Right;
    if (has(p, "back") || has(p, "behind") || has(p, "rear")) return Dir::Back;
    if (has(p, "front") || has(p, "forward") || has(p, "near")) return Dir::Front;
    return Dir::OtherSide;  // default for an unqualified "move"
}

}  // namespace

Result<std::vector<Arrangement>> RearrangeModule::run(const RearrangeRequest& in, const Context& ctx) {
    using R = Result<std::vector<Arrangement>>;
    const auto& objs = in.scene.objects;
    const std::string prompt = lower(in.prompt);

    // Target = a movable object named in the prompt (by label or material), else the sole movable one.
    int target = -1, movable = 0, lastMovable = -1;
    for (int i = 0; i < static_cast<int>(objs.size()); ++i) {
        if (objs[i].material.is_static) continue;
        ++movable; lastMovable = i;
        if (has(prompt, lower(objs[i].label)) || has(prompt, lower(objs[i].material.material_name))) {
            target = i; break;
        }
    }
    if (target < 0 && movable == 1) target = lastMovable;
    if (target < 0) return R::err("rearrange", "prompt names no movable target object");

    // Support = the largest static object by top-face XZ area — the surface we place onto.
    int support = -1; float bestArea = -1.f; Eigen::AlignedBox3f supportBox;
    for (int i = 0; i < static_cast<int>(objs.size()); ++i) {
        if (!objs[i].material.is_static) continue;
        Eigen::AlignedBox3f b = worldAabb(objs[i].mesh, objs[i].transform);
        float area = b.sizes().x() * b.sizes().z();
        if (area > bestArea) { bestArea = area; support = i; supportBox = b; }
    }
    if (support < 0) return R::err("rearrange", "no static support surface to place onto");

    const Eigen::AlignedBox3f box0 = worldAabb(objs[target].mesh, objs[target].transform);
    const Eigen::Vector3f c0 = box0.center();
    const Eigen::Vector3f half = 0.5f * box0.sizes();
    const Eigen::Vector3f sc = supportBox.center();
    const float supTop = supportBox.max().y();

    // Footprint centre stays within the support edges (minus a margin) so nothing overhangs.
    const float loX = supportBox.min().x() + half.x() + cfg_.support_margin;
    const float hiX = supportBox.max().x() - half.x() - cfg_.support_margin;
    const float loZ = supportBox.min().z() + half.z() + cfg_.support_margin;
    const float hiZ = supportBox.max().z() - half.z() - cfg_.support_margin;
    auto clampX = [&](float x) { return loX <= hiX ? std::clamp(x, loX, hiX) : sc.x(); };
    auto clampZ = [&](float z) { return loZ <= hiZ ? std::clamp(z, loZ, hiZ) : sc.z(); };

    Eigen::Vector2f goal;  // (x, z)
    switch (parseDir(prompt)) {
        case Dir::OtherSide: goal = {2.f * sc.x() - c0.x(), 2.f * sc.z() - c0.z()}; break;
        case Dir::Left:      goal = {supportBox.min().x(), c0.z()}; break;
        case Dir::Right:     goal = {supportBox.max().x(), c0.z()}; break;
        case Dir::Front:     goal = {c0.x(), supportBox.min().z()}; break;
        case Dir::Back:      goal = {c0.x(), supportBox.max().z()}; break;
        case Dir::Center:    goal = {sc.x(), sc.z()}; break;
    }
    goal = {clampX(goal.x()), clampZ(goal.y())};

    // Candidate goals: the requested spot plus a deterministic ring, in case it can't be reached.
    const float step = std::max(half.x(), half.z()) + cfg_.clearance;
    static const std::array<Eigen::Vector2f, 9> kRing = {{
        {0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}}};
    std::vector<Eigen::Vector2f> goals;
    for (const auto& o : kRing) {
        Eigen::Vector2f g{clampX(goal.x() + o.x() * step), clampZ(goal.y() + o.y() * step)};
        bool dup = std::any_of(goals.begin(), goals.end(),
                               [&](const Eigen::Vector2f& e) { return (e - g).squaredNorm() < 1e-8f; });
        if (!dup) goals.push_back(g);
        if (static_cast<int>(goals.size()) >= cfg_.max_eval) break;
    }

    const float diag = std::hypot(supportBox.sizes().x(), supportBox.sizes().z());
    const float invDiag = diag > 1e-6f ? 1.f / diag : 1.f;

    std::vector<Eigen::Isometry3f> base(objs.size());
    for (std::size_t i = 0; i < objs.size(); ++i) base[i] = objs[i].transform;

    PhysicsModule physics;
    std::vector<Arrangement> out;
    for (const auto& g : goals) {
        const float dy = (supTop + cfg_.drop_gap) - box0.min().y();
        const Eigen::Isometry3f cand =
            Eigen::Isometry3f(Eigen::Translation3f(g.x() - c0.x(), dy, g.y() - c0.z())) *
            objs[target].transform;

        // Egress: the moved footprint must clear every other movable object before we simulate.
        const Eigen::AlignedBox3f tbox = worldAabb(objs[target].mesh, cand);
        bool blocked = false;
        for (int i = 0; i < static_cast<int>(objs.size()) && !blocked; ++i)
            if (i != target && i != support)
                blocked = overlapsXZ(tbox, worldAabb(objs[i].mesh, base[i]), cfg_.clearance);
        if (blocked) continue;

        PhysicsRequest preq;
        preq.scene = in.scene;
        preq.arrangement.transforms = base;
        preq.arrangement.transforms[target] = cand;
        preq.max_steps = cfg_.max_steps;
        auto pr = physics.run(preq, ctx);
        if (!pr) return R::err(pr.error());

        Arrangement a;
        a.transforms = pr.value().resolved.transforms;
        const Eigen::AlignedBox3f fbox = worldAabb(objs[target].mesh, a.transforms[target]);
        const Eigen::Vector3f fc = fbox.center();
        const bool onTop = fbox.min().y() > supTop - cfg_.sink_tol;
        const bool onSupport = fc.x() > supportBox.min().x() && fc.x() < supportBox.max().x() &&
                               fc.z() > supportBox.min().z() && fc.z() < supportBox.max().z();
        a.physically_valid = pr.value().settled && onTop && onSupport;

        float clr = 1.f;
        for (int i = 0; i < static_cast<int>(objs.size()); ++i) {
            if (i == target || i == support) continue;
            const Eigen::AlignedBox3f ob = worldAabb(objs[i].mesh, base[i]);
            const float gx = std::max({ob.min().x() - fbox.max().x(), fbox.min().x() - ob.max().x(), 0.f});
            const float gz = std::max({ob.min().z() - fbox.max().z(), fbox.min().z() - ob.max().z(), 0.f});
            clr = std::min(clr, std::hypot(gx, gz) * invDiag);
        }
        const float goalMatch = 1.f - std::min(1.f, std::hypot(fc.x() - goal.x(), fc.z() - goal.y()) * invDiag);
        a.scores["goal_match"] = goalMatch;
        a.scores["clearance"] = std::min(1.f, clr);
        a.scores["displacement"] = std::min(1.f, std::hypot(fc.x() - c0.x(), fc.z() - c0.z()) * invDiag);
        a.scores["stability"] = a.physically_valid ? 1.f : 0.f;
        a.scores["total"] = 0.6f * goalMatch + 0.4f * std::min(1.f, clr);
        out.push_back(std::move(a));
    }

    if (out.empty()) return R::err("rearrange", "no candidate placement survived heuristics");

    std::stable_sort(out.begin(), out.end(), [](const Arrangement& a, const Arrangement& b) {
        if (a.physically_valid != b.physically_valid) return a.physically_valid;
        return a.scores.at("total") > b.scores.at("total");
    });
    if (in.n_candidates > 0 && static_cast<int>(out.size()) > in.n_candidates)
        out.resize(in.n_candidates);

    ctx.log("rearrange: " + std::to_string(out.size()) + " candidate(s), best valid=" +
            (out.front().physically_valid ? "yes" : "no"));
    return R::ok(std::move(out));
}

}  // namespace engine
