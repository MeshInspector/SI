#pragma once
#include "exports.h"

#include "DataModel/AttachmentPresets.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

// The attachment preset in words of the interface: the explanation shown beside an attachment and the table
// an orthodontist edits. Kept apart from DataModel/AttachmentPresets.h because both translate.
namespace AttachmentPresets
{

// A line of the explanation below: the headline carries whether its rule holds as a whole, a condition
// whether the movement clears that one axis.
struct Explanation
{
    std::string text;
    std::optional<bool> holds;
};

// Why the preset answers what it answers for this tooth, one line each: the rule and every axis it asks
// about, against the movement planned now - not as it was when an attachment was placed. Name an
// activator to be told about its rule even after the movement stopped clearing it; leave it out for
// whichever rule holds now.
[[nodiscard]] DATAMODELUTILS_API std::vector<Explanation> explainChoice(
    const Preset& preset, const ToothID tooth, const XfUtils::TransformValues& movement,
    const std::string& activator = {} );

// The preset as the table an orthodontist reads and edits: one row per rule, words in the language of
// the interface, teeth in FDI whatever numbering the screen uses - Palmer is drawn with glyphs of our
// own font and would reach a spreadsheet as empty boxes. Columns are separated by semicolons, the way a
// spreadsheet of a comma-decimal locale expects; scripts/attachments/presets_from_csv.py reads it back.
[[nodiscard]] DATAMODELUTILS_API std::string presetAsTable( const Preset& preset );

// What a table edited by a customer says, and everything that could not be read - a tooth that is not
// FDI, an activator no preset defines, a condition in words nobody wrote. The rules come back empty when
// anything went wrong: half a preset is worse than none. `known` gives the activators, which a table names
// by title, as Save writes it, or by id, as one written by hand may.
struct TableRead
{
    std::map<std::string, ToothRules> teeth;
    std::vector<std::string> problems;
};

[[nodiscard]] DATAMODELUTILS_API TableRead presetFromTable( const std::string& table, const Preset& known );

} // namespace AttachmentPresets
