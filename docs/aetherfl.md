# AetherFL: Physics and Fluids

AetherFL contains 2D and 3D particle-like rigid body simulation, circular/spherical collision handling, springs, distance joints, and Smoothed Particle Hydrodynamics (SPH) fluids. It uses the shared `aether::Vec2` and `aether::Vec3` types.

Include the module with `#include <aetherfl/physics.hpp>`, or include `<aether/aether.hpp>` for all modules.

## Bodies and worlds

`Body2D` and `Body3D` are circle/sphere bodies. Their public state includes position, velocity, accumulated force, mass, radius, restitution, gravity scale, friction, and fixed/sleeping flags. A 2D body also has angle, angular velocity, and torque. A 3D body stores orientation as a four-float array and angular velocity and torque as vectors. Construct bodies before adding them to a `World2D` or `World3D`.

```cpp
#include <aetherfl/physics.hpp>

int main() {
    using namespace aetherfl;
    World2D world;
    world.gravity = {0.0f, -9.81f};

    Body2D ball({1.0f, 3.0f}, 1.0f, 0.25f);
    Body2D anchor({2.0f, 3.0f}, 1.0f, 0.2f);
    anchor.fixed = true;
    world.add(ball);
    world.add(anchor);

    Spring2D spring(ball, anchor, 1.0f, 18.0f, 1.2f);
    world.addSpring(spring);
    for (int i = 0; i < 60; ++i)
        world.step(1.0f / 60.0f, 2);
}
```

Worlds hold non-owning pointers to bodies, springs, and joints. Keep each object alive while it is in a world. Remove an object from the world before destroying it. Springs and distance joints also refer to their bodies, which must outlive the constraint.

`applyForce` and `applyTorque` accumulate input until the next simulation step and wake a sleeping dynamic body. Set `fixed` for an immovable body. A world has configurable gravity and an optional horizontal floor (`hasFloor`, `floorY`, and `floorFriction`). Body-body collision candidates are filtered with a spatial hash; bodies use radii, not arbitrary collider shapes.

Use impulses for one-time changes such as a jump or hit. `applyImpulse` changes linear velocity immediately by impulse divided by mass at the body's center; `applyAngularImpulse` changes angular velocity using the body's current inertia. Fixed bodies ignore impulses. `World2D::overlapCircle` and `World3D::overlapSphere` return all bodies intersecting a query circle or sphere, including each body's radius. These queries preserve world insertion order and accept an optional body to ignore.

```cpp
ball.applyImpulse({0.0f, 4.0f});
if (auto nearby = world.overlapCircle({ball.position.x, ball.position.y}, 1.0f); !nearby.empty()) {
    std::cout << "nearby bodies: " << nearby.size() << '\n';
}
```

## Simulation timing

`step(deltaTime, substeps)` advances the simulation by the supplied interval, split into the requested number of substeps. Use a fixed `deltaTime` for stable behavior. `advance(frameDelta)` accumulates frame time and calls fixed-size steps using `fixedTimeStep`, while limiting large frame deltas with `maxFrameDelta` and catch-up work with `maxCatchUpSteps`. It returns the number of fixed steps performed.

Both worlds support `raycast` for the nearest body and `raycastAll` for all hits ordered by distance. Directions are normalized internally, and `maxDistance` is measured in world units. A ray starting inside a circle or sphere reports the exit surface. The optional `ignore` body is skipped. Queries use the worlds' current body positions and their circle/sphere radii.

After each `step`, `collisionEvents` contains body-to-body contacts with `Enter`, `Stay`, or `Exit` phase, contact point, normal (from `a` toward `b`), and penetration. Assign `collisionCallback` to receive the same events after simulation. Events do not include the world floor, which has no body object.

```cpp
if (auto hit = world.raycast({0, 3}, {0, -1}, 10.0f)) {
    std::cout << "hit at distance " << hit->distance << '\n';
}
world.collisionCallback = [](const CollisionEvent2D& event) {
    if (event.phase == CollisionPhase::Enter) playImpact();
};
```

```cpp
// Once per rendered frame:
const int simulatedSteps = world.advance(frameSeconds);
const float alpha = world.interpolationAlpha();
```

`interpolationAlpha()` is available for blending a separately saved previous/current transform when rendering between physics ticks. `resetAccumulator()` clears pending fractional time. Sleeping can be tuned or disabled with the world sleep settings. `reserve` lets the world preallocate storage when expected object counts are known.

## Springs and joints

`Spring2D`/`Spring3D` apply spring and damping forces. Their default rest length (`-1`) is inferred from the initial body positions. Stiffness and damping are constructor parameters and can also be adjusted through their public fields. `DistanceJoint2D`/`DistanceJoint3D` keep a target separation; their default distance (`-1`) is likewise inferred at construction. Add constraints with `addSpring` or `addJoint`, and remove them when no longer used.

## ObjectPool

`ObjectPool<T, BlockSize>` provides stable-address storage for frequently created objects. `create(args...)` constructs an object and returns a reference; `destroy` ends that object's lifetime and returns its slot for reuse. `size()` reports active objects and `capacity()` reports allocated slots. Pointers/references to a destroyed pooled object are invalid for use, even if a later object reuses the same address. The pool is non-copyable.

## SPH fluids

`SPHFluid2D` and `SPHFluid3D` are aliases for `SPHFluid<2>` and `SPHFluid<3>`. Particle positions, velocities, density, and pressure are stored in public vectors. Add particles with `addParticle`, optionally set bounds with `setBounds`, and advance with `step(deltaTime, substeps)`. `updateDensityPressure()` refreshes density and pressure estimates.

The main tuning values are `particleMass`, `smoothingRadius`, `restDensity`, `pressureStiffness`, `viscosity`, `particleRadius`, and `restitution`; `gravity` controls acceleration. The spatial grid accelerates neighbor lookup. Bounds are disabled until `setBounds` is called. Reserve expected particle storage before stepping to reduce allocations.

```cpp
SPHFluid2D fluid({}, 0.5f);
fluid.gravity = {0.0f, -9.81f};
fluid.setBounds({0.0f, 0.0f}, {10.0f, 6.0f});
fluid.addParticle({2.0f, 4.0f});
fluid.addParticle({2.2f, 4.0f});
fluid.step(1.0f / 60.0f, 2);
```

## Scope and examples

This module provides useful foundational simulation, not a full rigid-body engine: body collision geometry is limited to circles/spheres, and the worlds do not expose general polygon or mesh colliders. Tune time steps, masses, radii, and solver parameters for the scale of your simulation.

The combined `examples/aether_demo.cpp` contains a small 2D world and spring. `examples/aether_benchmark_demo.cpp` focuses on graphics benchmarking rather than physics.

