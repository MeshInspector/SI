#pragma once

#include "DataModel/DentalMaterial.h"

#include "MRViewer/MRRenderMeshObject.h"

class RenderDentalObject : public MR::RenderMeshObject
{
public:
    RenderDentalObject( const MR::VisualObject& visObj );
    virtual ~RenderDentalObject() = default;

    virtual bool render( const MR::ModelRenderParams& params ) override;
private:
    // Uniform locations of one shader program, looked up once instead of every frame
    struct UniformLocations
    {
        GLuint shader = 0;
        GLint model = -1;
        GLint view = -1;
        GLint proj = -1;
        GLint normal_matrix = -1;
        GLint onlyOddFragments = -1;
        GLint useSampleMask = -1;
        GLint mirrored = -1;
        GLint flatShading = -1;
        GLint perVertColoring = -1;
        GLint perFaceColoring = -1;
        GLint useClippingPlane = -1;
        GLint clippingPlane = -1;
        GLint specExp = -1;
        GLint specularStrength = -1;
        GLint ambientStrength = -1;
        GLint material_diffuse = -1;
        GLint globalAlpha = -1;
        GLint gamma = -1;
        GLint ligthPosEye = -1;
        GLint envMapCoeff = -1;
        GLint mainColor = -1;
        GLint showSelFaces = -1;
        GLint selectionColor = -1;
        GLint selBackColor = -1;
        GLint backColor = -1;
        GLint useTexture = -1;
        GLint tex = -1;
        GLint faceColors = -1;
        GLint faceNormals = -1;
        GLint selection = -1;
        GLint texturePerFace = -1;
        GLint envMap = -1;
        GLint glowColor = -1;
        GLint glowWidth = -1;
        GLint greyAmount = -1;
    };
    const UniformLocations& uniformLocations_( GLuint shader );

    // How a gingiva of the active pair is drawn while a jaw is highlighted; empty for anything else
    struct JawLook
    {
        std::optional<DentalMaterials::GlowParams> glow;
        float greyAmount = 0.f;
        std::optional<DentalMaterials::DentalMaterial> material;
    };
    std::optional<JawLook> jawLook_( MR::ViewportId viewportId );

    // the jaw and pair of this object, found by walking up from the parent, which is the cache key
    struct JawOf
    {
        const MR::Object* parent = nullptr;
        JawType jaw = JawType::Unknown;
        const DataModel::JawPair* pair = nullptr;
    };
    JawOf jawOf_;

    void bindDentalMesh_(
        const UniformLocations& loc, const MR::TransparencyMode& transparencyMode, const bool deepPeeling );

    const DataModel::DentalMeshObject* objectDental_;

    MR::GlTexture2 envMap_;
    GLuint shaderId_;
    GLuint shaderAlphaSortId_;
    GLuint shaderDeepPeelingId_;
    std::vector<UniformLocations> uniformCache_; // one per program this object has drawn with
};
