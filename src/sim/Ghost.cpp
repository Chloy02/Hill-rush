// SPDX-FileCopyrightText: 2026 Hill Rush contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sim/Ghost.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace hr {

namespace {

// File layout: "HRGH", u8 version, u8 wheels, u8 id length, id, f32 distance,
// u32 frames, then per frame: u8 flags and (chassis, head, wheels...) as x, y, angle.
// shortcut: raw little-endian values; fine for the x86-64 Linux/Windows builds, byte-swap if a big-endian port appears.
constexpr char kMagic[4] = {'H', 'R', 'G', 'H'};
constexpr uint8_t kVersion = 1;
constexpr uint8_t kMaxWheels = 8;
constexpr uint8_t kMaxIdLength = 32;

template <typename T>
void put(std::string& out, T value)
{
    out.append(reinterpret_cast<const char*>(&value), sizeof(T));
}

void putTransform(std::string& out, const b2Transform& xf)
{
    put(out, xf.p.x);
    put(out, xf.p.y);
    put(out, b2Rot_GetAngle(xf.q));
}

struct Reader {
    const std::string& data;
    size_t pos = 0;

    template <typename T>
    bool get(T& value)
    {
        if (data.size() - pos < sizeof(T)) return false;
        std::memcpy(&value, data.data() + pos, sizeof(T));
        pos += sizeof(T);
        return true;
    }

    bool getTransform(b2Transform& xf)
    {
        float x, y, angle;
        if (!get(x) || !get(y) || !get(angle)) return false;
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(angle)) return false;
        xf = {{x, y}, b2MakeRot(angle)};
        return true;
    }
};

} // namespace

VehiclePose Ghost::at(float time) const
{
    if (frames.empty()) return {};
    const float f = std::fmax(0.0f, time / kFrameTime);
    const size_t i = static_cast<size_t>(f);
    if (i + 1 >= frames.size()) return frames.back();
    return lerpPose(frames[i], frames[i + 1], f - static_cast<float>(i));
}

std::string Ghost::serialize() const
{
    const size_t wheels = frames.empty() ? 0 : frames.front().wheels.size();
    std::string out;
    out.reserve(16 + vehicle.size() + frames.size() * (1 + (2 + wheels) * 12));
    out.append(kMagic, sizeof(kMagic));
    put(out, kVersion);
    put(out, static_cast<uint8_t>(wheels));
    put(out, static_cast<uint8_t>(vehicle.size()));
    out += vehicle;
    put(out, distance);
    put(out, static_cast<uint32_t>(frames.size()));
    for (const VehiclePose& p : frames) {
        const int damage = p.rollCageDamage < 0 ? 0 : (p.rollCageDamage > 15 ? 15 : p.rollCageDamage);
        put(out, static_cast<uint8_t>((p.crashed ? 0x01 : 0) | (p.thrusting ? 0x02 : 0) | (p.boosting ? 0x04 : 0) |
                                      (p.rollCageBroken ? 0x08 : 0) | (damage << 4)));
        putTransform(out, p.chassis);
        putTransform(out, p.head);
        for (const b2Transform& w : p.wheels) putTransform(out, w);
    }
    return out;
}

bool Ghost::deserialize(const std::string& data, Ghost& out)
{
    Reader r{data};
    char magic[4];
    uint8_t version, wheels, idLength;
    if (!r.get(magic) || std::memcmp(magic, kMagic, sizeof(kMagic)) != 0) return false;
    if (!r.get(version) || version != kVersion) return false;
    if (!r.get(wheels) || wheels == 0 || wheels > kMaxWheels) return false;
    if (!r.get(idLength) || idLength > kMaxIdLength || data.size() - r.pos < idLength) return false;

    Ghost g;
    g.vehicle = data.substr(r.pos, idLength);
    r.pos += idLength;
    uint32_t count;
    if (!r.get(g.distance) || !std::isfinite(g.distance) || g.distance < 0.0f) return false;
    if (!r.get(count) || count == 0 || count > kMaxFrames) return false;
    const size_t frameSize = 1 + (2 + static_cast<size_t>(wheels)) * 12;
    if (data.size() - r.pos != count * frameSize) return false;

    g.frames.resize(count);
    for (VehiclePose& p : g.frames) {
        uint8_t flags = 0;
        if (!r.get(flags)) return false;
        p.crashed = (flags & 0x01) != 0;
        p.thrusting = (flags & 0x02) != 0;
        p.boosting = (flags & 0x04) != 0;
        p.rollCageBroken = (flags & 0x08) != 0;
        p.rollCageDamage = flags >> 4;
        p.wheels.resize(wheels);
        if (!r.getTransform(p.chassis) || !r.getTransform(p.head)) return false;
        for (b2Transform& w : p.wheels) {
            if (!r.getTransform(w)) return false;
        }
    }
    out = std::move(g);
    return true;
}

} // namespace hr
