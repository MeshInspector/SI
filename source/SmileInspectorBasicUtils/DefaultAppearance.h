#pragma once

#include "exports.h"

#include "DataModel/Attachment.h"

#include "MRMesh/MRColor.h"

namespace Coloring
{

// the colour of an attachment of type: additive, subtractive or other
BASICUTILS_API MR::Color attachmentColor( DataModel::Attachment::VolumeModificationType type );

// Gives object the look the config sets for its type: colour, material, point size, transparency.
// An object of a type without one, a container say, is left as it is.
BASICUTILS_API void applyDefaultAppearance( const std::shared_ptr<MR::Object>& object );
// The same for object and everything below it.
BASICUTILS_API void applyDefaultAppearanceTree( const std::shared_ptr<MR::Object>& object );

// Gives a dental mesh only the material and the point size of its kind, not the colour: for objects outside
// the case, such as the teeth library, whose colour is not ours to set.
BASICUTILS_API void applyDefaultMaterial( const std::shared_ptr<MR::Object>& object );
BASICUTILS_API void applyDefaultMaterialTree( const std::shared_ptr<MR::Object>& object );

} // namespace Coloring
