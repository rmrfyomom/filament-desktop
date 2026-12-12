#pragma once

#include "shell/Rasterizer.h"

#include <filament/Box.h>
#include <filament/Engine.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/TransformManager.h>
#include <math/mat4.h>
#include <math/vec2.h>
#include <math/vec3.h>
#include <utils/Entity.h>

#include <string>
#include <vector>

namespace fd {

using filament::math::float2;
using filament::math::float3;
using filament::math::float4;
using filament::math::mat4f;
using utils::Entity;

enum class Mat { GlassCube, Sprite, Frosted, Window, LitColor, SoftShadow, Terrain, Icon, Dunes, Bubble, WaterSurface, Content, DepthOnly, SkySprite, Count };

struct MeshData {
    std::vector<float3> positions;
    std::vector<float3> normals;
    std::vector<float2> uvs;
    std::vector<uint16_t> indices;
};

struct Mesh {
    filament::VertexBuffer* vb = nullptr;
    filament::IndexBuffer* ib = nullptr;
    uint32_t indexCount = 0;
    filament::Box aabb;
};

// Rounded box whose corner radii stay constant when its extents change: every vertex is
// stored as (corner sign, offset from the corner centre), so resizing only moves the
// corner centres. Windows use this for live resizing without stretching their bevels.
class RoundedBox {
public:
    RoundedBox() = default;
    void create(filament::Engine& engine, float3 halfExtents, float3 radius, int arcSegments, bool frontUVs);
    void resize(filament::Engine& engine, float3 halfExtents);
    void destroy(filament::Engine& engine);
    Mesh const& mesh() const { return mMesh; }
    float3 halfExtents() const { return mHalf; }

private:
    void computePositions(std::vector<float3>& pos, std::vector<float2>& uv) const;
    Mesh mMesh;
    std::vector<float3> mSign, mOffset;
    std::vector<uint8_t> mFront;
    float3 mHalf{}, mRadius{};
    bool mFrontUVs = false;
};

// A rounded rectangle (macOS-style corners, seen from the front) extruded straight back:
// flat front and back, vertical side walls, crisp 90° edges. Resizable without stretching
// the corners. Front-face UVs cover the rectangle; side and back get uv = -1.
class ExtrudedRoundedRect {
public:
    void create(filament::Engine& engine, float2 halfSize, float cornerRadius, float depth, int cornerSegments);
    void resize(filament::Engine& engine, float2 halfSize);
    void destroy(filament::Engine& engine);
    Mesh const& mesh() const { return mMesh; }

private:
    void computePositions(std::vector<float3>& pos, std::vector<float2>& uv) const;
    Mesh mMesh;
    std::vector<float2> mSign, mOffset;   // corner sign, offset from corner centre
    std::vector<float> mZ;
    std::vector<uint8_t> mFront;
    float2 mHalf{};
    float mRadius = 0, mDepth = 0;
};

struct RenderOpts {
    bool castShadows = false;
    bool receiveShadows = false;
    uint8_t priority = 4;
    bool culling = true;
    // Drawn by the overlay view instead of the main one: native resolution, no post-processing
    // (window content, plus depth-only stand-ins for whatever must hide it).
    bool overlay = false;
};

// Small façade over the Filament engine shared by all scene parts.
class Gfx {
public:
    Gfx(filament::Engine& engine, filament::Scene& scene, std::string const& resourceDir, Rasterizer& raster);
    ~Gfx();

    filament::Engine& engine() { return mEngine; }
    filament::Scene& scene() { return mScene; }
    void setOverlayScene(filament::Scene* s) { mOverlay = s; }
    Rasterizer& raster() { return mRaster; }
    filament::TransformManager& tm() { return mEngine.getTransformManager(); }
    filament::RenderableManager& rm() { return mEngine.getRenderableManager(); }

    filament::MaterialInstance* instance(Mat m);
    // Destroys an instance from instance() before Gfx goes (Gfx destroys the rest itself).
    void release(filament::MaterialInstance* mi);
    Mesh upload(MeshData const& data);
    void destroy(Mesh& mesh);

    Entity createRenderable(Mesh const& mesh, filament::MaterialInstance* mi, RenderOpts const& opts = {},
                            Entity parent = {});
    Entity createGroup(Entity parent = {});
    void setTransform(Entity e, mat4f const& m);
    void setParent(Entity child, Entity parent);
    void setVisible(Entity e, bool visible);   // adds/removes the entity (and children) from the scene
    void destroyEntity(Entity e);              // destroys components of e and all its children

    filament::Texture* createTexture(Bitmap const& bmp, bool mipmaps = true);
    // Replaces the image of *tex, recreating the texture if its size changed. Returns true if
    // the texture object changed (callers must re-bind it).
    bool updateTexture(filament::Texture*& tex, Bitmap const& bmp, bool mipmaps = true);
    filament::TextureSampler sampler(bool mipmaps = true) const;
    filament::Texture* whiteTexture() const { return mWhite; }
    filament::Texture* circleTexture() const { return mCircle; }   // anti-aliased white disc

    // Shared meshes
    Mesh quad;          // [-0.5, 0.5]^2 in XY, facing +Z, uv (0,0) bottom-left
    Mesh sphere;        // radius 1
    Mesh torus;         // major 1, minor 0.35
    RoundedBox cube;    // 1x1x1 rounded box (background shapes)
    Mesh glassCube;     // 1x1x1 cube with crisp edges and sphere-rounded vertices (dock)
    RoundedBox pill;    // unit pill for UI buttons, see TopBar

private:
    filament::Engine& mEngine;
    filament::Scene& mScene;
    filament::Scene* mOverlay = nullptr;
    std::vector<uint32_t> mOverlayIds;   // overlay renderables (also while hidden)
    Rasterizer& mRaster;
    filament::Material* mMaterials[size_t(Mat::Count)] = {};
    std::vector<filament::MaterialInstance*> mInstances;
    filament::Texture* mWhite = nullptr;
    filament::Texture* mCircle = nullptr;
};

MeshData makeQuad();
MeshData makeSphere(int rings, int segments);
MeshData makeTorus(float major, float minor, int rings, int segments);
// Unit cube whose 8 vertices are rounded off by a sphere of radius `cornerRadius` (measured
// from the centre, 0.5..0.866) blended in over `blend`; the middle of each edge stays crisp,
// softened only by a tiny `edgeBevel`.
MeshData makeExtrudedSquircle(float n, int segs);

} // namespace fd
