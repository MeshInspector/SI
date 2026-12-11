#pragma once
#include "exports.h"

#include "ToothId.h"
#include "XfExtractor.h"

#include "Utils/Reflection.h"

#include <array>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Which activator an automatic placement puts on a tooth, and what shape stands behind it. The preset
// lives in the configuration; scripts/attachments/presets_from_csv.py writes its `teeth` half.
namespace AttachmentPresets
{

// The two ends of an interval, written in the configuration as a pair - [ -3.0, 10.0 ] - with null for
// an end left open: [ 0.2, null ] is every value above 0.2. Nothing asks the ends to be symmetric.
using Interval = std::pair<std::optional<float>, std::optional<float>>;

// What a rule asks of one movement axis: to fall inside an interval, or outside one. An axis a rule
// leaves out takes no part in it - that is the "any" cell of the table, not a condition that always holds.
// An end of the interval counts as outside, so "outside 6" above "inside 6" answers every rotation, the
// 6 itself going to the first: at the threshold the movement is the large one.
struct Bounds
{
    std::optional<Interval> inside;
    std::optional<Interval> outside;

    [[nodiscard]] bool empty() const { return !inside && !outside; }
    // Whether the value clears every bound set here; an empty Bounds holds trivially, so ask empty() first.
    [[nodiscard]] DATAMODEL_API bool holds( float value ) const;

    MLHELPERS_REFLECTED(("inside", inside)("outside", outside))
};

// How the conditions of one rule combine. Lower case on purpose: these are the words the configuration
// holds, and the reflection reads an enum by the name of its enumerator.
enum class Match
{
    all,
    any
};

// Angles are in degrees, lengths in mm. An axis a rule says nothing about is left out of the
// configuration, which the reflection allows only for an optional.
struct Rule
{
    std::string activator;
    Match match = Match::all;
    std::optional<Bounds> rotation;
    std::optional<Bounds> buccal;
    std::optional<Bounds> occlusal;
    std::optional<Bounds> mesial;
    std::optional<Bounds> angulation;
    std::optional<Bounds> inclination;

    MLHELPERS_REFLECTED(("activator", activator)("match", match)("rotation", rotation)("buccal", buccal)
        ("occlusal", occlusal)("mesial", mesial)("angulation", angulation)("inclination", inclination))
};

// Everything about one axis, so that adding a seventh is a line here rather than an edit in every place
// that walks them: what the configuration calls it, which condition of a rule it is, what the planned
// movement measures along it, and how a table writes that number. Angles come in degrees, lengths in mm.
struct Axis
{
    const char* key; // as the configuration spells it, and as shapeBySign names it
    std::optional<Bounds> Rule::* bounds;
    float ( *value )( const XfUtils::TransformValues& movement );
    const char* label; // the caption, read under the "Teeth movement" context
    const char* unit;
    int decimals;
    XfUtils::TransformType type; // which sign of the per-quadrant table the value carries
};

// The six of them, in the order the teeth movement table lists its rows.
[[nodiscard]] DATAMODEL_API const std::array<Axis, 6>& axes();

// The rules of one tooth, however many. They are tried in order and the first one that holds wins, which
// is how a rule for several movements at once displaces the single-movement ones below it.
struct ToothRules
{
    std::optional<std::vector<Rule>> priorities;
    // The three of the preset as it was written before the list. Read so that a configuration of an
    // account keeps working; present means it is what the account wrote, so it wins over the list.
    std::optional<Rule> first;
    std::optional<Rule> second;
    std::optional<Rule> third;

    MLHELPERS_REFLECTED(("priorities", priorities)("first", first)("second", second)("third", third))
};

// What a rule says about one axis, or nullptr when it says nothing.
[[nodiscard]] DATAMODEL_API const Bounds* boundsOn( const Rule& rule, const Axis& axis );

// The rules of a tooth in the order they are tried.
[[nodiscard]] DATAMODEL_API std::vector<const Rule*> rulesInOrder( const ToothRules& tooth );

// Whether a key of `teeth` is an FDI number, "17" or "26", which is how the configuration keys a tooth.
[[nodiscard]] DATAMODEL_API bool isFdiKey( const std::string& key );

// Where the attachment comes from. Two shapes appear when the library keeps a mirrored pair, and then
// the sign of one axis picks between them - a rotation clockwise and counterclockwise, say.
struct ShapeBySign
{
    std::string axis;
    std::string positive;
    std::string negative;

    MLHELPERS_REFLECTED(("axis", axis)("positive", positive)("negative", negative))
};

// The same shape serves both, turned a quarter around the normal of the surface it sits on. Lower case
// for the same reason as Match: these are the words the configuration holds.
enum class Orientation
{
    horizontal,
    vertical
};

// The height along the crown a placement is measured from, in the tooth's own basis.
enum class Anchor
{
    crownCenter, // halfway up the crown, and what a preset that says nothing gets
    cervical, // the gum end of the crown
    occlusal // the biting end
};

// Where on the crown the attachment sits, the offsets in millimetres along the occlusal and mesial axes.
// Anything left out is the default: halfway up the crown, no offset either way.
struct Placement
{
    std::optional<Anchor> anchor;
    std::optional<float> offset;
    std::optional<float> mesialOffset;

    MLHELPERS_REFLECTED(("anchor", anchor)("offset", offset)("mesialOffset", mesialOffset))
};

// Everything about an activator that does not depend on the tooth, so that a change of library is a
// change here rather than in every rule that names it.
struct Activator
{
    // What to call it on screen: the id it is keyed by is ours and says nothing to an orthodontist.
    // Without a title the id has to do.
    std::optional<std::string> title;
    std::string library;
    std::string shape;
    std::optional<ShapeBySign> shapeBySign;
    std::optional<Orientation> orientation;
    std::optional<Placement> position;

    MLHELPERS_REFLECTED(("title", title)("library", library)("shape", shape)("shapeBySign", shapeBySign)
        ("orientation", orientation)("position", position))
};

struct Preset
{
    // Keyed by the activator id the rules name.
    std::map<std::string, Activator> activators;
    // Keyed by the FDI number of the tooth, as a string - "17", "26" - which is how the table writes it.
    std::map<std::string, ToothRules> teeth;

    MLHELPERS_REFLECTED(("activators", activators)("teeth", teeth))
};

// The activator the preset puts on `tooth`, or nothing when no rule of that tooth holds. `movement` is a
// delta transform as TeethTransforms::getToothDeltaTransform returns it, already signed per quadrant.
// `trace` gets a log line per rule of the tooth: pass or fail, by which conditions, set up or skipped.
[[nodiscard]] DATAMODEL_API std::optional<std::string> chooseActivator(
    const Preset& preset, const ToothID tooth, const XfUtils::TransformValues& movement,
    std::vector<std::string>* trace = nullptr );

// Whether the rule holds for that movement. A rule with no conditions left never holds: it would
// otherwise fire on every tooth, which is what a table full of "any" cells would quietly ask for.
[[nodiscard]] DATAMODEL_API bool ruleHolds( const Rule& rule, const XfUtils::TransformValues& movement );

// A movement along an axis the way the teeth movement table rounds it, a near-zero as zero.
[[nodiscard]] DATAMODEL_API std::string valueText( float value, int decimals );

// The same, with as many more digits as it takes not to round the value onto an end of `bounds`.
[[nodiscard]] DATAMODEL_API std::string valueText( float value, int decimals, const Bounds& bounds );

// The words a condition is written in: English for the log, the interface passes them translated.
struct BoundsWords
{
    std::string between = "> {:g} and < {:g}";
    std::string above = "> {:g}";
    std::string below = "< {:g}";
    std::string beyond = "<= {:g} or >= {:g}";
    std::string atMost = "<= {:g}";
    std::string atLeast = ">= {:g}";
    std::string anyValue = "any value"; // an inside interval open at both ends
    std::string noValue = "no value"; // an outside interval open at both ends
    std::string both = "({}) and ({})"; // a condition with both an inside and an outside interval
};

// What a condition asks of its axis in comparison signs, both of its intervals and open ends included.
[[nodiscard]] DATAMODEL_API std::string boundsText( const Bounds& bounds, const BoundsWords& words = {} );

// The start of every logged line about a tooth of the automatic placement, the tooth in FDI and universal.
[[nodiscard]] DATAMODEL_API std::string autoPlacementLogPrefix( const ToothID tooth );

// Everything wrong with a preset, one line each: a tooth key that is not FDI, an undefined activator,
// a rule without conditions, a rule an earlier priority of the same tooth already answers.
[[nodiscard]] DATAMODEL_API std::vector<std::string> validate( const Preset& preset );

// What to call an activator on screen: the name the preset gives it, or the id it is keyed by when it
// gives none. Never the id alone where an orthodontist reads it.
[[nodiscard]] DATAMODEL_API std::string activatorName( const Preset& preset, const std::string& id );

// The preset of the current configuration, read once and reread when the configuration changes.
[[nodiscard]] DATAMODEL_API const Preset& currentPreset();

// The `teeth` half of a preset as it goes into the configuration, indented to sit where it is pasted.
[[nodiscard]] DATAMODEL_API std::string teethAsConfigJson( const std::map<std::string, ToothRules>& teeth, int indent );

// The whole `AutoPlacement` section: the rules a table brought back, with the activators of the preset
// they were read against - a table names an activator but says nothing of the shape behind it.
[[nodiscard]] DATAMODEL_API std::string presetAsConfigJson( const Preset& preset, int indent );

} // namespace AttachmentPresets
