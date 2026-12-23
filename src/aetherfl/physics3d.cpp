#include "physics.hpp"
#include "physics_detail.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace aetherfl {
using namespace detail;
namespace {
int advanceFixed(float frameDelta,float fixedTimeStep,float maxFrameDelta,int maxCatchUpSteps,double& accumulator,const auto& step) {
    validateStep(frameDelta,1);
    if(!std::isfinite(fixedTimeStep)||fixedTimeStep<=0||!std::isfinite(maxFrameDelta)||maxFrameDelta<=0||maxCatchUpSteps<1)
        throw std::invalid_argument("invalid fixed timestep settings");
    const double fixed=fixedTimeStep;
    const double admitted=std::min({static_cast<double>(frameDelta),static_cast<double>(maxFrameDelta),fixed*maxCatchUpSteps});
    accumulator+=admitted;
    int count=0;
    while(accumulator+fixed*1e-9>=fixed&&count<maxCatchUpSteps){step(fixedTimeStep);accumulator=accumulator>fixed?accumulator-fixed:0;++count;}
    if(count==maxCatchUpSteps&&accumulator>=fixed)accumulator=std::fmod(accumulator,fixed);
    return count;
}
}

Body3D::Body3D(aether::Vec3 p,float m,float r):position(p),mass(m),radius(r){if(m<=0||r<0||!std::isfinite(m)||!std::isfinite(r))throw std::invalid_argument("invalid 3D body mass/radius");}

Spring3D::Spring3D(Body3D& x,Body3D& y,float rest,float k,float d):a(x),b(y),restLength(rest<0?aether::length(y.position-x.position):rest),stiffness(k),damping(d){if(&a==&b||k<0||d<0||restLength<0)throw std::invalid_argument("invalid spring");}
aether::Vec3 Spring3D::force()const{auto delta=b.position-a.position;float distance=aether::length(delta);if(distance<=1e-8f)return{};auto direction=delta/distance;float speed=aether::dot(b.velocity-a.velocity,direction);return direction*(stiffness*(distance-restLength)+damping*speed);}

DistanceJoint3D::DistanceJoint3D(Body3D& x,Body3D& y,float target,float stiffness_):a(x),b(y),distance(target<0?aether::length(y.position-x.position):target),stiffness(stiffness_){if(&a==&b||distance<0||stiffness<0||stiffness>1)throw std::invalid_argument("invalid distance joint");}
void DistanceJoint3D::solve(){auto delta=b.position-a.position;float len=aether::length(delta),ia=inverseMass(a.mass,a.fixed),ib=inverseMass(b.mass,b.fixed),sum=ia+ib;if(len<=1e-8f||sum==0)return;auto correction=delta/len*((len-distance)*stiffness/sum);if(aether::dot(correction,correction)>1e-8f){a.wake();b.wake();}a.position+=correction*ia;b.position-=correction*ib;}

Body3D& World3D::add(Body3D& body){bodies.push_back(&body);return body;}
Spring3D& World3D::addSpring(Spring3D& spring){springs.push_back(&spring);springTopologyDirty_=true;return spring;}
DistanceJoint3D& World3D::addJoint(DistanceJoint3D& joint){joints.push_back(&joint);return joint;}
bool World3D::remove(Body3D& body){const auto oldSize=bodies.size();std::erase(bodies,&body);if(oldSize==bodies.size())return false;std::erase_if(springs,[&](Spring3D* spring){return spring&&(&spring->a==&body||&spring->b==&body);});std::erase_if(joints,[&](DistanceJoint3D* joint){return joint&&(&joint->a==&body||&joint->b==&body);});for(auto* other:bodies)if(other->sleepSupport==&body){other->sleepSupport=nullptr;other->wake();}body.sleepSupport=nullptr;springTopologyDirty_=true;return true;}
bool World3D::remove(Spring3D& spring){const auto oldSize=springs.size();std::erase(springs,&spring);springTopologyDirty_|=oldSize!=springs.size();return oldSize!=springs.size();}
bool World3D::remove(DistanceJoint3D& joint){const auto oldSize=joints.size();std::erase(joints,&joint);return oldSize!=joints.size();}
void World3D::rebuildSpringAdjacency(){springTopology_=springs;springAdjacency_.clear();springForceCache_.resize(springs.size());for(std::size_t i=0;i<springs.size();++i)if(auto* spring=springs[i]){springAdjacency_[&spring->a].push_back({i,1});springAdjacency_[&spring->b].push_back({i,-1});}springTopologyDirty_=false;}
int World3D::advance(float frameDelta){return advanceFixed(frameDelta,fixedTimeStep,maxFrameDelta,maxCatchUpSteps,accumulator_,[this](float dt){step(dt);});}
void World3D::step(float deltaTime,int substeps){validateStep(deltaTime,substeps);if(springTopologyDirty_||springTopology_!=springs)rebuildSpringAdjacency();const float dt=deltaTime/substeps;
    for(int s=0;s<substeps;++s){
        for(std::size_t i=0;i<springs.size();++i)springForceCache_[i]=springs[i]?springs[i]->force():aether::Vec3{};
        accelerationCache_.resize(bodies.size());
        for(std::size_t i=0;i<bodies.size();++i){Body3D* body=bodies[i];Body3D* oldSupport=body->sleepSupport;body->grounded=false;body->sleepSupport=nullptr;
            if(body->fixed){body->velocity={};body->angularVelocity={};body->sleeping=false;body->sleepTimer=0;accelerationCache_[i]={};continue;}
            aether::Vec3 totalForce=body->force;const auto links=springAdjacency_.find(body);if(links!=springAdjacency_.end())for(const auto& link:links->second)totalForce+=springForceCache_[link.index]*link.sign;
            const auto acceleration=gravity*body->gravityScale+totalForce/body->mass;accelerationCache_[i]=acceleration;
            if(!sleepingEnabled)body->wake();
            if(body->sleeping){bool supported=hasFloor&&body->position.y-body->radius<=floorY+1e-3f;
                if(!supported&&oldSupport){const auto supportDelta=body->position-oldSupport->position;const float reach=body->radius+oldSupport->radius+0.01f;const bool supportStillThere=aether::dot(supportDelta,supportDelta)<=reach*reach;const bool supportStill=supportStillThere&&(oldSupport->fixed||oldSupport->sleeping||aether::dot(oldSupport->velocity,oldSupport->velocity)<=sleepLinearThreshold*sleepLinearThreshold);if(supportStill){supported=true;body->sleepSupport=oldSupport;}}
                const bool hasForce=aether::dot(body->force,body->force)/(body->mass*body->mass)>sleepAccelerationThreshold*sleepAccelerationThreshold;const float inertia=std::max(body->inertia(),1e-12f);const bool hasTorque=aether::dot(body->torque,body->torque)>sleepAngularThreshold*sleepAngularThreshold*inertia*inertia;
                aether::Vec3 unsupportedAcceleration=acceleration;
                if(supported){const aether::Vec3 normal=body->sleepSupport?aether::normalized(body->position-body->sleepSupport->position):aether::Vec3{0,1,0};const float along=aether::dot(acceleration,normal);unsupportedAcceleration=acceleration-normal*std::min(along,0.0f);}
                if(aether::dot(unsupportedAcceleration,unsupportedAcceleration)>sleepAccelerationThreshold*sleepAccelerationThreshold||hasForce||hasTorque)body->wake();
                else {body->grounded=supported;body->velocity={};body->angularVelocity={};continue;}}
            body->velocity+=acceleration*dt;body->position+=body->velocity*dt;
            if(body->inertia()>1e-12f)body->angularVelocity+=body->torque/body->inertia()*dt;
            auto q=body->orientation;auto w=body->angularVelocity;const float qw=q[0],qx=q[1],qy=q[2],qz=q[3];
            std::array<float,4> dq{-qx*w.x-qy*w.y-qz*w.z,qw*w.x+qy*w.z-qz*w.y,qw*w.y+qz*w.x-qx*w.z,qw*w.z+qx*w.y-qy*w.x};
            for(int i=0;i<4;++i)q[i]+=0.5f*dq[i]*dt;float qn=std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);if(qn>1e-8f)for(auto& v:q)v/=qn;body->orientation=q;
            if(hasFloor&&body->position.y-body->radius<floorY){body->position.y=floorY+body->radius;if(body->velocity.y<0)body->velocity.y=-body->velocity.y*aether::clamp(body->restitution,0,1);
                const float drag=std::max(0.0f,1-floorFriction*body->friction*dt);body->velocity.x*=drag;body->velocity.z*=drag;body->angularVelocity*=drag;body->grounded=true;}
        }
        float maxRadius=0;for(auto* body:bodies)maxRadius=std::max(maxRadius,std::max(0.0f,body->radius));const float cellSize=std::max(2*maxRadius,1e-4f);
        broadphase_.build(bodies.size(),[this,cellSize](std::size_t i){const auto& p=bodies[i]->position;return detail::SpatialHash<3>::Cell{static_cast<int>(std::floor(p.x/cellSize)),static_cast<int>(std::floor(p.y/cellSize)),static_cast<int>(std::floor(p.z/cellSize))};});
        detail::resolvePairsSIMD<3>(bodies,broadphase_.pairs(),[this](Body3D& a,Body3D& b){resolve(a,b);},collisionTouched_);
        for(auto* joint:joints)joint->solve();
        for(std::size_t i=0;i<bodies.size();++i){Body3D* body=bodies[i];if(body->fixed||body->sleeping)continue;if(!sleepingEnabled){body->sleepTimer=0;continue;}
            const float linear2=aether::dot(body->velocity,body->velocity),angular2=aether::dot(body->angularVelocity,body->angularVelocity);
            aether::Vec3 unsupportedAcceleration=accelerationCache_[i];if(body->grounded){const aether::Vec3 normal=body->sleepSupport?aether::normalized(body->position-body->sleepSupport->position):aether::Vec3{0,1,0};const float along=aether::dot(unsupportedAcceleration,normal);unsupportedAcceleration-=normal*std::min(along,0.0f);}
            const float accel2=aether::dot(unsupportedAcceleration,unsupportedAcceleration);
            const float external2=aether::dot(body->force,body->force)/(body->mass*body->mass),inertia=std::max(body->inertia(),1e-12f);
            const bool torqueSmall=aether::dot(body->torque,body->torque)<=sleepAngularThreshold*sleepAngularThreshold*inertia*inertia;
            if(linear2<=sleepLinearThreshold*sleepLinearThreshold&&angular2<=sleepAngularThreshold*sleepAngularThreshold&&(body->grounded||accel2<=sleepAccelerationThreshold*sleepAccelerationThreshold)&&external2<=sleepAccelerationThreshold*sleepAccelerationThreshold&&torqueSmall){
                body->sleepTimer+=dt;if(body->sleepTimer>=sleepDelay){body->sleeping=true;body->velocity={};body->angularVelocity={};}
            }else body->sleepTimer=0;
        }
    }
    for(auto* body:bodies){body->force={};body->torque={};}
}
void World3D::resolve(Body3D& a,Body3D& b){auto delta=b.position-a.position;float d2=aether::dot(delta,delta),minimum=a.radius+b.radius;if(d2>=minimum*minimum)return;
    float distance=std::sqrt(std::max(0.0f,d2));auto normal=distance>1e-6f?delta/distance:aether::Vec3{1,0,0};
    const auto relative=b.velocity-a.velocity;const float relative2=aether::dot(relative,relative);if((a.sleeping||b.sleeping)&&(relative2>1e-6f||minimum-distance>1e-3f)){a.wake();b.wake();}
    if(normal.y>0.5f){b.grounded=true;b.sleepSupport=&a;}else if(normal.y< -0.5f){a.grounded=true;a.sleepSupport=&b;}
    float ia=inverseMass(a.mass,a.fixed),ib=inverseMass(b.mass,b.fixed),sum=ia+ib;if(sum==0)return;
    auto correction=normal*((minimum-distance)/sum);a.position-=correction*ia;b.position+=correction*ib;
    float normalImpulse=0;float vn=aether::dot(b.velocity-a.velocity,normal);if(vn<0){float e=std::min(aether::clamp(a.restitution,0,1),aether::clamp(b.restitution,0,1));normalImpulse=-(1+e)*vn/sum;auto impulse=normal*normalImpulse;a.velocity-=impulse*ia;b.velocity+=impulse*ib;}
    if(normalImpulse<=0)return;auto ra=normal*a.radius,rb=-normal*b.radius;
    auto va=a.velocity+aether::cross(a.angularVelocity,ra),vb=b.velocity+aether::cross(b.angularVelocity,rb);
    auto tangentVelocity=vb-va-normal*aether::dot(vb-va,normal);float speed=aether::length(tangentVelocity);if(speed<=1e-8f)return;auto tangent=tangentVelocity/speed;
    float iia=inverseInertia(a.inertia(),a.fixed),iib=inverseInertia(b.inertia(),b.fixed);auto ca=aether::cross(ra,tangent),cb=aether::cross(rb,tangent);
    float jt=frictionImpulse(speed,sum+aether::dot(ca,ca)*iia+aether::dot(cb,cb)*iib,normalImpulse,std::sqrt(a.friction*b.friction));auto impulse=tangent*jt;
    a.velocity-=impulse*ia;b.velocity+=impulse*ib;a.angularVelocity-=aether::cross(ra,impulse)*iia;b.angularVelocity+=aether::cross(rb,impulse)*iib;
}


} // namespace aetherfl
