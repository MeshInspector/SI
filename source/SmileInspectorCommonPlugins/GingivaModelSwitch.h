#pragma once
#include "exports.h"

#include <memory>
#include <string>

namespace DataModel
{
class JawPair;
} // namespace DataModel

namespace GingivaModelSwitch
{

// A combo per jaw: the fake gingiva, or the real one under one of its deformers once it is built; with undo.
COREPLUGINS_API void draw( const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& idSuffix );

} // namespace GingivaModelSwitch
