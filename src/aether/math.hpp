#pragma once

#include <array>
#include <cstddef>
#include <cmath>
#include <stdexcept>

namespace aether {

struct Vec2 {
    float x{}, y{};
    constexpr Vec2() = default;
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}
    constexpr Vec2 operator+(Vec2 b) const { return {x + b.x, y + b.y}; }
    constexpr Vec2 operator-(Vec2 b) const { return {x - b.x, y - b.y}; }
    constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(float s) const { return {x / s, y / s}; }
    Vec2& operator+=(Vec2 b) { x += b.x; y += b.y; return *this; }
    Vec2& operator-=(Vec2 b) { x -= b.x; y -= b.y; return *this; }
    Vec2& operator*=(float s) { x *= s; y *= s; return *this; }
};

struct Vec3 {
    float x{}, y{}, z{};
    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    constexpr Vec3 operator+(Vec3 b) const { return {x + b.x, y + b.y, z + b.z}; }
    constexpr Vec3 operator-(Vec3 b) const { return {x - b.x, y - b.y, z - b.z}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(Vec3 b) { x += b.x; y += b.y; z += b.z; return *this; }
    Vec3& operator-=(Vec3 b) { x -= b.x; y -= b.y; z -= b.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
};

inline constexpr Vec3 operator*(float s, Vec3 v) { return v * s; }

struct Vec4 {
    float x{}, y{}, z{}, w{};
    constexpr Vec4() = default;
    constexpr Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    constexpr Vec4(Vec3 v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}
    constexpr Vec4 operator+(Vec4 b) const { return {x+b.x, y+b.y, z+b.z, w+b.w}; }
    constexpr Vec4 operator-(Vec4 b) const { return {x-b.x, y-b.y, z-b.z, w-b.w}; }
    constexpr Vec4 operator*(float s) const { return {x*s, y*s, z*s, w*s}; }
};

inline constexpr float dot(Vec2 a, Vec2 b) { return a.x*b.x + a.y*b.y; }
inline constexpr float dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline constexpr Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
inline float length(Vec2 v) { return std::sqrt(dot(v, v)); }
inline float length(Vec3 v) { return std::sqrt(dot(v, v)); }
inline Vec2 normalized(Vec2 v) { const float n=length(v); return n>1e-8f ? v/n : Vec2{}; }
inline Vec3 normalized(Vec3 v) { const float n=length(v); return n>1e-8f ? v/n : Vec3{}; }
inline constexpr float clamp(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

struct Mat4 {
    std::array<float, 16> values{};
    float& at(int row, int column) { return values[static_cast<std::size_t>(column * 4 + row)]; }
    float at(int row, int column) const { return values[static_cast<std::size_t>(column * 4 + row)]; }
    static Mat4 identity() {
        Mat4 m;
        for (int i=0; i<4; ++i) m.at(i, i)=1.0f;
        return m;
    }
};

struct Mat3 {
    std::array<float,9> values{};
    float& at(int row,int column) { return values[static_cast<std::size_t>(column*3+row)]; }
    float at(int row,int column) const { return values[static_cast<std::size_t>(column*3+row)]; }
};

inline Vec3 operator*(const Mat3& m,Vec3 v) {
    return {m.at(0,0)*v.x+m.at(0,1)*v.y+m.at(0,2)*v.z,
            m.at(1,0)*v.x+m.at(1,1)*v.y+m.at(1,2)*v.z,
            m.at(2,0)*v.x+m.at(2,1)*v.y+m.at(2,2)*v.z};
}

inline Mat3 inverseTranspose3x3(const Mat4& matrix) {
    const float a=matrix.at(0,0),b=matrix.at(0,1),c=matrix.at(0,2);
    const float d=matrix.at(1,0),e=matrix.at(1,1),f=matrix.at(1,2);
    const float g=matrix.at(2,0),h=matrix.at(2,1),i=matrix.at(2,2);
    const float c00=e*i-f*h,c01=f*g-d*i,c02=d*h-e*g;
    const float c10=c*h-b*i,c11=a*i-c*g,c12=b*g-a*h;
    const float c20=b*f-c*e,c21=c*d-a*f,c22=a*e-b*d;
    const float determinant=a*c00+b*c01+c*c02;
    if(!std::isfinite(determinant)||std::abs(determinant)<=1e-12f)
        throw std::invalid_argument("model transform has a singular normal matrix");
    const float inverseDeterminant=1.0f/determinant;
    Mat3 result;
    result.at(0,0)=c00*inverseDeterminant;result.at(0,1)=c01*inverseDeterminant;result.at(0,2)=c02*inverseDeterminant;
    result.at(1,0)=c10*inverseDeterminant;result.at(1,1)=c11*inverseDeterminant;result.at(1,2)=c12*inverseDeterminant;
    result.at(2,0)=c20*inverseDeterminant;result.at(2,1)=c21*inverseDeterminant;result.at(2,2)=c22*inverseDeterminant;
    return result;
}

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 out;
    for (int row=0; row<4; ++row)
        for (int col=0; col<4; ++col)
            for (int k=0; k<4; ++k) out.at(row, col) += a.at(row, k) * b.at(k, col);
    return out;
}

inline Vec4 operator*(const Mat4& m, Vec4 v) {
    return {
        m.at(0,0)*v.x + m.at(0,1)*v.y + m.at(0,2)*v.z + m.at(0,3)*v.w,
        m.at(1,0)*v.x + m.at(1,1)*v.y + m.at(1,2)*v.z + m.at(1,3)*v.w,
        m.at(2,0)*v.x + m.at(2,1)*v.y + m.at(2,2)*v.z + m.at(2,3)*v.w,
        m.at(3,0)*v.x + m.at(3,1)*v.y + m.at(3,2)*v.z + m.at(3,3)*v.w,
    };
}

inline Vec3 transformPoint(const Mat4& m, Vec3 p) {
    const Vec4 out = m * Vec4(p, 1.0f);
    if (std::abs(out.w) < 1e-8f) return {out.x, out.y, out.z};
    return {out.x/out.w, out.y/out.w, out.z/out.w};
}

inline Mat4 translation(Vec3 p) {
    Mat4 m = Mat4::identity();
    m.at(0,3)=p.x; m.at(1,3)=p.y; m.at(2,3)=p.z;
    return m;
}
inline Mat4 scaling(Vec3 s) {
    Mat4 m = Mat4::identity();
    m.at(0,0)=s.x; m.at(1,1)=s.y; m.at(2,2)=s.z;
    return m;
}
inline Mat4 rotationX(float a) {
    Mat4 m=Mat4::identity(); const float c=std::cos(a), s=std::sin(a);
    m.at(1,1)=c; m.at(1,2)=-s; m.at(2,1)=s; m.at(2,2)=c; return m;
}
inline Mat4 rotationY(float a) {
    Mat4 m=Mat4::identity(); const float c=std::cos(a), s=std::sin(a);
    m.at(0,0)=c; m.at(0,2)=s; m.at(2,0)=-s; m.at(2,2)=c; return m;
}
inline Mat4 rotationZ(float a) {
    Mat4 m=Mat4::identity(); const float c=std::cos(a), s=std::sin(a);
    m.at(0,0)=c; m.at(0,1)=-s; m.at(1,0)=s; m.at(1,1)=c; return m;
}
inline Mat4 perspective(float fovY, float aspect, float nearPlane, float farPlane) {
    if (!(fovY > 0 && fovY < 3.14159265f) || aspect <= 0 || nearPlane <= 0 || farPlane <= nearPlane)
        throw std::invalid_argument("invalid perspective projection values");
    const float f=1.0f/std::tan(fovY*0.5f);
    Mat4 m;
    m.at(0,0)=f/aspect; m.at(1,1)=f;
    m.at(2,2)=(farPlane+nearPlane)/(nearPlane-farPlane);
    m.at(2,3)=(2*farPlane*nearPlane)/(nearPlane-farPlane);
    m.at(3,2)=-1.0f;
    return m;
}
inline Mat4 orthographic(float left,float right,float bottom,float top,float nearPlane,float farPlane) {
    if(!std::isfinite(left)||!std::isfinite(right)||!std::isfinite(bottom)||!std::isfinite(top)||
       !std::isfinite(nearPlane)||!std::isfinite(farPlane)||right<=left||top<=bottom||farPlane<=nearPlane)
        throw std::invalid_argument("invalid orthographic projection values");
    Mat4 m=Mat4::identity();
    m.at(0,0)=2.0f/(right-left);m.at(1,1)=2.0f/(top-bottom);m.at(2,2)=-2.0f/(farPlane-nearPlane);
    m.at(0,3)=-(right+left)/(right-left);m.at(1,3)=-(top+bottom)/(top-bottom);
    m.at(2,3)=-(farPlane+nearPlane)/(farPlane-nearPlane);
    return m;
}
inline Mat4 lookAt(Vec3 eye, Vec3 target, Vec3 up={0,1,0}) {
    const Vec3 forward=normalized(target-eye);
    if (length(forward) < 1e-8f) throw std::invalid_argument("eye and target must differ");
    const Vec3 side=normalized(cross(forward, up));
    if (length(side) < 1e-8f) throw std::invalid_argument("up must not be parallel to view direction");
    const Vec3 realUp=cross(side, forward);
    Mat4 m=Mat4::identity();
    m.at(0,0)=side.x; m.at(0,1)=side.y; m.at(0,2)=side.z; m.at(0,3)=-dot(side, eye);
    m.at(1,0)=realUp.x; m.at(1,1)=realUp.y; m.at(1,2)=realUp.z; m.at(1,3)=-dot(realUp, eye);
    m.at(2,0)=-forward.x; m.at(2,1)=-forward.y; m.at(2,2)=-forward.z; m.at(2,3)=dot(forward, eye);
    return m;
}

} // namespace aether
