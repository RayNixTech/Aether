#include "physics.hpp"
#include "physics_detail.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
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
bool finite(aether::Vec2 v){return std::isfinite(v.x)&&std::isfinite(v.y);}
bool samePair(const CollisionEvent2D& x,const CollisionEvent2D& y){return x.a==y.a&&x.b==y.b;}
bool pairLess(const CollisionEvent2D& x,const CollisionEvent2D& y){const std::less<Body2D*> less;if(x.a!=y.a)return less(x.a,y.a);return less(x.b,y.b);}
}

Body2D::Body2D(aether::Vec2 p,float m,float r):position(p),mass(m),radius(r){if(m<=0||r<0||!std::isfinite(m)||!std::isfinite(r))throw std::invalid_argument("invalid 2D body mass/radius");}
void Body2D::applyImpulse(aether::Vec2 value){if(!finite(value))throw std::invalid_argument("impulse must be finite");if(fixed)return;if(!std::isfinite(mass)||mass<=0)throw std::invalid_argument("body mass must be positive and finite");wake();velocity+=value/mass;}
void Body2D::applyAngularImpulse(float value){if(!std::isfinite(value))throw std::invalid_argument("angular impulse must be finite");if(fixed)return;const float bodyInertia=inertia();if(!std::isfinite(bodyInertia))throw std::invalid_argument("body inertia must be finite");if(bodyInertia<=1e-12f)return;wake();angularVelocity+=value/bodyInertia;}
Spring2D::Spring2D(Body2D& x,Body2D& y,float rest,float k,float d):a(x),b(y),restLength(rest<0?aether::length(y.position-x.position):rest),stiffness(k),damping(d){if(&a==&b||k<0||d<0||restLength<0)throw std::invalid_argument("invalid spring");}
aether::Vec2 Spring2D::force()const{auto delta=b.position-a.position;float distance=aether::length(delta);if(distance<=1e-8f)return{};auto direction=delta/distance;float speed=aether::dot(b.velocity-a.velocity,direction);return direction*(stiffness*(distance-restLength)+damping*speed);}
DistanceJoint2D::DistanceJoint2D(Body2D& x,Body2D& y,float target,float stiffness_):a(x),b(y),distance(target<0?aether::length(y.position-x.position):target),stiffness(stiffness_){if(&a==&b||distance<0||stiffness<0||stiffness>1)throw std::invalid_argument("invalid distance joint");}
void DistanceJoint2D::solve(){auto delta=b.position-a.position;float len=aether::length(delta),ia=inverseMass(a.mass,a.fixed),ib=inverseMass(b.mass,b.fixed),sum=ia+ib;if(len<=1e-8f||sum==0)return;auto correction=delta/len*((len-distance)*stiffness/sum);if(aether::dot(correction,correction)>1e-8f){a.wake();b.wake();}a.position+=correction*ia;b.position-=correction*ib;
    const auto axis=delta/len;const float speed=aether::dot(b.velocity-a.velocity,axis);if(std::abs(speed)*stiffness>1e-2f){a.wake();b.wake();}const float impulse=speed*stiffness/sum;a.velocity+=axis*(impulse*ia);b.velocity-=axis*(impulse*ib);}
Body2D& World2D::add(Body2D& body){bodies.push_back(&body);return body;}
Spring2D& World2D::addSpring(Spring2D& spring){springs.push_back(&spring);springTopologyDirty_=true;return spring;}
DistanceJoint2D& World2D::addJoint(DistanceJoint2D& joint){joints.push_back(&joint);return joint;}
bool World2D::remove(Body2D& body){const auto oldSize=bodies.size();std::erase(bodies,&body);if(oldSize==bodies.size())return false;std::erase_if(springs,[&](Spring2D* spring){return spring&&(&spring->a==&body||&spring->b==&body);});std::erase_if(joints,[&](DistanceJoint2D* joint){return joint&&(&joint->a==&body||&joint->b==&body);});std::erase_if(previousContacts_,[&](const auto& event){return event.a==&body||event.b==&body;});std::erase_if(collisionEvents,[&](const auto& event){return event.a==&body||event.b==&body;});for(auto* other:bodies)if(other->sleepSupport==&body){other->sleepSupport=nullptr;other->wake();}body.sleepSupport=nullptr;springTopologyDirty_=true;return true;}
bool World2D::remove(Spring2D& spring){const auto oldSize=springs.size();std::erase(springs,&spring);springTopologyDirty_|=oldSize!=springs.size();return oldSize!=springs.size();}
bool World2D::remove(DistanceJoint2D& joint){const auto oldSize=joints.size();std::erase(joints,&joint);return oldSize!=joints.size();}
void World2D::rebuildSpringAdjacency(){springTopology_=springs;springAdjacency_.clear();springForceCache_.resize(springs.size());for(std::size_t i=0;i<springs.size();++i)if(auto* spring=springs[i]){springAdjacency_[&spring->a].push_back({i,1});springAdjacency_[&spring->b].push_back({i,-1});}springTopologyDirty_=false;}
int World2D::advance(float frameDelta){return advanceFixed(frameDelta,fixedTimeStep,maxFrameDelta,maxCatchUpSteps,accumulator_,[this](float dt){step(dt);});}
void World2D::step(float deltaTime,int substeps){validateStep(deltaTime,substeps);if(springTopologyDirty_||springTopology_!=springs)rebuildSpringAdjacency();const float dt=deltaTime/substeps;auto& currentContacts=contactScratch_;currentContacts.clear();
    for(int s=0;s<substeps;++s){
        for(std::size_t i=0;i<springs.size();++i)springForceCache_[i]=springs[i]?springs[i]->force():aether::Vec2{};
        accelerationCache_.resize(bodies.size());
        for(std::size_t i=0;i<bodies.size();++i){Body2D* body=bodies[i];Body2D* oldSupport=body->sleepSupport;body->grounded=false;body->sleepSupport=nullptr;
            if(body->fixed){body->velocity={};body->angularVelocity=0;body->sleeping=false;body->sleepTimer=0;accelerationCache_[i]={};continue;}
            aether::Vec2 totalForce=body->force;if(!springAdjacency_.empty()){const auto links=springAdjacency_.find(body);if(links!=springAdjacency_.end())for(const auto& link:links->second)totalForce+=springForceCache_[link.index]*link.sign;}
            const auto acceleration=gravity*body->gravityScale+totalForce/body->mass;accelerationCache_[i]=acceleration;
            if(!sleepingEnabled)body->wake();
            if(body->sleeping){bool supported=hasFloor&&body->position.y-body->radius<=floorY+1e-3f;
                if(!supported&&oldSupport){const auto supportDelta=body->position-oldSupport->position;const float reach=body->radius+oldSupport->radius+0.01f;const bool supportStillThere=aether::dot(supportDelta,supportDelta)<=reach*reach;const bool supportStill=supportStillThere&&(oldSupport->fixed||oldSupport->sleeping||aether::dot(oldSupport->velocity,oldSupport->velocity)<=sleepLinearThreshold*sleepLinearThreshold);if(supportStill){supported=true;body->sleepSupport=oldSupport;}}
                const bool hasForce=aether::dot(body->force,body->force)/(body->mass*body->mass)>sleepAccelerationThreshold*sleepAccelerationThreshold;
                const bool hasTorque=std::abs(body->torque)>sleepAngularThreshold*body->inertia();
                aether::Vec2 unsupportedAcceleration=acceleration;
                if(supported){const aether::Vec2 normal=body->sleepSupport?aether::normalized(body->position-body->sleepSupport->position):aether::Vec2{0,1};const float along=aether::dot(acceleration,normal);unsupportedAcceleration=acceleration-normal*std::min(along,0.0f);}
                if(aether::dot(unsupportedAcceleration,unsupportedAcceleration)>sleepAccelerationThreshold*sleepAccelerationThreshold||hasForce||hasTorque)body->wake();
                else {body->grounded=supported;body->velocity={};body->angularVelocity=0;continue;}}
            body->velocity+=acceleration*dt;body->position+=body->velocity*dt;
            if(body->inertia()>1e-12f)body->angularVelocity+=body->torque/body->inertia()*dt;
            body->angle+=body->angularVelocity*dt;
            if(hasFloor&&body->position.y-body->radius<floorY){body->position.y=floorY+body->radius;if(body->velocity.y<0)body->velocity.y=-body->velocity.y*aether::clamp(body->restitution,0,1);
                const float drag=std::max(0.0f,1-floorFriction*body->friction*dt);body->velocity.x*=drag;body->angularVelocity*=drag;body->grounded=true;}
        }
        float maxRadius=0;for(auto* body:bodies)maxRadius=std::max(maxRadius,std::max(0.0f,body->radius));const float cellSize=std::max(2*maxRadius,1e-4f);
        broadphase_.build(bodies.size(),[this,cellSize](std::size_t i){const auto& p=bodies[i]->position;return detail::SpatialHash<2>::Cell{detail::cellCoord(p.x,cellSize),detail::cellCoord(p.y,cellSize)};});
        detail::resolvePairsSIMD<2>(bodies,broadphase_.pairs(),[this,&currentContacts](Body2D& a,Body2D& b){const auto delta=b.position-a.position;const float d2=aether::dot(delta,delta),minimum=a.radius+b.radius;if(d2<minimum*minimum){const float distance=std::sqrt(std::max(0.0f,d2));auto normal=distance>1e-6f?delta/distance:aether::Vec2{1,0};Body2D* first=&a;Body2D* second=&b;if(std::less<Body2D*>{}(second,first)){std::swap(first,second);normal=normal*-1.0f;}currentContacts.push_back({CollisionPhase::Enter,first,second,(first->position+normal*first->radius+second->position-normal*second->radius)*0.5f,normal,minimum-distance});}resolve(a,b);},collisionTouched_);
        for(auto* joint:joints)joint->solve();
        for(std::size_t i=0;i<bodies.size();++i){Body2D* body=bodies[i];if(body->fixed||body->sleeping)continue;if(!sleepingEnabled){body->sleepTimer=0;continue;}
            const float linear2=aether::dot(body->velocity,body->velocity),angular2=body->angularVelocity*body->angularVelocity;
            aether::Vec2 unsupportedAcceleration=accelerationCache_[i];if(body->grounded){const aether::Vec2 normal=body->sleepSupport?aether::normalized(body->position-body->sleepSupport->position):aether::Vec2{0,1};const float along=aether::dot(unsupportedAcceleration,normal);unsupportedAcceleration-=normal*std::min(along,0.0f);}
            const float accel2=aether::dot(unsupportedAcceleration,unsupportedAcceleration);
            const float external2=aether::dot(body->force,body->force)/(body->mass*body->mass);
            if(linear2<=sleepLinearThreshold*sleepLinearThreshold&&angular2<=sleepAngularThreshold*sleepAngularThreshold&&(body->grounded||accel2<=sleepAccelerationThreshold*sleepAccelerationThreshold)&&external2<=sleepAccelerationThreshold*sleepAccelerationThreshold&&std::abs(body->torque)<=sleepAngularThreshold*body->inertia()){
                body->sleepTimer+=dt;if(body->sleepTimer>=sleepDelay){body->sleeping=true;body->velocity={};body->angularVelocity=0;}
            }else body->sleepTimer=0;
        }
    }
    std::sort(currentContacts.begin(),currentContacts.end(),pairLess);currentContacts.erase(std::unique(currentContacts.begin(),currentContacts.end(),samePair),currentContacts.end());
    // Sleeping bodies are not moved, so an exactly-touching pair must not be reported as Exit.
    const auto found=currentContacts.size();
    for(const auto& old:previousContacts_){
        const Body2D& a=*old.a;const Body2D& b=*old.b;
        if(!(a.sleeping||b.sleeping)||!(a.sleeping||a.fixed)||!(b.sleeping||b.fixed))continue;
        const auto delta=b.position-a.position;const float reach=a.radius+b.radius+1e-3f;
        if(aether::dot(delta,delta)<=reach*reach&&!std::binary_search(currentContacts.begin(),currentContacts.begin()+static_cast<std::ptrdiff_t>(found),old,pairLess))currentContacts.push_back(old);
    }
    if(currentContacts.size()!=found)std::sort(currentContacts.begin(),currentContacts.end(),pairLess);
    collisionEvents.clear();
    for(auto contact:currentContacts){const auto old=std::lower_bound(previousContacts_.begin(),previousContacts_.end(),contact,pairLess);contact.phase=old!=previousContacts_.end()&&samePair(*old,contact)?CollisionPhase::Stay:CollisionPhase::Enter;collisionEvents.push_back(contact);}
    for(auto old:previousContacts_)if(!std::binary_search(currentContacts.begin(),currentContacts.end(),old,pairLess)){old.phase=CollisionPhase::Exit;collisionEvents.push_back(old);}
    previousContacts_.swap(currentContacts);
    for(auto* body:bodies){body->force={};body->torque=0;}
    if(collisionCallback){const auto events=collisionEvents;for(const auto& event:events)collisionCallback(event);}
}
namespace {
aether::Vec2 rayDirection(aether::Vec2 origin,aether::Vec2 direction,float maxDistance){
    if(!finite(origin)||!finite(direction)||!std::isfinite(maxDistance)||maxDistance<0)throw std::invalid_argument("invalid 2D ray");
    const float d2=aether::dot(direction,direction);if(!std::isfinite(d2)||d2<=1e-16f)throw std::invalid_argument("ray direction must be nonzero");
    return direction/std::sqrt(d2);
}
bool rayHit(Body2D& body,aether::Vec2 origin,aether::Vec2 direction,float maxDistance,RaycastHit2D& hit){
    if(!std::isfinite(body.radius)||body.radius<0)return false;
    const auto offset=origin-body.position;const float b=aether::dot(offset,direction),c=aether::dot(offset,offset)-body.radius*body.radius,disc=b*b-c;
    if(!(disc>=0))return false;
    float t=-b-std::sqrt(disc);if(t<0)t=-b+std::sqrt(disc);if(t<0||t>maxDistance)return false;
    const auto point=origin+direction*t;auto normal=point-body.position;const float n2=aether::dot(normal,normal);
    normal=n2>1e-16f?normal/std::sqrt(n2):direction*-1.0f;hit={&body,t,point,normal};return true;
}
}
std::vector<RaycastHit2D> World2D::raycastAll(aether::Vec2 origin,aether::Vec2 direction,float maxDistance,const Body2D* ignore)const{
    direction=rayDirection(origin,direction,maxDistance);
    std::vector<RaycastHit2D> hits;RaycastHit2D hit;
    for(auto* body:bodies)if(body&&body!=ignore&&rayHit(*body,origin,direction,maxDistance,hit))hits.push_back(hit);
    std::sort(hits.begin(),hits.end(),[](const auto& a,const auto& b){return a.distance<b.distance;});return hits;
}
std::optional<RaycastHit2D> World2D::raycast(aether::Vec2 origin,aether::Vec2 direction,float maxDistance,const Body2D* ignore)const{
    direction=rayDirection(origin,direction,maxDistance);
    std::optional<RaycastHit2D> best;RaycastHit2D hit;
    for(auto* body:bodies)if(body&&body!=ignore&&rayHit(*body,origin,direction,maxDistance,hit)){best=hit;maxDistance=hit.distance;}
    return best;
}
std::vector<Body2D*> World2D::overlapCircle(aether::Vec2 center,float radius,const Body2D* ignore)const{
    if(!finite(center)||!std::isfinite(radius)||radius<0)throw std::invalid_argument("invalid overlap circle");
    std::vector<Body2D*> hits;
    for(Body2D* body:bodies){
        if(!body||body==ignore||!finite(body->position)||!std::isfinite(body->radius)||body->radius<0)continue;
        const double dx=static_cast<double>(body->position.x)-center.x;
        const double dy=static_cast<double>(body->position.y)-center.y;
        const double reach=static_cast<double>(radius)+body->radius;
        if(dx*dx+dy*dy<=reach*reach)hits.push_back(body);
    }
    return hits;
}
void World2D::resolve(Body2D& a,Body2D& b){auto delta=b.position-a.position;float d2=aether::dot(delta,delta),minimum=a.radius+b.radius;if(d2>=minimum*minimum)return;
    float distance=std::sqrt(std::max(0.0f,d2));auto normal=distance>1e-6f?delta/distance:aether::Vec2{1,0};
    const float relative2=aether::dot(b.velocity-a.velocity,b.velocity-a.velocity);if((a.sleeping||b.sleeping)&&(relative2>1e-6f||minimum-distance>1e-3f)){a.wake();b.wake();}
    if(normal.y>0.5f){b.grounded=true;b.sleepSupport=&a;}else if(normal.y< -0.5f){a.grounded=true;a.sleepSupport=&b;}
    float ia=inverseMass(a.mass,a.fixed),ib=inverseMass(b.mass,b.fixed),sum=ia+ib;if(sum==0)return;
    auto correction=normal*((minimum-distance)/sum);a.position-=correction*ia;b.position+=correction*ib;
    float normalImpulse=0;float vn=aether::dot(b.velocity-a.velocity,normal);if(vn<0){float e=std::min(aether::clamp(a.restitution,0,1),aether::clamp(b.restitution,0,1));normalImpulse=-(1+e)*vn/sum;auto impulse=normal*normalImpulse;a.velocity-=impulse*ia;b.velocity+=impulse*ib;}
    if(normalImpulse<=0)return;
    const aether::Vec2 ra=normal*a.radius,rb=normal*-b.radius;
    const auto va=a.velocity+aether::Vec2{-a.angularVelocity*ra.y,a.angularVelocity*ra.x};
    const auto vb=b.velocity+aether::Vec2{-b.angularVelocity*rb.y,b.angularVelocity*rb.x};
    auto tangentVelocity=vb-va-normal*aether::dot(vb-va,normal);float speed=aether::length(tangentVelocity);if(speed<=1e-8f)return;auto tangent=tangentVelocity/speed;
    float iia=inverseInertia(a.inertia(),a.fixed),iib=inverseInertia(b.inertia(),b.fixed);
    float ca=ra.x*tangent.y-ra.y*tangent.x,cb=rb.x*tangent.y-rb.y*tangent.x;
    float jt=frictionImpulse(speed,sum+ca*ca*iia+cb*cb*iib,normalImpulse,std::sqrt(a.friction*b.friction));auto impulse=tangent*jt;
    a.velocity-=impulse*ia;b.velocity+=impulse*ib;a.angularVelocity-=ca*jt*iia;b.angularVelocity+=cb*jt*iib;
}


} // namespace aetherfl
