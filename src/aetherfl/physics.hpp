#pragma once

#include "../aether/math.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <functional>
#include <optional>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <unordered_map>
#include <vector>

namespace aetherfl {

// Stable-address storage for bodies and other frequently created physics objects.
template<class T,std::size_t BlockSize=128>
class ObjectPool {
    static_assert(BlockSize>0);
    struct Slot {
        alignas(T) std::byte storage[sizeof(T)];
        Slot* next=nullptr;
        bool active=false;
        T* location() noexcept { return reinterpret_cast<T*>(storage); }
        T* object() noexcept { return std::launder(reinterpret_cast<T*>(storage)); }
    };
public:
    ObjectPool()=default;
    ObjectPool(const ObjectPool&)=delete;
    ObjectPool& operator=(const ObjectPool&)=delete;
    ~ObjectPool(){clearObjects();}

    template<class... Args>
    T& create(Args&&... args) {
        if(!free_)addBlock();
        Slot* slot=free_;free_=slot->next;slot->next=nullptr;
        try { std::construct_at(slot->location(),std::forward<Args>(args)...); }
        catch(...) { slot->next=free_;free_=slot;throw; }
        slot->active=true;++size_;return *slot->object();
    }
    void destroy(T* object) {
        Slot* slot=findSlot(object);
        if(!slot||!slot->active)throw std::invalid_argument("object is not active in this pool");
        std::destroy_at(slot->object());slot->active=false;--size_;slot->next=free_;free_=slot;
    }
    void destroy(T& object){destroy(&object);}
    void clear() noexcept { clearObjects();free_=nullptr;size_=0;for(auto& block:blocks_)for(std::size_t i=0;i<BlockSize;++i){block[i].active=false;block[i].next=free_;free_=&block[i];} }
    std::size_t size()const noexcept{return size_;}
    std::size_t capacity()const noexcept{return blocks_.size()*BlockSize;}
private:
    std::vector<std::unique_ptr<Slot[]>> blocks_;
    Slot* free_=nullptr;
    std::size_t size_=0;
    void addBlock(){blocks_.push_back(std::make_unique<Slot[]>(BlockSize));auto& block=blocks_.back();for(std::size_t i=0;i<BlockSize;++i){block[i].next=free_;free_=&block[i];}}
    Slot* findSlot(T* object)const noexcept {
        if(!object)return nullptr;
        const auto address=reinterpret_cast<std::uintptr_t>(object);
        for(const auto& block:blocks_){const auto begin=reinterpret_cast<std::uintptr_t>(block.get());const auto end=begin+sizeof(Slot)*BlockSize;if(address>=begin&&address<end){const auto offset=address-begin;if(offset%sizeof(Slot)!=0)return nullptr;return const_cast<Slot*>(&block[offset/sizeof(Slot)]);}}
        return nullptr;
    }
    void clearObjects()noexcept{for(auto& block:blocks_)for(std::size_t i=0;i<BlockSize;++i)if(block[i].active){std::destroy_at(block[i].object());block[i].active=false;}}
};

namespace detail {
template<std::size_t N> struct CellHash {
    std::size_t operator()(const std::array<int,N>& cell)const noexcept {
        std::size_t hash=1469598103934665603ull;
        for(int value:cell){hash^=static_cast<std::size_t>(static_cast<std::uint32_t>(value));hash*=1099511628211ull;}
        return hash;
    }
};

template<std::size_t N>
class SpatialHash {
public:
    using Cell=std::array<int,N>;
    using Pair=std::pair<std::size_t,std::size_t>;
    void reserve(std::size_t count){grid_.reserve(count);activeCells_.reserve(count);pairs_.reserve(count*2);}
    template<class CellAt>
    void build(std::size_t count,CellAt&& cellAt) {
        for(auto& entry:grid_)entry.second.clear();
        activeCells_.clear();pairs_.clear();
        for(std::size_t i=0;i<count;++i){const Cell cell=cellAt(i);auto it=grid_.try_emplace(cell).first;if(it->second.empty())activeCells_.push_back(cell);it->second.push_back(i);}
        constexpr int neighborCount=N==2?9:27;
        for(const Cell& cell:activeCells_){const auto& here=grid_.at(cell);for(int code=0;code<neighborCount;++code){int v=code;Cell other=cell;for(std::size_t d=0;d<N;++d){other[d]+=(v%3)-1;v/=3;}if(other<cell)continue;const auto found=grid_.find(other);if(found==grid_.end())continue;const auto& there=found->second;
                if(other==cell){for(std::size_t i=0;i<here.size();++i)for(std::size_t j=i+1;j<here.size();++j)pairs_.emplace_back(here[i],here[j]);}
                else for(std::size_t i:here)for(std::size_t j:there)pairs_.emplace_back(std::min(i,j),std::max(i,j));
            }}
        ++buildCount_;
        if(buildCount_%32==0&&grid_.size()>activeCells_.size()*4+128){for(auto it=grid_.begin();it!=grid_.end();)if(it->second.empty())it=grid_.erase(it);else ++it;}
    }
    const std::vector<Pair>& pairs()const noexcept{return pairs_;}
private:
    std::unordered_map<Cell,std::vector<std::size_t>,CellHash<N>> grid_;
    std::vector<Cell> activeCells_;
    std::vector<Pair> pairs_;
    std::size_t buildCount_=0;
};
}

struct Body2D {
    aether::Vec2 position{}, velocity{}, force{};
    float mass=1, radius=0.5f, restitution=0, gravityScale=1, friction=0.5f;
    float angle=0, angularVelocity=0, torque=0;
    bool grounded=false, fixed=false, sleeping=false;
    float sleepTimer=0;
    Body2D* sleepSupport=nullptr;
    Body2D(aether::Vec2 position_,float mass_=1,float radius_=0.5f);
    float inertia() const { return 0.5f*mass*radius*radius; }
    void wake(){if(!fixed){sleeping=false;sleepTimer=0;}}
    void applyForce(aether::Vec2 value){wake();force+=value;}
    void applyTorque(float value){wake();torque+=value;}
    void applyImpulse(aether::Vec2 value);
    void applyAngularImpulse(float value);
};

struct Body3D {
    aether::Vec3 position{}, velocity{}, force{}, angularVelocity{}, torque{};
    std::array<float,4> orientation{1,0,0,0};
    float mass=1, radius=0.5f, restitution=0, gravityScale=1, friction=0.5f;
    bool grounded=false, fixed=false, sleeping=false;
    float sleepTimer=0;
    Body3D* sleepSupport=nullptr;
    Body3D(aether::Vec3 position_,float mass_=1,float radius_=0.5f);
    float inertia() const { return 0.4f*mass*radius*radius; }
    void wake(){if(!fixed){sleeping=false;sleepTimer=0;}}
    void applyForce(aether::Vec3 value){wake();force+=value;}
    void applyTorque(aether::Vec3 value){wake();torque+=value;}
    void applyImpulse(aether::Vec3 value);
    void applyAngularImpulse(aether::Vec3 value);
};

enum class CollisionPhase { Enter, Stay, Exit };
struct RaycastHit2D { Body2D* body=nullptr;float distance=0; aether::Vec2 point{},normal{}; };
struct RaycastHit3D { Body3D* body=nullptr;float distance=0; aether::Vec3 point{},normal{}; };
struct CollisionEvent2D { CollisionPhase phase=CollisionPhase::Enter;Body2D* a=nullptr;Body2D* b=nullptr;aether::Vec2 point{},normal{};float penetration=0; };
struct CollisionEvent3D { CollisionPhase phase=CollisionPhase::Enter;Body3D* a=nullptr;Body3D* b=nullptr;aether::Vec3 point{},normal{};float penetration=0; };

struct Spring2D {
    Body2D& a; Body2D& b; float restLength, stiffness=20, damping=1;
    Spring2D(Body2D& a_,Body2D& b_,float rest=-1,float stiffness_=20,float damping_=1);
    aether::Vec2 force() const;
};
struct DistanceJoint2D {
    Body2D& a; Body2D& b; float distance, stiffness=1;
    DistanceJoint2D(Body2D& a_,Body2D& b_,float distance_=-1,float stiffness_=1);
    void solve();
};
struct Spring3D {
    Body3D& a; Body3D& b; float restLength, stiffness=20, damping=1;
    Spring3D(Body3D& a_,Body3D& b_,float rest=-1,float stiffness_=20,float damping_=1);
    aether::Vec3 force() const;
};
struct DistanceJoint3D {
    Body3D& a; Body3D& b; float distance, stiffness=1;
    DistanceJoint3D(Body3D& a_,Body3D& b_,float distance_=-1,float stiffness_=1);
    void solve();
};

class World2D {
public:
    aether::Vec2 gravity{0,-9.81f};
    float floorY=0, floorFriction=0.6f;
    bool hasFloor=true;
    float fixedTimeStep=1.0f/60.0f, maxFrameDelta=0.25f;
    int maxCatchUpSteps=8;
    bool sleepingEnabled=true;
    float sleepLinearThreshold=0.025f, sleepAngularThreshold=0.025f,
          sleepAccelerationThreshold=0.1f, sleepDelay=0.5f;
    std::vector<Body2D*> bodies;
    std::vector<Spring2D*> springs;
    std::vector<DistanceJoint2D*> joints;
    std::vector<CollisionEvent2D> collisionEvents;
    std::function<void(const CollisionEvent2D&)> collisionCallback;
    Body2D& add(Body2D& body);
    Spring2D& addSpring(Spring2D& spring);
    DistanceJoint2D& addJoint(DistanceJoint2D& joint);
    bool remove(Body2D& body);
    bool remove(Spring2D& spring);
    bool remove(DistanceJoint2D& joint);
    void reserve(std::size_t bodyCount,std::size_t springCount=0,std::size_t jointCount=0){bodies.reserve(bodyCount);springs.reserve(springCount);joints.reserve(jointCount);broadphase_.reserve(bodyCount);springForceCache_.reserve(springCount);accelerationCache_.reserve(bodyCount);collisionTouched_.reserve(bodyCount);springAdjacency_.reserve(bodyCount);}
    void step(float deltaTime,int substeps=1);
    int advance(float frameDelta);
    std::optional<RaycastHit2D> raycast(aether::Vec2 origin,aether::Vec2 direction,float maxDistance,
                                        const Body2D* ignore=nullptr) const;
    std::vector<RaycastHit2D> raycastAll(aether::Vec2 origin,aether::Vec2 direction,float maxDistance,
                                         const Body2D* ignore=nullptr) const;
    std::vector<Body2D*> overlapCircle(aether::Vec2 center,float radius,const Body2D* ignore=nullptr) const;
    void resetAccumulator(){accumulator_=0;}
    float interpolationAlpha()const{return fixedTimeStep>0?static_cast<float>(accumulator_/fixedTimeStep):0;}
private:
    struct SpringLink {std::size_t index;float sign;};
    detail::SpatialHash<2> broadphase_;
    std::vector<Spring2D*> springTopology_;
    std::unordered_map<Body2D*,std::vector<SpringLink>> springAdjacency_;
    std::vector<aether::Vec2> springForceCache_,accelerationCache_;
    std::vector<std::uint8_t> collisionTouched_;
    double accumulator_=0;
    bool springTopologyDirty_=true;
    std::vector<CollisionEvent2D> previousContacts_,contactScratch_;
    void rebuildSpringAdjacency();
    static void resolve(Body2D& a,Body2D& b);
};

class World3D {
public:
    aether::Vec3 gravity{0,-9.81f,0};
    float floorY=0, floorFriction=0.6f;
    bool hasFloor=true;
    float fixedTimeStep=1.0f/60.0f, maxFrameDelta=0.25f;
    int maxCatchUpSteps=8;
    bool sleepingEnabled=true;
    float sleepLinearThreshold=0.025f, sleepAngularThreshold=0.025f,
          sleepAccelerationThreshold=0.1f, sleepDelay=0.5f;
    std::vector<Body3D*> bodies;
    std::vector<Spring3D*> springs;
    std::vector<DistanceJoint3D*> joints;
    std::vector<CollisionEvent3D> collisionEvents;
    std::function<void(const CollisionEvent3D&)> collisionCallback;
    Body3D& add(Body3D& body);
    Spring3D& addSpring(Spring3D& spring);
    DistanceJoint3D& addJoint(DistanceJoint3D& joint);
    bool remove(Body3D& body);
    bool remove(Spring3D& spring);
    bool remove(DistanceJoint3D& joint);
    void reserve(std::size_t bodyCount,std::size_t springCount=0,std::size_t jointCount=0){bodies.reserve(bodyCount);springs.reserve(springCount);joints.reserve(jointCount);broadphase_.reserve(bodyCount);springForceCache_.reserve(springCount);accelerationCache_.reserve(bodyCount);collisionTouched_.reserve(bodyCount);springAdjacency_.reserve(bodyCount);}
    void step(float deltaTime,int substeps=1);
    int advance(float frameDelta);
    std::optional<RaycastHit3D> raycast(aether::Vec3 origin,aether::Vec3 direction,float maxDistance,
                                        const Body3D* ignore=nullptr) const;
    std::vector<RaycastHit3D> raycastAll(aether::Vec3 origin,aether::Vec3 direction,float maxDistance,
                                         const Body3D* ignore=nullptr) const;
    std::vector<Body3D*> overlapSphere(aether::Vec3 center,float radius,const Body3D* ignore=nullptr) const;
    void resetAccumulator(){accumulator_=0;}
    float interpolationAlpha()const{return fixedTimeStep>0?static_cast<float>(accumulator_/fixedTimeStep):0;}
private:
    struct SpringLink {std::size_t index;float sign;};
    detail::SpatialHash<3> broadphase_;
    std::vector<Spring3D*> springTopology_;
    std::unordered_map<Body3D*,std::vector<SpringLink>> springAdjacency_;
    std::vector<aether::Vec3> springForceCache_,accelerationCache_;
    std::vector<std::uint8_t> collisionTouched_;
    double accumulator_=0;
    bool springTopologyDirty_=true;
    std::vector<CollisionEvent3D> previousContacts_,contactScratch_;
    void rebuildSpringAdjacency();
    static void resolve(Body3D& a,Body3D& b);
};

template<std::size_t N>
class SPHFluid {
public:
    using Vector=std::array<float,N>;
    std::vector<Vector> positions,velocities;
    std::vector<float> density,pressure;
    Vector gravity{};
    Vector boundsMin{},boundsMax{};
    bool bounded=false;
    float particleMass=1, smoothingRadius=0.5f, restDensity=0,
          pressureStiffness=20, viscosity=0.1f, particleRadius=0.04f,restitution=0.2f;

    SPHFluid(std::vector<Vector> positions_={},float smoothing=0.5f);
    void reserve(std::size_t particleCount){positions.reserve(particleCount);velocities.reserve(particleCount);density.reserve(particleCount);pressure.reserve(particleCount);neighborOffsets_.reserve(particleCount+1);accelerationScratch_.reserve(particleCount);grid_.reserve(particleCount);activeCells_.reserve(particleCount);}
    std::size_t addParticle(Vector position,Vector velocity={});
    // Bulk insert: recomputes density once instead of once per particle.
    void addParticles(const std::vector<Vector>& newPositions);
    void setBounds(Vector minimum,Vector maximum){boundsMin=minimum;boundsMax=maximum;bounded=true;}
    void step(float deltaTime,int substeps=1);
    void updateDensityPressure();
private:
    using Cell=std::array<int,N>;
    struct CellHash { std::size_t operator()(const Cell& c) const noexcept; };
    using Grid=std::unordered_map<Cell,std::vector<std::size_t>,CellHash>;
    Grid grid_;
    std::vector<Cell> activeCells_;
    std::vector<std::size_t> neighborOffsets_,neighborList_;
    std::vector<Vector> accelerationScratch_;
    std::size_t gridBuildCount_=0;
    void buildGrid();
    void updateDensityPressureFromGrid();
    void collideBounds();
};

using SPHFluid2D=SPHFluid<2>;
using SPHFluid3D=SPHFluid<3>;

} // namespace aetherfl
