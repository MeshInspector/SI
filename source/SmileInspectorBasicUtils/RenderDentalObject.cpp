#include "RenderDentalObject.h"

#include "ColorGingiva.h"
#include "DentalMaterials.h"
#include "OpenGLWidget.h"

#include "MRViewer/MRGLMacro.h"
#include "MRViewer/MRGLStaticHolder.h"

using namespace MR;

RenderDentalObject::RenderDentalObject( const MR::VisualObject& visObj )
  : MR::RenderMeshObject( visObj ), objectDental_( dynamic_cast<const DataModel::DentalMeshObject*>( &visObj ) ),
    shaderId_( 0 ), shaderAlphaSortId_( 0 ), shaderDeepPeelingId_( 0 )
{}

bool RenderDentalObject::render( const MR::ModelRenderParams& renderParams )
{
    if ( !objectDental_ )
    {
        return MR::RenderMeshObject::render( renderParams );
    }

    if ( !dynamic_cast<const DataModel::Gingiva*>( objectDental_ ) &&
         !dynamic_cast<const DataModel::Tooth*>( objectDental_ ) )
    {
        return MR::RenderMeshObject::render( renderParams );
    }

    bool depthTest = objMesh_->getVisualizeProperty( VisualizeMaskType::DepthTest, renderParams.viewportId );
    RenderModelPassMask desiredPass = !depthTest ? RenderModelPassMask::NoDepthTest
        : ( objMesh_->getGlobalAlpha( renderParams.viewportId ) < 255 ||
            objMesh_->getFrontColor( objMesh_->isSelected(), renderParams.viewportId ).a < 255 ||
            objMesh_->getBackColor( renderParams.viewportId ).a < 255 )
        ? RenderModelPassMask::Transparent
        : RenderModelPassMask::Opaque;
    if ( !bool( renderParams.passMask & desiredPass ) )
        return false; // Nothing to draw in this pass.

    if ( !Viewer::constInstance()->isGLInitialized() )
    {
        objMesh_->resetDirty();
        return false;
    }

    GLuint shader = 0;
    bool deepPeeling = false;
    if ( desiredPass == RenderModelPassMask::Transparent )
    {
        if ( renderParams.transparencyMode.isAlphaSortEnabled() )
        {
            if ( !shaderAlphaSortId_ )
            {
                if ( auto openGLWidget = MR::Viewer::instanceRef().getPluginInstance<OpenGLWidget>() )
                {
                    if ( !OpenGLWidget::isOldGl() )
                        shaderAlphaSortId_ = openGLWidget->getShaderId( "common_v430_trans.frag" );
                }
            }
            shader = shaderAlphaSortId_;
        }
        else if ( renderParams.transparencyMode.isDepthPeelingEnabled() )
        {
            if ( !shaderDeepPeelingId_ )
            {
                if ( auto openGLWidget = MR::Viewer::instanceRef().getPluginInstance<OpenGLWidget>() )
                {
                    shaderDeepPeelingId_ = openGLWidget->getShaderId( "common_old_trans.frag" );
                }
            }
            shader = shaderDeepPeelingId_;
            deepPeeling = true;
        }
    }
    else
    {
        if ( !shaderId_ )
        {
            if ( auto openGLWidget = MR::Viewer::instanceRef().getPluginInstance<OpenGLWidget>() )
            {
                shaderId_ =
                    openGLWidget->getShaderId( OpenGLWidget::isOldGl() ? "common_old.frag" : "common_v430.frag" );
            }
        }
        shader = shaderId_;
    }
    if ( !shader )
        return MR::RenderMeshObject::render( renderParams );

    update_( renderParams.viewportId );

    objectPreRenderSetup( renderParams.transparencyMode, desiredPass, depthTest );

    // Initialize uniform
    GL_EXEC( glViewport(
        (GLsizei)renderParams.viewport.x, (GLsizei)renderParams.viewport.y, (GLsizei)renderParams.viewport.z,
        (GLsizei)renderParams.viewport.w ) );

    const auto& loc = uniformLocations_( shader );
    bindDentalMesh_( loc, renderParams.transparencyMode, deepPeeling );

    // Send transformations to the GPU
    GL_EXEC( glUniformMatrix4fv( loc.model, 1, GL_TRUE, renderParams.modelMatrix.data() ) );
    GL_EXEC( glUniformMatrix4fv( loc.view, 1, GL_TRUE, renderParams.viewMatrix.data() ) );
    GL_EXEC( glUniformMatrix4fv( loc.proj, 1, GL_TRUE, renderParams.projMatrix.data() ) );
    if ( renderParams.normMatrixPtr )
    {
        GL_EXEC( glUniformMatrix4fv( loc.normal_matrix, 1, GL_TRUE, renderParams.normMatrixPtr->data() ) );
    }

    const bool onlyOdd =
        objMesh_->getVisualizeProperty( MeshVisualizePropertyType::OnlyOddFragments, renderParams.viewportId );
    GL_EXEC( glUniform1i( loc.onlyOddFragments, onlyOdd ) );
    // gl_SampleMask is ignored without MSAA, which can change at run time; asked only while the stipple is on
    GLint samples = 0;
    if ( onlyOdd && shader != shaderAlphaSortId_ )
        GL_EXEC( glGetIntegerv( GL_SAMPLES, &samples ) );
    GL_EXEC( glUniform1i( loc.useSampleMask, samples > 1 ) );
    GL_EXEC( glUniform1i( loc.mirrored, renderParams.modelMatrix.det() < 0.0f ) );
    GL_EXEC( glUniform1i(
        loc.flatShading,
        objMesh_->getVisualizeProperty( MeshVisualizePropertyType::FlatShading, renderParams.viewportId ) ) );
    GL_EXEC( glUniform1i( loc.perVertColoring, objMesh_->getColoringType() == ColoringType::VertsColorMap ) );
    GL_EXEC( glUniform1i( loc.perFaceColoring, objMesh_->getColoringType() == ColoringType::FacesColorMap ) );

    GL_EXEC( glUniform1i( loc.useClippingPlane, objMesh_->globalClippedByPlane( renderParams.viewportId ) ) );
    GL_EXEC( glUniform4f(
        loc.clippingPlane, renderParams.clipPlane.n.x, renderParams.clipPlane.n.y, renderParams.clipPlane.n.z,
        renderParams.clipPlane.d ) );

    const auto look = jawLook_( renderParams.viewportId );
    const auto ownMaterial = objectDental_->getDentalMaterial();
    const auto& material = look && look->material ? *look->material : ownMaterial;

    GL_EXEC( glUniform1f( loc.specExp, material.shininess ) );
    GL_EXEC( glUniform1f( loc.specularStrength, material.specular ) );
    GL_EXEC( glUniform1f( loc.ambientStrength, material.ambient ) );
    GL_EXEC( glUniform1f( loc.material_diffuse, material.diffuse ) );
    GL_EXEC( glUniform1f( loc.globalAlpha, objMesh_->getGlobalAlpha( renderParams.viewportId ) / 255.0f ) );
    GL_EXEC( glUniform1f( loc.gamma, material.gamma ) );
    GL_EXEC( glUniform3fv( loc.ligthPosEye, 1, &renderParams.lightPos.x ) );

    // the env map texture is bound only for the object's own material, so an override can use it only then
    const bool useEnvMap = material.useEnvironmentMap && ownMaterial.useEnvironmentMap;
    GL_EXEC( glUniform1f( loc.envMapCoeff, useEnvMap ? material.envCoeff : 0.f ) );

    const auto mainColor = Vector4f( objMesh_->getFrontColor( objMesh_->isSelected(), renderParams.viewportId ) );
    GL_EXEC( glUniform4f( loc.mainColor, mainColor[0], mainColor[1], mainColor[2], mainColor[3] ) );
    GL_EXEC( glUniform1i(
        loc.showSelFaces,
        objMesh_->getVisualizeProperty( MeshVisualizePropertyType::SelectedFaces, renderParams.viewportId ) ) );
    const auto selectionColor = Vector4f( objMesh_->getSelectedFacesColor( renderParams.viewportId ) );
    const auto backColor = Vector4f( objMesh_->getBackColor( renderParams.viewportId ) );
    const auto selectionBackfacesColor = Vector4f(
        backColor.x * selectionColor.x, backColor.y * selectionColor.y, backColor.z * selectionColor.z,
        backColor.w * selectionColor.w );
    GL_EXEC(
        glUniform4f( loc.selectionColor, selectionColor[0], selectionColor[1], selectionColor[2], selectionColor[3] ) );
    GL_EXEC( glUniform4f(
        loc.selBackColor, selectionBackfacesColor[0], selectionBackfacesColor[1], selectionBackfacesColor[2],
        selectionBackfacesColor[3] ) );

    // alpha 0 is what the shader branches on, so no glow is an all-zero colour
    const auto& glow = look ? look->glow : objectDental_->getGlow();
    const auto glowColor = glow ? Vector4f( glow->color ) : Vector4f();
    const float glowWidth = glow ? std::clamp( glow->width, 0.01f, 1.f ) : 0.f; // smoothstep needs a non-empty range
    GL_EXEC( glUniform4f( loc.glowColor, glowColor[0], glowColor[1], glowColor[2], glowColor[3] ) );
    GL_EXEC( glUniform1f( loc.glowWidth, glowWidth ) );
    GL_EXEC( glUniform1f( loc.greyAmount, look ? look->greyAmount : 0.f ) );

    // Render fill
    if ( objMesh_->getVisualizeProperty( MeshVisualizePropertyType::Faces, renderParams.viewportId ) )
    {
        GL_EXEC( glUniform4f( loc.backColor, backColor[0], backColor[1], backColor[2], backColor[3] ) );

        // Texture
        GL_EXEC( glUniform1i(
            loc.useTexture,
            objMesh_->getVisualizeProperty( MeshVisualizePropertyType::Texture, renderParams.viewportId ) ||
                objMesh_->hasAncillaryTexture() ) );

        GL_EXEC( glDepthFunc( getDepthFunctionLess( renderParams.depthFunction ) ) );
        drawMesh_( true, renderParams.viewportId );
        GL_EXEC( glDepthFunc( getDepthFunctionLess( DepthFunction::Default ) ) );
    }
    // Render wireframe
    if ( objMesh_->getVisualizeProperty( MeshVisualizePropertyType::Edges, renderParams.viewportId ) )
        renderMeshEdges_( renderParams, desiredPass );
    if ( objMesh_->getVisualizeProperty( MeshVisualizePropertyType::BordersHighlight, renderParams.viewportId ) )
        renderEdges_(
            renderParams, desiredPass, borderArrayObjId_, objMesh_->getBordersColor( renderParams.viewportId ),
            DIRTY_BORDER_LINES );
    if ( objMesh_->getVisualizeProperty( MeshVisualizePropertyType::SelectedEdges, renderParams.viewportId ) )
        renderEdges_(
            renderParams, desiredPass, selectedEdgesArrayObjId_,
            objMesh_->getSelectedEdgesColor( renderParams.viewportId ), DIRTY_EDGES_SELECTION );
    // Render vertices
    if ( objMesh_->getVisualizeProperty( MeshVisualizePropertyType::Points, renderParams.viewportId ) )
        renderMeshVerts_( renderParams, desiredPass );

    objectPostRenderSetup( renderParams.transparencyMode, desiredPass, depthTest );

    return true;
}

std::optional<RenderDentalObject::JawLook> RenderDentalObject::jawLook_( MR::ViewportId viewportId )
{
    const JawType highlighted = DentalMaterials::getHighlightedJaw();
    if ( highlighted == JawType::Unknown || !dynamic_cast<const DataModel::Gingiva*>( objectDental_ ) )
        return {};

    // the jaw is an ancestor, not always the parent: a stage gingiva lives under the stages of its jaw
    const MR::Object* parent = objectDental_->parent();
    if ( parent != jawOf_.parent )
    {
        jawOf_ = { .parent = parent };
        for ( auto object = parent; object; object = object->parent() )
        {
            if ( const auto jaw = dynamic_cast<const DataModel::Jaw*>( object ); jaw && jawOf_.jaw == JawType::Unknown )
                jawOf_.jaw = jaw->getJawType();
            else if ( const auto pair = dynamic_cast<const DataModel::JawPair*>( object ) )
            {
                jawOf_.pair = pair;
                break;
            }
        }
    }
    if ( jawOf_.jaw == JawType::Unknown || jawOf_.pair != DataModel::getActiveJawPair().get() )
        return {};

    JawLook look;
    const bool active = jawOf_.jaw == highlighted;
    const auto& glow = active ? DentalMaterials::getGlowActiveGingiva() : DentalMaterials::getGlowInactiveGingiva();
    if ( glow.enabled )
        look.glow = glow;
    if ( active )
        return look;

    const auto& greyOut = DentalMaterials::getGreyOutInactiveGingiva();
    look.greyAmount = greyOut.enabled ? greyOut.amount : 0.f;
    // the pale material is a colorized one; a gingiva with an empty colour map is not drawn recolored
    if ( Coloring::isColorizeGingiva() &&
         objMesh_->getVisualizeProperty( MeshVisualizePropertyType::Texture, viewportId ) )
        look.material = DentalMaterials::getMaterialGingivaColorizedInactive();
    return look;
}

const RenderDentalObject::UniformLocations& RenderDentalObject::uniformLocations_( GLuint shader )
{
    for ( const auto& cached : uniformCache_ )
        if ( cached.shader == shader )
            return cached;

    auto& res = uniformCache_.emplace_back();
    res.shader = shader;
    res.model = glGetUniformLocation( shader, "model" );
    res.view = glGetUniformLocation( shader, "view" );
    res.proj = glGetUniformLocation( shader, "proj" );
    res.normal_matrix = glGetUniformLocation( shader, "normal_matrix" );
    res.onlyOddFragments = glGetUniformLocation( shader, "onlyOddFragments" );
    res.useSampleMask = glGetUniformLocation( shader, "useSampleMask" );
    res.mirrored = glGetUniformLocation( shader, "mirrored" );
    res.flatShading = glGetUniformLocation( shader, "flatShading" );
    res.perVertColoring = glGetUniformLocation( shader, "perVertColoring" );
    res.perFaceColoring = glGetUniformLocation( shader, "perFaceColoring" );
    res.useClippingPlane = glGetUniformLocation( shader, "useClippingPlane" );
    res.clippingPlane = glGetUniformLocation( shader, "clippingPlane" );
    res.specExp = glGetUniformLocation( shader, "specExp" );
    res.specularStrength = glGetUniformLocation( shader, "specularStrength" );
    res.ambientStrength = glGetUniformLocation( shader, "ambientStrength" );
    res.material_diffuse = glGetUniformLocation( shader, "material_diffuse" );
    res.globalAlpha = glGetUniformLocation( shader, "globalAlpha" );
    res.gamma = glGetUniformLocation( shader, "gamma" );
    res.ligthPosEye = glGetUniformLocation( shader, "ligthPosEye" );
    res.envMapCoeff = glGetUniformLocation( shader, "envMapCoeff" );
    res.mainColor = glGetUniformLocation( shader, "mainColor" );
    res.showSelFaces = glGetUniformLocation( shader, "showSelFaces" );
    res.selectionColor = glGetUniformLocation( shader, "selectionColor" );
    res.selBackColor = glGetUniformLocation( shader, "selBackColor" );
    res.backColor = glGetUniformLocation( shader, "backColor" );
    res.useTexture = glGetUniformLocation( shader, "useTexture" );
    res.tex = glGetUniformLocation( shader, "tex" );
    res.faceColors = glGetUniformLocation( shader, "faceColors" );
    res.faceNormals = glGetUniformLocation( shader, "faceNormals" );
    res.selection = glGetUniformLocation( shader, "selection" );
    res.texturePerFace = glGetUniformLocation( shader, "texturePerFace" );
    res.envMap = glGetUniformLocation( shader, "envMap" );
    res.glowColor = glGetUniformLocation( shader, "glowColor" );
    res.glowWidth = glGetUniformLocation( shader, "glowWidth" );
    res.greyAmount = glGetUniformLocation( shader, "greyAmount" );
    return res;
}

void RenderDentalObject::bindDentalMesh_(
    const UniformLocations& loc, const MR::TransparencyMode& transparencyMode, const bool deepPeeling )
{
    const GLuint shader = loc.shader;

    GL_EXEC( glBindVertexArray( meshArrayObjId_ ) );
    GL_EXEC( glUseProgram( shader ) );

    auto positions = loadVertPosBuffer_();
    bindVertexAttribArray(
        shader, "position", vertPosBuffer_, positions, 3, positions.dirty(), positions.glSize() != 0 );

    auto normals = loadVertNormalsBuffer_();
    bindVertexAttribArray( shader, "normal", vertNormalsBuffer_, normals, 3, normals.dirty(), normals.glSize() != 0 );

    auto colormaps = loadVertColorsBuffer_();
    bindVertexAttribArray( shader, "K", vertColorsBuffer_, colormaps, 4, colormaps.dirty(), colormaps.glSize() != 0 );

    auto uvs = loadVertUVBuffer_();
    bindVertexAttribArray( shader, "texcoord", vertUVBuffer_, uvs, 2, uvs.dirty(), uvs.glSize() != 0 );

    auto faces = loadFaceIndicesBuffer_();
    facesIndicesBuffer_.loadDataOpt( GL_ELEMENT_ARRAY_BUFFER, faces.dirty(), faces );

    GL_EXEC( glActiveTexture( GL_TEXTURE0 ) );

    if ( bool( dirty_ & DIRTY_TEXTURE ) )
    {
        dirty_ &= ~DIRTY_TEXTURE;
        if ( objMesh_->hasAncillaryTexture() )
        {
            const auto& texture = objMesh_->getAncillaryTexture();

            textureArray_.loadDataOpt(
                true,
                { .resolution = GlTexture2::ToResolution( texture.resolution ),
                  .internalFormat = GL_RGBA,
                  .format = GL_RGBA,
                  .type = GL_UNSIGNED_BYTE,
                  .wrap = texture.wrap,
                  .filter = texture.filter },
                texture.pixels );
        }
        else
        {
            const auto& textures = objMesh_->getTextures();

            auto res = textures.empty() ? Vector2i() : textures.front().resolution;
            auto wrap = textures.empty() ? WrapType::Clamp : textures.front().wrap;
            auto filter = textures.empty() ? FilterType::Linear : textures.front().filter;

            auto& buffer = MR::GLStaticHolder::getStaticGLBuffer();
            auto texSize = res.x * res.y;
            auto pixels = buffer.prepareBuffer<Color>( size_t( texSize * textures.size() ) );
            size_t numTex = 0;
            for ( const auto& tex : textures )
                std::copy( tex.pixels.begin(), tex.pixels.end(), &pixels[texSize * numTex++] );

            GlTexture2DArray::Settings settings;
            settings.resolution = Vector3i{ res.x, res.y, int( textures.size() ) };
            settings.internalFormat = GL_RGBA;
            settings.format = GL_RGBA;
            settings.type = GL_UNSIGNED_BYTE;
            settings.wrap = wrap;
            settings.filter = filter;

            textureArray_.loadData( settings, pixels );
        }
    }
    else
        textureArray_.bind();
    GL_EXEC( glUniform1i( loc.tex, 0 ) );

    // Diffuse
    GL_EXEC( glActiveTexture( GL_TEXTURE1 ) );
    if ( dirty_ & DIRTY_PRIMITIVE_COLORMAP )
    {
        dirty_ &= ~DIRTY_PRIMITIVE_COLORMAP;
        // TODO: avoid copying if no need to resize, and avoid double copying if resize is needed
        auto facesColorMap = objMesh_->getFacesColorMap();
        auto res = calcTextureRes( int( facesColorMap.size() ), maxTexSize_ );
        facesColorMap.resize( res.x * res.y );
        faceColorsTex_.loadData(
            { .resolution = GlTexture2::ToResolution( res ),
              .internalFormat = GL_RGBA8,
              .format = GL_RGBA,
              .type = GL_UNSIGNED_BYTE },
            facesColorMap );
    }
    else
        faceColorsTex_.bind();
    GL_EXEC( glUniform1i( loc.faceColors, 1 ) );

    // Normals
    auto faceNormals = loadFaceNormalsTextureBuffer_();
    GL_EXEC( glActiveTexture( GL_TEXTURE2 ) );
    facesNormalsTex_.loadDataOpt(
        faceNormals.dirty(),
        { .resolution = GlTexture2::ToResolution( faceNormalsTextureSize_ ),
          .internalFormat = GL_RGBA32F,
          .format = GL_RGBA,
          .type = GL_FLOAT },
        faceNormals );
    GL_EXEC( glUniform1i( loc.faceNormals, 2 ) );

    // Selection
    auto faceSelection = loadFaceSelectionTextureBuffer_();
    GL_EXEC( glActiveTexture( GL_TEXTURE3 ) );
    faceSelectionTex_.loadDataOpt(
        faceSelection.dirty(),
        { .resolution = GlTexture2::ToResolution( faceSelectionTextureSize_ ),
          .internalFormat = GL_R32UI,
          .format = GL_RED_INTEGER,
          .type = GL_UNSIGNED_INT },
        faceSelection );
    GL_EXEC( glUniform1i( loc.selection, 3 ) );

    // Texture per faces
    auto texturePerFaces = loadTexturePerFaceTextureBuffer_();
    GL_EXEC( glActiveTexture( GL_TEXTURE4 ) );
    texturePerFace_.loadDataOpt(
        texturePerFaces.dirty(),
        { .resolution = GlTexture2::ToResolution( texturePerFaceSize_ ),
          .internalFormat = GL_R8UI,
          .format = GL_RED_INTEGER,
          .type = GL_UNSIGNED_BYTE },
        texturePerFaces );
    GL_EXEC( glUniform1i( loc.texturePerFace, 4 ) );

    // Environment map
    if ( objectDental_->getDentalMaterial().useEnvironmentMap )
    {
        if ( const auto& envMap = objectDental_->getEnvMap() )
        {
            GL_EXEC( glActiveTexture( GL_TEXTURE5 ) );
            envMap_.loadDataOpt(
                objectDental_->isDirtyEnvMap(),
                { .resolution = GlTexture2::ToResolution( envMap->resolution ),
                  .internalFormat = GL_RGBA,
                  .format = GL_RGBA,
                  .type = GL_UNSIGNED_BYTE,
                  .wrap = envMap->wrap,
                  .filter = envMap->filter },
                envMap->pixels );
            objectDental_->resetDirtyEnvMap();
        }
    }
    GL_EXEC( glUniform1i( loc.envMap, 5 ) );

    if ( deepPeeling )
        bindDepthPeelingTextures( shader, transparencyMode, GL_TEXTURE6 );
}

using DentalObject = DataModel::DentalMeshObject;
MR_REGISTER_RENDER_OBJECT_IMPL( DentalObject, RenderDentalObject )
