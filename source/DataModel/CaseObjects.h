#pragma once
#include "exports.h"

#include "DentalBitset.h"
#include "DentalContainer.h"
#include "JawQuadrant.h"
#include "JawType.h"
#include "StageAndJaw.h"
#include "Tooth.h"
#include "ToothId.h"

#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

// The objects of the case: how each kind is added, removed and found, a block per kind in
// alphabetical order. What is computed from the objects is logic and lives elsewhere.
namespace DataModel
{

class Aligner;
struct AlignerGeometry;
class Arch;
class Attachment;
struct AttachmentGeometry;
struct CBCTSource;
class Crown;
class Crowns;
class CTTeeth;
class CTTooth;
struct DeformerParams;
class FakeGingiva;
class Filler;
class FillerData;
struct FillerGeometry;
class Fillers;
class Gingiva;
enum class GingivaDeformerType;
class GingivaScan;
class Jaw;
class JawPair;
class JawScan;
class Library;
class Nightguard;
class OriginalScan;
class Pontic;
class Pontics;
class PrintableMatrix;
class PrintableModel;
struct PrintableModelExtension;
struct PrintableModelGeometry;
class RealGingiva;
struct RealGingivaGeometry;
struct RealGingivaTrimline;
class SkullBone;
class SkullVoxels;
class Stage;
class StageGingiva;
class Stages;
class Teeth;
class Tooth;
class Veneer;
class VeneerMinimumThickness;
class VeneerUnits;

// Aligner
// Makes the aligner of stageAndJaw from what the export computed; it is not in the case until added.
DATAMODEL_API std::shared_ptr<Aligner> makeAligner( AlignerGeometry geometry, const StageAndJaw& stageAndJaw );
DATAMODEL_API void addAligner(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw, const std::shared_ptr<Aligner>& aligner );
DATAMODEL_API void removeAligner( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );
DATAMODEL_API std::shared_ptr<Aligner> getAligner(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );

// Arch
DATAMODEL_API bool addArch(
    const std::shared_ptr<JawPair>& jawPair, const std::shared_ptr<Arch>& arch, const JawType jawType );
DATAMODEL_API void removeArch( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<Arch> getArch( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Attachment
DATAMODEL_API std::shared_ptr<Attachment> makeAttachment( AttachmentGeometry geometry );
DATAMODEL_API bool addAttachment( const std::shared_ptr<Tooth>& tooth, std::shared_ptr<Attachment> );
DATAMODEL_API void removeAttachment( std::shared_ptr<Attachment> attachment );
DATAMODEL_API std::vector<std::shared_ptr<Attachment>> getAttachments( const std::shared_ptr<Tooth>& tooth );

// Crown
DATAMODEL_API bool addCrown( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<Crown> crown );
DATAMODEL_API void removeCrown( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API std::shared_ptr<Crown> getCrown( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
// collect crowns from jawPair, by jawType. By default gives all crowns.
DATAMODEL_API DentalContainer<std::shared_ptr<Crown>> getCrowns(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODEL_API DentalBitset
getCrownsIds( const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODEL_API bool hasCrowns( const std::shared_ptr<JawPair>& jawPair );
DATAMODEL_API bool hasCrowns( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Crowns
DATAMODEL_API void removeCrownsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<Crowns> getCrownsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// CTTeeth
DATAMODEL_API void removeCTTeethTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<CTTeeth> getCTTeethTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// CTTooth
DATAMODEL_API bool addCTTooth( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<CTTooth> tooth );
DATAMODEL_API void removeCTTooth( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API std::shared_ptr<CTTooth> getCTTooth( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API DentalContainer<std::shared_ptr<CTTooth>> getCTTeeth(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODEL_API bool hasCTTeeth( const std::shared_ptr<JawPair>& jawPair );
DATAMODEL_API bool hasCTTeeth( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// FakeGingiva
DATAMODEL_API bool addFakeGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<FakeGingiva> gingiva );
DATAMODEL_API void removeFakeGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<FakeGingiva> getFakeGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Filler
/// Returns the name that a Filler geometry object carries, in either the manual or automatic format.
DATAMODEL_API std::string fillerObjectName( ToothID first, ToothID second, bool manual );
// Makes the filler from what the export computed, named after its teeth; it is not in the case until added.
DATAMODEL_API std::shared_ptr<Filler> makeFiller( FillerGeometry geometry );

// FillerData
DATAMODEL_API bool addFillerData( const std::shared_ptr<Jaw>& jaw, std::shared_ptr<FillerData> fillerData );
DATAMODEL_API std::vector<std::shared_ptr<FillerData>> getFillerDataObjects( const std::shared_ptr<Jaw>& jaw );

// Fillers
// Makes the fillers of stageAndJaw, a filler of each geometry; it is not in the case until added.
DATAMODEL_API std::shared_ptr<Fillers> makeFillers(
    std::vector<FillerGeometry> geometries, const StageAndJaw& stageAndJaw );
DATAMODEL_API void addFillers(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw, const std::shared_ptr<Fillers>& fillers );
DATAMODEL_API void removeFillers( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );
DATAMODEL_API std::shared_ptr<Fillers> getFillers(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );

// Gingiva
DATAMODEL_API bool addGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<Gingiva> gingiva );
DATAMODEL_API bool removeGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType,
    std::optional<std::string_view> name = std::nullopt );
DATAMODEL_API std::shared_ptr<Gingiva> getGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType,
    std::optional<std::string_view> name = std::nullopt );

// GingivaScan
// Makes the gingiva scan of mesh, its topology protected; it is not in the case until added.
DATAMODEL_API std::shared_ptr<GingivaScan> makeGingivaScan( MR::Mesh mesh );
DATAMODEL_API bool addGingivaScan(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<GingivaScan> gingivaScan );
DATAMODEL_API void removeGingivaScan( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<GingivaScan> getGingivaScan(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Jaw
DATAMODEL_API bool addJawChild( const std::shared_ptr<Jaw>& jaw, std::shared_ptr<MR::Object> object );
DATAMODEL_API std::shared_ptr<Jaw> getJaw( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<Jaw> getJawFromChild( const std::shared_ptr<MR::Object>& objInCase );

// JawPair
DATAMODEL_API const std::shared_ptr<JawPair>& getJawPair( const int index );
DATAMODEL_API std::shared_ptr<JawPair> getJawPairFromChild( const std::shared_ptr<MR::Object>& objInCase );
DATAMODEL_API const std::shared_ptr<JawPair>& getJawPairByRevisionName( const std::string& revisionName );
DATAMODEL_API const std::shared_ptr<JawPair>& getJawPairByUid( const std::string& uid );
DATAMODEL_API int getJawPairCount();
DATAMODEL_API int getJawPairIndex( const std::shared_ptr<JawPair>& jawPair );
// Case keeps its main setup by uid, so the answer is read from it: an index of it falls back to the
// first setup where that uid names none, which would call that one main
DATAMODEL_API bool isMainJawPair( const std::shared_ptr<JawPair>& jawPair );
DATAMODEL_API bool hasJawPairs();

// JawScan
DATAMODEL_API std::shared_ptr<JawScan> getJawScan( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::vector<std::shared_ptr<JawScan>> getJawScans( const std::vector<std::shared_ptr<Jaw>>& jaws );

// Library
// Warning! For most of cases use `getLibrary` for take library from librarian.
// Typically getLibraryFromScene need for LibraryEditor only, and for protect some of plugins due to
// DataModel::Library cast to DataModel::JawPair.
DATAMODEL_API std::shared_ptr<Library> getLibraryFromScene();

// Nightguard
DATAMODEL_API bool addNightguard(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<Nightguard> );
DATAMODEL_API void removeNightguard( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<Nightguard> getNightguard(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// OriginalScan
DATAMODEL_API std::shared_ptr<OriginalScan> getOriginalScan(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Pontic
DATAMODEL_API bool addPontic( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<Pontic> pontic );
DATAMODEL_API void removePontic( const std::shared_ptr<JawPair>& jawPair, const ToothID& toothId );
// collect teeth from jawPair, by jawType. By default gives all pontics
DATAMODEL_API DentalContainer<std::shared_ptr<Pontic>> getPontics(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODEL_API DentalBitset getPonticsIds( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API bool hasPontics( const std::shared_ptr<JawPair>& jawPair );
DATAMODEL_API bool hasPontics( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Pontics
DATAMODEL_API void removePonticsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<Pontics> getPonticsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// PrintableMatrix
DATAMODEL_API void addPrintableMatrix(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<PrintableMatrix>& printableMatrix );
DATAMODEL_API void removePrintableMatrix( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );
DATAMODEL_API std::shared_ptr<PrintableMatrix> getPrintableMatrix(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );
// full copy of the model as a matrix: mesh, regions, basis and trimline, so it can go through the export steps
DATAMODEL_API std::shared_ptr<PrintableMatrix> getPrintableMatrixFromPrintableModel(
    const std::shared_ptr<PrintableModel>& printableModel );

// PrintableModel
// Makes the printable model of stageAndJaw from what the export computed; it is not in the case until
// added.
DATAMODEL_API std::shared_ptr<PrintableModel> makePrintableModel(
    PrintableModelGeometry geometry, const StageAndJaw& stageAndJaw );
// Makes a copy of from, a model or a matrix as from is, with what an export step changed and protected by its
// regions; the rest stays as in from.
DATAMODEL_API std::shared_ptr<PrintableModel> makeExtendedPrintableModel(
    const PrintableModel& from, PrintableModelExtension extension );
DATAMODEL_API void addPrintableModel(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<PrintableModel>& printableModel );
DATAMODEL_API void removePrintableModel( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );
DATAMODEL_API std::shared_ptr<PrintableModel> getPrintableModel(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );

// Skull
#ifndef VIEWER_ONLY
// Gives the skull to jawPair and puts it beside the pairs, before the case metadata if there is one; pairs may share
// one skull. The skull the pair had before leaves the scene once no pair holds it.
DATAMODEL_API bool addSkull( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<SkullVoxels> skull );
// Takes the skull from jawPair; it leaves the scene once no pair holds it.
DATAMODEL_API void removeSkull( const std::shared_ptr<JawPair>& jawPair );
// A case has one CBCT: every jaw pair records source and holds skull.
DATAMODEL_API void setCaseCBCT( const CBCTSource& source, const std::shared_ptr<SkullVoxels>& skull );
#endif
// Every jaw pair of the case, and the skull it holds, records source as the CBCT of the case.
DATAMODEL_API void setCaseCBCTSource( const CBCTSource& source );
DATAMODEL_API std::shared_ptr<SkullVoxels> getCBCT( const std::shared_ptr<JawPair>& jawPair );
// The CBCT the case records: that of the active jaw pair, or of the first jaw pair that records one.
DATAMODEL_API CBCTSource getCaseCBCTSource();

// RealGingiva
// The real gingiva with its zero stage as a hidden child, not yet added to the case.
DATAMODEL_API std::shared_ptr<RealGingiva> makeRealGingiva(
    RealGingivaGeometry geometry, const GingivaDeformerType deformerType, const DeformerParams& deformerParams );
// Replaces the jaw's real gingiva; fires RealGingivaChanged.
DATAMODEL_API bool addRealGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<RealGingiva> gingiva );
// Takes the jaw's real gingiva out of the case whole, its zero stage still under it; fires RealGingivaChanged.
DATAMODEL_API void removeRealGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
// Switches the deformer that carries the jaw's real gingiva onto the stages; fires RealGingivaChanged if it changed.
DATAMODEL_API void setRealGingivaDeformerType(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const GingivaDeformerType deformerType );
// Retunes the deformer of the jaw's real gingiva; fires RealGingivaChanged if the tuning changed.
DATAMODEL_API void setRealGingivaDeformerParams(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const DeformerParams& deformerParams );
DATAMODEL_API std::shared_ptr<RealGingiva> getRealGingiva(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
// The jaw has a real gingiva whose zero stage holds a mesh.
[[nodiscard]] DATAMODEL_API bool hasZeroStageGingiva( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
// Puts the geometry into the jaw's zero stage, keeping its real gingiva and deformer; fires RealGingivaChanged.
DATAMODEL_API bool setZeroStageGeometry(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, RealGingivaGeometry geometry );
// Puts the cutting line on the jaw's gingiva scan, nullopt clears it; fires RealGingivaTrimlineChanged.
DATAMODEL_API bool setRealGingivaTrimline(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::optional<RealGingivaTrimline> trimline );
[[nodiscard]] DATAMODEL_API std::optional<RealGingivaTrimline> getRealGingivaTrimline(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// SkullBone
DATAMODEL_API bool addSkullBone(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<SkullBone> bone );
DATAMODEL_API void removeSkullBone( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<SkullBone> getSkullBone( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Stage
DATAMODEL_API std::shared_ptr<Stage> makeStage(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );
DATAMODEL_API std::shared_ptr<Stage> getStage( const std::shared_ptr<Stages>& stages, const int stageIndex );
DATAMODEL_API std::shared_ptr<Stage> getStage(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );

// StageGingiva
// Makes the gingiva of stageIndex from the mesh the gingiva generated for it, placed by xf; it is not in the case
// until added.
DATAMODEL_API std::shared_ptr<StageGingiva> makeStageGingiva(
    MR::Mesh mesh, const MR::AffineXf3f& xf, const int stageIndex );
DATAMODEL_API void addStageGingiva(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<StageGingiva>& stageGingiva );
DATAMODEL_API void removeStageGingiva( const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );
DATAMODEL_API std::shared_ptr<StageGingiva> getStageGingiva(
    const std::shared_ptr<JawPair>& jawPair, const StageAndJaw& stageAndJaw );

// Stages
DATAMODEL_API std::shared_ptr<Stages> makeStages( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API void removeStages( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<Stages> getStages( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::vector<std::shared_ptr<Stages>> getStages( const std::shared_ptr<JawPair>& jawPair );

// Teeth
DATAMODEL_API void removeTeethTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<Teeth> getTeethTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Tooth
DATAMODEL_API bool addTooth( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<Tooth> tooth );
DATAMODEL_API void removeTooth( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API std::shared_ptr<Tooth> getTooth( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
// collect teeth from jawPair, by jawType. By default gives all teeth
DATAMODEL_API DentalContainer<std::shared_ptr<Tooth>> getTeeth(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown,
    const ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API DentalBitset getTeethIds(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown,
    const ExactToothType toothType = ExactToothType::Tooth );
// collect teeth from jawPair, by given quadrant
DATAMODEL_API DentalContainer<std::shared_ptr<Tooth>> getQuadrantTeeth(
    const std::shared_ptr<JawPair>& jawPair, const JawQuadrant quadrant,
    ExactToothType toothType = ExactToothType::Tooth );
DATAMODEL_API bool hasTeeth( const std::shared_ptr<JawPair>& jawPair );
DATAMODEL_API bool hasTeeth( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// Veneer
DATAMODEL_API bool addVeneer( const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<Veneer> );
DATAMODEL_API void removeVeneer( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<Veneer> getVeneer( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// VeneerMinimumThickness
DATAMODEL_API bool addVeneerMinimumThickness(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, std::shared_ptr<VeneerMinimumThickness> );
DATAMODEL_API void removeVeneerMinimumThickness( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<VeneerMinimumThickness> getVeneerMinimumThickness(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// VeneerUnit
DATAMODEL_API bool addVeneerUnit( const std::shared_ptr<JawPair>& jawPair, std::shared_ptr<Tooth> tooth );
DATAMODEL_API void removeVeneerUnit( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
DATAMODEL_API std::shared_ptr<Tooth> getVeneerUnit( const std::shared_ptr<JawPair>& jawPair, const ToothID tid );
// collect teeth from jawPair, by jawType. By default gives all teeth.
DATAMODEL_API DentalContainer<std::shared_ptr<Tooth>> getVeneerUnits(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType = JawType::Unknown );
DATAMODEL_API bool hasVeneerUnits( const std::shared_ptr<JawPair>& jawPair );
DATAMODEL_API bool hasVeneerUnits( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

// VeneerUnits
DATAMODEL_API void removeVeneerUnitsTree( const std::shared_ptr<JawPair>& jawPair, const JawType jawType );
DATAMODEL_API std::shared_ptr<VeneerUnits> getVeneerUnitsTree(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType );

} // namespace DataModel
