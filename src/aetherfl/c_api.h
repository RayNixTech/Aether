#ifndef AETHERFL_C_API_H
#define AETHERFL_C_API_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(AETHER_CPU_SHARED)
#if defined(AETHER_CPU_BUILD)
#define AETHERFL_API __declspec(dllexport)
#else
#define AETHERFL_API __declspec(dllimport)
#endif
#else
#define AETHERFL_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AetherFlWorld2D AetherFlWorld2D;
typedef struct AetherFlBody2D AetherFlBody2D;
typedef struct AetherFlSpring2D AetherFlSpring2D;
typedef struct AetherFlDistanceJoint2D AetherFlDistanceJoint2D;

typedef struct AetherFlRaycastHit2D {
    AetherFlBody2D* body;
    float distance;
    float point_x;
    float point_y;
    float normal_x;
    float normal_y;
} AetherFlRaycastHit2D;

typedef struct AetherFlCollision2D {
    int phase;
    AetherFlBody2D* body_a;
    AetherFlBody2D* body_b;
    float point_x;
    float point_y;
    float normal_x;
    float normal_y;
    float penetration;
} AetherFlCollision2D;

AETHERFL_API uint32_t aetherfl_abi_version(void);
AETHERFL_API const char* aetherfl_last_error(void);
AETHERFL_API void aetherfl_clear_error(void);
AETHERFL_API AetherFlWorld2D* aetherfl_world2d_create(void);
AETHERFL_API void aetherfl_world2d_destroy(AetherFlWorld2D* world);
AETHERFL_API void aetherfl_world2d_set_gravity(AetherFlWorld2D* world, float x, float y);
AETHERFL_API AetherFlBody2D* aetherfl_world2d_add_body(AetherFlWorld2D* world,
                                                        float x, float y,
                                                        float mass, float radius);
AETHERFL_API void aetherfl_world2d_remove_body(AetherFlWorld2D* world,
                                                AetherFlBody2D* body);
AETHERFL_API void aetherfl_world2d_step(AetherFlWorld2D* world, float delta_time,
                                         int substeps);
AETHERFL_API int aetherfl_world2d_advance(AetherFlWorld2D* world, float frame_delta);
AETHERFL_API size_t aetherfl_world2d_body_count(const AetherFlWorld2D* world);
AETHERFL_API void aetherfl_body2d_get_position(const AetherFlBody2D* body, float* x, float* y);
AETHERFL_API void aetherfl_body2d_set_fixed(AetherFlBody2D* body, int fixed);
AETHERFL_API void aetherfl_body2d_apply_impulse(AetherFlBody2D* body, float x, float y);
AETHERFL_API void aetherfl_body2d_get_velocity(const AetherFlBody2D* body, float* x, float* y);
AETHERFL_API void aetherfl_body2d_set_velocity(AetherFlBody2D* body, float x, float y);
AETHERFL_API void aetherfl_body2d_set_position(AetherFlBody2D* body, float x, float y);
AETHERFL_API void aetherfl_body2d_apply_force(AetherFlBody2D* body, float x, float y);
AETHERFL_API void aetherfl_body2d_apply_torque(AetherFlBody2D* body, float value);
AETHERFL_API float aetherfl_body2d_get_angle(const AetherFlBody2D* body);
AETHERFL_API void aetherfl_body2d_set_restitution(AetherFlBody2D* body, float value);
AETHERFL_API void aetherfl_body2d_set_friction(AetherFlBody2D* body, float value);

AETHERFL_API void aetherfl_world2d_set_floor(AetherFlWorld2D* world, int enabled,
                                              float floor_y, float friction);
AETHERFL_API int aetherfl_world2d_raycast(AetherFlWorld2D* world,
                                           float origin_x, float origin_y,
                                           float direction_x, float direction_y,
                                           float max_distance,
                                           AetherFlRaycastHit2D* hit);
AETHERFL_API size_t aetherfl_world2d_overlap_circle(AetherFlWorld2D* world,
                                                     float center_x, float center_y,
                                                     float radius,
                                                     AetherFlBody2D** bodies,
                                                     size_t capacity);
AETHERFL_API size_t aetherfl_world2d_collision_count(const AetherFlWorld2D* world);
AETHERFL_API int aetherfl_world2d_get_collision(const AetherFlWorld2D* world,
                                                 size_t index,
                                                 AetherFlCollision2D* collision);
AETHERFL_API void aetherfl_world2d_clear_collisions(AetherFlWorld2D* world);

AETHERFL_API AetherFlSpring2D* aetherfl_world2d_add_spring(AetherFlWorld2D* world,
                                                           AetherFlBody2D* body_a,
                                                           AetherFlBody2D* body_b,
                                                           float rest_length,
                                                           float stiffness,
                                                           float damping);
AETHERFL_API void aetherfl_world2d_remove_spring(AetherFlWorld2D* world,
                                                  AetherFlSpring2D* spring);
AETHERFL_API AetherFlDistanceJoint2D* aetherfl_world2d_add_distance_joint(AetherFlWorld2D* world,
                                                                          AetherFlBody2D* body_a,
                                                                          AetherFlBody2D* body_b,
                                                                          float distance,
                                                                          float stiffness);
AETHERFL_API void aetherfl_world2d_remove_distance_joint(AetherFlWorld2D* world,
                                                          AetherFlDistanceJoint2D* joint);

#ifdef __cplusplus
}
#endif

#endif
