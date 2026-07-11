#include "engine/modules/physics/PhysicsModule.h"

#include <cmath>
#include <memory>
#include <vector>

#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionShapes/btShapeHull.h>

namespace engine {
namespace {

btTransform toBt(const Eigen::Isometry3f& T) {
    const Eigen::Quaternionf q(T.rotation());
    const Eigen::Vector3f p = T.translation();
    btTransform bt;
    bt.setOrigin(btVector3(p.x(), p.y(), p.z()));
    bt.setRotation(btQuaternion(q.x(), q.y(), q.z(), q.w()));
    return bt;
}

Eigen::Isometry3f fromBt(const btTransform& bt) {
    const btQuaternion q = bt.getRotation();
    const btVector3 p = bt.getOrigin();
    Eigen::Isometry3f T = Eigen::Isometry3f::Identity();
    T.linear() = Eigen::Quaternionf(q.w(), q.x(), q.y(), q.z()).toRotationMatrix();
    T.translation() = Eigen::Vector3f(p.x(), p.y(), p.z());
    return T;
}

// Signed volume via the divergence theorem; watertight meshes give the enclosed volume.
float meshVolume(const Mesh& m) {
    double v = 0.0;
    for (const auto& t : m.tris) {
        const Eigen::Vector3f& a = m.verts[t[0]];
        const Eigen::Vector3f& b = m.verts[t[1]];
        const Eigen::Vector3f& c = m.verts[t[2]];
        v += static_cast<double>(a.dot(b.cross(c)));
    }
    return std::abs(static_cast<float>(v / 6.0));
}

}  // namespace

Result<PhysicsResult> PhysicsModule::run(const PhysicsRequest& in, const Context& ctx) {
    const auto& objs = in.scene.objects;
    for (std::size_t i = 0; i < objs.size(); ++i) {
        const Mesh& m = objs[i].mesh;
        if (objs[i].material.is_static) {
            if (m.tris.empty())
                return Result<PhysicsResult>::err("physics", "static object has no triangles");
        } else if (m.verts.size() < 4) {
            return Result<PhysicsResult>::err("physics", "dynamic object needs >= 4 vertices for a hull");
        }
    }

    btDefaultCollisionConfiguration collisionCfg;
    btCollisionDispatcher dispatcher(&collisionCfg);
    btDbvtBroadphase broadphase;
    btSequentialImpulseConstraintSolver solver;
    btDiscreteDynamicsWorld world(&dispatcher, &broadphase, &solver, &collisionCfg);
    world.setGravity(btVector3(in.scene.gravity.x(), in.scene.gravity.y(), in.scene.gravity.z()));

    // Owned Bullet resources, plus per-object bookkeeping to read poses back out.
    std::vector<std::unique_ptr<btCollisionShape>> shapes;
    std::vector<std::unique_ptr<btTriangleMesh>> triMeshes;
    std::vector<std::unique_ptr<btDefaultMotionState>> motions;
    std::vector<std::unique_ptr<btRigidBody>> bodies;
    struct Slot { btRigidBody* body; bool dynamic; Eigen::Vector3f centroid; Eigen::Isometry3f start; };
    std::vector<Slot> slots(objs.size());
    std::vector<btRigidBody*> dynamics;

    for (std::size_t i = 0; i < objs.size(); ++i) {
        const SceneObject& o = objs[i];
        const bool is_static = o.material.is_static;
        const Eigen::Isometry3f start =
            i < in.arrangement.transforms.size() ? in.arrangement.transforms[i] : o.transform;

        btCollisionShape* shape = nullptr;
        btScalar mass = 0;
        btVector3 inertia(0, 0, 0);
        Eigen::Vector3f centroid = Eigen::Vector3f::Zero();
        Eigen::Isometry3f world_tf = start;

        if (is_static) {
            auto tm = std::make_unique<btTriangleMesh>();
            for (const auto& t : o.mesh.tris) {
                const auto& a = o.mesh.verts[t[0]];
                const auto& b = o.mesh.verts[t[1]];
                const auto& c = o.mesh.verts[t[2]];
                tm->addTriangle({a.x(), a.y(), a.z()}, {b.x(), b.y(), b.z()}, {c.x(), c.y(), c.z()});
            }
            auto* mesh_shape = new btBvhTriangleMeshShape(tm.get(), true);
            triMeshes.push_back(std::move(tm));
            shape = mesh_shape;
        } else {
            // Center the hull on the mesh centroid so the body origin is its center of mass;
            // fold that offset back into the world transform to preserve position.
            centroid = o.mesh.centroid;
            btConvexHullShape raw;
            for (const auto& v : o.mesh.verts)
                raw.addPoint(btVector3(v.x() - centroid.x(), v.y() - centroid.y(), v.z() - centroid.z()), false);
            raw.recalcLocalAabb();
            raw.setMargin(cfg_.collision_margin);
            btShapeHull hull(&raw);
            hull.buildHull(cfg_.collision_margin);
            shape = new btConvexHullShape(
                reinterpret_cast<const btScalar*>(hull.getVertexPointer()), hull.numVertices(), sizeof(btVector3));
            mass = std::max(cfg_.min_mass, o.material.density_kg_m3 * meshVolume(o.mesh));
            shape->calculateLocalInertia(mass, inertia);
            world_tf = start * Eigen::Translation3f(centroid);
        }
        shape->setMargin(cfg_.collision_margin);
        shapes.emplace_back(shape);

        auto motion = std::make_unique<btDefaultMotionState>(toBt(world_tf));
        btRigidBody::btRigidBodyConstructionInfo info(mass, motion.get(), shape, inertia);
        info.m_friction = o.material.friction;
        info.m_restitution = o.material.restitution;
        auto body = std::make_unique<btRigidBody>(info);
        if (!is_static) {
            body->setActivationState(DISABLE_DEACTIVATION);  // keep velocities under our rest thresholds
            dynamics.push_back(body.get());
        }
        world.addRigidBody(body.get());
        slots[i] = Slot{body.get(), !is_static, centroid, start};
        motions.push_back(std::move(motion));
        bodies.push_back(std::move(body));
    }

    const float lin2 = cfg_.linear_rest * cfg_.linear_rest;
    const float ang2 = cfg_.angular_rest * cfg_.angular_rest;
    bool settled = dynamics.empty();
    int at_rest = 0;
    for (int step = 0; step < in.max_steps && !settled; ++step) {
        world.stepSimulation(cfg_.timestep, 0, cfg_.timestep);
        bool all_rest = true;
        for (btRigidBody* b : dynamics) {
            if (b->getLinearVelocity().length2() > lin2 || b->getAngularVelocity().length2() > ang2) {
                all_rest = false;
                break;
            }
        }
        at_rest = all_rest ? at_rest + 1 : 0;
        if (at_rest >= cfg_.rest_window) settled = true;
    }

    PhysicsResult out;
    out.settled = settled;
    out.resolved.transforms.resize(objs.size());
    for (std::size_t i = 0; i < objs.size(); ++i) {
        if (slots[i].dynamic) {
            const Eigen::Isometry3f T = fromBt(slots[i].body->getWorldTransform());
            out.resolved.transforms[i] = T * Eigen::Translation3f(-slots[i].centroid);
        } else {
            out.resolved.transforms[i] = slots[i].start;
        }
    }
    out.resolved.physically_valid = settled;

    for (auto& b : bodies) world.removeRigidBody(b.get());
    ctx.log("physics: settled=" + std::string(settled ? "yes" : "no"));
    return Result<PhysicsResult>::ok(std::move(out));
}

}  // namespace engine
