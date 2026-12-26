#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define AETHERFL_HAS_SSE2 1
#else
#define AETHERFL_HAS_SSE2 0
#endif

namespace aetherfl::detail {
inline float inverseMass(float mass,bool fixed) { return fixed?0.0f:1.0f/mass; }
inline float inverseInertia(float inertia,bool fixed) { return fixed||inertia<=1e-12f?0.0f:1.0f/inertia; }
inline float frictionImpulse(float speed,float denominator,float normalImpulse,float coefficient) {
    if(denominator<=1e-12f)return 0;
    return std::clamp(-speed/denominator,-coefficient*normalImpulse,coefficient*normalImpulse);
}
inline void validateStep(float dt,int substeps) {
    if(!std::isfinite(dt)||dt<0||substeps<1)throw std::invalid_argument("invalid world step");
}

// Safe float -> grid cell conversion: NaN/inf/huge values would otherwise be undefined behaviour.
inline int cellCoord(float value,float cellSize) {
    const float c=std::floor(value/cellSize);
    if(!(c==c))return 0;
    return static_cast<int>(std::clamp(c,-1.0e9f,1.0e9f));
}

template<std::size_t N,class Body,class Resolver>
inline void resolvePairsSIMD(const std::vector<Body*>& bodies,
                             const std::vector<std::pair<std::size_t,std::size_t>>& pairs,
                             Resolver&& resolve,
                             std::vector<std::uint8_t>& touched) {
    touched.assign(bodies.size(),0);
    std::size_t i=0;
#if AETHERFL_HAS_SSE2
    for(;i+4<=pairs.size();i+=4){
        alignas(16) float dx[4],dy[4],dz[4]{},minimumSquared[4];
        for(std::size_t lane=0;lane<4;++lane){const auto& pair=pairs[i+lane];const auto& a=*bodies[pair.first];const auto& b=*bodies[pair.second];
            dx[lane]=b.position.x-a.position.x;dy[lane]=b.position.y-a.position.y;
            if constexpr(N==3)dz[lane]=b.position.z-a.position.z;
            const float minimum=a.radius+b.radius;minimumSquared[lane]=minimum*minimum;
        }
        const __m128 x=_mm_load_ps(dx),y=_mm_load_ps(dy);
        __m128 distanceSquared=_mm_add_ps(_mm_mul_ps(x,x),_mm_mul_ps(y,y));
        if constexpr(N==3){const __m128 z=_mm_load_ps(dz);distanceSquared=_mm_add_ps(distanceSquared,_mm_mul_ps(z,z));}
        const __m128 radii=_mm_load_ps(minimumSquared);
        const int mask=_mm_movemask_ps(_mm_cmplt_ps(distanceSquared,radii));
        for(int lane=0;lane<4;++lane){const auto& pair=pairs[i+static_cast<std::size_t>(lane)];if((mask&(1<<lane))||touched[pair.first]||touched[pair.second]){resolve(*bodies[pair.first],*bodies[pair.second]);touched[pair.first]=touched[pair.second]=1;}}
    }
#endif
    for(;i<pairs.size();++i){const auto& pair=pairs[i];resolve(*bodies[pair.first],*bodies[pair.second]);touched[pair.first]=touched[pair.second]=1;}
}
} // namespace aetherfl::detail

#undef AETHERFL_HAS_SSE2
