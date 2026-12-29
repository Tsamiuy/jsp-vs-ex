/* bone_pose.h -- 12 floats per game bone: three basis columns and the origin. */
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

namespace bone_pose {
constexpr int limit = 256; /* LL_BONES */

struct Vec {
    float x, y, z;

    float dot(Vec v) const { return x * v.x + y * v.y + z * v.z; }

    Vec cross(Vec v) const { return { y * v.z - z * v.y, z * v.x - x * v.z, x * v.y - y * v.x }; }

    Vec scale(float k) const { return { x * k, y * k, z * k }; }

    float length() const { return std::sqrt(dot(*this)); }

    Vec unit(float n) const { return n == 0 ? Vec{} : Vec{ x / n, y / n, z / n }; }

    bool valid() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }
};

struct Pose {
    Vec x, y, z, origin;

    bool valid() const { return x.valid() && y.valid() && z.valid() && origin.valid(); }
};

struct Bone {
    int32_t index;
    Pose pose;
};

/* Rows of the inverse. Keep the inverse translation separate, as in affine_inverse() * child. */
inline bool relative(const Pose& p, const Pose& child, Pose& out)
{
    Vec a = p.y.cross(p.z), b = p.z.cross(p.x), c = p.x.cross(p.y);
    const float det = p.x.x * a.x + p.y.x * b.x + p.z.x * c.x;
    if (!std::isfinite(det)) return false;
    if (det == 0) { /* a flat parent has no inverse: use its rows as they are, one bone must not stop the fighter */
        a = { p.x.x, p.y.x, p.z.x };
        b = { p.x.y, p.y.y, p.z.y };
        c = { p.x.z, p.y.z, p.z.z };
    } else {
        const float inv = 1.0f / det;
        a = a.scale(inv);
        b = b.scale(inv);
        c = c.scale(inv);
    }
    auto turn = [&](Vec v) -> Vec { return { a.dot(v), b.dot(v), c.dot(v) }; };
    const Vec u = turn(child.origin), v = turn(p.origin);
    out = { turn(child.x), turn(child.y), turn(child.z), { u.x - v.x, u.y - v.y, u.z - v.z } };
    return out.valid();
}

struct Workspace {
    Pose world[limit];
    Bone local[limit], skew[limit];
    int poses = 0, skews = 0;

    /* Nothing is submitted until the entire pose is valid. */
    bool prepare(const uint8_t* bytes, int64_t size, int64_t offset, int64_t count, const int32_t* map, int64_t maps,
                 const int32_t* up, int64_t parents, int32_t bones)
    {
        poses = skews = 0;
        if (!bytes || !map || !up || bones <= 0 || count <= 0 || count > limit || count != maps || count != parents ||
            offset < 0 || offset % 4 || offset > size || count > (size - offset) / 48)
            return false;
        int used = 0, kept = 0;
        for (int i = 0; i < count; ++i) {
            const int32_t id = map[i], parent = up[i];
            if (id >= bones || parent < -1 || parent >= i) return false;
            float f[12];
            std::memcpy(f, bytes + offset + 48 * i, sizeof f);
            const Vec x{ f[0], -f[1], -f[2] }, y{ -f[3], f[4], f[5] }, z{ -f[6], f[7], f[8] };
            Pose& t = world[i];
            t = { x, y, z, { -f[9], f[10], f[11] } };
            if (!t.valid()) return false;
            if (id < 0) continue; /* an unmapped parent still supplies its original transform */

            const float lx = x.length(), ly = y.length(), lz = z.length();
            if (!std::isfinite(lx) || !std::isfinite(ly) || !std::isfinite(lz)) return false;
            if (lx < 0.001 || ly < 0.001 || lz < 0.001) {
                t.x = { 0.001f, 0, 0 };
                t.y = { 0, 0.001f, 0 };
                t.z = { 0, 0, 0.001f };
            } else if (std::fabs(double(x.dot(y))) + std::fabs(double(x.dot(z))) + std::fabs(double(y.dot(z))) > 0.01) {
                skew[kept++] = { id, t };
                const Vec a = x.unit(lx), normal = a.cross(y);
                const Vec c = normal.unit(normal.length());
                if (!c.valid()) return false;
                if (c.length() > 0.5f) {
                    t.x = a.scale(lx);
                    t.y = c.cross(a).scale(ly);
                    t.z = c.scale(lz);
                } else {
                    t.x = { 1, 0, 0 };
                    t.y = { 0, 1, 0 };
                    t.z = { 0, 0, 1 };
                }
            }
            if (!t.valid()) return false;
            Bone& dest = local[used++];
            dest.index = id;
            if (parent < 0)
                dest.pose = t;
            else if (!relative(world[parent], t, dest.pose))
                return false;
        }
        poses = used;
        skews = kept;
        return true;
    }
};
} // namespace bone_pose

#ifndef BONE_POSE_STANDALONE
#    include <godot_cpp/classes/skeleton3d.hpp>
#    include <godot_cpp/variant/array.hpp>
#    include <godot_cpp/variant/packed_byte_array.hpp>
#    include <godot_cpp/variant/packed_int32_array.hpp>
#    include <godot_cpp/variant/transform3d.hpp>

namespace bone_pose {
inline godot::Vector3 vector3(Vec v) { return godot::Vector3(v.x, v.y, v.z); }

inline godot::Transform3D transform(const Pose& p)
{
    return godot::Transform3D(godot::Basis(vector3(p.x), vector3(p.y), vector3(p.z)), vector3(p.origin));
}

/* Skeleton3D takes a pose apart into turn and size. Now and then rounding leaves its turn a hair outside what it
 * accepts: it then reports an error and the bone stands unturned for that step. Such a pose is taken apart here, more
 * exactly. */
inline void set_pose(godot::Skeleton3D* sk, int bone, const godot::Transform3D& t)
{
    godot::Basis turn = t.basis.orthonormalized();
    if (std::fabs(std::fabs(turn.determinant()) - 1.0f) < 4e-6f) {
        sk->set_bone_pose(bone, t);
        return;
    }
    turn.orthonormalize();
    turn.orthonormalize();
    if (turn.determinant() < 0.0f) turn = turn.scaled(godot::Vector3(-1, -1, -1));
    sk->set_bone_pose_position(bone, t.origin);
    sk->set_bone_pose_rotation(bone, turn.get_quaternion());
    sk->set_bone_pose_scale(bone, t.basis.get_scale());
}

struct Solver {
    Workspace work;
    godot::Array empty;
    bool busy = false;

    Solver() { empty.make_read_only(); }

    godot::Array apply(const godot::PackedByteArray& block, int64_t offset, int64_t count, godot::Skeleton3D* sk,
                       const godot::PackedInt32Array& map, const godot::PackedInt32Array& up)
    {
        if (!sk || busy || count <= 0 || count > limit || map.size() != count || up.size() != count ||
            block.size() < count * 48 ||
            !work.prepare(block.ptr(), block.size(), offset, count, map.ptr(), map.size(), up.ptr(), up.size(),
                          sk->get_bone_count()))
            return empty;
        busy = true;
        for (int i = 0; i < work.poses; ++i) set_pose(sk, work.local[i].index, transform(work.local[i].pose));
        busy = false;
        if (!work.skews) return empty;
        godot::Array result;
        result.resize(2 * work.skews);
        for (int i = 0; i < work.skews; ++i) {
            result[2 * i] = work.skew[i].index;
            result[2 * i + 1] = transform(work.skew[i].pose);
        }
        return result;
    }
};
} // namespace bone_pose
#endif
