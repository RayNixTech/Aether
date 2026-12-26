#include <aetherfl/c_api.h>

#include <stdio.h>

int main(void) {
    if (aetherfl_abi_version() != 1u) return 1;

    AetherFlWorld2D* world = aetherfl_world2d_create();
    if (!world) {
        fputs("failed to create 2D world\n", stderr);
        return 1;
    }

    aetherfl_world2d_set_gravity(world, 0.0f, -9.81f);
    AetherFlBody2D* body = aetherfl_world2d_add_body(world, 0.0f, 10.0f, 1.0f, 0.5f);
    if (!body) {
        aetherfl_world2d_destroy(world);
        fputs("failed to create 2D body\n", stderr);
        return 1;
    }

    aetherfl_world2d_step(world, 1.0f / 60.0f, 1);
    float x = 99.0f;
    float y = 99.0f;
    aetherfl_body2d_get_position(body, &x, &y);

    if (aetherfl_world2d_body_count(world) != 1u) {
        aetherfl_world2d_remove_body(world, body);
        aetherfl_world2d_destroy(world);
        return 1;
    }

    AetherFlWorld2D* other = aetherfl_world2d_create();
    if (!other) {
        aetherfl_world2d_destroy(world);
        return 1;
    }
    aetherfl_clear_error();
    aetherfl_world2d_remove_body(other, body);
    if (aetherfl_last_error()[0] == '\0') {
        fputs("cross-world body removal did not report an error\n", stderr);
        aetherfl_world2d_destroy(other);
        aetherfl_world2d_destroy(world);
        return 1;
    }

    aetherfl_world2d_set_floor(world, 1, 0.0f, 0.6f);
    aetherfl_body2d_set_velocity(body, 1.0f, 2.0f);
    aetherfl_body2d_set_restitution(body, 0.5f);
    aetherfl_body2d_set_friction(body, 0.4f);

    aetherfl_world2d_destroy(other);
    aetherfl_world2d_destroy(world);
    return 0;
}
