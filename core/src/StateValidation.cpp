// SPDX-License-Identifier: AGPL-3.0-or-later
// 由来: SONOVEIL Source/Core/StateValidation.cpp (docs/REUSE_LOG.md)。
#include "cheebow/audio/StateValidation.h"

#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace cheebow::audio::state
{
Result validate (std::span<const ParameterDescriptor> table, int stateVersion, int currentStateVersion,
                 std::span<const Entry> entries, std::string_view productName)
{
    Result r;
    if (stateVersion < 1)
    {
        r.error = "invalid stateVersion " + std::to_string (stateVersion);
        return r;
    }
    if (stateVersion > currentStateVersion)
    {
        r.error = "state was saved by a newer " + std::string (productName) + " (stateVersion " + std::to_string (stateVersion)
                + ", this build reads up to " + std::to_string (currentStateVersion) + ")";
        return r;
    }
    if (entries.size() > maxEntries)
    {
        r.error = "too many parameter entries (" + std::to_string (entries.size()) + ")";
        return r;
    }

    std::unordered_map<std::string_view, std::size_t> index;
    index.reserve (table.size());
    for (std::size_t i = 0; i < table.size(); ++i) index.emplace (table[i].id, i);

    std::vector<float> values (table.size());
    std::vector<bool> present (table.size(), false);
    std::unordered_set<std::string_view> seen;

    for (const auto& e : entries)
    {
        if (! seen.insert (e.id).second)
        {
            r.error = "duplicate parameter id: " + e.id;
            return r;
        }
        if (! std::isfinite (e.value))
        {
            r.error = "non-finite value for " + e.id;
            return r;
        }
        const auto found = index.find (e.id);
        if (found == index.end())
        {
            r.warnings.push_back ("unknown parameter ignored: " + e.id);
            continue;
        }
        const auto& d = table[found->second];
        // double のうちに範囲へ収めてから float にする: float に入らない有限の値 (1e300 など) をそのまま float にすると
        // 範囲外の変換 (未定義) で、結果の inf は端ではなく既定値になっていた (6H-R1 の K-3)。NaN と無限大は今までどおり
        // sanitise が既定値にする。範囲の中の値は、これまでと同じ float になる。
        const double limited = ! std::isfinite (e.value) ? e.value
                             : e.value < static_cast<double> (d.minValue) ? static_cast<double> (d.minValue)
                             : e.value > static_cast<double> (d.maxValue) ? static_cast<double> (d.maxValue) : e.value;
        const float sanitised = sanitise (d, static_cast<float> (limited));
        if (std::abs (static_cast<double> (sanitised) - e.value) > 1.0e-4 * static_cast<double> (d.maxValue - d.minValue))
            r.warnings.push_back ("value adjusted into range: " + e.id);
        values[found->second] = sanitised;
        present[found->second] = true;
    }

    for (std::size_t i = 0; i < table.size(); ++i)
    {
        if (present[i]) continue;
        values[i] = table[i].defaultValue;
        r.warnings.push_back ("missing parameter set to default: " + std::string (table[i].id));
    }

    r.ok = true;
    r.values = std::move (values);
    return r;
}
} // namespace cheebow::audio::state
