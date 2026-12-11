#include "VisibilityUtils.h"

#include "DataModel/Aligner.h"
#include "DataModel/Arch.h"
#include "DataModel/Attachment.h"
#include "DataModel/CTTeeth.h"
#include "DataModel/Fillers.h"
#include "DataModel/JawPair.h"
#include "DataModel/Nightguard.h"
#include "DataModel/OriginalScan.h"
#include "DataModel/Pontics.h"
#include "DataModel/PrintableMatrix.h"
#include "DataModel/PrintableModel.h"
#include "DataModel/SkullBone.h"
#include "DataModel/SkullVoxels.h"
#include "DataModel/Veneer.h"
#include "DataModel/VeneerMinimumThickness.h"
#include "DataModel/VeneerUnits.h"

#include <map>

namespace
{

// The attachments switch of each jaw pair, which is of the application, not of the case
std::map<std::weak_ptr<DataModel::JawPair>, bool, std::owner_less<>>& sAttachmentsVisible()
{
    static std::map<std::weak_ptr<DataModel::JawPair>, bool, std::owner_less<>> switches;
    return switches;
}

} // namespace

namespace Visibility
{

void setJawVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getJaw( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setJawsVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    setJawVisible( on, jawPair, JawType::Upper, viewportMask );
    setJawVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setOriginalScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getOriginalScan( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setOriginalScansVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    setOriginalScanVisible( on, jawPair, JawType::Upper, viewportMask );
    setOriginalScanVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setJawScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getJawScan( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setJawScansVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    setJawScanVisible( on, jawPair, JawType::Upper, viewportMask );
    setJawScanVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setGingivaScanVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getGingivaScan( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setGingivaScansVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    setGingivaScanVisible( on, jawPair, JawType::Upper, viewportMask );
    setGingivaScanVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setGingivaVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getGingiva( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setGingivasVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all()*/ )
{
    setGingivaVisible( on, jawPair, JawType::Upper, viewportMask );
    setGingivaVisible( on, jawPair, JawType::Lower, viewportMask );
}

void showGingivaOfJawType( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto jaw = DataModel::getJaw( jawPair, jawType );
    const auto activeGingiva = DataModel::getGingiva( jawPair, jawType );
    // a model with no gingiva yet gets the visibility once its gingiva is made, so the old one keeps it until then
    if ( !jaw || !activeGingiva )
        return;
    std::vector<std::shared_ptr<DataModel::Gingiva>> gingivas;
    MR::ViewportMask shownMask;
    for ( const auto& child : jaw->children() )
        if ( auto gingiva = std::dynamic_pointer_cast<DataModel::Gingiva>( child ) )
        {
            shownMask |= gingiva->visibilityMask();
            gingivas.push_back( std::move( gingiva ) );
        }
    for ( const auto& gingiva : gingivas )
        gingiva->setVisibilityMask( gingiva == activeGingiva ? shownMask : MR::ViewportMask{} );
}

void setCrownsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getCrownsTree( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setCrownsTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all()*/ )
{
    setCrownsTreeVisible( on, jawPair, JawType::Upper, viewportMask );
    setCrownsTreeVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setTeethTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getTeethTree( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setTeethTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all()*/ )
{
    setTeethTreeVisible( on, jawPair, JawType::Upper, viewportMask );
    setTeethTreeVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setPonticsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getPonticsTree( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setPonticsTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all()*/ )
{
    setPonticsTreeVisible( on, jawPair, JawType::Upper, viewportMask );
    setPonticsTreeVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setCTTeethTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getCTTeethTree( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setCTTeethTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all()*/ )
{
    setCTTeethTreeVisible( on, jawPair, JawType::Upper, viewportMask );
    setCTTeethTreeVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setVeneerUnitsTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getVeneerUnitsTree( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

bool isVeneerUnitsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( const auto object = DataModel::getVeneerUnitsTree( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

void setVeneerUnitsTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    setVeneerUnitsTreeVisible( on, jawPair, JawType::Upper, viewportMask );
    setVeneerUnitsTreeVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setFillersTreeVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    for ( const auto& [_, object] : DataModel::getFillersMap( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setAttachmentsVisible( const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;
    auto& switches = sAttachmentsVisible();
    std::erase_if( switches, []( const auto& item ) { return item.first.expired(); } ); // the pairs closed since
    switches[jawPair] = on;
}

bool areAttachmentsVisible( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto& switches = sAttachmentsVisible();
    const auto it = switches.find( jawPair );
    return it == switches.end() || it->second;
}

void setFillersTreesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    for ( const auto jawType : DataModel::getJawTypes( jawPair ) )
    {
        setFillersTreeVisible( on, jawPair, jawType, viewportMask );
    }
}

void setPrintableModelVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    for ( const auto& [_, object] : DataModel::getPrintableModelsMap( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setPrintableModelsVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    setPrintableModelVisible( on, jawPair, JawType::Upper, viewportMask );
    setPrintableModelVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setPrintableMatrixVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    for ( const auto& [_, object] : DataModel::getPrintableMatricesMap( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setPrintableMatricesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all()*/ )
{
    setPrintableMatrixVisible( on, jawPair, JawType::Upper, viewportMask );
    setPrintableMatrixVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setAlignerVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    for ( const auto& [_, object] : DataModel::getAlignersMap( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setAlignersVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    setAlignerVisible( on, jawPair, JawType::Upper, viewportMask );
    setAlignerVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setCrownVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getCrown( jawPair, tid ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setToothVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getTooth( jawPair, tid ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setArchVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getArch( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setArchesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    setArchVisible( on, jawPair, JawType::Upper, viewportMask );
    setArchVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setVeneerVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getVeneer( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setNightguardVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getNightguard( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setSkullBoneVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getSkullBone( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

void setSkullBonesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    setSkullBoneVisible( on, jawPair, JawType::Upper, viewportMask );
    setSkullBoneVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setCBCTVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getCBCT( jawPair ) )
    {
        object->setVisible( on, viewportMask );
        DataModel::updateJawsPos( on );
    }
}

bool isNightguardVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getNightguard( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isVeneerVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getVeneer( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

void setVeneersVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    setVeneerVisible( on, jawPair, JawType::Upper, viewportMask );
    setVeneerVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setNightguardsVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, MR::ViewportMask viewportMask )
{
    setNightguardVisible( on, jawPair, JawType::Upper, viewportMask );
    setNightguardVisible( on, jawPair, JawType::Lower, viewportMask );
}

void setVeneerMinimumThicknessVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getVeneerMinimumThickness( jawPair, jawType ) )
    {
        object->setVisible( on, viewportMask );
    }
}

bool isVeneerMinimumThicknessVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    if ( const auto object = DataModel::getVeneerMinimumThickness( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

void setVeneerMinimumThicknessesVisible(
    const bool on, const std::shared_ptr<DataModel::JawPair>& jawPair,
    MR::ViewportMask viewportMask /* = MR::ViewportMask::all()*/ )
{
    setVeneerMinimumThicknessVisible( on, jawPair, JawType::Upper, viewportMask );
    setVeneerMinimumThicknessVisible( on, jawPair, JawType::Lower, viewportMask );
}

bool isJawVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getJaw( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isOriginalScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getOriginalScan( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isJawScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getJawScan( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isGingivaScanVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getGingivaScan( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isGingivaVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getGingiva( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isCrownsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getCrownsTree( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isTeethTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getTeethTree( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isPonticsTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getPonticsTree( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isCTTeethTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getCTTeethTree( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isCrownVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getCrown( jawPair, tid ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isToothVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getTooth( jawPair, tid ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isFillersTreeVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any() */ )
{
    for ( const auto& [_, object] : DataModel::getFillersMap( jawPair, jawType ) )
    {
        if ( object->isVisible( viewportMask ) )
        {
            return true;
        }
    }
    return false;
}

bool isAnyAttachmentVisible( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIdx )
{
    if ( !areAttachmentsVisible( jawPair ) )
        return false;
    for ( const auto& tooth : DataModel::getTeethPresented( jawPair, stageIdx ) )
    {
        if ( !DataModel::getAttachments( tooth ).empty() )
            return true;
    }
    return false;
}

bool isPrintableModelVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    for ( const auto& [_, object] : DataModel::getPrintableModelsMap( jawPair, jawType ) )
    {
        if ( object->isVisible( viewportMask ) )
        {
            return true;
        }
    }
    return false;
}

bool isPrintableMatrixVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    for ( const auto& [_, object] : DataModel::getPrintableMatricesMap( jawPair, jawType ) )
    {
        if ( object->isVisible( viewportMask ) )
        {
            return true;
        }
    }
    return false;
}

bool isAlignerVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    for ( const auto& [_, object] : DataModel::getAlignersMap( jawPair, jawType ) )
    {
        if ( object->isVisible( viewportMask ) )
        {
            return true;
        }
    }
    return false;
}

bool isArchVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getArch( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isSkullBoneVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    MR::ViewportMask viewportMask /*= MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getSkullBone( jawPair, jawType ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool isCBCTVisible(
    const std::shared_ptr<DataModel::JawPair>& jawPair, MR::ViewportMask viewportMask /* = MR::ViewportMask::any()*/ )
{
    if ( const auto object = DataModel::getCBCT( jawPair ) )
    {
        return object->isVisible( viewportMask );
    }
    return false;
}

bool toggleJawVisibility(
    const std::shared_ptr<DataModel::JawPair>& jawPair, MR::ViewportMask viewportMask /*= MR::ViewportMask::any() */ )
{
    if ( !( DataModel::getJaw( jawPair, JawType::Upper ) ) || !( DataModel::getJaw( jawPair, JawType::Lower ) ) )
    {
        // Skipping toggle because one or both jaws are missing
        return false;
    }

    auto upperVisibility = isJawVisible( jawPair, JawType::Upper, viewportMask );
    auto lowerVisibility = isJawVisible( jawPair, JawType::Lower, viewportMask );

    // Check one of jaw is visible
    if ( upperVisibility xor lowerVisibility )
    {
        // toggle
        setJawVisible( lowerVisibility, jawPair, JawType::Upper, viewportMask );
        setJawVisible( upperVisibility, jawPair, JawType::Lower, viewportMask );
        Logs::trace( "Toggle Jaw Visibility" );
        return true;
    }
    return false;
}

void hideAll(
    const std::shared_ptr<DataModel::JawPair>& pair, MR::ViewportMask viewportMask /*= MR::ViewportMask::all() */ )
{
    if ( !pair )
        return;

    setOriginalScansVisible( false, pair, viewportMask );
    setJawScansVisible( false, pair, viewportMask );
    setGingivaScansVisible( false, pair, viewportMask );
    setGingivasVisible( false, pair, viewportMask );
    setCrownsTreesVisible( false, pair, viewportMask );
    setTeethTreesVisible( false, pair, viewportMask );
    setCTTeethTreesVisible( false, pair, viewportMask );
    setVeneerUnitsTreesVisible( false, pair, viewportMask );
    setArchesVisible( false, pair, viewportMask );
    setVeneersVisible( false, pair, viewportMask );
    setVeneerMinimumThicknessesVisible( false, pair, viewportMask );
    setCBCTVisible( false, pair, viewportMask );
    setSkullBonesVisible( false, pair, viewportMask );
    setPonticsTreesVisible( false, pair, viewportMask );
}

void setTeethVisibleByPresence( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndex )
{
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( jawPair, JawType::Unknown, DataModel::ExactToothType::Any ) )
    {
        tooth->setVisible( DataModel::isToothPresented( jawPair, tooth->getToothID(), stageIndex ) );
    }
}

MR::ViewportMask managedViewports()
{
    const bool currentViewport =
        MLHelpers::getConfig<bool, "technical.Plugins.VisibilityWidget.manageVisibilityOnlyInCurrentViewport">();
    return currentViewport ? MR::getViewerInstance().viewport().id : MR::ViewportMask::all();
}

void showToothWithParents(
    const std::shared_ptr<DataModel::JawPair>& jawPair, DataModel::Tooth& tooth, const int stageIndex,
    MR::ViewportMask viewportMask )
{
    if ( const auto parent = tooth.parent() )
        parent->setGlobalVisibility( true, viewportMask );
    tooth.setVisible( DataModel::isToothPresented( jawPair, tooth.getToothID(), stageIndex ), viewportMask );
}

void setupOnCaseOpened( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndex )
{
    hideAll( jawPair );
    if ( DataModel::hasTeeth( jawPair, JawType::Upper ) || DataModel::hasTeeth( jawPair, JawType::Lower ) )
    {
        setTeethTreesVisible( true, jawPair );
        setPonticsTreesVisible( true, jawPair );
        setGingivasVisible( true, jawPair );
        setAttachmentsVisible( true, jawPair );
        setTeethVisibleByPresence( jawPair, stageIndex );
    }
    else if ( DataModel::hasCrowns( jawPair ) )
    {
        setCrownsTreesVisible( true, jawPair );
        setGingivaScansVisible( true, jawPair );
    }
    else
    {
        setJawScansVisible( true, jawPair );
    }
}

} // namespace Visibility
