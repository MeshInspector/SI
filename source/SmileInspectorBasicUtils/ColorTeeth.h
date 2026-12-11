#pragma once
#include "exports.h"

#include "DataModel/ToothChart.h"

#include "MRMesh/MRColor.h"

namespace DataModel
{
class JawPair;
class Tooth;
} // namespace DataModel

namespace Coloring
{

// the colour of a tooth chart button for status
BASICUTILS_API MR::Color colorStatus( ToothChartStatus status );
// the colour of a tooth in the scene for status
BASICUTILS_API MR::Color colorStatusTooth( ToothChartStatus status );
// what a pontic is drawn in, in the scene and on the tooth chart alike: it is no tooth, and the colour
// is what says so
BASICUTILS_API MR::Color colorPontic();
// the colour a tooth has by default: the pontic colour or the colour of its status
BASICUTILS_API MR::Color getColorToothDefault( const std::shared_ptr<DataModel::Tooth>& tooth );

BASICUTILS_API void setColorToothDefault( const std::shared_ptr<DataModel::Tooth>& tooth );
BASICUTILS_API void setTeethColorDefault( const std::shared_ptr<DataModel::JawPair>& jawPair );

} // namespace Coloring
