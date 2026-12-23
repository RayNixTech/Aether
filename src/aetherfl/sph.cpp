#include "physics.hpp"
#include "physics_detail.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace aetherfl {
using namespace detail;

template<std::size_t N>
std::size_t SPHFluid<N>::CellHash::operator()(const std::array<int,N>& cell)const noexcept {
    std::size_t hash=1469598103934665603ull;
    for(int value:cell){hash^=static_cast<std::size_t>(static_cast<std::uint32_t>(value));hash*=1099511628211ull;}
    return hash;
}

template<std::size_t N>
SPHFluid<N>::SPHFluid(std::vector<Vector> initial,float smoothing):positions(std::move(initial)),smoothingRadius(smoothing) {
    if(!std::isfinite(smoothingRadius)||smoothingRadius<=0)throw std::invalid_argument("smoothing radius must be positive");
    velocities.resize(positions.size());
    restDensity=N==2?particleMass*4.0f/(3.14159265f*smoothingRadius*smoothingRadius):particleMass*315.0f/(64.0f*3.14159265f*std::pow(smoothingRadius,3.0f));
    updateDensityPressure();
}

template<std::size_t N>
std::size_t SPHFluid<N>::addParticle(Vector position,Vector velocity) {
    positions.push_back(position);velocities.push_back(velocity);updateDensityPressure();return positions.size()-1;
}

template<std::size_t N>
void SPHFluid<N>::buildGrid() {
    for(auto& entry:grid_)entry.second.clear();
    activeCells_.clear();
    for(std::size_t i=0;i<positions.size();++i){Cell cell{};for(std::size_t d=0;d<N;++d)cell[d]=static_cast<int>(std::floor(positions[i][d]/smoothingRadius));auto it=grid_.try_emplace(cell).first;if(it->second.empty())activeCells_.push_back(cell);it->second.push_back(i);}
    ++gridBuildCount_;
    if(gridBuildCount_%32==0&&grid_.size()>activeCells_.size()*4+128){for(auto it=grid_.begin();it!=grid_.end();)if(it->second.empty())it=grid_.erase(it);else ++it;}
}

template<std::size_t N>
void SPHFluid<N>::neighbors(std::size_t index,std::vector<std::size_t>& output)const {
    output.clear();Cell base{};for(std::size_t d=0;d<N;++d)base[d]=static_cast<int>(std::floor(positions[index][d]/smoothingRadius));
    int total=1;for(std::size_t d=0;d<N;++d)total*=3;
    for(int code=0;code<total;++code){int v=code;Cell cell=base;for(std::size_t d=0;d<N;++d){cell[d]+=(v%3)-1;v/=3;}const auto found=grid_.find(cell);if(found!=grid_.end())output.insert(output.end(),found->second.begin(),found->second.end());}
}

template<std::size_t N>
void SPHFluid<N>::updateDensityPressureFromGrid() {
    density.assign(positions.size(),0);pressure.assign(positions.size(),0);
    if(positions.empty())return;
    const float h=smoothingRadius,h2=h*h;
    const float constant=N==2?4.0f/(3.14159265f*std::pow(h,8.0f)):315.0f/(64.0f*3.14159265f*std::pow(h,9.0f));
    for(std::size_t i=0;i<positions.size();++i){float sum=0;neighbors(i,neighborScratch_);for(const std::size_t j:neighborScratch_){float distanceSquared=0;for(std::size_t d=0;d<N;++d){const float delta=positions[i][d]-positions[j][d];distanceSquared+=delta*delta;}if(distanceSquared<h2){const float kernel=h2-distanceSquared;sum+=particleMass*constant*kernel*kernel*kernel;}}density[i]=std::max(sum,1e-12f);pressure[i]=std::max(pressureStiffness*(density[i]-restDensity),0.0f);}
}

template<std::size_t N>
void SPHFluid<N>::updateDensityPressure() {
    if(!std::isfinite(smoothingRadius)||smoothingRadius<=0)throw std::invalid_argument("smoothing radius must be positive");
    buildGrid();updateDensityPressureFromGrid();
}

template<std::size_t N>
void SPHFluid<N>::step(float deltaTime,int substeps) {
    validateStep(deltaTime,substeps);
    if(!std::isfinite(smoothingRadius)||smoothingRadius<=0)throw std::invalid_argument("smoothing radius must be positive");
    if(positions.empty()){density.clear();pressure.clear();return;}
    if(velocities.size()!=positions.size())velocities.resize(positions.size());
    const float dt=deltaTime/substeps,h=smoothingRadius,h2=h*h;
    const float gradientConstant=N==2?-30.0f/(3.14159265f*std::pow(h,5.0f)):-45.0f/(3.14159265f*std::pow(h,6.0f));
    const float laplacianConstant=N==2?40.0f/(3.14159265f*std::pow(h,5.0f)):45.0f/(3.14159265f*std::pow(h,6.0f));
    accelerationScratch_.resize(positions.size());
    for(int substep=0;substep<substeps;++substep){
        buildGrid();updateDensityPressureFromGrid();
        std::fill(accelerationScratch_.begin(),accelerationScratch_.end(),gravity);
        for(std::size_t i=0;i<positions.size();++i){neighbors(i,neighborScratch_);for(const std::size_t j:neighborScratch_){if(i==j)continue;Vector delta{};float distanceSquared=0;for(std::size_t d=0;d<N;++d){delta[d]=positions[i][d]-positions[j][d];distanceSquared+=delta[d]*delta[d];}if(distanceSquared<=1e-12f||distanceSquared>=h2)continue;
                const float distance=std::sqrt(distanceSquared),densityA=std::max(density[i],1e-12f),densityB=std::max(density[j],1e-12f);
                const float grad=gradientConstant*(h-distance)*(h-distance)/distance;
                const float pressureTerm=pressure[i]/(densityA*densityA)+pressure[j]/(densityB*densityB);
                const float lap=laplacianConstant*(h-distance);
                for(std::size_t d=0;d<N;++d){const float pressureAcceleration=-particleMass*pressureTerm*delta[d]*grad;const float viscosityAcceleration=viscosity*particleMass*(velocities[j][d]-velocities[i][d])*lap/densityB;accelerationScratch_[i][d]+=pressureAcceleration+viscosityAcceleration;}
            }}
        for(std::size_t i=0;i<positions.size();++i)for(std::size_t d=0;d<N;++d){velocities[i][d]+=accelerationScratch_[i][d]*dt;positions[i][d]+=velocities[i][d]*dt;}
        collideBounds();
    }
    buildGrid();updateDensityPressureFromGrid();
}

template<std::size_t N>
void SPHFluid<N>::collideBounds() {
    if(!bounded)return;
    for(std::size_t i=0;i<positions.size();++i)for(std::size_t d=0;d<N;++d){const float low=boundsMin[d]+particleRadius,high=boundsMax[d]-particleRadius;if(positions[i][d]<low){positions[i][d]=low;velocities[i][d]=std::abs(velocities[i][d])*restitution;}if(positions[i][d]>high){positions[i][d]=high;velocities[i][d]=-std::abs(velocities[i][d])*restitution;}}
}

template class SPHFluid<2>;
template class SPHFluid<3>;

} // namespace aetherfl
