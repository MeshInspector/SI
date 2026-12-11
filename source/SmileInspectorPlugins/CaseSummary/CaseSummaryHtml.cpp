#include "CaseSummaryHtml.h"

#pragma warning( push )
#pragma warning( disable : 4244 )
#include "inja/inja.hpp"
#pragma warning( pop )

#include <json/json.h>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <MRMesh/MRBase64.h>
#include <Utils/execute.h>
#include <MRMesh/MRSystem.h>
#include <DataModelUtils/CaseSummaryJson.h>
#include <Utils/FileIO.h>
#include <SmileInspectorCommonPlugins/SIUIElements.h>
#include <SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h>
#include <SmileInspectorCommonPlugins/UIUtils.h>

// ---------------------------------------------------------------------------
// Anonymous namespace: shared constants, types, and geometry helpers
// ---------------------------------------------------------------------------
namespace
{

// ---- Arch layout geometry constants (pages 3 & 4) ----
constexpr float kArchOffsetX = 30.0f;
constexpr float kArchOffsetYLower = -100.0f;

// ---- Linear layout geometry constants (page 5) ----
constexpr float kLinearStartX = 55.0f;
constexpr float kLinearStepX = 44.0f;
constexpr float kLinearCenterY = 100.0f;
constexpr float kAlignerAmplitude = 28.0f;
constexpr float kAlignerScallopDepth = 10.0f;

// ---- Natural SVG dimensions {width, height} for each FDI tooth number ----
// All teeth are rendered at their intrinsic pixel size so that every tooth
// uses the same scale factor and tooth-number labels look identical across all teeth.
const std::unordered_map<int, std::pair<int, int>> kNaturalToothDims = {
    { 11, { 35, 44 } }, { 12, { 29, 41 } }, { 13, { 30, 43 } }, { 14, { 25, 39 } }, { 15, { 27, 37 } },
    { 16, { 37, 33 } }, { 17, { 36, 32 } }, { 18, { 34, 26 } }, { 21, { 36, 45 } }, { 22, { 29, 41 } },
    { 23, { 30, 43 } }, { 24, { 25, 39 } }, { 25, { 28, 39 } }, { 26, { 38, 34 } }, { 27, { 37, 33 } },
    { 28, { 36, 27 } }, { 31, { 27, 41 } }, { 32, { 26, 41 } }, { 33, { 31, 42 } }, { 34, { 27, 42 } },
    { 35, { 28, 40 } }, { 36, { 39, 35 } }, { 37, { 37, 34 } }, { 38, { 37, 28 } }, { 41, { 27, 41 } },
    { 42, { 26, 41 } }, { 43, { 31, 42 } }, { 44, { 27, 42 } }, { 45, { 28, 40 } }, { 46, { 39, 35 } },
    { 47, { 37, 34 } }, { 48, { 37, 28 } } };

// ---- Attachment data structures ----
struct AttachItem
{
    bool isAdditive;
    int from;
    int to;
};

struct AttachInfo
{
    int additiveCount = 0;
    int subtractiveCount = 0;
    std::vector<AttachItem> items;
};

using AttachmentMap = std::map<int, AttachInfo>;

} // anonymous namespace

// ---------------------------------------------------------------------------
// Binary / MIME helpers
// ---------------------------------------------------------------------------

static std::vector<unsigned char> readBinary( const std::filesystem::path& path )
{
    std::ifstream file( path, std::ios::binary );
    if ( !file.is_open() )
    {
        Logs::error( "readBinary: failed to open file: {}", path.string() );
        return {};
    }
    std::vector<unsigned char> bytes( std::istreambuf_iterator<char>( file ), {} );
    if ( bytes.empty() )
        Logs::warn( "readBinary: file is empty: {}", path.string() );
    return bytes;
}

static std::string mimeForExt( const std::filesystem::path& path )
{
    auto ext = path.extension().string();
    std::transform( ext.begin(), ext.end(), ext.begin(), ::tolower );
    if ( ext == ".svg" )
        return "image/svg+xml";
    if ( ext == ".png" )
        return "image/png";
    if ( ext == ".jpg" || ext == ".jpeg" )
        return "image/jpeg";
    if ( ext == ".bmp" )
        return "image/bmp";
    if ( ext == ".gif" )
        return "image/gif";
    if ( ext == ".webp" )
        return "image/webp";
    return "application/octet-stream";
}

// Encode a file as a base64 data URI ready to use in src="..."
static std::string photoDataUri( const std::filesystem::path& path )
{
    auto bytes = readBinary( path );
    if ( bytes.empty() )
    {
        Logs::warn( "photoDataUri: could not read file: {}", path.string() );
        return {};
    }
    return "data:" + mimeForExt( path ) + ";base64," + MR::encode64( bytes.data(), bytes.size() );
}

// ---------------------------------------------------------------------------
// SVG / geometry helpers
// ---------------------------------------------------------------------------

// Return natural (width, height) pixel dimensions for a tooth SVG.
static std::pair<float, float> naturalToothDims( int fdi )
{
    auto it = kNaturalToothDims.find( fdi );
    return it != kNaturalToothDims.end() ? std::make_pair( (float)it->second.first, (float)it->second.second )
                                         : std::make_pair( 30.0f, 30.0f );
}

// Format an IPR value to one decimal place; drop leading zero for sub-1 values.
static std::string formatIprValue( float value )
{
    value = std::round( value * 10.f ) / 10.f;
    std::string result = fmt::format( "{:.1f}", value );
    if ( !result.empty() && result[0] == '0' )
        result.erase( result.begin() );
    return result;
}

// Return a flat-top hexagon polygon string centred at (cx, cy) with circumradius size.
static std::string makeHexagonPolygon( float cx, float cy, float size )
{
    return fmt::format(
        "{:.1f},{:.1f} {:.1f},{:.1f} {:.1f},{:.1f} {:.1f},{:.1f} {:.1f},{:.1f} {:.1f},{:.1f}", cx + size * 0.5f,
        cy - size * 0.866f, cx + size, cy, cx + size * 0.5f, cy + size * 0.866f, cx - size * 0.5f, cy + size * 0.866f,
        cx - size, cy, cx - size * 0.5f, cy - size * 0.866f );
}

// ---------------------------------------------------------------------------
// Closed SVG path for the aligner body outline on page 5.
//   buccalAbove = true  -> buccal gingival margin is ABOVE the tooth row (upper arch)
//   buccalAbove = false -> buccal gingival margin is BELOW the tooth row (lower arch)
//   curveAmplitude > 0  -> parabolic arch curvature: molars shift away from centre
// ---------------------------------------------------------------------------
static std::string makeAlignerBodyPath(
    const std::vector<float>& xs, float centerY, bool buccalAbove, float amplitude, float scallopDepth,
    float curveAmplitude = 0.0f )
{
    if ( xs.empty() )
        return {};

    const float baseBuccalPeak = buccalAbove ? ( centerY - amplitude ) : ( centerY + amplitude );
    const float baseBuccalValley = buccalAbove ? ( baseBuccalPeak + scallopDepth ) : ( baseBuccalPeak - scallopDepth );
    const float baseLingualPeak = buccalAbove ? ( centerY + amplitude ) : ( centerY - amplitude );
    const float baseLingualValley =
        buccalAbove ? ( baseLingualPeak - scallopDepth ) : ( baseLingualPeak + scallopDepth );

    const float centerXCoord = ( xs.front() + xs.back() ) / 2.0f;
    const float halfSpan = xs.size() > 1 ? ( xs.back() - xs.front() ) / 2.0f : 1.0f;

    // Parabolic Y-offset: shifts molars away from arch centre
    auto yOffset = [&]( float x ) -> float
    {
        float t = ( x - centerXCoord ) / halfSpan; // -1 ... +1
        float raw = curveAmplitude * t * t; // 0 at centre, curveAmplitude at edges
        return buccalAbove ? raw : -raw;
    };

    auto buccalPeak = [&]( float x )
    {
        return baseBuccalPeak + yOffset( x );
    };
    auto buccalValley = [&]( float x )
    {
        return baseBuccalValley + yOffset( x );
    };
    auto lingualPeak = [&]( float x )
    {
        return baseLingualPeak + yOffset( x );
    };
    auto lingualValley = [&]( float x )
    {
        return baseLingualValley + yOffset( x );
    };

    const float startX = xs.front() - 22.0f;
    const float endX = xs.back() + 22.0f;
    const float bezierControl = 14.0f;

    std::string path;

    // -- Buccal edge: left to right --
    path += fmt::format( "M{:.1f},{:.1f}", startX, buccalValley( startX ) );
    path += fmt::format(
        " C{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", startX + bezierControl, buccalValley( startX ),
        xs[0] - bezierControl, buccalPeak( xs[0] ), xs[0], buccalPeak( xs[0] ) );

    for ( size_t i = 0; i + 1 < xs.size(); ++i )
    {
        const float midX = ( xs[i] + xs[i + 1] ) / 2.0f;
        path += fmt::format(
            " C{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", xs[i] + bezierControl, buccalPeak( xs[i] ),
            midX - bezierControl, buccalValley( midX ), midX, buccalValley( midX ) );
        path += fmt::format(
            " C{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", midX + bezierControl, buccalValley( midX ),
            xs[i + 1] - bezierControl, buccalPeak( xs[i + 1] ), xs[i + 1], buccalPeak( xs[i + 1] ) );
    }

    path += fmt::format(
        " C{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", xs.back() + bezierControl, buccalPeak( xs.back() ),
        endX - bezierControl, buccalValley( endX ), endX, buccalValley( endX ) );

    // Right end-cap
    path += fmt::format( " L{:.1f},{:.1f}", endX, lingualValley( endX ) );

    // -- Lingual edge: right to left --
    path += fmt::format(
        " C{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", endX - bezierControl, lingualValley( endX ),
        xs.back() + bezierControl, lingualPeak( xs.back() ), xs.back(), lingualPeak( xs.back() ) );

    for ( int i = (int)xs.size() - 1; i >= 1; --i )
    {
        const float midX = ( xs[i] + xs[i - 1] ) / 2.0f;
        path += fmt::format(
            " C{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", xs[i] - bezierControl, lingualPeak( xs[i] ),
            midX + bezierControl, lingualValley( midX ), midX, lingualValley( midX ) );
        path += fmt::format(
            " C{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", midX - bezierControl, lingualValley( midX ),
            xs[i - 1] + bezierControl, lingualPeak( xs[i - 1] ), xs[i - 1], lingualPeak( xs[i - 1] ) );
    }

    path += fmt::format(
        " C{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", xs[0] - bezierControl, lingualPeak( xs[0] ),
        startX + bezierControl, lingualValley( startX ), startX, lingualValley( startX ) );
    path += " Z";
    return path;
}

// ---------------------------------------------------------------------------
// Template data section builders
// ---------------------------------------------------------------------------

static void buildHeaderFields( const Json::Value& input, Json::Value& out )
{
    const Json::Value& header = input["Header"];
    out["case_id"] = header["CaseCloudCMSId"];
    out["patient_name"] = header["Patient First Name"].asString() + " " + header["Patient Last Name"].asString();
    out["doctor_name"] = header["Doctor First Name"].asString() + " " + header["Doctor Last Name"].asString();
    Logs::info( "buildHeaderFields: case_id={}", out["case_id"].asString() );
}

static void buildAlignerCounts( const Json::Value& setup, Json::Value& out )
{
    const int maxAlignersCount = setup["Maxillary aligners number"].asInt();
    const int mandAlignersCount = setup["Mandibular aligners number"].asInt();
    const int totalSteps = std::max( maxAlignersCount, mandAlignersCount );

    out["max_aligners"] = maxAlignersCount;
    out["mand_aligners"] = mandAlignersCount;
    out["max_passive"] = totalSteps - maxAlignersCount;
    out["mand_passive"] = totalSteps - mandAlignersCount;
}

static void buildPhotoPages( const std::vector<std::filesystem::path>& photos, Json::Value& out )
{
    const int photosPerPage = 9;
    const int totalPhotos = (int)photos.size();
    out["photo_pages"] = Json::Value( Json::arrayValue );

    for ( int pageIndex = 0; pageIndex * photosPerPage < totalPhotos; ++pageIndex )
    {
        Json::Value page;
        page["photos"] = Json::Value( Json::arrayValue );

        const int rangeStart = pageIndex * photosPerPage;
        const int rangeEnd = std::min( rangeStart + photosPerPage, totalPhotos );
        for ( int i = rangeStart; i < rangeEnd; ++i )
        {
            const std::string uri = photoDataUri( photos[i] );
            if ( uri.empty() )
            {
                Logs::warn( "buildPhotoPages: skipping unreadable photo: {}", photos[i].string() );
                continue;
            }
            Json::Value photo;
            photo["src"] = uri;
            page["photos"].append( photo );
        }

        if ( page["photos"].size() > 0 )
            out["photo_pages"].append( page );
    }

    Logs::info( "buildPhotoPages: {} photo(s) -> {} page(s)", totalPhotos, out["photo_pages"].size() );
}

static void buildClinicalData( const Json::Value& input, const Json::Value& setup, Json::Value& out )
{
    Json::Value& clinical = out["clinical"];

    // DoctorsComments may live at setup level or at the top-level input object
    std::string doctorsComments;
    if ( setup.isMember( "DoctorsComments" ) )
        doctorsComments = setup["DoctorsComments"].asString();
    else if ( input.isMember( "DoctorsComments" ) )
        doctorsComments = input["DoctorsComments"].asString();
    else
        Logs::warn( "buildClinicalData: DoctorsComments field not found in JSON" );

    clinical["doctors_notes"] = doctorsComments;
}

static AttachmentMap buildAttachmentMap( const Json::Value& setup )
{
    AttachmentMap result;
    for ( const Json::Value& toothEntry : setup["AttachmentsSection"] )
    {
        const int fdi = toothEntry["FDI"].asInt();
        if ( !toothEntry.isMember( "Attachments" ) )
            continue;

        AttachInfo info;
        for ( const Json::Value& attachment : toothEntry["Attachments"] )
        {
            const bool isAdditive = attachment["Volume Modification Type"].asString() == "Additive";
            if ( isAdditive )
                ++info.additiveCount;
            else
                ++info.subtractiveCount;

            const int stageStart = attachment.isMember( "Stage Start" ) ? attachment["Stage Start"].asInt() : 0;
            const int stageEnd = attachment.isMember( "Stage End" ) ? attachment["Stage End"].asInt() : 0;
            info.items.push_back( { isAdditive, stageStart, stageEnd } );
        }

        if ( !info.items.empty() )
            result[fdi] = std::move( info );
    }
    return result;
}

// Build tooth data for the arch layout used on pages 3 (separation) and 4 (attachments).
static void buildArchTeeth(
    const Json::Value& setup, const Json::Value& coords, const AttachmentMap& attachMap, Json::Value& out )
{
    out["teeth"] = Json::Value( Json::arrayValue );

    for ( const Json::Value& toothSpec : setup["AlignersSpecificationSection"] )
    {
        const int fdi = toothSpec["FDI"].asInt();
        const bool isUpper = ToothID::fromFdi( fdi ).isUpper();

        Json::Value tooth;
        tooth["fdi"] = fdi;
        tooth["missing"] = ( toothSpec["status"].asString() == "NotExist" );
        tooth["extracted"] = ( toothSpec["status"].asString() == "Extracted" );

        const float coordX = coords[std::to_string( fdi )]["x"].asFloat();
        float coordY = coords[std::to_string( fdi )]["y"].asFloat();
        if ( fdi >= 30 )
            coordY += kArchOffsetYLower;
        const float toothCX = kArchOffsetX + coordX;
        const float toothCY = coordY;

        tooth["x"] = toothCX;
        tooth["y"] = toothCY;
        tooth["is_upper"] = isUpper;

        const auto attachIt = attachMap.find( fdi );
        const bool hasAttachment = ( attachIt != attachMap.end() );
        tooth["has_att"] = hasAttachment;
        tooth["add_att"] = hasAttachment ? attachIt->second.additiveCount : 0;
        tooth["sub_att"] = hasAttachment ? attachIt->second.subtractiveCount : 0;

        if ( hasAttachment )
        {
            const auto& items = attachIt->second.items;
            const int count = static_cast<int>( items.size() );
            const float halfHeight = naturalToothDims( fdi ).second / 2.0f;

            const float circleRadius = ( count == 1 ) ? 5.0f : 3.0f;
            const float circleSpacing = 8.0f;

            const float circleY = isUpper ? toothCY - halfHeight * 0.45f : toothCY + halfHeight * 0.45f;
            const float lineY1 = isUpper ? toothCY - halfHeight - 4.0f : toothCY + halfHeight + 4.0f;
            const float lineY2 = isUpper ? lineY1 - 22.0f : lineY1 + 22.0f;

            Json::Value attachCircles( Json::arrayValue );
            for ( int i = 0; i < count; ++i )
            {
                const float offsetX = ( count == 1 ) ? 0.0f : ( i - ( count - 1 ) / 2.0f ) * circleSpacing;
                Json::Value circle;
                circle["cx"] = toothCX + offsetX;
                circle["cy"] = circleY;
                circle["r"] = circleRadius;
                circle["fill"] = items[i].isAdditive ? "#2563eb" : "#ef4444";
                attachCircles.append( circle );
            }
            tooth["att_circles"] = attachCircles;
            tooth["att_line_y1"] = lineY1;
            tooth["att_line_y2"] = lineY2;

            const float labelLineHeight = 10.0f;
            Json::Value attachLabels( Json::arrayValue );
            for ( int i = 0; i < count; ++i )
            {
                const float labelY =
                    isUpper ? lineY2 - 6.0f - i * labelLineHeight : lineY2 + 11.0f + i * labelLineHeight;

                Json::Value label;
                label["text"] = fmt::format( "{}&ndash;{}", items[i].from, items[i].to );
                label["fill"] = items[i].isAdditive ? "#2563eb" : "#ef4444";
                label["y"] = labelY;
                attachLabels.append( label );
            }
            tooth["att_labels"] = attachLabels;
        }
        else
        {
            tooth["att_circles"] = Json::Value( Json::arrayValue );
            tooth["att_labels"] = Json::Value( Json::arrayValue );
            tooth["att_line_y1"] = 0.0f;
            tooth["att_line_y2"] = 0.0f;
        }

        out["teeth"].append( tooth );
    }
}

// Build IPR data for the separation scheme on page 3.
static void buildIprGeometry( const Json::Value& setup, const Json::Value& coords, Json::Value& out )
{
    // ---- Collect raw per-contact stage values ----
    out["ipr"] = Json::Value( Json::arrayValue );
    for ( const Json::Value& contact : setup["IPRSection"]["ContactIPR"] )
    {
        const Json::Value& stagesField = contact["iprAtStages"];
        if ( stagesField.isNull() || ( stagesField.isArray() && stagesField.empty() ) )
            continue;

        Json::Value item;
        item["t1"] = contact["toothFDI"];
        item["t2"] = contact["nextToothFDI"];

        Json::Value rawStages( Json::arrayValue );
        float totalValue = 0.0f;
        for ( const Json::Value& stageObj : stagesField )
        {
            for ( auto it = stageObj.begin(); it != stageObj.end(); ++it )
            {
                const float stageValue = ( *it ).asFloat();
                Json::Value stage;
                stage["stage"] = std::stoi( it.key().asString() );
                stage["raw"] = stageValue;
                rawStages.append( stage );
                totalValue += stageValue;
            }
        }

        if ( rawStages.empty() )
            continue;

        item["value"] = formatIprValue( totalValue );
        item["multi"] = ( rawStages.size() > 1 );
        item["stages_raw"] = rawStages;
        out["ipr"].append( item );
    }

    // ---- Compute per-entry display geometry ----
    const float hexSize = 9.0f;
    const float hexHalfHeight = hexSize * 0.866f;
    const float stickLength = 25.0f;
    const float stageSpacing = 18.0f;
    const float separatorGap = 3.0f;
    const float totalHexGap = hexHalfHeight + 4.0f;
    const float labelShift = 12.0f;

    for ( Json::Value& ipr : out["ipr"] )
    {
        const int fdi1 = ipr["t1"].asInt();
        const int fdi2 = ipr["t2"].asInt();
        const float x1 = coords[std::to_string( fdi1 )]["x"].asFloat();
        const float x2 = coords[std::to_string( fdi2 )]["x"].asFloat();
        const float contactX = kArchOffsetX + ( x1 + x2 ) / 2.0f;
        const float yBase = coords[std::to_string( fdi1 )]["y"].asFloat();
        const bool isUpper = ToothID::fromFdi( fdi1 ).isUpper();

        const float direction = isUpper ? -1.0f : +1.0f;

        // Stage number is centred on contactX; hex column is to the right
        const float hexColumnX = contactX + 14.0f;

        const float lineStartY = isUpper ? yBase - 5.0f : yBase + 5.0f + kArchOffsetYLower;
        const float lineEndY = lineStartY + direction * stickLength;
        const float stage0Y = lineEndY + direction * labelShift;

        const int stageCount = (int)ipr["stages_raw"].size();

        Json::Value stageEntries( Json::arrayValue );
        for ( int k = 0; k < stageCount; ++k )
        {
            const Json::Value& rawStage = ipr["stages_raw"][k];
            const float stageY = stage0Y + direction * k * stageSpacing;

            Json::Value entry;
            entry["stage"] = rawStage["stage"];
            entry["val"] = formatIprValue( rawStage["raw"].asFloat() );
            entry["hex_y"] = stageY;
            entry["hex_cx"] = hexColumnX;
            entry["poly"] = makeHexagonPolygon( hexColumnX, stageY, hexSize );
            entry["lbl_x"] = contactX;
            entry["lbl_y"] = stageY + 3.5f;
            stageEntries.append( entry );
        }

        const float lastStageY = stage0Y + direction * ( stageCount - 1 ) * stageSpacing;
        const float separatorY = lastStageY + direction * ( hexHalfHeight + separatorGap );
        const float totalHexY = separatorY + direction * totalHexGap;

        ipr["stages"] = stageEntries;
        ipr["sep_y"] = separatorY;
        ipr["sep_x1"] = contactX - 2.0f;
        ipr["sep_x2"] = hexColumnX + hexSize + 2.0f;
        ipr["tot_cx"] = hexColumnX;
        ipr["hex_y"] = totalHexY;
        ipr["polygon_points"] = makeHexagonPolygon( hexColumnX, totalHexY, hexSize );
        ipr["x"] = contactX;
        ipr["y_start"] = lineStartY;
        ipr["y_end"] = lineEndY;
    }
}

// Build the linear tooth layout and aligner body paths for page 5.
static void buildLinearLayout(
    const Json::Value& setup, const Json::Value& builtIpr, const AttachmentMap& attachMap, Json::Value& out )
{
    const std::vector<int> upperOrder = { 18, 17, 16, 15, 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27, 28 };
    const std::vector<int> lowerOrder = { 48, 47, 46, 45, 44, 43, 42, 41, 31, 32, 33, 34, 35, 36, 37, 38 };

    // FDI -> tooth spec lookup
    std::map<int, const Json::Value*> specMap;
    for ( const Json::Value& toothSpec : setup["AlignersSpecificationSection"] )
        specMap[toothSpec["FDI"].asInt()] = &toothSpec;

    // {fdi, fdi} -> IPR display value lookup (symmetric)
    std::map<std::pair<int, int>, std::string> iprValueMap;
    for ( const Json::Value& iprEntry : builtIpr )
    {
        const int t1 = iprEntry["t1"].asInt();
        const int t2 = iprEntry["t2"].asInt();
        const std::string value = iprEntry["value"].asString();
        iprValueMap[{ t1, t2 }] = value;
        iprValueMap[{ t2, t1 }] = value;
    }

    // Buccal edge valley Y (used for IPR hex positioning):
    //   upper arch: buccal is above -> valley = centerY - amplitude + depth
    //   lower arch: buccal is below -> valley = centerY + amplitude - depth
    const float upperBuccalValleyY = kLinearCenterY - kAlignerAmplitude + kAlignerScallopDepth; // = 82
    const float lowerBuccalValleyY = kLinearCenterY + kAlignerAmplitude - kAlignerScallopDepth; // = 118

    auto buildArch = [&]( const std::vector<int>& order, float buccalValleyY, bool isUpperArch, Json::Value& archArray,
                          std::vector<float>& xPositions )
    {
        archArray = Json::Value( Json::arrayValue );
        const float centerIndex = ( order.size() - 1 ) / 2.0f;

        for ( size_t i = 0; i < order.size(); ++i )
        {
            const int fdi = order[i];
            const float toothX = kLinearStartX + i * kLinearStepX;
            xPositions.push_back( toothX );

            // Parabolic arch curve: molars curve toward the buccal side
            const float distFromCenter = std::fabs( (float)i - centerIndex );
            const float toothCurveAmp = 20.0f;
            const float normalizedDist = centerIndex > 0.0f ? distFromCenter / centerIndex : 0.0f;
            const float curveOffset = toothCurveAmp * normalizedDist * normalizedDist;
            const float toothY = kLinearCenterY + ( isUpperArch ? curveOffset : -curveOffset );

            Json::Value tooth;
            tooth["fdi"] = fdi;
            tooth["x"] = toothX;
            tooth["y"] = toothY;

            const auto [naturalW, naturalH] = naturalToothDims( fdi );
            tooth["img_w"] = naturalW;
            tooth["img_h"] = naturalH;
            tooth["half_w"] = naturalW / 2.0f;
            tooth["half_h"] = naturalH / 2.0f;

            const auto specIt = specMap.find( fdi );
            tooth["missing"] = specIt != specMap.end() && ( ( *specIt->second )["status"].asString() == "NotExist" );
            tooth["extracted"] = specIt != specMap.end() && ( ( *specIt->second )["status"].asString() == "Extracted" );

            const auto attachIt = attachMap.find( fdi );
            tooth["add_att"] = attachIt != attachMap.end() ? attachIt->second.additiveCount : 0;
            tooth["sub_att"] = attachIt != attachMap.end() ? attachIt->second.subtractiveCount : 0;

            // IPR between this tooth and the next tooth in display order
            tooth["has_ipr"] = false;
            tooth["ipr_val"] = "";
            tooth["ipr_x"] = toothX;
            tooth["ipr_hex_y"] = 0.0f;
            tooth["ipr_poly"] = "";

            if ( i + 1 < order.size() )
            {
                const int nextFdi = order[i + 1];
                const auto iprIt = iprValueMap.find( { fdi, nextFdi } );
                if ( iprIt != iprValueMap.end() )
                {
                    const float iprHexSize = 8.0f;
                    const float iprX = ( toothX + ( kLinearStartX + ( i + 1 ) * kLinearStepX ) ) / 2.0f;
                    const float hexY = isUpperArch ? ( buccalValleyY - 18.0f ) : ( buccalValleyY + 18.0f );
                    const float lineEndY =
                        isUpperArch ? ( hexY + iprHexSize * 0.866f ) : ( hexY - iprHexSize * 0.866f );

                    tooth["has_ipr"] = true;
                    tooth["ipr_val"] = iprIt->second;
                    tooth["ipr_x"] = iprX;
                    tooth["ipr_hex_y"] = hexY;
                    tooth["ipr_poly"] = makeHexagonPolygon( iprX, hexY, iprHexSize );
                    tooth["ipr_line_y1"] = buccalValleyY;
                    tooth["ipr_line_y2"] = lineEndY;
                }
            }

            archArray.append( tooth );
        }
    };

    std::vector<float> upperXs, lowerXs;
    buildArch( upperOrder, upperBuccalValleyY, true, out["upper_linear"], upperXs );
    buildArch( lowerOrder, lowerBuccalValleyY, false, out["lower_linear"], lowerXs );

    const float curveAmplitude = 20.0f;
    out["upper_aligner_path"] =
        makeAlignerBodyPath( upperXs, kLinearCenterY, true, kAlignerAmplitude, kAlignerScallopDepth, curveAmplitude );
    out["lower_aligner_path"] =
        makeAlignerBodyPath( lowerXs, kLinearCenterY, false, kAlignerAmplitude, kAlignerScallopDepth, curveAmplitude );
}

// Subfolder of html_template/teeth holding the silhouettes of the selected notation.
// The name comes from the enumerator, so a folder has to be added beside every ToothIdFormat
// and renaming one renames the folder; a missing folder only costs the pictures in the report.
static std::string toothSilhouetteFolder()
{
    std::string folder{ magic_enum::enum_name( toothIdFormat() ) };
    std::transform( folder.begin(), folder.end(), folder.begin(), []( const char c ) { return char( tolower( c ) ); } );
    return folder;
}

// ---------------------------------------------------------------------------
// Top-level data normalizer: assembles the full JSON context for the template.
// ---------------------------------------------------------------------------
Json::Value normalizeForTemplate(
    const Json::Value& input, const Json::Value& coords, const std::vector<std::filesystem::path>& photos )
{
    Json::Value out;

    out["notation"] = toothSilhouetteFolder();
    buildHeaderFields( input, out );

    int activeJawPairIndex = DataModel::Case::instance().getActiveJawPairIndex();
    if ( input["Setups"].isArray() && int( input["Setups"].size() ) > activeJawPairIndex )
    {
        const Json::Value& setup = input["Setups"][activeJawPairIndex];
        buildAlignerCounts( setup, out );
        buildPhotoPages( photos, out );
        buildClinicalData( input, setup, out );

        const AttachmentMap attachMap = buildAttachmentMap( setup );
        buildArchTeeth( setup, coords, attachMap, out );
        buildIprGeometry( setup, coords, out );
        buildLinearLayout( setup, out["ipr"], attachMap, out );

        Logs::info( "normalizeForTemplate: done, teeth={}, ipr={}", out["teeth"].size(), out["ipr"].size() );
        return out;
    }
    else
    {
        Logs::error( "Active Setup {} not found in the json.", activeJawPairIndex );
        return {};
    }
}

// ---------------------------------------------------------------------------
// Template rendering helpers
// ---------------------------------------------------------------------------

// Replace every src="<path>" and href="<path>" in htmlContent with base64 data URIs.
// http(s) URLs, anchors (#), data: URIs, and empty values are left untouched.
// searchRoots is a list of directories searched in order for each relative path.
//
// FORMAT CONTRACT: this function is intentionally a simple scanner, not a full
// HTML parser.  It processes only HTML that we ourselves generate (inja output
// from template.html), which always uses the canonical form:
//   attr="value"   -- double quotes, no spaces around '='
// Do NOT pass arbitrary third-party HTML through this function.  If the
// template is ever changed to use single-quoted attributes or spaces around
// '=', the needles below must be updated accordingly.
static std::string embedResources(
    const std::string& htmlContent, const std::vector<std::filesystem::path>& searchRoots )
{
    // Matches the canonical attribute syntax produced by our template renderer.
    // See FORMAT CONTRACT above before modifying.
    const std::string needles[] = { "src=\"", "href=\"" };

    std::string result;
    size_t pos = 0;

    while ( pos < htmlContent.size() )
    {
        // Find whichever attribute prefix comes first
        size_t bestPos = std::string::npos;
        size_t bestNeedle = 0;
        for ( size_t ni = 0; ni < std::size( needles ); ++ni )
        {
            const size_t found = htmlContent.find( needles[ni], pos );
            if ( found < bestPos )
            {
                bestPos = found;
                bestNeedle = ni;
            }
        }

        if ( bestPos == std::string::npos )
        {
            result += htmlContent.substr( pos );
            break;
        }

        const std::string& needle = needles[bestNeedle];
        result += htmlContent.substr( pos, bestPos - pos );

        const size_t valueStart = bestPos + needle.size();
        const size_t valueEnd = htmlContent.find( '"', valueStart );
        if ( valueEnd == std::string::npos )
        {
            result += htmlContent.substr( bestPos );
            break;
        }

        const std::string ref = htmlContent.substr( valueStart, valueEnd - valueStart );

        const bool shouldSkip = ref.empty() || ref.rfind( "data:", 0 ) == 0 || ref.rfind( "http", 0 ) == 0 ||
            ref.rfind( "#", 0 ) == 0 || ref.rfind( "javascript:", 0 ) == 0;

        if ( shouldSkip )
        {
            result += needle + ref + "\"";
            pos = valueEnd + 1;
            continue;
        }

        // Search for the file in the provided roots
        std::filesystem::path resolvedPath;

        if ( ref == SI::UI::cWideLogoIcon )
        {
            const std::filesystem::path path = ImGuiHelpers::getSvgFileByNameFromResource( SI::UI::cWideLogoIcon );
            if ( path.empty() || !std::filesystem::exists( path ) )
                Logs::warn( "{} not found in resource directory", SI::UI::cWideLogoIcon );
            else
                resolvedPath = path;
        }
        else
            for ( const auto& root : searchRoots )
            {
                auto candidate = root / ref;
                if ( std::filesystem::exists( candidate ) )
                {
                    resolvedPath = candidate;
                    break;
                }
            }

        if ( resolvedPath.empty() )
        {
            Logs::warn( "embedResources: resource not found in any search root: {}", ref );
            result += needle + ref + "\"";
        }
        else
        {
            const auto dataUri = photoDataUri( resolvedPath );
            result += needle + ( dataUri.empty() ? ref : dataUri ) + "\"";
        }

        pos = valueEnd + 1;
    }
    return result;
}

namespace
{

// An account's resources mirror our resource folder in the user one; a template file found there wins over ours.
std::vector<std::filesystem::path> sTemplateRoots()
{
    return {
        Utils::Platform::userResourceDir() / "html_template",
        Utils::Platform::resourceDir() / "resource" / "html_template" };
}

// The first root holding the file, or our own copy of it when none does.
std::filesystem::path sTemplateFile(
    const std::vector<std::filesystem::path>& roots, const std::filesystem::path& name )
{
    std::error_code ec;
    for ( const auto& root : roots )
        if ( std::filesystem::exists( root / name, ec ) )
            return root / name;
    return roots.back() / name;
}

} // namespace

// Render the inja template file using the pre-written JSON data file.
// Returns an empty string and logs on failure.
static std::string renderTemplate(
    const std::filesystem::path& templateFile, const std::filesystem::path& dataFile,
    const std::vector<std::filesystem::path>& roots )
{
    inja::Environment env;
    // inja looks an include up beside the file including it; here each file is looked up on its own
    env.set_search_included_templates_in_files( false );
    env.set_include_callback( [&env, &roots]( const std::string&, const std::string& name )
                              { return env.parse_template( sTemplateFile( roots, name ).string() ); } );
    std::string result;
    try
    {
        result = env.render_file_with_json_file( templateFile.string(), dataFile.string() );
    }
    catch ( const std::exception& e )
    {
        Logs::error( "renderTemplate: inja render failed: {}", e.what() );
        return {};
    }
    return result;
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
const std::filesystem::path CaseSummaryHtml::getHtmlFile(
    const std::filesystem::path& saveFolder, const std::vector<std::filesystem::path>* iDownloadedFiles )
{
    if ( saveFolder.empty() )
    {
        Logs::error( "CaseSummaryHtml::html: save folder path is empty" );
        return {};
    }

    std::vector<std::filesystem::path> photos;
    if ( iDownloadedFiles )
        photos = *iDownloadedFiles;

    // ---- Save raw case summary JSON ----
    const auto rawJsonPath = saveFolder / CaseSummaryJson::getSummaryJsonFileNameWithExtension();
    bool jsonFileSaved = false;
    const bool jsonOk = CaseSummaryJson::saveJsonIfApplicable( rawJsonPath, &jsonFileSaved );
    if ( !( jsonOk && jsonFileSaved ) )
    {
        Logs::error( "CaseSummaryHtml::html: failed to save case summary JSON" );
        return {};
    }

    // ---- Load raw case summary JSON ----
    Json::Value caseData;
    {
        const auto loadResult = Utils::FileIO::loadJsonFromFile( rawJsonPath );
        if ( !loadResult )
        {
            Logs::error( "CaseSummaryHtml::html: failed to load JSON from: {}", rawJsonPath.string() );
            return {};
        }
        caseData = loadResult.value();
    }

    // ---- Locate template resources ----
    const auto templateRoots = sTemplateRoots();
    const auto coordsPath = sTemplateFile( templateRoots, "coords.json" );
    const auto templatePath = sTemplateFile( templateRoots, "template.html" );

    if ( !std::filesystem::exists( templateRoots.back() ) )
        Logs::error( "CaseSummaryHtml::html: html_template directory not found: {}", templateRoots.back().string() );
    if ( !std::filesystem::exists( coordsPath ) )
        Logs::error( "CaseSummaryHtml::html: coords.json not found: {}", coordsPath.string() );
    if ( !std::filesystem::exists( templatePath ) )
        Logs::error( "CaseSummaryHtml::html: template.html not found: {}", templatePath.string() );

    // ---- Load tooth coordinates ----
    Json::Value coords;
    {
        const auto loadResult = Utils::FileIO::loadJsonFromFile( coordsPath );
        if ( !loadResult )
        {
            Logs::error( "CaseSummaryHtml::html: failed to load coords from: {}", coordsPath.string() );
            return {};
        }
        coords = loadResult.value();
    }

    // ---- Normalize data and save to intermediate JSON for inja ----
    Json::Value normalizedData = normalizeForTemplate( caseData, coords, photos );
    const auto normalizedJsonPath = saveFolder / "data_normalized.json";
    if ( !Utils::FileIO::saveJsonToFile( normalizedData, normalizedJsonPath ) )
        return {};

    // ---- Render HTML template ----
    std::string renderedHtml = renderTemplate( templatePath, normalizedJsonPath, templateRoots );
    if ( renderedHtml.empty() )
    {
        Logs::error( "CaseSummaryHtml::html: template rendering produced empty output" );
        return {};
    }

    // ---- Embed external resources as base64 data URIs ----
    // Photos are already encoded inside the normalized JSON;
    // only template-local assets need embedding here (logo, tooth SVGs, legends).
    renderedHtml = embedResources( renderedHtml, templateRoots );

    // ---- Write the self-contained HTML report ----
    const auto reportPath = saveFolder / "report.html";
    if ( !Utils::FileIO::saveTextToFile( renderedHtml, reportPath ) )
        return {};

    Logs::info( "CaseSummaryHtml::html: report written to {}", reportPath.string() );
    return reportPath;
}
