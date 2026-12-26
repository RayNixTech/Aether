#include "c_api.h"
#include "physics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
thread_local std::string g_last_error;

void set_error(const char* message) { g_last_error = message ? message : "unknown error"; }
void set_exception(const std::exception& error) { g_last_error = error.what(); }

bool all_finite(std::initializer_list<float> values) {
    for (float v : values) if (!std::isfinite(v)) { set_error("value must be finite"); return false; }
    return true;
}
}

struct AetherFlBody2D {
    aetherfl::Body2D* value;
};

struct AetherFlSpring2D {
    aetherfl::Spring2D* value;
};

struct AetherFlDistanceJoint2D {
    aetherfl::DistanceJoint2D* value;
};

struct AetherFlWorld2D {
    aetherfl::World2D value;
    std::vector<AetherFlBody2D*> bodies;
    std::vector<AetherFlSpring2D*> springs;
    std::vector<AetherFlDistanceJoint2D*> joints;
    std::vector<aetherfl::CollisionEvent2D> collisions;

    std::unordered_map<const aetherfl::Body2D*, AetherFlBody2D*> handles;

    AetherFlBody2D* find_body(const aetherfl::Body2D* cpp_body) const {
        const auto found = handles.find(cpp_body);
        return found == handles.end() ? nullptr : found->second;
    }
};

extern "C" {

uint32_t aetherfl_abi_version(void) { g_last_error.clear(); return 1u; }
const char* aetherfl_last_error(void) { return g_last_error.c_str(); }
void aetherfl_clear_error(void) { g_last_error.clear(); }

AetherFlWorld2D* aetherfl_world2d_create(void) {
    g_last_error.clear();
    try {
        auto world = std::make_unique<AetherFlWorld2D>();
        // Called once per fixed step, so advance() neither loses nor duplicates events.
        world->value.collisionCallback = [w = world.get()](const aetherfl::CollisionEvent2D& event) { w->collisions.push_back(event); };
        return world.release();
    }
    catch (const std::exception& error) { set_exception(error); return nullptr; }
    catch (...) { set_error("failed to create 2D world"); return nullptr; }
}

void aetherfl_world2d_destroy(AetherFlWorld2D* world) {
    if (!world) return;
    g_last_error.clear();
    // The whole world goes away, so nothing needs to be unlinked one by one.
    for (auto* spring : world->springs) { delete spring->value; delete spring; }
    for (auto* joint : world->joints) { delete joint->value; delete joint; }
    for (auto* body : world->bodies) { delete body->value; delete body; }
    delete world;
}

void aetherfl_world2d_set_gravity(AetherFlWorld2D* world, float x, float y) {
    g_last_error.clear();
    if (!world) { set_error("world is null"); return; }
    if (!all_finite({x, y})) return;
    world->value.gravity = aether::Vec2{x, y};
}

AetherFlBody2D* aetherfl_world2d_add_body(AetherFlWorld2D* world,
                                           float x, float y,
                                           float mass, float radius) {
    g_last_error.clear();
    if (!world) { set_error("world is null"); return nullptr; }
    if (!all_finite({x, y})) return nullptr;
    try {
        auto value = std::make_unique<aetherfl::Body2D>(aether::Vec2{x, y}, mass, radius);
        auto handle = std::make_unique<AetherFlBody2D>();
        handle->value = value.get();
        // Reserve first so that nothing can throw after the world holds the pointer.
        world->bodies.reserve(world->bodies.size() + 1);
        world->value.bodies.reserve(world->value.bodies.size() + 1);
        world->handles.emplace(value.get(), handle.get());
        world->value.add(*value);
        world->bodies.push_back(handle.get());
        value.release();
        return handle.release();
    } catch (const std::exception& error) { set_exception(error); return nullptr; }
    catch (...) { set_error("failed to create 2D body"); return nullptr; }
}

void aetherfl_world2d_remove_body(AetherFlWorld2D* world, AetherFlBody2D* body) {
    g_last_error.clear();
    if (!world) { set_error("world is null"); return; }
    if (!body) { set_error("body is null"); return; }
    auto found = std::find(world->bodies.begin(), world->bodies.end(), body);
    if (found == world->bodies.end()) { set_error("body belongs to another world or was already removed"); return; }

    for (auto it = world->springs.begin(); it != world->springs.end();) {
        auto* spring = *it;
        if (spring->value && (&spring->value->a == body->value || &spring->value->b == body->value)) {
            world->value.remove(*spring->value); delete spring->value; delete spring; it = world->springs.erase(it);
        } else ++it;
    }
    for (auto it = world->joints.begin(); it != world->joints.end();) {
        auto* joint = *it;
        if (joint->value && (&joint->value->a == body->value || &joint->value->b == body->value)) {
            world->value.remove(*joint->value); delete joint->value; delete joint; it = world->joints.erase(it);
        } else ++it;
    }
    const auto* removed = body->value;
    std::erase_if(world->collisions, [removed](const auto& event) { return event.a == removed || event.b == removed; });
    world->handles.erase(removed);
    world->value.remove(*body->value);
    world->bodies.erase(found);
    delete body->value;
    delete body;
}

void aetherfl_world2d_step(AetherFlWorld2D* world, float delta_time, int substeps) {
    g_last_error.clear();
    if (!world) { set_error("world is null"); return; }
    try { world->value.step(delta_time, substeps); }
    catch (const std::exception& error) { set_exception(error); }
    catch (...) { set_error("failed to step 2D world"); }
}

int aetherfl_world2d_advance(AetherFlWorld2D* world, float frame_delta) {
    g_last_error.clear();
    if (!world) { set_error("world is null"); return 0; }
    try { return world->value.advance(frame_delta); }
    catch (const std::exception& error) { set_exception(error); return 0; }
    catch (...) { set_error("failed to advance 2D world"); return 0; }
}

size_t aetherfl_world2d_body_count(const AetherFlWorld2D* world) { return world ? world->bodies.size() : 0u; }

void aetherfl_body2d_get_position(const AetherFlBody2D* body, float* x, float* y) {
    g_last_error.clear();
    if (!body) { set_error("body is null"); return; }
    if (x) *x = body->value->position.x;
    if (y) *y = body->value->position.y;
}

void aetherfl_body2d_set_fixed(AetherFlBody2D* body, int fixed) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return; } body->value->fixed = fixed != 0; body->value->wake();
}

void aetherfl_body2d_apply_impulse(AetherFlBody2D* body, float x, float y) {
    g_last_error.clear();
    if (!body) { set_error("body is null"); return; }
    try { body->value->applyImpulse(aether::Vec2{x, y}); }
    catch (const std::exception& error) { set_exception(error); }
}

void aetherfl_body2d_get_velocity(const AetherFlBody2D* body, float* x, float* y) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return; }
    if (x) *x = body->value->velocity.x;
    if (y) *y = body->value->velocity.y;
}
void aetherfl_body2d_set_velocity(AetherFlBody2D* body, float x, float y) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return; } if (!all_finite({x, y})) return; body->value->velocity = aether::Vec2{x, y}; body->value->wake();
}
void aetherfl_body2d_set_position(AetherFlBody2D* body, float x, float y) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return; } if (!all_finite({x, y})) return; body->value->position = aether::Vec2{x, y}; body->value->wake();
}
void aetherfl_body2d_apply_force(AetherFlBody2D* body, float x, float y) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return; } if (!all_finite({x, y})) return; body->value->applyForce(aether::Vec2{x, y});
}
void aetherfl_body2d_apply_torque(AetherFlBody2D* body, float value) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return; } if (!all_finite({value})) return; body->value->applyTorque(value);
}
float aetherfl_body2d_get_angle(const AetherFlBody2D* body) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return 0.0f; } return body->value->angle;
}
void aetherfl_body2d_set_restitution(AetherFlBody2D* body, float value) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return; } if (!all_finite({value})) return; body->value->restitution = value;
}
void aetherfl_body2d_set_friction(AetherFlBody2D* body, float value) {
    g_last_error.clear(); if (!body) { set_error("body is null"); return; } if (!all_finite({value})) return; if (value < 0.0f) { set_error("friction must not be negative"); return; } body->value->friction = value;
}

void aetherfl_world2d_set_floor(AetherFlWorld2D* world, int enabled, float floor_y, float friction) {
    g_last_error.clear(); if (!world) { set_error("world is null"); return; }
    if (!all_finite({floor_y, friction})) return;
    world->value.hasFloor = enabled != 0; world->value.floorY = floor_y; world->value.floorFriction = friction;
}

int aetherfl_world2d_raycast(AetherFlWorld2D* world, float origin_x, float origin_y,
                             float direction_x, float direction_y, float max_distance,
                             AetherFlRaycastHit2D* hit) {
    g_last_error.clear();
    if (!world) { set_error("world is null"); return 0; }
    if (!hit) { set_error("hit is null"); return 0; }
    try {
        const auto result = world->value.raycast(aether::Vec2{origin_x, origin_y}, aether::Vec2{direction_x, direction_y}, max_distance);
        if (!result) return 0;
        hit->body = world->find_body(result->body); hit->distance = result->distance;
        hit->point_x = result->point.x; hit->point_y = result->point.y;
        hit->normal_x = result->normal.x; hit->normal_y = result->normal.y;
        return 1;
    } catch (const std::exception& error) { set_exception(error); return 0; }
    catch (...) { set_error("raycast failed"); return 0; }
}

size_t aetherfl_world2d_overlap_circle(AetherFlWorld2D* world, float center_x, float center_y,
                                       float radius, AetherFlBody2D** bodies, size_t capacity) {
    g_last_error.clear(); if (!world) { set_error("world is null"); return 0u; }
    try {
        const auto overlaps = world->value.overlapCircle(aether::Vec2{center_x, center_y}, radius);
        if (bodies) for (size_t i = 0; i < overlaps.size() && i < capacity; ++i) bodies[i] = world->find_body(overlaps[i]);
        return overlaps.size();
    } catch (const std::exception& error) { set_exception(error); return 0u; }
    catch (...) { set_error("overlap query failed"); return 0u; }
}

size_t aetherfl_world2d_collision_count(const AetherFlWorld2D* world) { return world ? world->collisions.size() : 0u; }
int aetherfl_world2d_get_collision(const AetherFlWorld2D* world, size_t index, AetherFlCollision2D* collision) {
    g_last_error.clear(); if (!world) { set_error("world is null"); return 0; } if (!collision) { set_error("collision is null"); return 0; }
    if (index >= world->collisions.size()) return 0;
    const auto& event = world->collisions[index];
    collision->phase = static_cast<int>(event.phase);
    collision->body_a = world->find_body(event.a);
    collision->body_b = world->find_body(event.b);
    collision->point_x = event.point.x; collision->point_y = event.point.y;
    collision->normal_x = event.normal.x; collision->normal_y = event.normal.y; collision->penetration = event.penetration;
    return 1;
}
void aetherfl_world2d_clear_collisions(AetherFlWorld2D* world) { g_last_error.clear(); if (world) world->collisions.clear(); else set_error("world is null"); }

AetherFlSpring2D* aetherfl_world2d_add_spring(AetherFlWorld2D* world, AetherFlBody2D* body_a,
                                               AetherFlBody2D* body_b, float rest_length,
                                               float stiffness, float damping) {
    g_last_error.clear();
    if (!world || !body_a || !body_b) { set_error("world or body is null"); return nullptr; }
    if (std::find(world->bodies.begin(), world->bodies.end(), body_a) == world->bodies.end() ||
        std::find(world->bodies.begin(), world->bodies.end(), body_b) == world->bodies.end()) { set_error("body belongs to another world"); return nullptr; }
    if (!all_finite({rest_length, stiffness, damping})) return nullptr;
    try {
        auto value = std::make_unique<aetherfl::Spring2D>(*body_a->value, *body_b->value, rest_length, stiffness, damping);
        auto handle = std::make_unique<AetherFlSpring2D>();
        handle->value = value.get();
        world->springs.reserve(world->springs.size() + 1);
        world->value.springs.reserve(world->value.springs.size() + 1);
        world->value.addSpring(*value);
        world->springs.push_back(handle.get());
        value.release();
        return handle.release();
    } catch (const std::exception& error) { set_exception(error); return nullptr; }
    catch (...) { set_error("failed to create spring"); return nullptr; }
}
void aetherfl_world2d_remove_spring(AetherFlWorld2D* world, AetherFlSpring2D* spring) {
    g_last_error.clear(); if (!world || !spring) { set_error("world or spring is null"); return; }
    auto found = std::find(world->springs.begin(), world->springs.end(), spring); if (found == world->springs.end()) { set_error("spring belongs to another world or was already removed"); return; }
    world->value.remove(*spring->value); world->springs.erase(found); delete spring->value; delete spring;
}

AetherFlDistanceJoint2D* aetherfl_world2d_add_distance_joint(AetherFlWorld2D* world, AetherFlBody2D* body_a,
                                                              AetherFlBody2D* body_b, float distance,
                                                              float stiffness) {
    g_last_error.clear();
    if (!world || !body_a || !body_b) { set_error("world or body is null"); return nullptr; }
    if (std::find(world->bodies.begin(), world->bodies.end(), body_a) == world->bodies.end() ||
        std::find(world->bodies.begin(), world->bodies.end(), body_b) == world->bodies.end()) { set_error("body belongs to another world"); return nullptr; }
    if (!all_finite({distance, stiffness})) return nullptr;
    try {
        auto value = std::make_unique<aetherfl::DistanceJoint2D>(*body_a->value, *body_b->value, distance, stiffness);
        auto handle = std::make_unique<AetherFlDistanceJoint2D>();
        handle->value = value.get();
        world->joints.reserve(world->joints.size() + 1);
        world->value.joints.reserve(world->value.joints.size() + 1);
        world->value.addJoint(*value);
        world->joints.push_back(handle.get());
        value.release();
        return handle.release();
    } catch (const std::exception& error) { set_exception(error); return nullptr; }
    catch (...) { set_error("failed to create joint"); return nullptr; }
}
void aetherfl_world2d_remove_distance_joint(AetherFlWorld2D* world, AetherFlDistanceJoint2D* joint) {
    g_last_error.clear(); if (!world || !joint) { set_error("world or joint is null"); return; }
    auto found = std::find(world->joints.begin(), world->joints.end(), joint); if (found == world->joints.end()) { set_error("joint belongs to another world or was already removed"); return; }
    world->value.remove(*joint->value); world->joints.erase(found); delete joint->value; delete joint;
}

}
