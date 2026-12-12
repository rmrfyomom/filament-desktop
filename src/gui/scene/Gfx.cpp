#include "scene/Gfx.h"
#include "util/Anim.h"

#include <filament/IndexBuffer.h>
#include <filament/VertexBuffer.h>
#include <geometry/SurfaceOrientation.h>
#include <utils/EntityManager.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <algorithm>

using namespace filament;

namespace fd {
namespace {

template <typename T>
backend::BufferDescriptor copyBuffer(T const* data, size_t count) {
    size_t n = count * sizeof(T);
    void* p = std::malloc(n);
    std::memcpy(p, data, n);
    return backend::BufferDescriptor(p, n, [](void* buf, size_t, void*) { std::free(buf); });
}

Texture::PixelBufferDescriptor pixels(Bitmap const& bmp) {
    size_t n = bmp.pixels.size();
    void* p = std::malloc(n);
    std::memcpy(p, bmp.pixels.data(), n);
    return Texture::PixelBufferDescriptor(p, n, Texture::Format::RGBA, Texture::Type::UBYTE, 1, 0, 0, 0,
                                          [](void* buf, size_t, void*) { std::free(buf); });
}

std::vector<math::short4> tangentQuats(std::vector<float3> const& normals) {
    std::unique_ptr<geometry::SurfaceOrientation> so(
        geometry::SurfaceOrientation::Builder().vertexCount(normals.size()).normals(normals.data()).build());
    std::vector<math::short4> q(normals.size());
    so->getQuats(q.data(), q.size());
    return q;
}

Box boundsOf(std::vector<float3> const& p) {
    float3 lo(1e9f), hi(-1e9f);
    for (auto const& v : p) { lo = min(lo, v); hi = max(hi, v); }
    return Box().set(lo, hi);
}

std::vector<char> readFile(std::string const& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    return std::vector<char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void collectTree(TransformManager& tm, Entity e, std::vector<Entity>& out) {
    out.push_back(e);
    auto ti = tm.getInstance(e);
    if (!ti) return;
    size_t n = tm.getChildCount(ti);
    if (!n) return;
    std::vector<Entity> kids(n);
    tm.getChildren(ti, kids.data(), n);
    for (Entity k : kids) collectTree(tm, k, out);
}

} // namespace

// ---- RoundedBox -----------------------------------------------------------------------------

void RoundedBox::create(Engine& engine, float3 half, float3 radius, int arc, bool frontUVs) {
    mHalf = half;
    mRadius = radius;
    mFrontUVs = frontUVs;
    MeshData md;

    // Sample positions along one axis of a face, from -1 side to +1 side, expressed as
    // (sign of the corner centre, offset parameter in [-1, 1] times radius).
    struct Sample { float sign; float t; };   // t: tangent-space offset (0 on flat part)
    auto axisSamples = [&](int segs) {
        std::vector<Sample> s;
        for (int k = segs; k >= 1; --k) s.push_back({ -1.0f, -std::tan(float(k) / segs * kPi * 0.25f) });
        s.push_back({ -1.0f, 0.0f });
        s.push_back({ 1.0f, 0.0f });
        for (int k = 1; k <= segs; ++k) s.push_back({ 1.0f, std::tan(float(k) / segs * kPi * 0.25f) });
        return s;
    };
    auto samples = axisSamples(arc);
    const int n = int(samples.size());

    for (int axis = 0; axis < 3; ++axis) {
        for (float side : { 1.0f, -1.0f }) {
            int ua = (axis + 1) % 3, va = (axis + 2) % 3;
            uint16_t base = uint16_t(mSign.size());
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i < n; ++i) {
                    // direction from corner centre, before normalisation (unit-radius space)
                    float3 d{}, sign{};
                    d[axis] = side;
                    sign[axis] = side;
                    d[ua] = samples[i].t;
                    sign[ua] = samples[i].sign;
                    d[va] = samples[j].t;
                    sign[va] = samples[j].sign;
                    float3 dir = normalize(d);
                    mSign.push_back(sign);
                    mOffset.push_back(dir * radius);   // ellipsoidal corner
                    md.normals.push_back(normalize(dir / radius));
                    mFront.push_back(axis == 2 && side > 0 ? 1 : 0);
                }
            }
            for (int j = 0; j < n - 1; ++j) {
                for (int i = 0; i < n - 1; ++i) {
                    uint16_t a = base + j * n + i, b = a + 1, c = a + n, e = c + 1;
                    // winding: face normal = side * axis. (ua x va) == axis.
                    if (side > 0) {
                        md.indices.insert(md.indices.end(), { a, b, e, a, e, c });
                    } else {
                        md.indices.insert(md.indices.end(), { a, e, b, a, c, e });
                    }
                }
            }
        }
    }
    computePositions(md.positions, md.uvs);

    auto q = tangentQuats(md.normals);
    size_t vc = md.positions.size();
    mMesh.vb = VertexBuffer::Builder()
                   .vertexCount(uint32_t(vc))
                   .bufferCount(3)
                   .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
                   .attribute(VertexAttribute::TANGENTS, 1, VertexBuffer::AttributeType::SHORT4)
                   .normalized(VertexAttribute::TANGENTS)
                   .attribute(VertexAttribute::UV0, 2, VertexBuffer::AttributeType::FLOAT2)
                   .build(engine);
    mMesh.vb->setBufferAt(engine, 0, copyBuffer(md.positions.data(), vc));
    mMesh.vb->setBufferAt(engine, 1, copyBuffer(q.data(), vc));
    mMesh.vb->setBufferAt(engine, 2, copyBuffer(md.uvs.data(), vc));
    mMesh.ib = IndexBuffer::Builder().indexCount(uint32_t(md.indices.size()))
                   .bufferType(IndexBuffer::IndexType::USHORT).build(engine);
    mMesh.ib->setBuffer(engine, copyBuffer(md.indices.data(), md.indices.size()));
    mMesh.indexCount = uint32_t(md.indices.size());
    mMesh.aabb = Box().set(-half, half);
}

void RoundedBox::computePositions(std::vector<float3>& pos, std::vector<float2>& uv) const {
    float3 inner = max(mHalf - mRadius, float3(0.0f));
    pos.resize(mSign.size());
    uv.resize(mSign.size());
    for (size_t i = 0; i < mSign.size(); ++i) {
        float3 p = mSign[i] * inner + mOffset[i];
        pos[i] = p;
        if (mFrontUVs && mFront[i]) {
            uv[i] = { p.x / (2.0f * mHalf.x) + 0.5f, p.y / (2.0f * mHalf.y) + 0.5f };
        } else if (mFrontUVs) {
            uv[i] = { -1.0f, -1.0f };
        } else {
            uv[i] = { p.x + 0.5f, p.y + 0.5f };
        }
    }
}

void RoundedBox::resize(Engine& engine, float3 half) {
    if (all(lessThan(abs(half - mHalf), float3(1e-5f)))) return;
    mHalf = half;
    std::vector<float3> pos;
    std::vector<float2> uv;
    computePositions(pos, uv);
    mMesh.vb->setBufferAt(engine, 0, copyBuffer(pos.data(), pos.size()));
    mMesh.vb->setBufferAt(engine, 2, copyBuffer(uv.data(), uv.size()));
    mMesh.aabb = Box().set(-half, half);
}

void RoundedBox::destroy(Engine& engine) {
    if (mMesh.vb) engine.destroy(mMesh.vb);
    if (mMesh.ib) engine.destroy(mMesh.ib);
    mMesh = {};
}

// ---- ExtrudedRoundedRect ------------------------------------------------------------------

void ExtrudedRoundedRect::create(Engine& engine, float2 half, float r, float depth, int segs) {
    mHalf = half;
    mRadius = r;
    mDepth = depth;
    MeshData md;
    // outline, counter-clockwise seen from the front, starting at the top-right corner
    struct OutlinePt { float2 sign, offset; float2 normal; };
    std::vector<OutlinePt> outline;
    const float2 signs[4] = { { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } };
    for (int c = 0; c < 4; ++c) {
        float a0 = float(c) * kPi * 0.5f;
        for (int i = 0; i <= segs; ++i) {
            float a = a0 + float(i) / segs * kPi * 0.5f;
            float2 n{ std::cos(a), std::sin(a) };
            outline.push_back({ signs[c], n * r, n });
        }
    }
    const int n = int(outline.size());
    auto add = [&](float2 sign, float2 off, float z, float3 nrm, bool front) {
        mSign.push_back(sign);
        mOffset.push_back(off);
        mZ.push_back(z);
        mFront.push_back(front ? 1 : 0);
        md.normals.push_back(nrm);
        return uint16_t(mSign.size() - 1);
    };
    for (float side : { 1.0f, -1.0f }) {
        float z = side * depth * 0.5f;
        uint16_t centre = add({ 0, 0 }, { 0, 0 }, z, { 0, 0, side }, side > 0);
        uint16_t first = uint16_t(mSign.size());
        for (auto const& o : outline) add(o.sign, o.offset, z, { 0, 0, side }, side > 0);
        for (int i = 0; i < n; ++i) {
            uint16_t a = first + uint16_t(i), b = first + uint16_t((i + 1) % n);
            if (side > 0) md.indices.insert(md.indices.end(), { centre, a, b });
            else md.indices.insert(md.indices.end(), { centre, b, a });
        }
    }
    // side walls: smooth around the corners, separate vertices from the caps (crisp edges)
    uint16_t wall = uint16_t(mSign.size());
    for (auto const& o : outline) {
        add(o.sign, o.offset, depth * 0.5f, { o.normal.x, o.normal.y, 0 }, false);
        add(o.sign, o.offset, -depth * 0.5f, { o.normal.x, o.normal.y, 0 }, false);
    }
    for (int i = 0; i < n; ++i) {
        uint16_t f0 = wall + uint16_t(2 * i), b0 = f0 + 1;
        uint16_t f1 = wall + uint16_t(2 * ((i + 1) % n)), b1 = f1 + 1;
        md.indices.insert(md.indices.end(), { f0, b0, b1, f0, b1, f1 });
    }
    computePositions(md.positions, md.uvs);

    auto q = tangentQuats(md.normals);
    size_t vc = md.positions.size();
    mMesh.vb = VertexBuffer::Builder()
                   .vertexCount(uint32_t(vc))
                   .bufferCount(3)
                   .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
                   .attribute(VertexAttribute::TANGENTS, 1, VertexBuffer::AttributeType::SHORT4)
                   .normalized(VertexAttribute::TANGENTS)
                   .attribute(VertexAttribute::UV0, 2, VertexBuffer::AttributeType::FLOAT2)
                   .build(engine);
    mMesh.vb->setBufferAt(engine, 0, copyBuffer(md.positions.data(), vc));
    mMesh.vb->setBufferAt(engine, 1, copyBuffer(q.data(), vc));
    mMesh.vb->setBufferAt(engine, 2, copyBuffer(md.uvs.data(), vc));
    mMesh.ib = IndexBuffer::Builder().indexCount(uint32_t(md.indices.size()))
                   .bufferType(IndexBuffer::IndexType::USHORT).build(engine);
    mMesh.ib->setBuffer(engine, copyBuffer(md.indices.data(), md.indices.size()));
    mMesh.indexCount = uint32_t(md.indices.size());
    mMesh.aabb = Box().set(float3{ -half.x, -half.y, -depth * 0.5f }, float3{ half.x, half.y, depth * 0.5f });
}

void ExtrudedRoundedRect::computePositions(std::vector<float3>& pos, std::vector<float2>& uv) const {
    float2 inner = max(mHalf - float2(mRadius), float2(0.0f));
    pos.resize(mSign.size());
    uv.resize(mSign.size());
    for (size_t i = 0; i < mSign.size(); ++i) {
        float2 p = mSign[i] * inner + mOffset[i];
        pos[i] = { p.x, p.y, mZ[i] };
        uv[i] = mFront[i] ? float2{ p.x / (2.0f * mHalf.x) + 0.5f, p.y / (2.0f * mHalf.y) + 0.5f } : float2(-1.0f);
    }
}

void ExtrudedRoundedRect::resize(Engine& engine, float2 half) {
    if (std::abs(half.x - mHalf.x) < 1e-5f && std::abs(half.y - mHalf.y) < 1e-5f) return;
    mHalf = half;
    std::vector<float3> pos;
    std::vector<float2> uv;
    computePositions(pos, uv);
    mMesh.vb->setBufferAt(engine, 0, copyBuffer(pos.data(), pos.size()));
    mMesh.vb->setBufferAt(engine, 2, copyBuffer(uv.data(), uv.size()));
    mMesh.aabb = Box().set(float3{ -half.x, -half.y, -mDepth * 0.5f }, float3{ half.x, half.y, mDepth * 0.5f });
}

void ExtrudedRoundedRect::destroy(Engine& engine) {
    if (mMesh.vb) engine.destroy(mMesh.vb);
    if (mMesh.ib) engine.destroy(mMesh.ib);
    mMesh = {};
}

// ---- Primitive generators -------------------------------------------------------------------

MeshData makeQuad() {
    MeshData m;
    m.positions = { { -0.5f, -0.5f, 0 }, { 0.5f, -0.5f, 0 }, { 0.5f, 0.5f, 0 }, { -0.5f, 0.5f, 0 } };
    m.normals.assign(4, { 0, 0, 1 });
    m.uvs = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    m.indices = { 0, 1, 2, 0, 2, 3 };
    return m;
}

MeshData makeSphere(int rings, int segs) {
    MeshData m;
    for (int r = 0; r <= rings; ++r) {
        float v = float(r) / rings, th = v * kPi;
        for (int s = 0; s <= segs; ++s) {
            float u = float(s) / segs, ph = u * 2.0f * kPi;
            float3 n{ std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph) };
            m.positions.push_back(n);
            m.normals.push_back(n);
            m.uvs.push_back({ u, 1.0f - v });
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < segs; ++s) {
            uint16_t a = r * (segs + 1) + s, b = a + 1, c = a + segs + 1, d = c + 1;
            m.indices.insert(m.indices.end(), { a, b, c, b, d, c });
        }
    return m;
}

MeshData makeTorus(float R, float r, int rings, int segs) {
    MeshData m;
    for (int i = 0; i <= rings; ++i) {
        float u = float(i) / rings * 2.0f * kPi;
        float3 c{ std::cos(u) * R, 0, std::sin(u) * R };
        for (int j = 0; j <= segs; ++j) {
            float v = float(j) / segs * 2.0f * kPi;
            float3 n{ std::cos(u) * std::cos(v), std::sin(v), std::sin(u) * std::cos(v) };
            m.positions.push_back(c + n * r);
            m.normals.push_back(n);
            m.uvs.push_back({ float(i) / rings, float(j) / segs });
        }
    }
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < segs; ++j) {
            uint16_t a = i * (segs + 1) + j, b = a + 1, c = a + segs + 1, d = c + 1;
            m.indices.insert(m.indices.end(), { a, c, b, b, c, d });
        }
    return m;
}

MeshData makeExtrudedSquircle(float n, int segs) {
    // The app-icon outline (a superellipse |x|^n + |y|^n = r^n: Apple's continuous-curvature
    // "squircle") as the front face of a unit cube, extruded straight back to an identical
    // back face. Front, back and sides meet at crisp edges; only the outline is rounded.
    MeshData m;
    const float h = 0.5f;
    std::vector<float2> outline, onrm;
    for (int i = 0; i < segs; ++i) {
        float t = float(i) / segs * 2.0f * kPi;
        float c = std::cos(t), s = std::sin(t);
        auto sp = [n](float v) { return std::copysign(std::pow(std::abs(v), 2.0f / n), v); };
        float2 p{ h * sp(c), h * sp(s) };
        outline.push_back(p);
        // gradient of |x|^n + |y|^n
        float2 g{ std::copysign(std::pow(std::abs(p.x), n - 1.0f), p.x),
                  std::copysign(std::pow(std::abs(p.y), n - 1.0f), p.y) };
        onrm.push_back(normalize(g));
    }
    auto add = [&](float3 p, float3 nrm) {
        m.positions.push_back(p);
        m.normals.push_back(nrm);
        m.uvs.push_back({ p.x + 0.5f, p.y + 0.5f });
        return uint16_t(m.positions.size() - 1);
    };
    for (float side : { 1.0f, -1.0f }) {
        uint16_t centre = add({ 0, 0, side * h }, { 0, 0, side });
        uint16_t first = uint16_t(m.positions.size());
        for (auto p : outline) add({ p.x, p.y, side * h }, { 0, 0, side });
        for (int i = 0; i < segs; ++i) {
            uint16_t a = first + uint16_t(i), b = first + uint16_t((i + 1) % segs);
            if (side > 0) m.indices.insert(m.indices.end(), { centre, a, b });
            else m.indices.insert(m.indices.end(), { centre, b, a });
        }
    }
    uint16_t wall = uint16_t(m.positions.size());
    for (int i = 0; i < segs; ++i) {
        float3 nrm{ onrm[size_t(i)].x, onrm[size_t(i)].y, 0 };
        add({ outline[size_t(i)].x, outline[size_t(i)].y, h }, nrm);
        add({ outline[size_t(i)].x, outline[size_t(i)].y, -h }, nrm);
    }
    for (int i = 0; i < segs; ++i) {
        uint16_t f0 = wall + uint16_t(2 * i), b0 = f0 + 1;
        uint16_t f1 = wall + uint16_t(2 * ((i + 1) % segs)), b1 = f1 + 1;
        m.indices.insert(m.indices.end(), { f0, b0, b1, f0, b1, f1 });
    }
    return m;
}

// ---- Gfx ------------------------------------------------------------------------------------

static char const* kMaterialFiles[] = { "glass_cube", "sprite", "frosted", "window", "lit_color", "shadow", "terrain", "icon", "dunes", "bubble", "water_surface", "content", "depth_only", "sky_sprite" };

Gfx::Gfx(Engine& engine, Scene& scene, std::string const& resourceDir, Rasterizer& raster)
    : mEngine(engine), mScene(scene), mRaster(raster) {
    for (size_t i = 0; i < size_t(Mat::Count); ++i) {
        auto bytes = readFile(resourceDir + "/materials/" + kMaterialFiles[i] + ".filamat");
        mMaterials[i] = Material::Builder().package(bytes.data(), bytes.size()).build(engine);
    }
    quad = upload(makeQuad());
    sphere = upload(makeSphere(32, 48));
    torus = upload(makeTorus(1.0f, 0.35f, 64, 32));
    cube.create(engine, float3(0.5f), float3(0.15f), 6, false);
    glassCube = upload(makeExtrudedSquircle(5.0f, 256));
    pill.create(engine, float3(0.5f), float3(0.25f), 5, false);

    Bitmap w;
    w.width = w.height = 1;
    w.pixels = { 255, 255, 255, 255 };
    mWhite = createTexture(w, false);

    // flat disc with a one-pixel soft edge, premultiplied
    Bitmap disc;
    disc.width = disc.height = 128;
    disc.pixels.resize(128 * 128 * 4);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            float d = std::hypot(x + 0.5f - 64.0f, y + 0.5f - 64.0f);
            auto a = uint8_t(std::clamp(63.0f - d, 0.0f, 1.0f) * 255.0f + 0.5f);
            uint8_t* px = &disc.pixels[size_t(y * 128 + x) * 4];
            px[0] = px[1] = px[2] = px[3] = a;
        }
    mCircle = createTexture(disc, true);
}

Gfx::~Gfx() {
    for (auto* mi : mInstances) mEngine.destroy(mi);
    destroy(quad);
    destroy(sphere);
    destroy(torus);
    cube.destroy(mEngine);
    destroy(glassCube);
    pill.destroy(mEngine);
    mEngine.destroy(mWhite);
    mEngine.destroy(mCircle);
    for (auto* m : mMaterials) mEngine.destroy(m);
}

MaterialInstance* Gfx::instance(Mat m) {
    auto* mi = mMaterials[size_t(m)]->createInstance();
    mInstances.push_back(mi);
    return mi;
}

void Gfx::release(MaterialInstance* mi) {
    if (!mi) return;
    auto it = std::find(mInstances.begin(), mInstances.end(), mi);
    if (it != mInstances.end()) mInstances.erase(it);
    mEngine.destroy(mi);
}

Mesh Gfx::upload(MeshData const& md) {
    Mesh mesh;
    size_t vc = md.positions.size();
    auto q = tangentQuats(md.normals);
    std::vector<float2> uvs = md.uvs;
    uvs.resize(vc, float2(0.0f));
    mesh.vb = VertexBuffer::Builder()
                  .vertexCount(uint32_t(vc))
                  .bufferCount(3)
                  .attribute(VertexAttribute::POSITION, 0, VertexBuffer::AttributeType::FLOAT3)
                  .attribute(VertexAttribute::TANGENTS, 1, VertexBuffer::AttributeType::SHORT4)
                  .normalized(VertexAttribute::TANGENTS)
                  .attribute(VertexAttribute::UV0, 2, VertexBuffer::AttributeType::FLOAT2)
                  .build(mEngine);
    mesh.vb->setBufferAt(mEngine, 0, copyBuffer(md.positions.data(), vc));
    mesh.vb->setBufferAt(mEngine, 1, copyBuffer(q.data(), vc));
    mesh.vb->setBufferAt(mEngine, 2, copyBuffer(uvs.data(), vc));
    mesh.ib = IndexBuffer::Builder().indexCount(uint32_t(md.indices.size()))
                  .bufferType(IndexBuffer::IndexType::USHORT).build(mEngine);
    mesh.ib->setBuffer(mEngine, copyBuffer(md.indices.data(), md.indices.size()));
    mesh.indexCount = uint32_t(md.indices.size());
    mesh.aabb = boundsOf(md.positions);
    return mesh;
}

void Gfx::destroy(Mesh& mesh) {
    if (mesh.vb) mEngine.destroy(mesh.vb);
    if (mesh.ib) mEngine.destroy(mesh.ib);
    mesh = {};
}

Entity Gfx::createRenderable(Mesh const& mesh, MaterialInstance* mi, RenderOpts const& o, Entity parent) {
    Entity e = utils::EntityManager::get().create();
    RenderableManager::Builder(1)
        .boundingBox(mesh.aabb)
        .material(0, mi)
        .geometry(0, RenderableManager::PrimitiveType::TRIANGLES, mesh.vb, mesh.ib, 0, mesh.indexCount)
        .castShadows(o.castShadows)
        .receiveShadows(o.receiveShadows)
        .priority(o.priority)
        .culling(o.culling)
        .build(mEngine, e);
    tm().create(e, parent ? tm().getInstance(parent) : TransformManager::Instance{});
    if (o.overlay && mOverlay) {
        mOverlay->addEntity(e);
        mOverlayIds.push_back(e.getId());
    } else {
        mScene.addEntity(e);
    }
    return e;
}

Entity Gfx::createGroup(Entity parent) {
    Entity e = utils::EntityManager::get().create();
    tm().create(e, parent ? tm().getInstance(parent) : TransformManager::Instance{});
    return e;
}

void Gfx::setTransform(Entity e, mat4f const& m) { tm().setTransform(tm().getInstance(e), m); }

void Gfx::setParent(Entity child, Entity parent) {
    tm().setParent(tm().getInstance(child), parent ? tm().getInstance(parent) : TransformManager::Instance{});
}

void Gfx::setVisible(Entity e, bool visible) {
    std::vector<Entity> all;
    collectTree(tm(), e, all);
    for (Entity x : all) {
        if (!rm().hasComponent(x)) continue;
        bool overlay = std::find(mOverlayIds.begin(), mOverlayIds.end(), x.getId()) != mOverlayIds.end();
        Scene& s = overlay && mOverlay ? *mOverlay : mScene;
        if (visible) s.addEntity(x);
        else s.remove(x);
    }
}

void Gfx::destroyEntity(Entity e) {
    std::vector<Entity> all;
    collectTree(tm(), e, all);
    for (auto it = all.rbegin(); it != all.rend(); ++it) {
        mScene.remove(*it);
        if (mOverlay) mOverlay->remove(*it);
        mOverlayIds.erase(std::remove(mOverlayIds.begin(), mOverlayIds.end(), it->getId()), mOverlayIds.end());
        rm().destroy(*it);
        tm().destroy(*it);
        utils::EntityManager::get().destroy(*it);
    }
}

TextureSampler Gfx::sampler(bool mipmaps) const {
    TextureSampler s(mipmaps ? TextureSampler::MinFilter::LINEAR_MIPMAP_LINEAR : TextureSampler::MinFilter::LINEAR,
                     TextureSampler::MagFilter::LINEAR, TextureSampler::WrapMode::CLAMP_TO_EDGE);
    if (mipmaps) s.setAnisotropy(8.0f);
    return s;
}

static uint8_t mipLevels(int w, int h) {
    int m = std::max(w, h), l = 1;
    while (m > 1) { m >>= 1; ++l; }
    return uint8_t(l);
}

Texture* Gfx::createTexture(Bitmap const& bmp, bool mipmaps) {
    Texture* t = Texture::Builder()
                     .width(uint32_t(bmp.width))
                     .height(uint32_t(bmp.height))
                     .levels(mipmaps ? mipLevels(bmp.width, bmp.height) : 1)
                     .format(Texture::InternalFormat::SRGB8_A8)
                     .sampler(Texture::Sampler::SAMPLER_2D)
                     .usage(Texture::Usage::DEFAULT | Texture::Usage::GEN_MIPMAPPABLE)
                     .build(mEngine);
    t->setImage(mEngine, 0, pixels(bmp));
    if (mipmaps) t->generateMipmaps(mEngine);
    return t;
}

bool Gfx::updateTexture(Texture*& tex, Bitmap const& bmp, bool mipmaps) {
    if (bmp.empty()) return false;
    if (tex && int(tex->getWidth()) == bmp.width && int(tex->getHeight()) == bmp.height) {
        tex->setImage(mEngine, 0, pixels(bmp));
        if (mipmaps && tex->getLevels() > 1) tex->generateMipmaps(mEngine);
        return false;
    }
    if (tex) mEngine.destroy(tex);
    tex = createTexture(bmp, mipmaps);
    return true;
}

} // namespace fd
